@echo off
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build

set FLAGS=/nologo /std:c++20 /EHsc /W4 /MT /utf-8 /DUNICODE /D_UNICODE /Fobuild\
cl %FLAGS% /Fe:build\match_test.exe tests\match_test.cpp || exit /b 1
build\match_test.exe || exit /b 1
cl %FLAGS% /Fe:build\ranking_test.exe tests\ranking_test.cpp || exit /b 1
build\ranking_test.exe || exit /b 1
cl %FLAGS% /Fe:build\userlists_test.exe tests\userlists_test.cpp || exit /b 1
build\userlists_test.exe || exit /b 1
cl %FLAGS% /Fe:build\hotkey_test.exe tests\hotkey_test.cpp || exit /b 1
build\hotkey_test.exe || exit /b 1
cl %FLAGS% /Fe:build\calc_test.exe tests\calc_test.cpp || exit /b 1
build\calc_test.exe || exit /b 1
cl %FLAGS% /Fe:build\units_test.exe tests\units_test.cpp || exit /b 1
build\units_test.exe || exit /b 1
cl %FLAGS% /Fe:build\snippets_test.exe tests\snippets_test.cpp || exit /b 1
build\snippets_test.exe || exit /b 1
cl %FLAGS% /Fe:build\dates_test.exe tests\dates_test.cpp || exit /b 1
build\dates_test.exe || exit /b 1
cl %FLAGS% /Fe:build\clipboard_test.exe tests\clipboard_test.cpp || exit /b 1
build\clipboard_test.exe || exit /b 1
cl %FLAGS% /Fe:build\listview_test.exe tests\listview_test.cpp || exit /b 1
build\listview_test.exe || exit /b 1
cl %FLAGS% /Fe:build\actions_test.exe tests\actions_test.cpp || exit /b 1
build\actions_test.exe || exit /b 1
cl %FLAGS% /Fe:build\filesearch_test.exe tests\filesearch_test.cpp || exit /b 1
build\filesearch_test.exe || exit /b 1
cl %FLAGS% /Fe:build\bindings_test.exe tests\bindings_test.cpp || exit /b 1
build\bindings_test.exe || exit /b 1
cl %FLAGS% /Fe:build\system_test.exe tests\system_test.cpp || exit /b 1
build\system_test.exe || exit /b 1
cl %FLAGS% /Fe:build\windowlayout_test.exe tests\windowlayout_test.cpp || exit /b 1
build\windowlayout_test.exe || exit /b 1
cl %FLAGS% /Fe:build\quicklinks_test.exe tests\quicklinks_test.cpp || exit /b 1
build\quicklinks_test.exe || exit /b 1
cl %FLAGS% /Fe:build\windowlist_test.exe tests\windowlist_test.cpp || exit /b 1
build\windowlist_test.exe || exit /b 1
cl %FLAGS% /Fe:build\layouts_test.exe tests\layouts_test.cpp || exit /b 1
build\layouts_test.exe || exit /b 1
cl %FLAGS% /Fe:build\customcommands_test.exe tests\customcommands_test.cpp || exit /b 1
build\customcommands_test.exe || exit /b 1
cl %FLAGS% /Fe:build\deeplink_test.exe tests\deeplink_test.cpp || exit /b 1
build\deeplink_test.exe || exit /b 1
cl %FLAGS% /Fe:build\emoji_test.exe tests\emoji_test.cpp || exit /b 1
build\emoji_test.exe || exit /b 1
cl %FLAGS% /Fe:build\updates_test.exe tests\updates_test.cpp || exit /b 1
build\updates_test.exe || exit /b 1
cl %FLAGS% /Fe:build\raycastimport_test.exe tests\raycastimport_test.cpp || exit /b 1
build\raycastimport_test.exe || exit /b 1
cl %FLAGS% /Fe:build\menusearch_test.exe tests\menusearch_test.cpp || exit /b 1
build\menusearch_test.exe || exit /b 1
cl %FLAGS% /Fe:build\calendar_test.exe tests\calendar_test.cpp || exit /b 1
build\calendar_test.exe || exit /b 1
cl %FLAGS% /Fe:build\notes_test.exe tests\notes_test.cpp || exit /b 1
build\notes_test.exe || exit /b 1
cl %FLAGS% /Fe:build\dictionary_test.exe tests\dictionary_test.cpp || exit /b 1
build\dictionary_test.exe || exit /b 1
cl %FLAGS% /Fe:build\backup_test.exe tests\backup_test.cpp || exit /b 1
build\backup_test.exe || exit /b 1
cl %FLAGS% /Fe:build\ai_test.exe tests\ai_test.cpp || exit /b 1
build\ai_test.exe || exit /b 1
cl %FLAGS% /Fe:build\aichat_test.exe tests\aichat_test.cpp || exit /b 1
build\aichat_test.exe || exit /b 1
rc /nologo /fo build\tinycast.res res\tinycast.rc || exit /b 1
cl %FLAGS% /O1 /Fe:build\tinycast.exe src\main.cpp build\tinycast.res /link /SUBSYSTEM:WINDOWS || exit /b 1
powershell -NoProfile -ExecutionPolicy Bypass -File res\make-dictionary.ps1 || exit /b 1
echo Built build\tinycast.exe
