from contextlib import redirect_stdout
from io import StringIO
from unittest.mock import patch
import tempfile
import unittest
import zipfile
from pathlib import Path
from tools import check

class InputTests(unittest.TestCase):
    def test_bad_rom(self):
        with tempfile.TemporaryDirectory() as tmp:
            archive = Path(tmp)/"test.zip"
            with zipfile.ZipFile(archive, "w") as z:
                z.writestr("d-50_222.ic22", bytes(65536))
            with self.assertRaisesRegex(SystemExit, "IC22"):
                check.load(archive)

    def test_artwork(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            self.assertEqual(list(check.artwork(folder)), [])
            logo = folder/"maker.svg"
            logo.write_text('<svg xmlns="http://www.w3.org/2000/svg"/>')
            self.assertEqual(list(check.artwork(folder)), ["maker"])
            logo.write_text("<html/>")
            with self.assertRaises(ValueError):
                list(check.artwork(folder))

    def test_default_marks_and_partial_override(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            defaults = dict(check.panel_marks(directory))
            self.assertEqual(len(defaults), 5)
            self.assertEqual(set(defaults), set(check.artwork(check.root/'assets/defaults/d50')))
            for file in defaults.values():
                self.assertTrue(check.ET.parse(file).getroot().findall('{http://www.w3.org/2000/svg}path'))
            (directory/'model.svg').write_text('<svg')
            custom = directory/'maker.svg'
            custom.write_text('<svg xmlns="http://www.w3.org/2000/svg"/>')
            self.assertEqual(dict(check.panel_marks(directory)), dict(defaults, maker=custom))

    def test_survey_omits_local_artwork_paths(self):
        with patch.object(check, 'load', return_value=b'synthetic') as load, \
                patch.object(check, 'panel_marks', return_value=[('maker', '/private/path')]) as marks, \
                patch.object(check.subprocess, 'run') as run:
            run.return_value.returncode = 1
            output = StringIO()
            with redirect_stdout(output):
                self.assertEqual(check.main(['private.zip', '--survey-f9bf']), 1)
            load.assert_called_once_with('private.zip')
            marks.assert_not_called()
            self.assertEqual(output.getvalue(), 'IC25 + IC22 v2.22 + IC30 OK: 9 bytes\n')
            run.assert_called_once_with([check.root/'build'/'probe', '--survey-f9bf'], input=b'synthetic')
            with redirect_stdout(output):
                check.main(['private.zip', '--la32-bus'])
                check.main(['private.zip', '--ae92-boundary'])
                check.main(['private.zip', '--find-cycle'])
                check.main(['private.zip', '--find-pair', '8192'])
                marks.assert_not_called()
                check.main(['private.zip', '--ae92-route', '2'])
            self.assertIn('/private/path', output.getvalue())
