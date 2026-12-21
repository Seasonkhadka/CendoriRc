"""Build dist/CendoriRC_Laptop.zip: the RC status screen for another Windows PC.

One double-click (RC_Status.cmd) gives, together:
  - the RC status screen (tools/rc_status.py),
  - the whole serial log saved to logs/ (with the PC time),
  - screen capture with S or Enter (dev firmware) to screenshots/.
The board's port is found by itself (FTDI second channel = board UART0).

The zip carries its own small Python (from the Python that runs this script,
standard library precompiled into one zip, plus pyserial), so nothing has to
be installed on the other PC.

Run with the Python 3.11 that has pyserial:
  %LOCALAPPDATA%\\Programs\\Python\\Python311\\python.exe tools\\make_laptop_kit.py
"""
import glob
import os
import shutil
import sys
import time
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIST = os.path.join(ROOT, "dist")
NAME = "CendoriRC_Laptop"
STAGE = os.path.join(DIST, NAME)
ZIP = os.path.join(DIST, NAME + ".zip")
PYHOME = sys.base_prefix
VER = "python%d%d" % sys.version_info[:2]

# standard library parts the tools never use (keeps the zip small)
SKIP_LIB = {"site-packages", "test", "tests", "idlelib", "tkinter", "turtledemo", "ensurepip",
            "lib2to3", "pydoc_data", "venv", "__pycache__", "sqlite3", "dbm", "curses"}
# extension modules not needed (Tk, SSL, SQLite)
SKIP_DLL = ("_tkinter", "tcl", "tk", "_ssl", "libssl", "libcrypto", "_hashlib", "_sqlite3", "sqlite3")

LAUNCHER = r"""@echo off
rem RC status screen + serial log (logs\) + screen capture (S / Enter, screenshots\).
rem Port: found by itself. To give it: RC_Status.cmd COM5
title RC status - log + capture
cd /d "%~dp0"
"%~dp0python\python.exe" "%~dp0tools\rc_status.py" %*
if errorlevel 1 pause
"""

README = """CendoriRC 노트북용 RC 상태 화면 (만든 날짜: {date})
=====================================================

실행: RC_Status.cmd 더블클릭
  - 설치할 것 없음 (파이썬이 python 폴더에 같이 들어 있음)
  - 보드 USB를 꽂으면 포트를 알아서 찾습니다.
    포트가 여러 개라 못 찾으면, 명령창에서  RC_Status.cmd COM5  처럼 직접 줍니다.

한 창에서 세 가지가 같이 됩니다.
  1) RC 상태 화면: 본체 통신 품질, 실내 공기, 에어컨 상태, 최근 일 (1초마다 갱신)
  2) 로그 저장: 받은 시리얼 로그 전체를 logs 폴더에 저장 (켤 때마다 새 파일,
     줄마다 노트북 시각). 창 아래에 저장 중인 파일 이름이 보입니다.
  3) 화면 캡처: 창에서 S 또는 Enter -> screenshots 폴더에 PNG 저장 후 열림
     (개발용 펌웨어에서만 됩니다. 일반 제품 펌웨어는 캡처 명령이 없습니다.)

종료: Ctrl + C (또는 창 닫기)

주의
  - PlatformIO 시리얼 모니터나 업로드가 같은 포트를 쓰는 중이면 열리지 않습니다.
    그것을 닫으면 자동으로 연결됩니다.
  - 이 프로그램은 보드를 리셋하지 않고, 펌웨어도 바꾸지 않습니다. 읽기만 합니다.
  - logs 폴더의 .log 파일을 PC로 보내면 (예: Tailscale 파일 보내기) 같은 로그로 분석할 수 있습니다.

포함된 것: Python {pyver} (PSF 라이선스), pyserial {serialver} (BSD 라이선스) - licenses 폴더 참고
"""


PYSERIAL_LICENSE = """pySerial - https://github.com/pyserial/pyserial
Copyright {owner}
All rights reserved.

SPDX-License-Identifier: BSD-3-Clause

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.
3. Neither the name of the copyright holder nor the names of its contributors
   may be used to endorse or promote products derived from this software
   without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
"""


def lib_filter(path):
    parts = set(os.path.normpath(path).split(os.sep))
    return not (parts & SKIP_LIB)


def build_stdlib_zip(dest):
    lib = os.path.join(PYHOME, "Lib")
    with zipfile.PyZipFile(dest, "w", zipfile.ZIP_DEFLATED, optimize=0) as z:
        z.writepy(lib, filterfunc=lib_filter)  # top-level modules
        for name in sorted(os.listdir(lib)):
            p = os.path.join(lib, name)
            if name in SKIP_LIB or not os.path.isfile(os.path.join(p, "__init__.py")):
                continue
            z.writepy(p, filterfunc=lib_filter)  # packages, compiled
        import serial  # lives in site-packages, which lib_filter skips
        z.writepy(os.path.dirname(serial.__file__))


def main():
    import serial
    if os.path.isdir(STAGE):
        shutil.rmtree(STAGE)
    py = os.path.join(STAGE, "python")
    os.makedirs(os.path.join(py, "DLLs"))
    os.makedirs(os.path.join(STAGE, "tools"))
    os.makedirs(os.path.join(STAGE, "licenses"))

    for f in ("python.exe", "python3.dll", VER + ".dll", "vcruntime140.dll", "vcruntime140_1.dll"):
        shutil.copy2(os.path.join(PYHOME, f), py)
    for f in glob.glob(os.path.join(PYHOME, "DLLs", "*")):
        b = os.path.basename(f).lower()
        if b.endswith((".pyd", ".dll")) and not b.startswith(SKIP_DLL):
            shutil.copy2(f, os.path.join(py, "DLLs"))
    build_stdlib_zip(os.path.join(py, VER + ".zip"))
    # ._pth: only these folders on the path (no installed Python is used)
    with open(os.path.join(py, VER + "._pth"), "w", encoding="ascii", newline="\r\n") as f:
        f.write(f"{VER}.zip\n.\nDLLs\n..\\tools\n")

    for f in ("rc_status.py", "screenshot.py"):
        shutil.copy2(os.path.join(ROOT, "tools", f), os.path.join(STAGE, "tools"))
    with open(os.path.join(STAGE, "RC_Status.cmd"), "w", encoding="ascii", newline="\r\n") as f:
        f.write(LAUNCHER.lstrip("\n"))
    with open(os.path.join(STAGE, "README.txt"), "w", encoding="utf-8-sig", newline="\r\n") as f:
        f.write(README.format(date=time.strftime("%Y-%m-%d %H:%M"), pyver=sys.version.split()[0],
                              serialver=serial.__version__))
    shutil.copy2(os.path.join(PYHOME, "LICENSE.txt"), os.path.join(STAGE, "licenses", "Python_LICENSE.txt"))
    lic = glob.glob(os.path.join(os.path.dirname(os.path.dirname(serial.__file__)),
                                 "pyserial-*.dist-info", "LICENSE*"))
    if lic:
        shutil.copy2(lic[0], os.path.join(STAGE, "licenses", "pyserial_LICENSE.txt"))
    else:  # the wheel has no license file: its header says BSD-3-Clause
        with open(serial.__file__, encoding="utf-8") as f:
            owner = next((l.strip("# \n") for l in f if l.startswith("# (C)")), "(C) Chris Liechti")
        with open(os.path.join(STAGE, "licenses", "pyserial_LICENSE.txt"), "w", encoding="utf-8") as f:
            f.write(PYSERIAL_LICENSE.format(owner=owner))

    if os.path.exists(ZIP):
        os.remove(ZIP)
    with zipfile.ZipFile(ZIP, "w", zipfile.ZIP_DEFLATED) as z:
        for d, _, files in os.walk(STAGE):
            for f in files:
                p = os.path.join(d, f)
                z.write(p, os.path.join(NAME, os.path.relpath(p, STAGE)))
    print("built", ZIP, "%.1f MB" % (os.path.getsize(ZIP) / 1e6))


if __name__ == "__main__":
    main()
