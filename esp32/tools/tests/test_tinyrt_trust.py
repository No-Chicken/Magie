"""Product signing configuration must fail closed before firmware compilation."""
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ec

SOURCE = Path(__file__).resolve().parents[1] / 'codegen' / 'generate_tinyrt_trust.py'


class TrustTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(SOURCE.is_file(), 'Product trust generator is missing')
        spec = importlib.util.spec_from_file_location('trust_generator', SOURCE)
        self.module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.module)
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        for scalar in (1, 2, 3):
            key = ec.derive_private_key(scalar, ec.SECP256R1()).public_key()
            (self.root / f'key{scalar}.sec1').write_bytes(key.public_bytes(
                serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint))

    def manifest(self, keys):
        path = self.root / 'trust.json'
        path.write_text(json.dumps({'keys': keys}), encoding='utf-8')
        return path

    def render(self, **kwargs):
        return self.module.render_trust_header(**kwargs)

    def test_s31_community_trust_is_pinned_and_fail_closed(self):
        root=SOURCE.parents[2]/'config/community'
        keys,_=self.module.read_keys(manifest=root/'trust.json')
        public=root/'community-app-signing.sec1'
        self.module.require_community_trust(keys,public)
        for changed in ([],[(100,'demo.',keys[0][2],'release')],[(1,'',keys[0][2],'release')],[(100,'',keys[0][2],'development')],keys+[(1,'',self.module.DEVELOPMENT_PUBLIC,'development')]):
            with self.subTest(keys=changed),self.assertRaises(ValueError):self.module.require_community_trust(changed,public)
        with self.assertRaises(ValueError):self.module.require_community_trust(keys,self.root/'key2.sec1')

    def test_no_authority_means_no_keys(self):
        self.assertIn('TINYRT_TRUSTED_KEY_COUNT 0', self.render())

    def test_aot_defaults_none_and_current_previous_release_are_explicit(self):
        text=self.render(public_key=self.root/'key2.sec1')
        self.assertIn('.aot_authority=TINYRT_AOT_AUTHORITY_NONE',text)
        keys=[{'key_id':i,'public_key':f'key{i}.sec1','app_id_prefix':'demo.','aot_authority':'release'} for i in (2,3)]
        text=self.render(manifest=self.manifest(keys))
        self.assertEqual(text.count('.aot_authority=TINYRT_AOT_AUTHORITY_RELEASE'),2)

    def test_public_key_never_gets_release_and_development_scope_is_explicit(self):
        entry={'key_id':1,'public_key':'key1.sec1','app_id_prefix':'demo.','aot_authority':'release'}
        with self.assertRaisesRegex(ValueError,'release'):
            self.render(manifest=self.manifest([entry]),allow_development_key=True)
        entry['aot_authority']='development'
        self.assertIn('TINYRT_AOT_AUTHORITY_DEVELOPMENT',self.render(manifest=self.manifest([entry]),allow_development_key=True))
        for prefix in ('','other.','demo','demoish.'):
            with self.subTest(prefix=prefix):
                self.assertIn('.app_id_prefix="'+prefix+'"',self.render(manifest=self.manifest([{**entry,'app_id_prefix':prefix}]),allow_development_key=True))
        for authority in ('RELEASE','unknown',1,True,None):
            with self.subTest(authority=authority),self.assertRaisesRegex(ValueError,'authority'):
                self.render(manifest=self.manifest([{**entry,'aot_authority':authority}]),allow_development_key=True)

    def test_public_development_key_requires_explicit_opt_in(self):
        with self.assertRaisesRegex(ValueError, 'development'):
            self.render(public_key=self.root / 'key1.sec1')
        text = self.render(public_key=self.root / 'key1.sec1', app_prefix='demo.',
                           allow_development_key=True)
        self.assertIn('.app_id_prefix="demo."', text)

    def test_two_publishers_and_disabled_key(self):
        path = self.manifest([
            {'key_id': 100, 'public_key': 'key2.sec1', 'app_id_prefix': 'acme.'},
            {'key_id': 101, 'public_key': 'key3.sec1', 'app_id_prefix': 'games.'},
            {'key_id': 102, 'public_key': 'no-longer-present.sec1',
             'app_id_prefix': 'retired.', 'enabled': False},
        ])
        text = self.render(manifest=path)
        self.assertIn('TINYRT_TRUSTED_KEY_COUNT 2', text)
        self.assertIn('.app_id_prefix="acme."', text)
        self.assertNotIn('.key_id=102', text)

    def test_duplicate_ids_and_unknown_fields_rejected(self):
        key = {'key_id': 100, 'public_key': 'key2.sec1', 'app_id_prefix': 'acme.'}
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            self.render(manifest=self.manifest([key, key]))
        with self.assertRaisesRegex(ValueError, 'fields'):
            self.render(manifest=self.manifest([{**key, 'enabeld': False}]))

    def test_duplicate_json_keys_rejected(self):
        path = self.root / 'trust.json'
        path.write_text('{"keys":[],"keys":[]}', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            self.render(manifest=path)

    def test_manifest_scope_must_be_explicit(self):
        with self.assertRaisesRegex(ValueError, 'fields'):
            self.render(manifest=self.manifest([{'key_id': 100, 'public_key': 'key2.sec1'}]))

    def test_invalid_curve_point_and_prefix_rejected(self):
        path = self.root / 'invalid.sec1'
        path.write_bytes(b'\x04' + bytes(64))
        with self.assertRaisesRegex(ValueError, 'P-256'):
            self.render(public_key=path)
        for prefix in ['evil"};', 'UPPER.', 'a' * 32]:
            with self.assertRaisesRegex(ValueError, 'prefix'):
                self.render(public_key=self.root / 'key2.sec1', app_prefix=prefix)

    def test_integer_types_and_configuration_ambiguity_rejected(self):
        for key_id in [-1, 2**32, True, 1.5]:
            with self.assertRaisesRegex(ValueError, 'key ID'):
                self.render(public_key=self.root / 'key2.sec1', key_id=key_id)
        with self.assertRaisesRegex(ValueError, 'one'):
            self.render(manifest=self.manifest([]), public_key=self.root / 'key2.sec1')


if __name__ == '__main__':
    unittest.main()
