@echo off
rem =========================================================================
rem use_real_profile.bat - restore the profile that was live before
rem                        use_fake_profile.bat replaced it.
rem
rem It restores PlatformProfile.before-fake.xml, which use_fake_profile.bat
rem created on its very first run and never overwrites. Both the source
rem configs dir and the runtime configs dir are restored.
rem
rem If you already have the vendor's real address map: put it at
rem   SITTool\configs\PlatformProfile.before-fake.xml
rem and run this script (or simply copy it over PlatformProfile.xml in both
rem configs dirs yourself).
rem
rem After running: restart SITTool (the profile is read at startup).
rem =========================================================================
setlocal EnableDelayedExpansion

pushd "%~dp0..\..\.." || (echo [ERROR] cannot locate project root & exit /b 1)
set "ROOT=%CD%"
popd

set "SRC=%ROOT%\SITTool\configs"
set "RUN=%ROOT%\x64\Debug\SITTool\configs"

if not exist "%SRC%\PlatformProfile.before-fake.xml" (
  echo [ERROR] no backup to restore:
  echo         %SRC%\PlatformProfile.before-fake.xml
  echo.
  echo         Put the real address map there and run this script again,
  echo         or copy it over PlatformProfile.xml in both configs dirs.
  exit /b 1
)

copy /y "%SRC%\PlatformProfile.before-fake.xml" "%SRC%\PlatformProfile.xml" >nul
if exist "%RUN%\PlatformProfile.before-fake.xml" (
  copy /y "%RUN%\PlatformProfile.before-fake.xml" "%RUN%\PlatformProfile.xml" >nul
)

echo.
echo [OK] restored the profile that was active before the fake table
echo      NOTE: any manual edit made to PlatformProfile.xml after the switch
echo            is replaced by this backup. Copy your edit away first if needed.
echo      source : %SRC%\PlatformProfile.xml
echo      runtime: %RUN%\PlatformProfile.xml
echo.
echo Active program points in the RUNTIME configs dir (what SITTool reads):
findstr /r /c:"^ *addr=" "%RUN%\PlatformProfile.xml"
echo.
echo Note: addrSource=placeholder means the address gate will reject
echo       configurations until the vendor supplies the real addresses.
echo       Restart SITTool so the restored profile is loaded.

endlocal
