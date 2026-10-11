import importlib.util
from pathlib import Path
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[1] / 'codegen' / 'generate_device_versions.py'

class VersionSourceTests(unittest.TestCase):
    def load(self):
        spec = importlib.util.spec_from_file_location('device_versions', TOOL)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module

    def test_semantic_versions_reject_unsafe_or_truncated_values(self):
        module = self.load()
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'VERSION'
            for value in ('0.0.1', '1.2.3-rc.1+build.2'):
                path.write_text(value + '\n', encoding='utf-8')
                self.assertEqual(module.read_version(path), value)
            for value in ('', '1.2', '01.2.3', '1.2.3\"', '1.2.3\n2.3.4', '1.2.3+' + 'x'*32,
                          '1.2.3-01', '1.2.3-a..b', '1.2.3+build..2'):
                path.write_text(value, encoding='utf-8')
                with self.assertRaises(ValueError): module.read_version(path)

    def test_build_header_reads_each_single_source_and_lvgl(self):
        module = self.load()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name, value in (('firmware', '1.2.3'), ('tinyrt', '2.3.4'), ('sdk', '3.4.5')):
                (root / name).write_text(value + '\n', encoding='utf-8')
            header = root / 'lv_version.h'
            header.write_text('#define LVGL_VERSION_MAJOR 9\n#define LVGL_VERSION_MINOR 5\n#define LVGL_VERSION_PATCH 0\n', encoding='utf-8')
            output = module.render(root/'firmware', root/'tinyrt', root/'sdk', header)
            for value in ('1.2.3', '2.3.4', '3.4.5', '9.5.0'): self.assertIn('"'+value+'"', output)
            header.write_text('#define LVGL_VERSION_MAJOR 9\n', encoding='utf-8')
            with self.assertRaises(ValueError): module.render(root/'firmware', root/'tinyrt', root/'sdk', header)

if __name__ == '__main__': unittest.main()
