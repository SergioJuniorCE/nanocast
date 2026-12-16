@echo off
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
if not exist build\qjs mkdir build\qjs

set SKIP_TESTS=0
if /i "%~1"=="notest" set SKIP_TESTS=1
if /i "%~1"=="--no-test" set SKIP_TESTS=1

set FLAGS=/nologo /std:c++20 /EHsc /W4 /MT /utf-8 /DUNICODE /D_UNICODE /Islate /Fobuild\
set QJSFLAGS=/nologo /std:c11 /O1 /MT /W0 /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0601 /D_GNU_SOURCE /DQUICKJS_NG_BUILD /experimental:c11atomics /Ithird_party\quickjs /Fobuild\qjs\
if %SKIP_TESTS%==1 if exist build\qjs\quickjs.obj if exist build\qjs\libregexp.obj if exist build\qjs\libunicode.obj if exist build\qjs\dtoa.obj goto :qjs_done
cl %QJSFLAGS% /c third_party\quickjs\quickjs.c || exit /b 1
cl %QJSFLAGS% /c third_party\quickjs\libregexp.c || exit /b 1
cl %QJSFLAGS% /c third_party\quickjs\libunicode.c || exit /b 1
cl %QJSFLAGS% /c third_party\quickjs\dtoa.c || exit /b 1
:qjs_done
cl %FLAGS% /O1 /Ithird_party\quickjs /Fe:build\nanocast-ext.exe src\extmain.cpp build\qjs\quickjs.obj build\qjs\libregexp.obj build\qjs\libunicode.obj build\qjs\dtoa.obj /link /SUBSYSTEM:CONSOLE /STACK:8388608 || exit /b 1
if %SKIP_TESTS%==1 goto :build_app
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
cl %FLAGS% /Fe:build\currency_test.exe tests\currency_test.cpp || exit /b 1
build\currency_test.exe || exit /b 1
cl %FLAGS% /Fe:build\weather_test.exe tests\weather_test.cpp || exit /b 1
build\weather_test.exe || exit /b 1
cl %FLAGS% /Fe:build\snippets_test.exe tests\snippets_test.cpp || exit /b 1
build\snippets_test.exe || exit /b 1
cl %FLAGS% /Fe:build\dates_test.exe tests\dates_test.cpp || exit /b 1
build\dates_test.exe || exit /b 1
cl %FLAGS% /Fe:build\clipboard_test.exe tests\clipboard_test.cpp || exit /b 1
build\clipboard_test.exe || exit /b 1
cl %FLAGS% /Fe:build\listview_test.exe tests\listview_test.cpp || exit /b 1
build\listview_test.exe || exit /b 1
cl %FLAGS% /Fe:build\grid_test.exe tests\grid_test.cpp || exit /b 1
build\grid_test.exe || exit /b 1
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
cl %FLAGS% /Fe:build\fallbacks_test.exe tests\fallbacks_test.cpp || exit /b 1
build\fallbacks_test.exe || exit /b 1
cl %FLAGS% /Fe:build\listeditors_test.exe tests\listeditors_test.cpp || exit /b 1
build\listeditors_test.exe || exit /b 1
cl %FLAGS% /Fe:build\windowlist_test.exe tests\windowlist_test.cpp || exit /b 1
build\windowlist_test.exe || exit /b 1
cl %FLAGS% /Fe:build\windowsizes_test.exe tests\windowsizes_test.cpp || exit /b 1
build\windowsizes_test.exe || exit /b 1
cl %FLAGS% /Fe:build\layouts_test.exe tests\layouts_test.cpp || exit /b 1
build\layouts_test.exe || exit /b 1
cl %FLAGS% /Fe:build\rooms_test.exe tests\rooms_test.cpp || exit /b 1
build\rooms_test.exe || exit /b 1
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
cl %FLAGS% /Fe:build\settings_test.exe tests\settings_test.cpp || exit /b 1
build\settings_test.exe || exit /b 1
cl %FLAGS% /Fe:build\speechpacks_test.exe tests\speechpacks_test.cpp || exit /b 1
build\speechpacks_test.exe || exit /b 1
cl %FLAGS% /Fe:build\extensions_test.exe tests\extensions_test.cpp || exit /b 1
build\extensions_test.exe || exit /b 1
cl %FLAGS% /Fe:build\extensions_host_test.exe tests\extensions_host_test.cpp || exit /b 1
build\extensions_host_test.exe || exit /b 1
cl %FLAGS% /Fe:build\quickactions_test.exe tests\quickactions_test.cpp || exit /b 1
build\quickactions_test.exe || exit /b 1
cl %FLAGS% /Fe:build\camera_test.exe tests\camera_test.cpp || exit /b 1
build\camera_test.exe || exit /b 1
cl %FLAGS% /Fe:build\ai_test.exe tests\ai_test.cpp || exit /b 1
build\ai_test.exe || exit /b 1
cl %FLAGS% /Fe:build\aichat_test.exe tests\aichat_test.cpp || exit /b 1
build\aichat_test.exe || exit /b 1
cl %FLAGS% /Fe:build\mcp_fake_server.exe tests\mcp_fake_server.cpp || exit /b 1
cl %FLAGS% /Fe:build\mcp_test.exe tests\mcp_test.cpp || exit /b 1
build\mcp_test.exe || exit /b 1
cl %FLAGS% /Fe:build\dictation_test.exe tests\dictation_test.cpp || exit /b 1
build\dictation_test.exe || exit /b 1
cl %FLAGS% /Fe:build\icon_test.exe tests\icon_test.cpp || exit /b 1
build\icon_test.exe || exit /b 1
cl %FLAGS% /Fe:build\ui_test.exe tests\ui_test.cpp || exit /b 1
build\ui_test.exe || exit /b 1
cl %FLAGS% /Fe:build\gridtile_test.exe tests\gridtile_test.cpp || exit /b 1
build\gridtile_test.exe || exit /b 1
cl %FLAGS% /Fe:build\sync_test.exe tests\sync_test.cpp || exit /b 1
build\sync_test.exe || exit /b 1
cl %FLAGS% /Fe:build\shot_test.exe tests\shot_test.cpp || exit /b 1
build\shot_test.exe || exit /b 1
cl %FLAGS% /Fe:build\onboarding_test.exe tests\onboarding_test.cpp || exit /b 1
build\onboarding_test.exe || exit /b 1
:build_app
rc /nologo /fo build\nanocast.res res\nanocast.rc || exit /b 1
cl %FLAGS% /O1 /bigobj /Fe:build\nanocast.exe src\main.cpp build\nanocast.res /link /SUBSYSTEM:WINDOWS || exit /b 1
if %SKIP_TESTS%==1 if exist build\dictionary.bin goto :dict_done
powershell -NoProfile -ExecutionPolicy Bypass -File res\make-dictionary.ps1 || exit /b 1
:dict_done
echo Built build\nanocast.exe
