"""The firmware AOT profile must match the SDK pin and the core's real patches."""
import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

SOURCE=Path(__file__).resolve().parents[1]/'codegen'/'generate_tinyrt_profile.py'
ESP32=SOURCE.parents[2]
sha=lambda data:hashlib.sha256(data).hexdigest()
def encoded(value):return (json.dumps(value,sort_keys=True)+'\n').encode('utf-8')

class ProfileTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(SOURCE.is_file(),'firmware AOT profile generator is missing')
        spec=importlib.util.spec_from_file_location('profile_generator',SOURCE)
        self.tool=importlib.util.module_from_spec(spec);spec.loader.exec_module(self.tool)
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup);self.root=Path(self.temp.name)
        self.patch=self.root/'compiler.patch';self.patch.write_bytes(b'compiler patch')
        self.runtime=self.root/'runtime.patch';self.runtime.write_bytes(b'runtime patch')
        self.options=['--target=xtensa','--cpu=esp32s3','--bounds-checks=1','--stack-bounds-checks=1',
                      '--opt-level=3','--size-level=0','--disable-simd','--disable-ref-types','--enable-loop-poll']
        self.lock=dict(schema=1,wamr=dict(url='upstream-wamr',commit='a'*40),llvm=dict(url='upstream-llvm',commit='b'*40),
                       patches=['compiler.patch','runtime.patch'],aot_format_version=5,target_options=self.options)
        self.source_lock=self.root/'source-lock.json'
        self.pin=self.root/'esp32s3.json'
        self.pinned=dict(schema=1,aot_format=5,wamr_commit='a'*40,llvm_commit='b'*40,runtime_abi_revision=1,options=self.options,
            options_sha256=sha(json.dumps(self.options,separators=(',',':')).encode()),
            compiler_patch_sha256=sha(b''.join(bytes.fromhex(sha(p.read_bytes())) for p in (self.patch,self.runtime))),
            runtime_patch_sha256=sha(bytes.fromhex(sha(self.runtime.read_bytes()))))
        self.repin()

    def compat(self):
        description=dict(schema=1,wamr_commit='a'*40,llvm_commit='b'*40,aot_format_version=5,
            target_arch='xtensa',target_cpu='esp32s3',compiler_patch_sha256=self.pinned['compiler_patch_sha256'],
            runtime_patch_sha256=self.pinned['runtime_patch_sha256'],runtime_abi_revision=1,
            target_options_sha256=self.pinned['options_sha256'])
        return hashlib.sha256(json.dumps(description,sort_keys=True,separators=(',',':')).encode()).digest()

    def repin(self):
        self.source_lock.write_bytes(encoded(self.lock))
        self.pinned['source_lock_sha256']=sha(self.source_lock.read_bytes())
        self.pinned['compat_id']=self.compat().hex()
        self.pin.write_bytes(encoded(self.pinned))

    def render(self,**overrides):
        options=dict(enable_aot=True,pin=self.pin,source_lock=self.source_lock,
                     runtime_patches=[self.runtime],target_arch='xtensa',target_cpu='esp32s3')
        options.update(overrides);return self.tool.render_profile(**options)

    def test_default_needs_no_files_and_all_profile_bytes_are_zero(self):
        text=self.tool.render_profile()
        self.assertIn('tinyrt_aot_profile_candidate={0}',text)
        self.assertNotIn('.enabled=true',text)

    def test_enabled_header_matches_independent_compatibility_hash(self):
        text=self.render();self.assertIn('.enabled=true',text)
        self.assertIn('.compat_id={'+','.join(f'0x{x:02x}' for x in self.compat())+'}',text)

    def test_changed_patch_or_lock_fails_even_when_the_pin_is_self_consistent(self):
        for path in (self.patch,self.runtime,self.source_lock,self.pin):
            before=path.read_bytes();path.write_bytes(before+b'!')
            with self.subTest(path=path.name),self.assertRaises(ValueError):self.render()
            path.write_bytes(before)
        with self.assertRaises(ValueError):self.render(runtime_patches=[self.patch,self.runtime])
        with self.assertRaises(ValueError):self.render(runtime_patches=[self.runtime,self.runtime])

    def test_pin_with_wrong_compat_id_fails(self):
        self.pinned['compat_id']='0'*63+'1';self.pin.write_bytes(encoded(self.pinned))
        with self.assertRaisesRegex(ValueError,'compat_id'):self.render()

    def test_target_abi_and_safety_options_are_fixed(self):
        with self.assertRaises(ValueError):self.render(target_cpu='other')
        self.pinned['runtime_abi_revision']=2;self.pin.write_bytes(encoded(self.pinned))
        with self.assertRaises(ValueError):self.render()
        self.pinned['runtime_abi_revision']=1;self.options[-1]='--disable-loop-poll'
        self.pinned['options_sha256']=sha(json.dumps(self.options,separators=(',',':')).encode());self.repin()
        with self.assertRaises(ValueError):self.render()

    def test_enabling_requires_every_explicit_input(self):
        for field in ('pin','source_lock','runtime_patches','target_arch','target_cpu'):
            with self.subTest(field=field),self.assertRaises(ValueError):self.render(**{field:None})

    def test_repository_pins_match_the_checked_out_core(self):
        patches=[ESP32/'tinyrt/patches/wamr'/name for name in ('0001-exec-env-cancellation.patch','0002-aot-dbus-writes.patch',
                 '0003-aot-mapping-budget.patch','0004-esp-idf-native-stack.patch')]
        for pin,lock,arch,cpu in (('esp32s31','source-lock-esp32s31.json','riscv32','generic-rv32'),
                                  ('esp32s3','source-lock.json','xtensa','esp32s3')):
            with self.subTest(pin=pin):
                self.assertIn('.enabled=true',self.tool.render_profile(enable_aot=True,
                    pin=ESP32/'tinyrt-sdk/tools/toolchains'/(pin+'.json'),source_lock=ESP32/'tinyrt/tools/toolchain'/lock,
                    runtime_patches=patches,target_arch=arch,target_cpu=cpu))

if __name__=='__main__':unittest.main()
