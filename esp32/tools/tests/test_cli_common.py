"""CLI helpers shared by ota.py, flash_all.py and app.py; no build or device access."""
import importlib.util
from pathlib import Path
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
        self.assertIn('-DEEBADGE_DEV=ON',idf.call_args.args[0])

if __name__=='__main__':unittest.main()
