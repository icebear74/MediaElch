# MediaElch Scripts

This directory contains helper scripts for MediaElch development. All bash
scripts are designed to run on Ubuntu and possibly macOS.
They are intended for use in Docker containers or CIs like Jenkins.

## Headless Linux and Windows releases

On an **x86_64 Debian/Ubuntu server**, run from the repository root:

```sh
bash scripts/release/setup-headless.sh
bash scripts/release/build-headless.sh all --clean
```

Setup installs Docker Engine and Git when missing, starts Docker using systemd if
necessary, builds the Linux builder, and downloads the published Windows MXE
cross-compiler image. It uses sudo when needed, but does not add users to the
root-equivalent Docker group. On other x86_64 Linux distributions, install Docker
Engine and Git yourself before running setup. No desktop, display server, Wine,
Windows installation or FUSE mount is required on the build server.

The build produces a **Linux x86_64 AppImage** (Qt 5, Ubuntu 22.04/glibc 2.35
baseline) and a **Windows x64 portable ZIP** (Qt 6, Windows 10/11) containing
`MediaElch.exe`, Qt plugins, DLLs, MediaInfo and FFmpeg.
The Windows packaging step includes the upstream runtime DLL lists and follows
DLL imports recursively (including Qt plugins), aborting on unresolved non-system
DLLs. Windows system DLLs are not redistributed.
Packages are placed in `build/headless/artifacts/`. These are GUI applications:
building is headless, but normal use on the destination machine requires a desktop.
On Linux, make the AppImage executable and run it; without FUSE, use
`./MediaElch_linux_....AppImage --appimage-extract-and-run`.
On Windows, extract the complete ZIP and start `MediaElch/MediaElch.exe`.

Both scripts accept `linux` or `windows` instead of `all`. For example:

```sh
bash scripts/release/setup-headless.sh windows
bash scripts/release/build-headless.sh windows --jobs 4 --output "$HOME/releases"
```

**Commit your changes first.** Each build clones the current committed `HEAD` into
a separate workspace under `build/headless/run-*/`; it does not compile uncommitted
changes or reuse existing build objects. Logs and workspaces are retained there for
diagnosis. The current checkout, its submodules and its build directories are not
modified. Build containers run with your UID/GID, even when Docker requires sudo.

Internet access is needed for container images, QuaZip, deployment tools and the
checksum-verified MediaInfo/FFmpeg downloads used by the existing release scripts.
Allow several GB of disk space for downloaded images and both builds. Builds run
sequentially and use all CPU cores by default. `--clean` explicitly requests a fresh
build (this is also the default); previous workspaces are retained, never reused.
Use `--jobs 2` to limit memory consumption if needed. Nothing is signed,
uploaded or published automatically.

If downloading the Windows builder fails, build it locally instead:

```sh
bash scripts/release/setup-headless.sh windows --build-windows-image
```

Building MXE and Qt from source can take several hours and tens of GB of disk
space. Docker caches the resulting image for later builds. A successful package
build is not a substitute for testing the application on the destination OS.

The orchestration and DLL-resolution regression tests run without Docker or a
desktop using `python3 -B -m unittest discover -s test/scripts -p 'test_*.py'`.
