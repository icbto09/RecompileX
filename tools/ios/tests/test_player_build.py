import importlib.util
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
PROBE = ROOT / "tools/ios/probe"
sys.path.insert(0, str(PROBE))
specification = importlib.util.spec_from_file_location("player_build", PROBE / "player_build.py")
player_build = importlib.util.module_from_spec(specification)
specification.loader.exec_module(player_build)


def git(directory, *arguments):
    environment = dict(os.environ, GIT_AUTHOR_NAME="Test", GIT_AUTHOR_EMAIL="test@example.com", GIT_COMMITTER_NAME="Test", GIT_COMMITTER_EMAIL="test@example.com")
    return subprocess.run(["git", "-C", str(directory), *arguments], check=True, capture_output=True, text=True, env=environment).stdout.strip()


class PlayerBuildTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        base = pathlib.Path(self.temporary.name).resolve()
        self.origin = base / "origin"
        self.origin.mkdir()
        git(self.origin, "init", "-q", "-b", "main")
        self.publish("first")
        self.checkout = base / "checkout"
        subprocess.run(["git", "clone", "-q", str(self.origin), str(self.checkout)], check=True, capture_output=True)

    def tearDown(self):
        self.temporary.cleanup()

    def publish(self, text):
        script = self.origin / "tools/ios/build-player-local.sh"
        script.parent.mkdir(parents=True, exist_ok=True)
        script.write_text(f"echo built {text} at $(git -C \"$(dirname \"$0\")\" rev-parse HEAD)\n", encoding="utf-8")
        git(self.origin, "add", "-A")
        git(self.origin, "commit", "-q", "-m", text)
        return git(self.origin, "rev-parse", "HEAD")

    def run_build(self):
        return subprocess.run([sys.executable, str(PROBE / "player_build.py"), "--root", str(self.checkout)], capture_output=True, text=True, env={key: value for key, value in os.environ.items() if key != "RECOMPILEX_REPOSITORY"})

    def test_builds_the_published_revision_with_its_own_script(self):
        revision = self.publish("second")
        result = self.run_build()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(f"built second at {revision}", result.stdout)
        self.assertEqual(git(self.checkout, "rev-parse", "HEAD"), revision)

    def test_refuses_a_changed_checkout(self):
        (self.checkout / "extra.txt").write_text("local\n", encoding="utf-8")
        result = self.run_build()
        self.assertEqual(result.returncode, 1)
        self.assertIn("The player build did not start: repository is dirty", result.stderr)
        self.assertNotIn("built", result.stdout)

    def test_refuses_while_another_build_runs(self):
        descriptor, _ = player_build.local_build.acquire_build_lock(self.checkout, "other")
        try:
            result = self.run_build()
        finally:
            os.close(descriptor)
        self.assertEqual(result.returncode, 1)
        self.assertIn("another local build holds the lock", result.stderr)

    def test_the_lock_lasts_until_the_script_ends(self):
        script = self.origin / "tools/ios/build-player-local.sh"
        script.write_text(f"\"{sys.executable}\" \"{PROBE / 'player_build.py'}\" --root \"{self.checkout}\" || echo nested build refused\n", encoding="utf-8")
        git(self.origin, "commit", "-q", "-a", "-m", "nested")
        result = self.run_build()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("nested build refused", result.stdout)
        self.assertIn("another local build holds the lock", result.stderr)


if __name__ == "__main__":
    unittest.main()
