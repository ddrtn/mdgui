"""Check real CMake/Git identities, archive fallback and build metadata agreement."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class BuildIdentityTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='mdgui сборка ')
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.source = self.root / 'source'
        self.output = self.root / 'external build'
        for path in ('cmake/BuildIdentity.cmake', 'cmake/build-id.txt.in', 'src/app/build_id.h.in'):
            target = self.source / path
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / path, target)
        (self.source / 'VERSION').write_text('0.2.0\n')
        (self.source / 'CMakeLists.txt').write_text('# test source\n')

    def generate(self, override=''):
        result = subprocess.run(['cmake', f'-DSOURCE_DIR={self.source}',
            f'-DOUTPUT_DIR={self.output}', f'-DSOURCE_ID={override}',
            '-P', str(self.source / 'cmake/BuildIdentity.cmake')], capture_output=True)
        return result

    def identity(self, override=''):
        result = self.generate(override)
        self.assertEqual(result.returncode, 0, result.stderr.decode())
        identity = (self.output / 'BUILD-ID.txt').read_text().strip()
        self.assertIn(f'#define MDGUI_BUILD_ID "{identity}"',
                      (self.output / 'generated/mdgui_build_id.h').read_text())
        return identity

    def git(self, *args):
        return subprocess.check_output(['git', '-c', 'user.name=Build Test',
            '-c', 'user.email=build-test@example.invalid', '-c', 'commit.gpgsign=false',
            '-C', str(self.source), *args], stderr=subprocess.STDOUT).decode().strip()

    def test_archive_reproducibility_and_content_change(self):
        first = self.identity()
        self.assertTrue(first.startswith('archive-'))
        header = self.output / 'generated/mdgui_build_id.h'
        stamp = header.stat().st_mtime_ns
        self.assertEqual(self.identity(), first)
        self.assertEqual(header.stat().st_mtime_ns, stamp)
        (self.source / 'src/example.cpp').write_text('changed')
        self.assertNotEqual(self.identity(), first)

    def test_path_does_not_enter_archive_identity(self):
        expected = self.identity()
        other = self.root / 'копия'
        shutil.copytree(self.source, other)
        self.source = other
        self.assertEqual(self.identity(), expected)

    def test_override_and_invalid_values(self):
        self.assertEqual(self.identity('release-abc.1+test'), 'release-abc.1+test')
        for value in ('0', 'OFF'):
            self.assertEqual(self.identity(value), value)
        for value in ('bad id', '"unsafe', '../outside', 'x' * 129, 'a;message(FATAL_ERROR x)'):
            self.assertNotEqual(self.generate(value).returncode, 0, value)

    @unittest.skipUnless(shutil.which('git'), 'Requires Git')
    def test_git_commit_dirty_and_refresh_without_configure(self):
        self.git('init', '-b', 'main')
        self.git('add', '.')
        self.git('commit', '-m', 'Initial source')
        first = self.git('rev-parse', 'HEAD')
        self.assertEqual(self.identity(), 'git-' + first)
        path = self.source / 'src/example.cpp'
        path.write_text('first change')
        dirty = self.identity()
        self.assertTrue(dirty.startswith('git-' + first + '-dirty-'))
        path.write_text('second change')
        self.assertNotEqual(self.identity(), dirty)
        self.git('add', '.')
        self.git('commit', '-m', 'Changed source')
        self.assertEqual(self.identity(), 'git-' + self.git('rev-parse', 'HEAD'))

    @unittest.skipUnless(shutil.which('git'), 'Requires Git')
    def test_parent_repository_is_not_the_application_repository(self):
        subprocess.run(['git', 'init', str(self.root)], check=True, capture_output=True)
        self.assertTrue(self.identity().startswith('archive-'))


if __name__ == '__main__':
    unittest.main()
