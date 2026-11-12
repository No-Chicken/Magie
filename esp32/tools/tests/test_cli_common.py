"""CLI helpers shared by ota.py, flash_all.py and app.py; no build or device access."""
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

SOURCE=Path(__file__).resolve().parents[1]/'cli'/'_common.py'

class CommonTests(unittest.TestCase):
    def setUp(self):
        spec=importlib.util.spec_from_file_location('cli_common',SOURCE)
        self.tool=importlib.util.module_from_spec(spec);spec.loader.exec_module(self.tool)

    def test_build_dir_keeps_release_and_dev_apart(self):
        self.assertEqual(self.tool.build_dir('s31').name,'build-s31-v2')
        self.assertEqual(self.tool.build_dir('s31',True).name,'build-s31-dev')
        with self.assertRaises(SystemExit):self.tool.build_dir('s3',True)

    def test_dev_configure_needs_no_release_directory(self):
        with patch.object(self.tool,'idf',return_value=0) as idf:self.tool.configure_dev('s31')
        self.assertIn('-DMAGIE_DEV=ON',idf.call_args.args[0])

    def test_cached_dev_build_keeps_development_profile(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory=Path(temporary)/'build-s31-dev';directory.mkdir()
            (directory/'CMakeCache.txt').write_text('EEBADGE_DEV:BOOL=ON\n',encoding='utf-8')
            def build(arguments):
                version='0.4.1-dev' if '-DMAGIE_DEV=ON' in arguments else '0.4.1'
                (directory/'project_description.json').write_text(json.dumps({'project_version':version}),encoding='utf-8')
                return 0
            with patch.object(self.tool,'build_dir',return_value=directory),patch.object(self.tool,'idf',side_effect=build):
                try:result=self.tool.build_firmware('s31',True)
                except SystemExit as error:self.fail('cached development build lost its profile: '+str(error))
            self.assertEqual(result,directory)
            self.assertEqual(self.tool.build_profile(directory),'0.4.1-dev')

if __name__=='__main__':unittest.main()
