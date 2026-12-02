@echo off
rem Builds spain-tiler (Release) with MSVC + Ninja + the vcpkg bundled with Visual Studio.
rem Usage: build.cmd [test]
setlocal
set "VSROOT="
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
if "%VSROOT%"=="" (echo Visual Studio with C++ tools not found & exit /b 1)
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if "%VCPKG_ROOT%"=="" set "VCPKG_ROOT=%VSROOT%\VC\vcpkg"
cd /d "%~dp0"
cmake --preset release -G Ninja || exit /b 1
cmake --build build\release || exit /b 1
if /i "%1"=="test" ctest --preset release || exit /b 1
echo built: %~dp0build\release\spain-tiler.exe
