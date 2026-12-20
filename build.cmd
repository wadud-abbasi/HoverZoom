@echo off
setlocal
cd /d "%~dp0"
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build mkdir build
if /i "%~1"=="test" (
  cl /nologo /std:c++17 /O2 /EHsc /W4 /utf-8 /MT /DUNICODE /D_UNICODE /Fo:build\ /Fe:build\tests.exe tests.cpp /link /MANIFEST:EMBED /MANIFESTINPUT:app.manifest user32.lib shell32.lib Magnification.lib || exit /b 1
  build\tests.exe
  if errorlevel 1 exit /b 1
  build\tests.exe render
  if errorlevel 1 exit /b 1
  exit /b 0
)
rc /nologo /fo build\HoverZoom.res HoverZoom.rc || exit /b 1
cl /nologo /std:c++17 /O2 /EHsc /W4 /utf-8 /MT /DNDEBUG /DUNICODE /D_UNICODE /Fo:build\ /Fe:build\HoverZoom.exe main.cpp build\HoverZoom.res /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:app.manifest user32.lib shell32.lib Magnification.lib || exit /b 1
build\HoverZoom.exe --init
if errorlevel 1 exit /b 1
