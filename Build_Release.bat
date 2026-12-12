@echo off
setlocal EnableExtensions EnableDelayedExpansion

rem ---------------------------------------------------------------------------
rem  GlassKey release build (Windows x64)
rem
rem  Configures, builds, tests and packages exactly what CI publishes, so a
rem  local release is never a different shape from a tagged one:
rem
rem    build\GlassKey_artefacts\Release\VST3\GlassKey.vst3
rem    build\GlassKey_artefacts\Release\Standalone\GlassKey.exe
rem    dist\GlassKey-v<version>-Windows-x64.zip
rem
rem  Usage:  Build_Release.bat [--clean]
rem ---------------------------------------------------------------------------

cd /d "%~dp0"

set "GENERATOR_ARGS=-A x64"
set "CLEAN=0"
if /I "%~1"=="--clean" set "CLEAN=1"

set /p VERSION=<VERSION
set "VERSION=!VERSION: =!"
if "!VERSION!"=="" (
    echo [error] VERSION is empty.
    exit /b 1
)

echo ==========================================================
echo  GlassKey !VERSION! release build
echo ==========================================================

where cmake >nul 2>nul
if errorlevel 1 (
    echo [error] CMake was not found on PATH.
    echo         Install CMake 3.22+ and a Visual Studio 2022 C++ toolchain,
    echo         then run this script from a normal command prompt.
    exit /b 1
)

if "!CLEAN!"=="1" (
    echo [1/5] Removing build\ and dist\ ...
    if exist build rmdir /s /q build
    if exist dist rmdir /s /q dist
) else (
    echo [1/5] Reusing build\ ^(pass --clean for a from-scratch build^).
)

echo [2/5] Configuring ...
cmake -S . -B build %GENERATOR_ARGS% -DCMAKE_BUILD_TYPE=Release -DGLASSKEY_BUILD_PREVIEW=OFF
if errorlevel 1 goto :failed

rem The version resource is generated at configure time; refuse to build if the
rem binary would ship the wrong version metadata.
findstr /c:"\"FileVersion\",      \"!VERSION!" build\generated\GlassKeyVersion.rc >nul || (
    echo [error] build\generated\GlassKeyVersion.rc does not report !VERSION!.
    goto :failed
)

echo [3/5] Building VST3, Standalone and tests ...
cmake --build build --config Release --target GlassKey_VST3 GlassKey_Standalone GlassKeyTests --parallel
if errorlevel 1 goto :failed

echo [4/5] Running the DSP accuracy suite ...
build\GlassKeyTests_artefacts\Release\GlassKeyTests.exe
if errorlevel 1 (
    echo [error] Accuracy tests failed - nothing was packaged.
    goto :failed
)

echo [5/5] Packaging dist\GlassKey-v!VERSION!-Windows-x64.zip ...
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$ErrorActionPreference='Stop';" ^
  "$v='!VERSION!'; $dist=\"dist\GlassKey-v$v-Windows-x64\";" ^
  "if (Test-Path $dist) { Remove-Item -Recurse -Force $dist };" ^
  "New-Item -ItemType Directory -Force -Path $dist | Out-Null;" ^
  "Copy-Item -Recurse 'build\GlassKey_artefacts\Release\VST3\GlassKey.vst3' \"$dist/\";" ^
  "Copy-Item 'build\GlassKey_artefacts\Release\Standalone\GlassKey.exe' \"$dist/\";" ^
  "Copy-Item 'installer' \"$dist/installer\" -Recurse -Force;" ^
  "Copy-Item 'LICENSE','NOTICE','README.md','CHANGELOG.md' \"$dist/\";" ^
  "Copy-Item 'VERSION' \"$dist/\";" ^
  "Compress-Archive -Path \"$dist/*\" -DestinationPath \"dist\GlassKey-v$v-Windows-x64.zip\" -Force"
if errorlevel 1 goto :failed

echo.
echo Done.
echo   zip      : dist\GlassKey-v!VERSION!-Windows-x64.zip
echo   VST3     : build\GlassKey_artefacts\Release\VST3\GlassKey.vst3
echo   Standalone: build\GlassKey_artefacts\Release\Standalone\GlassKey.exe
echo.
echo To publish: bump VERSION and CHANGELOG.md, then
echo   git tag v!VERSION! ^&^& git push origin v!VERSION!
exit /b 0

:failed
echo.
echo [error] Release build failed. See the output above.
exit /b 1
