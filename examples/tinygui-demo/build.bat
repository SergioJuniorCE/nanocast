@echo off
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build

set FLAGS=/nologo /std:c++20 /EHsc /W4 /MT /utf-8 /DUNICODE /D_UNICODE /I..\..\tinygui /Fobuild\
cl %FLAGS% /Fe:build\tinygui-demo.exe main.cpp /link /SUBSYSTEM:WINDOWS || exit /b 1
build\tinygui-demo.exe --self-test || exit /b 1
echo Built examples\tinygui-demo\build\tinygui-demo.exe
