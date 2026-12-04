@echo off
rem Serve this browser bundle over HTTP and open it in the default browser.
rem
rem A page fetches its .wasm and .data siblings, so it must be served from an
rem HTTP origin rather than opened as a file. Pass --port / --no-open through to
rem serve.py, for example:  serve.cmd --port 9000 --no-open
setlocal
set "HERE=%~dp0"

set "PY="
where py >nul 2>&1
if not errorlevel 1 set "PY=py -3"

if not defined PY (
    where python >nul 2>&1
    if not errorlevel 1 set "PY=python"
)

if not defined PY if defined EMSDK_PYTHON set "PY=%EMSDK_PYTHON%"

if not defined PY (
    echo serve: no Python 3 interpreter found on PATH.
    echo Install Python 3, or run serve.py with an interpreter you have.
    exit /b 1
)

%PY% "%HERE%serve.py" %*
exit /b %ERRORLEVEL%
