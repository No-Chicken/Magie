"""Run production svc CMake through IDF early/normal configure passes, without a board."""
import json,os,pathlib,shutil,subprocess,sys,tempfile,unittest
ROOT=pathlib.Path(__file__).resolve().parents[2]

@unittest.skipUnless(shutil.which('cmake'),'CMake is required for configure-path coverage')
class CommunityTrustConfigure(unittest.TestCase):
    def test_s31_default_and_empty_override_after_early_pass(self):
        if not (ROOT/'tinyrt-sdk/VERSION').is_file() or not (ROOT/'managed_components/lvgl__lvgl/lv_version.h').is_file():
            self.skipTest('initialize SDK and LVGL dependencies to exercise production version generation')
        with tempfile.TemporaryDirectory() as directory:
            work=pathlib.Path(directory);source=work/'source';source.mkdir()
            cmake=f'''cmake_minimum_required(VERSION 3.20)
project(community_trust_probe NONE)
set(TINYRT_ROOT "{(ROOT/'tinyrt').as_posix()}")
function(idf_component_register)
 set(COMPONENT_LIB probe PARENT_SCOPE)
endfunction()
function(idf_build_get_property output property)
 set(${{output}} "{pathlib.Path(sys.executable).as_posix()}" PARENT_SCOPE)
endfunction()
function(target_include_directories)
endfunction()
set(CMAKE_BUILD_EARLY_EXPANSION TRUE)
include("{(ROOT/'components/svc/CMakeLists.txt').as_posix()}")
set(CONFIG_IDF_TARGET_ESP32S31 TRUE)
set(CMAKE_BUILD_EARLY_EXPANSION FALSE)
include("{(ROOT/'components/svc/CMakeLists.txt').as_posix()}")
'''
            (source/'CMakeLists.txt').write_text(cmake,encoding='utf8')
            command=['cmake','-S',str(source),'-B',str(work/'normal')]
            cp=subprocess.run(command,capture_output=True)
            self.assertEqual(cp.returncode,0,(cp.stdout+cp.stderr).decode(errors='replace'))
            header=(work/'normal/tinyrt_trust.h').read_text()
            self.assertIn('TINYRT_TRUSTED_KEY_COUNT 1',header);self.assertIn('.key_id=100u',header)
            self.assertIn('.app_id_prefix=""',header);self.assertIn('TINYRT_AOT_AUTHORITY_RELEASE',header)
            for label,value in [('empty',''),('missing',str(work/'missing.json'))]:
                with self.subTest(case=label):
                    cp=subprocess.run(['cmake','-S',str(source),'-B',str(work/label),'-DTINYRT_TRUST_MANIFEST:FILEPATH='+value],capture_output=True)
                    self.assertNotEqual(cp.returncode,0)
                    self.assertFalse((work/label/'tinyrt_trust.h').exists())

if __name__=='__main__':unittest.main()
