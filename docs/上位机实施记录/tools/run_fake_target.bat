@echo off
rem =========================================================================
rem run_fake_target.bat - launch fake_target.py with a REAL Python interpreter.
rem
rem Why this exists:
rem   The "python" found in PATH on this machine is the Microsoft Store stub
rem   (C:\Users\pl\AppData\Local\Microsoft\WindowsApps\python.exe, version
rem   0.0.0.0). It does not run scripts - it just returns immediately with no
rem   output at all. So "python fake_target.py ..." silently does nothing.
rem
rem This launcher tries known-good interpreters first, then falls back to
rem whatever "python" resolves to, and finally to the "py" launcher.
rem
rem Usage:
rem   run_fake_target.bat                       -> start 6 fake CPUs
rem   run_fake_target.bat --cpu 0               -> only CPU0
rem   run_fake_target.bat --reboot-after-download 8 --boot-seq 17
rem   run_fake_target.bat --selftest
rem   run_fake_target.bat --dryrun
rem All arguments are passed through unchanged.
rem =========================================================================
setlocal EnableDelayedExpansion

set "PYEXE="

rem --- 1) known-good interpreters (first one that exists wins) -------------
for %%P in (
  "C:\Users\pl\.workbuddy\binaries\python\versions\3.13.12\python.exe"
  "C:\Users\pl\.workbuddy\binaries\python\versions\3.13.14\python.exe"
  "E:\Users\pl\anaconda3\python.exe"
  "D:\SoftWare\Anaconda\python.exe"
  "C:\Python313\python.exe"
  "C:\Python311\python.exe"
) do (
  if not defined PYEXE if exist %%~P set "PYEXE=%%~P"
)

rem --- 2) fallback: whatever "where python" gives (skip the Store stub) ----
if not defined PYEXE (
  for /f "delims=" %%I in ('where python 2^>nul') do (
    if not defined PYEXE (
      echo %%I | findstr /i /c:"WindowsApps" >nul
      if errorlevel 1 set "PYEXE=%%I"
    )
  )
)

rem --- 3) fallback: the Windows "py" launcher -----------------------------
if not defined PYEXE (
  where py >nul 2>nul && set "PYEXE=py"
)

if not defined PYEXE (
  echo [launcher] ERROR: no usable python found on this machine.
  echo [launcher] install Python 3 or edit the candidate list in this .bat
  exit /b 1
)

echo [launcher] python = %PYEXE%
"%PYEXE%" -u "%~dp0fake_target.py" %*
endlocal
