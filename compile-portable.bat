@echo off
setlocal
cd /d "%~dp0"
rem Optional first argument: path to the portable msvc folder.
if not defined MWM_MSVC set "MWM_MSVC=%~dp0msvc"
if not "%~1"=="" set "MWM_MSVC=%~f1"
if not exist "%MWM_MSVC%\setup_x64.bat" if exist "%MWM_MSVC%\msvc\setup_x64.bat" set "MWM_MSVC=%MWM_MSVC%\msvc"
if not exist "%MWM_MSVC%\setup_x64.bat" if exist "%~dp0msvc\setup_x64.bat" set "MWM_MSVC=%~dp0msvc"
if not exist "%MWM_MSVC%\setup_x64.bat" goto missing
if not exist "%MWM_MSVC%\setup_x86.bat" goto missing
if not exist "src\main.cpp" goto wrongfolder
if not exist build\x64 mkdir build\x64
if not exist build\x86 mkdir build\x86
if not exist release mkdir release
call :build64
if errorlevel 1 goto failed
call :build32
if errorlevel 1 goto failed
echo.
echo Build succeeded. All four binaries are in release\.
set "BUILD_EXIT=0"
goto finish

:build64
setlocal
call "%MWM_MSVC%\setup_x64.bat"
if errorlevel 1 goto archfailed
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" goto archfailed
set "FLAGS=/nologo /std:c++20 /EHsc /utf-8 /O2 /MT /W4 /guard:cf /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00"
set "SECURITY=/DYNAMICBASE /NXCOMPAT /GUARD:CF"
pushd resources
rc /nologo /fo "..\build\x64\app.res" app.rc
set "RC_RESULT=%errorlevel%"
popd
if not "%RC_RESULT%"=="0" goto archfailed
cl %FLAGS% /LD /Fo"build\x64\\" /Fe"release\miniWindowManagerHook.dll" src\placement_hook.cpp /link /MACHINE:X64 /IMPLIB:build\x64\miniWindowManagerHook.lib %SECURITY% user32.lib comctl32.lib ole32.lib uuid.lib
if errorlevel 1 goto archfailed
cl %FLAGS% /Fo"build\x64\\" /Fe"release\miniWindowManager.exe" src\core.cpp src\windows.cpp src\virtual_desktop.cpp src\placement_host.cpp src\saved_position.cpp src\main.cpp src\rule_editor.cpp src\rule_icons.cpp src\ui_theme.cpp src\localization.cpp src\windows_startup.cpp build\x64\app.res /link /SUBSYSTEM:WINDOWS /MACHINE:X64 /MANIFEST:NO %SECURITY% user32.lib gdi32.lib advapi32.lib shell32.lib ole32.lib uuid.lib dwmapi.lib comctl32.lib wtsapi32.lib uxtheme.lib oleaut32.lib taskschd.lib msimg32.lib gdiplus.lib
if errorlevel 1 goto archfailed
endlocal & exit /b 0

:build32
setlocal
call "%MWM_MSVC%\setup_x86.bat"
if errorlevel 1 goto archfailed
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x86" goto archfailed
set "FLAGS=/nologo /std:c++20 /EHsc /utf-8 /O2 /MT /W4 /guard:cf /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00"
set "SECURITY=/DYNAMICBASE /NXCOMPAT /GUARD:CF"
cl %FLAGS% /LD /Fo"build\x86\\" /Fe"release\miniWindowManagerHook32.dll" src\placement_hook.cpp /link /MACHINE:X86 /IMPLIB:build\x86\miniWindowManagerHook32.lib %SECURITY% user32.lib comctl32.lib ole32.lib uuid.lib
if errorlevel 1 goto archfailed
cl %FLAGS% /Fo"build\x86\\" /Fe"release\miniWindowManagerHookHost32.exe" src\hook_host32.cpp /link /SUBSYSTEM:CONSOLE /MACHINE:X86 %SECURITY% user32.lib ole32.lib uuid.lib
if errorlevel 1 goto archfailed
endlocal & exit /b 0

:archfailed
endlocal & exit /b 1
:missing
echo Portable MSVC not found: "%MWM_MSVC%"
echo Both setup_x64.bat and setup_x86.bat are required.
goto failed
:wrongfolder
echo Place this script in the miniWindowManager source folder beside compile.bat.
:failed
echo Build failed. See compiler output above.
set "BUILD_EXIT=1"
:finish
cd /d "%TEMP%"
echo.
pause
endlocal & exit /b %BUILD_EXIT%
