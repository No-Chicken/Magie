"""Pinned public build provenance must match before enabling firmware AOT."""
import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

SOURCE=Path(__file__).resolve().parents[1]/'generate_tinyrt_profile.py'
sha=lambda data:hashlib.sha256(data).hexdigest()
def encoded(value):return (json.dumps(value,sort_keys=True)+'\n').encode('utf-8')

class ProfileTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(SOURCE.is_file(),'firmware AOT profile generator is missing')
        spec=importlib.util.spec_from_file_location('profile_generator',SOURCE)
        self.tool=importlib.util.module_from_spec(spec);spec.loader.exec_module(self.tool)
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup);self.root=Path(self.temp.name)
        self.compiler=self.root/'wamrc.exe';self.compiler.write_bytes(b'fixture compiler')
        self.patch=self.root/'compiler.patch';self.patch.write_bytes(b'compiler patch')
        self.runtime=self.root/'runtime.patch';self.runtime.write_bytes(b'runtime patch')
        self.options=['--target=xtensa','--cpu=esp32s3','--bounds-checks=1','--stack-bounds-checks=1',
                      '--opt-level=3','--size-level=0','--disable-simd','--disable-ref-types','--enable-loop-poll']
        self.lock=dict(schema=1,wamr=dict(url='upstream-wamr',commit='a'*40),llvm=dict(url='upstream-llvm',commit='b'*40),
                       patches=['compiler.patch','runtime.patch'],aot_format_version=5,target_options=self.options)
        self.source_lock=self.root/'source-lock.json';self.source_lock.write_bytes(encoded(self.lock))
        self.prov=dict(schema=1,source_lock_sha256=sha(self.source_lock.read_bytes()),sources={k:self.lock[k] for k in ('wamr','llvm')},
                       patches=[dict(name=p.name,sha256=sha(p.read_bytes())) for p in (self.patch,self.runtime)],
                       compiler=dict(path=str(self.compiler),sha256=sha(self.compiler.read_bytes())),target_options=self.options,
                       target_options_sha256=sha(json.dumps(self.options,separators=(',',':')).encode()))
        self.provenance=self.root/'provenance.json';self.provenance.write_bytes(encoded(self.prov))
        self.profile=dict(schema=1,provenance_sha256=sha(self.provenance.read_bytes()),
                          compiler_patch_sha256=sha(b''.join(bytes.fromhex(p['sha256']) for p in self.prov['patches'])),
                          runtime_patch_sha256=sha(bytes.fromhex(sha(self.runtime.read_bytes()))),runtime_abi_revision=1,
                          signing_key_id=7,signing_key_sha256='1'*64,development=False)
        self.release=self.root/'release-profile.json';self.release.write_bytes(encoded(self.profile))

    def render(self,**overrides):
        options=dict(enable_aot=True,source_lock=self.source_lock,provenance=self.provenance,release_profile=self.release,
                     runtime_patches=[self.runtime],target_arch='xtensa',target_cpu='esp32s3')
        options.update(overrides);return self.tool.render_profile(**options)

    def repin(self):
        self.source_lock.write_bytes(encoded(self.lock));self.prov['source_lock_sha256']=sha(self.source_lock.read_bytes())
        self.provenance.write_bytes(encoded(self.prov));self.profile['provenance_sha256']=sha(self.provenance.read_bytes())
        self.release.write_bytes(encoded(self.profile))

    def test_default_needs_no_files_and_all_profile_bytes_are_zero(self):
        text=self.tool.render_profile()
        self.assertIn('tinyrt_aot_profile_candidate={0}',text)
        self.assertNotIn('.enabled=true',text)

    def test_enabled_header_matches_independent_compatibility_hash(self):
        description=dict(schema=1,wamr_commit='a'*40,llvm_commit='b'*40,aot_format_version=5,
            target_arch='xtensa',target_cpu='esp32s3',compiler_patch_sha256=self.profile['compiler_patch_sha256'],
            runtime_patch_sha256=self.profile['runtime_patch_sha256'],runtime_abi_revision=1,
            target_options_sha256=self.prov['target_options_sha256'])
        compat=hashlib.sha256(json.dumps(description,sort_keys=True,separators=(',',':')).encode()).digest()
        text=self.render();self.assertIn('.enabled=true',text);self.assertIn('.allow_development=false',text)
        self.assertIn('.compat_id={'+','.join(f'0x{x:02x}' for x in compat)+'}',text)
        self.profile['development']=True;self.release.write_bytes(encoded(self.profile))
        self.assertIn('.allow_development=true',self.render())

    def test_modified_inputs_or_patch_order_fail_closed(self):
        for path in (self.compiler,self.patch,self.runtime,self.source_lock,self.provenance):
            before=path.read_bytes();path.write_bytes(before+b'!')
            with self.subTest(path=path.name),self.assertRaises(ValueError):self.render()
            path.write_bytes(before)
        with self.assertRaises(ValueError):self.render(runtime_patches=[self.patch,self.runtime])
        with self.assertRaises(ValueError):self.render(runtime_patches=[self.runtime,self.runtime])

    def test_target_abi_and_safety_options_are_fixed(self):
        with self.assertRaises(ValueError):self.render(target_cpu='other')
        self.profile['runtime_abi_revision']=2;self.release.write_bytes(encoded(self.profile))
        with self.assertRaises(ValueError):self.render()
        self.profile['runtime_abi_revision']=1;self.options[-1]='--disable-loop-poll';self.repin()
        with self.assertRaises(ValueError):self.render()

    def test_enabling_requires_every_explicit_input(self):
        for field in ('source_lock','provenance','release_profile','runtime_patches','target_arch','target_cpu'):
            with self.subTest(field=field),self.assertRaises(ValueError):self.render(**{field:None})

    def test_s31_requires_soft_float_abi_and_fixed_features(self):
        self.options[:2]=['--target=riscv32','--cpu=generic-rv32']
        self.options[5]='--size-level=3'
        self.options += ['--target-abi=ilp32f','--cpu-features=+m,+a,+c,+f,-d']
        self.prov['target_options_sha256']=sha(json.dumps(self.options,separators=(',',':')).encode())
        self.repin()
        self.assertIn('.target_arch="riscv32"',self.render(target_arch='riscv32',target_cpu='generic-rv32'))
        self.options[-2]='--target-abi=ilp32d'
        self.prov['target_options_sha256']=sha(json.dumps(self.options,separators=(',',':')).encode())
        self.repin()
        with self.assertRaises(ValueError):self.render(target_arch='riscv32',target_cpu='generic-rv32')

if __name__=='__main__':unittest.main()
