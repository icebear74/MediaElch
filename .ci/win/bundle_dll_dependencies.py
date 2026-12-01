#!/usr/bin/env python3
"""Bundle non-system PE imports recursively, checking the complete Windows package."""

import argparse
from collections import deque
from pathlib import Path
import re
import shutil
import subprocess
import sys


# These are provided by supported Windows installations, not by MXE.
SYSTEM_DLLS = set("""
advapi32.dll authz.dll avicap32.dll avrt.dll bcrypt.dll bcryptprimitives.dll cabinet.dll
cfgmgr32.dll comctl32.dll comdlg32.dll crypt32.dll cryptbase.dll cryptsp.dll
d2d1.dll d3d9.dll d3d11.dll d3d12.dll d3dcompiler_47.dll dcomp.dll
dnsapi.dll dsound.dll dwmapi.dll dwrite.dll dxgi.dll dxva2.dll
evr.dll gdi32.dll glu32.dll hid.dll imm32.dll iphlpapi.dll kernel32.dll
ksuser.dll mf.dll mfcore.dll mfplat.dll mfreadwrite.dll mfuuid.dll
mpr.dll msacm32.dll msimg32.dll msvcrt.dll mswsock.dll ncrypt.dll netapi32.dll
normaliz.dll ntdll.dll odbc32.dll ole32.dll oleacc.dll oleaut32.dll opengl32.dll
powrprof.dll propsys.dll psapi.dll rasapi32.dll rpcrt4.dll secur32.dll
setupapi.dll shell32.dll shcore.dll shlwapi.dll strmiids.dll user32.dll
userenv.dll usp10.dll uxtheme.dll version.dll vfw32.dll winhttp.dll wininet.dll
winmm.dll winspool.drv wintrust.dll wlanapi.dll wldap32.dll wmvcore.dll
ws2_32.dll wtsapi32.dll
""".split())


def bundle(package, search_dirs, objdump):
    """Resolve each executable and plugin against Windows or packaged dependencies."""
    available = {}
    for directory in search_dirs:
        if not directory.is_dir():
            raise RuntimeError(f"Missing DLL search directory: {directory}")
        for path in directory.iterdir():
            if path.suffix.lower() == ".dll":
                available.setdefault(path.name.lower(), path)

    pending = deque(
        path for path in package.rglob("*")
        if path.is_file() and path.suffix.lower() in {".dll", ".exe"}
    )
    if not pending:
        raise RuntimeError(f"No Windows executables or DLLs in {package}")
    # Only DLLs next to the executable satisfy application-wide imports.
    packaged = {
        path.name.lower() for path in package.iterdir()
        if path.is_file() and path.suffix.lower() == ".dll"
    }
    checked = set()
    while pending:
        path = pending.popleft()
        if path in checked:
            continue
        checked.add(path)
        result = subprocess.run(
            [objdump, "-p", str(path)], check=True, capture_output=True, text=True
        )
        for name in re.findall(r"^\s*DLL Name:\s*(\S+)", result.stdout, re.MULTILINE):
            key = name.lower()
            if key in SYSTEM_DLLS or key.startswith(("api-ms-win-", "ext-ms-win-")):
                continue
            if key in packaged:
                continue
            source = available.get(key)
            if source is None:
                raise RuntimeError(f"{path.name}: missing dependency {name}")
            destination = package / source.name
            shutil.copy2(source, destination)
            packaged.add(key)
            pending.append(destination)
            print(f"Bundled {source.name} (required by {path.name})")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--package", type=Path, required=True)
    parser.add_argument("--search", type=Path, action="append", required=True)
    parser.add_argument("--objdump", required=True)
    args = parser.parse_args()
    try:
        bundle(args.package, args.search, args.objdump)
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"DLL packaging failed: {error}\n")


if __name__ == "__main__":
    main()
