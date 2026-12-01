"""Run with: python3 -B -m unittest discover -s test/scripts -p 'test_*.py'."""

import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location(
    "bundle_dll_dependencies", ROOT / ".ci/win/bundle_dll_dependencies.py"
)
dlls = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dlls)


class DllBundleTests(unittest.TestCase):
    def test_includes_transitive_dlls_and_plugin_dependencies(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            package = root / "MediaElch"
            libraries = root / "libraries"
            (package / "platforms").mkdir(parents=True)
            libraries.mkdir()
            for name in ("MediaElch.exe", "MediaInfo.dll", "platforms/qwindows.dll"):
                (package / name).touch()
            for name in ("Qt6Core.dll", "libstdc++-6.dll", "Qt6Gui.dll"):
                (libraries / name).touch()
            imports = {
                "MediaElch.exe": ["QT6CORE.dll", "MediaInfo.dll", "KERNEL32.dll"],
                "Qt6Core.dll": ["libstdc++-6.dll", "api-ms-win-core-file-l1-1-0.dll"],
                "qwindows.dll": ["Qt6Gui.dll", "USER32.dll"],
                "Qt6Gui.dll": ["Qt6Core.dll"],
            }

            def objdump(args, **kwargs):
                names = imports.get(Path(args[-1]).name, [])
                return subprocess.CompletedProcess(args, 0, "\n".join(f"DLL Name: {n}" for n in names))

            with patch.object(dlls.subprocess, "run", side_effect=objdump):
                dlls.bundle(package, [libraries], "objdump")
            for name in ("Qt6Core.dll", "libstdc++-6.dll", "Qt6Gui.dll", "MediaInfo.dll"):
                self.assertTrue((package / name).is_file())
            self.assertFalse((package / "KERNEL32.dll").exists())

    def test_missing_dll_aborts_packaging(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "MediaElch.exe").touch()
            with patch.object(dlls.subprocess, "run", return_value=subprocess.CompletedProcess(
                [], 0, " DLL Name: unavailable.dll\n"
            )):
                with self.assertRaisesRegex(RuntimeError, "missing dependency unavailable.dll"):
                    dlls.bundle(root, [root], "objdump")


@unittest.skipUnless(shutil.which("git") and shutil.which("bash"), "Git and Bash required")
class HeadlessBuildTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="mediaelch-release-test-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.repo = self.root / "source with spaces"
        script_dir = self.repo / "scripts/release"
        script_dir.mkdir(parents=True)
        self.script = script_dir / "build-headless.sh"
        shutil.copy2(ROOT / "scripts/release/build-headless.sh", self.script)
        for args in (
            ["init", "-q"],
            ["add", "."],
            ["-c", "user.name=Release Test", "-c", "user.email=test@example.invalid",
             "-c", "commit.gpgsign=false", "-c", "core.hooksPath=/dev/null",
             "commit", "-qm", "test fixture"],
        ):
            subprocess.run(["git", "-C", str(self.repo), *args], check=True, capture_output=True)
        bin_dir = self.root / "bin"
        bin_dir.mkdir()
        docker = bin_dir / "docker"
        docker.write_text("""#!/usr/bin/env python3
import json, os, pathlib, sys
args = sys.argv[1:]
with open(os.environ["MOCK_DOCKER_LOG"], "a") as log:
    log.write(json.dumps(args) + "\\n")
if args[0] == "run":
    if os.environ.get("MOCK_DOCKER_FAIL"):
        sys.exit(7)
    if not os.environ.get("MOCK_DOCKER_NO_OUTPUT"):
        source = pathlib.Path(args[args.index("-v") + 1].rsplit(":", 1)[0])
        target = next(arg for arg in args if arg.startswith("RELEASE_TARGET=")).split("=")[1]
        name = "MediaElch_linux_test.AppImage" if target == "linux" else "MediaElch_win_Qt6_test.zip"
        (source / name).write_bytes(b"mock release package")
""")
        docker.chmod(0o755)
        self.log = self.root / "docker.jsonl"
        self.env = dict(os.environ, PATH=f"{bin_dir}:{os.environ['PATH']}",
                        MOCK_DOCKER_LOG=str(self.log))

    def run_build(self, *args):
        return subprocess.run(["bash", str(self.script), *args], env=self.env,
                              capture_output=True, text=True)

    def test_all_targets_clean_build_and_cpu_limit(self):
        output = self.root / "output with spaces"
        first = self.run_build("all", "--clean", "--jobs", "3", "--output", str(output))
        self.assertEqual(first.returncode, 0, first.stderr)
        self.assertEqual(len(list(output.iterdir())), 2)
        second = self.run_build("linux", "--clean", "--output", str(output))
        self.assertEqual(second.returncode, 0, second.stderr)
        commands = [json.loads(line) for line in self.log.read_text().splitlines()]
        runs = [args for args in commands if args[0] == "run"]
        self.assertEqual(len(runs), 3)
        self.assertIn("JOBS=3", runs[0])
        cores = subprocess.check_output(["getconf", "_NPROCESSORS_ONLN"], text=True).strip()
        self.assertIn(f"JOBS={cores}", runs[2])
        self.assertIn("QT_QPA_PLATFORM=offscreen", runs[0])
        self.assertIn("APPIMAGE_EXTRACT_AND_RUN=1", runs[0])
        mounts = [args[args.index("-v") + 1] for args in runs]
        self.assertEqual(len(set(mounts)), 3)
        self.assertTrue(self.script.exists())

    def test_container_failure_is_not_reported_as_success(self):
        self.env["MOCK_DOCKER_FAIL"] = "1"
        result = self.run_build("all")
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn("Release packages written", result.stdout)

    def test_no_artifact_is_an_error_even_if_container_succeeds(self):
        self.env["MOCK_DOCKER_NO_OUTPUT"] = "1"
        result = self.run_build("linux")
        self.assertNotEqual(result.returncode, 0)

    def test_invalid_jobs_rejected_before_starting_docker(self):
        result = self.run_build("--jobs", "0")
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.log.exists())


if __name__ == "__main__":
    unittest.main()
