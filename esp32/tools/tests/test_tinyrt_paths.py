"""Exercise standalone CMake resolution; no SDK or device access needed."""
import os, subprocess, sys, tempfile, unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
CMAKE=os.environ.get('CMAKE_COMMAND','cmake')
class Paths(unittest.TestCase):
    def run_config(self, override=None):
        with tempfile.TemporaryDirectory() as tmp:
            output=Path(tmp)/'result.txt'
            script=Path(tmp)/'probe.cmake'
            script.write_text('include("'+(ROOT/'esp32/cmake/tinyrt_paths.cmake').as_posix()+'")\nfile(WRITE "'+output.as_posix()+'" "${TINYRT_ROOT}\n${WAMR_SOURCE_DIR}")\n',encoding='utf-8')
            args=[CMAKE]
            if override is not None:args+=['-DTINYRT_ROOT='+str(override)]
            args+=['-P',str(script)]
            result=subprocess.run(args,capture_output=True,text=True)
            return result,output.read_text(encoding='utf-8').splitlines() if output.exists() else []
    def test_default_resolves_runtime_without_sdk(self):
        result,paths=self.run_config()
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertEqual(Path(paths[0]),ROOT/'esp32/tinyrt')
        self.assertEqual(Path(paths[1]),ROOT/'esp32/tinyrt/third_party/wamr')
    def test_explicit_core_path_is_respected(self):
        with tempfile.TemporaryDirectory(prefix='tinyrt core ') as tmp:
            core=Path(tmp);(core/'runtime/include').mkdir(parents=True)
            (core/'runtime/include/tinyrt_runtime.h').write_text('fixture',encoding='utf-8')
            result,paths=self.run_config(core)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertEqual(Path(paths[0]),core)
    def test_missing_core_reports_initialize_or_override(self):
        with tempfile.TemporaryDirectory() as tmp:
            result,_=self.run_config(Path(tmp)/'missing')
            self.assertNotEqual(result.returncode,0)
            self.assertIn('TinyRT checkout missing',result.stderr)
    def test_ble_wrapper_finds_nested_sdk(self):
        result=subprocess.run([sys.executable,str(ROOT/'esp32/tools/internal/tinyrt_push.py'),'--help'],capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertIn('usage:',result.stdout)
    def test_app_package_bundler_finds_nested_sdk(self):
        result=subprocess.run([sys.executable,str(ROOT/'app/tools/bundle_package.py'),'--help'],capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertIn('usage:',result.stdout)
if __name__=='__main__':unittest.main()
