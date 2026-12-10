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


@unittest.skipUnless(shutil.which("zip") and shutil.which("bash"), "zip and Bash required")
class WindowsPackagingTests(unittest.TestCase):
    def test_upstream_runtime_lists_and_qt_plugins_are_packaged(self):
        for qt in ("5", "6"):
            with self.subTest(qt=qt), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                project = root / "project"
                win = project / ".ci/win"
                win.mkdir(parents=True)
                script = (ROOT / ".ci/win/package_windows.sh").read_text()
                script = script.replace('export MXE_DIR="/build/mxe"',
                                        'export MXE_DIR="$TEST_MXE_DIR"')
                (win / "package_windows.sh").write_text(script)
                shutil.copy2(ROOT / ".ci/win/bundle_dll_dependencies.py", win)
                dll_list = ROOT / f".ci/win/dll_list_qt{qt}.txt"
                shutil.copy2(dll_list, win)
                (project / ".ci/ci_utils.sh").write_text("""
print_info() { :; }
print_success() { :; }
print_fatal() { echo "$*" >&2; exit 1; }
gather_project_and_system_details() { ME_VERSION_NAME=test; }
WIN_FFMPEG_FOLDER_NAME=ffmpeg
""")
                mxe = root / "mxe"
                target = "x86_64-w64-mingw32.shared"
                lib = mxe / "usr" / target

                def create(path, content=b"fixture"):
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes(content)

                entries = [line for line in dll_list.read_text().splitlines()
                           if line and not line.startswith("#")]
                for entry in entries:
                    create(lib / entry)
                plugins = ["sqldrivers/qsqlite.dll", "platforms/qwindows.dll",
                           "platforms/qminimal.dll", "imageformats/qjpeg.dll"]
                if qt == "5":
                    plugins += ["styles/qwindowsvistastyle.dll", "mediaservice/dsengine.dll"]
                    create(lib / "bin/opengl32.dll", b"mesa")
                    create(lib / "bin/libgallium_wgl.dll", b"gallium")
                else:
                    plugins += ["styles/qmodernwindowsstyle.dll", "iconengines/qsvgicon.dll",
                                "tls/qopensslbackend.dll", "multimedia/plugin.dll",
                                "networkinformation/plugin.dll"]
                    create(lib / "bin/libssl-test.dll")
                    create(lib / "bin/libcrypto-test.dll")
                for plugin in plugins:
                    create(lib / f"qt{qt}/plugins" / plugin)
                create(project / f"build/win-qt{qt}/release/MediaElch.exe")
                create(project / "third_party/packaging_win/MediaInfo.dll")
                create(project / "third_party/packaging_win/ffmpeg/bin/ffmpeg.exe")
                translations = root / "translations"
                create(translations / "qt_de.qm")
                binary = root / "bin"
                create(binary / "qmake", b'#!/bin/sh\nprintf "%s\\n" "$TEST_TRANSLATIONS"\n')
                (binary / "qmake").chmod(0o755)
                objdump = mxe / "usr/bin" / f"{target}-objdump"
                create(objdump, b"#!/bin/sh\nexit 0\n")
                objdump.chmod(0o755)
                env = dict(os.environ, QT_MAJOR_VERSION=qt, TEST_MXE_DIR=str(mxe),
                           TEST_TRANSLATIONS=str(translations),
                           PATH=f"{binary}:{os.environ['PATH']}")
                result = subprocess.run(["bash", str(win / "package_windows.sh")],
                                        env=env, capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                package = project / f"build/win-qt{qt}/pkg-zip/MediaElch"
                for entry in entries:
                    self.assertTrue((package / Path(entry).name).is_file(), entry)
                self.assertTrue((package / "MediaInfo.dll").is_file())
                for plugin in plugins:
                    self.assertTrue((package / plugin).is_file(), plugin)
                if qt == "5":
                    self.assertEqual((package / "opengl32sw.dll").read_bytes(), b"mesa")
                    self.assertEqual((package / "libgallium_wgl.dll").read_bytes(), b"gallium")
                else:
                    self.assertTrue((package / "libssl-test.dll").is_file())
                    self.assertTrue((package / "libcrypto-test.dll").is_file())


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
