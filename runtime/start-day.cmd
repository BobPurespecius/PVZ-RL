@echo off
setlocal
pushd "%~dp0.." || exit /b 1
set "EXE=.venv-demo\Scripts\python.exe"
if exist "%EXE%" goto packages
echo Preparing the local PvZ RL viewer...
py -3.12 -c "import sys;sys.exit(sys.maxsize <= 2**32)" >nul 2>&1
if not errorlevel 1 (
    py -3.12 -m venv .venv-demo
    goto packages
)
python -c "import sys;sys.exit(sys.version_info[:2] != (3,12) or sys.maxsize <= 2**32)" >nul 2>&1
if errorlevel 1 (
    echo Please install Python 3.12 x64 with the Python launcher.
    echo https://www.python.org/downloads/release/python-31210/
    goto error
)
python -m venv .venv-demo

:packages
if not exist "%EXE%" goto error
"%EXE%" -c "import cv2, numpy, PIL; assert (cv2.__version__, numpy.__version__, PIL.__version__) == ('4.13.0','2.3.4','12.2.0')" >nul 2>&1
if errorlevel 1 (
    "%EXE%" -m pip install --disable-pip-version-check --only-binary=:all: -r requirements-demo.txt
    if errorlevel 1 goto error
)
"%EXE%" -m pvz_rl.demo %*
if errorlevel 1 goto error
popd
exit /b 0

:error
echo See README.md for installation and PC game resources.
popd
pause
exit /b 1
