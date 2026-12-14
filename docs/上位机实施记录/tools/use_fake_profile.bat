@echo off
rem =========================================================================
rem use_fake_profile.bat - switch the live PlatformProfile.xml to the
rem                         LOCAL-TEST fake-address table.
rem
rem Why:
rem   Without a vendor-supplied address map every program point is
rem   addr="0x0" addrSource="placeholder", so the address gate rejects every
rem   configuration and nothing can be downloaded. This script installs a
rem   table whose 5 points are all "verified" but whose addresses are
rem   FABRICATED (0x1000 / 1010 / 1020 / 1030 / 1040) - enough to exercise
rem   compile -> validate -> download -> feedback offline.
rem
rem   The real addresses do NOT exist at those locations. Using this table on
rem   the real target would write to the wrong memory.
rem
rem Behaviour:
rem   - the profile that was live before the first switch is kept as
rem     PlatformProfile.before-fake.xml and is NEVER overwritten,
rem     so repeated runs cannot lose the original;
rem   - both the source configs dir and the runtime configs dir are updated
rem     (the app reads the runtime one).
rem
rem After running: restart SITTool (the profile is read at startup).
rem =========================================================================
setlocal EnableDelayedExpansion

pushd "%~dp0..\..\.." || (echo [ERROR] cannot locate project root & exit /b 1)
set "ROOT=%CD%"
popd

set "SRC=%ROOT%\SITTool\configs"
set "RUN=%ROOT%\x64\Debug\SITTool\configs"
set "FAKE=%SRC%\PlatformProfile.local-test.xml"

if not exist "%FAKE%" (
  echo [ERROR] fake table not found:
  echo         %FAKE%
  exit /b 1
)

rem --- keep the very first original, never overwrite it -------------------
if not exist "%SRC%\PlatformProfile.before-fake.xml" (
  if exist "%SRC%\PlatformProfile.xml" (
    copy /y "%SRC%\PlatformProfile.xml" "%SRC%\PlatformProfile.before-fake.xml" >nul
    echo [backup] %SRC%\PlatformProfile.xml
  )
)
if not exist "%RUN%\PlatformProfile.before-fake.xml" (
  if exist "%RUN%\PlatformProfile.xml" (
    copy /y "%RUN%\PlatformProfile.xml" "%RUN%\PlatformProfile.before-fake.xml" >nul
    echo [backup] %RUN%\PlatformProfile.xml
  )
)

rem --- install the fake table into both dirs ------------------------------
copy /y "%FAKE%" "%SRC%\PlatformProfile.xml" >nul
if not exist "%RUN%" mkdir "%RUN%"
copy /y "%FAKE%" "%RUN%\PlatformProfile.xml" >nul

echo.
echo [OK] live profile = LOCAL-TEST fake table
echo      source : %SRC%\PlatformProfile.xml
echo      runtime: %RUN%\PlatformProfile.xml
echo.
echo Active program points in the RUNTIME configs dir (what SITTool reads):
findstr /r /c:"^ *addr=" "%RUN%\PlatformProfile.xml"
echo.
echo WARNING: fabricated addresses, local functional verification only.
echo          Do NOT download to the real target with this table.
echo          Run use_real_profile.bat to switch back.
echo          Restart SITTool so the new profile is loaded.

endlocal
