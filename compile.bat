@echo off
setlocal
set "BUILD_EXIT=1"
cd /d "%~dp0" || goto wrongfolder
if not exist "src\main.cpp" goto wrongfolder
rem Locate the installed MSVC toolchain; CMake and MSBuild are not required.
set "MWM_VCVARS="
if defined VSINSTALLDIR if exist "%VSINSTALLDIR%\VC\Auxiliary\Build\vcvarsall.bat" set "MWM_VCVARS=%VSINSTALLDIR%\VC\Auxiliary\Build\vcvarsall.bat"
if defined MWM_VCVARS goto compiler_found
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto missing
for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "MWM_VCVARS=%%I\VC\Auxiliary\Build\vcvarsall.bat"
:compiler_found
if not defined MWM_VCVARS goto missing
if not exist "%MWM_VCVARS%" goto missing
set "MWM_STAGE=creating output directories"
if not exist "build\x64" mkdir "build\x64"
if not exist "build\x86" mkdir "build\x86"
if not exist "release" mkdir "release"
if not exist "build\x64\" goto failed
if not exist "build\x86\" goto failed
if not exist "release\" goto failed
set "MWM_STAGE=x64 compiler, resources and binaries"
call :build64
if errorlevel 1 goto failed
set "MWM_STAGE=x86 compiler and companion binaries"
call :build32
if errorlevel 1 goto failed
set "MWM_STAGE=checking output files"
for %%F in (miniWindowManager.exe miniWindowManagerHook.dll miniWindowManagerHook32.dll miniWindowManagerHookHost32.exe) do if not exist "release\%%F" goto failed
echo Build succeeded. All four binaries are in release\.
set "BUILD_EXIT=0"
goto finish

:build64
setlocal
call "%MWM_VCVARS%" x64
if errorlevel 1 goto archfailed
cd /d "%~dp0" || goto archfailed
where cl.exe >nul 2>nul || goto archfailed
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" (
  echo MSVC did not initialize the x64 target.
  goto archfailed
)
set "FLAGS=/nologo /std:c++20 /EHsc /utf-8 /O2 /MT /W4 /guard:cf /DNOMINMAX /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00"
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
call "%MWM_VCVARS%" x64_x86
if errorlevel 1 goto archfailed
cd /d "%~dp0" || goto archfailed
where cl.exe >nul 2>nul || goto archfailed
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x86" (
  echo MSVC did not initialize the x86 target.
  goto archfailed
)
set "FLAGS=/nologo /std:c++20 /EHsc /utf-8 /O2 /MT /W4 /guard:cf /DNOMINMAX /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00"
set "SECURITY=/DYNAMICBASE /NXCOMPAT /GUARD:CF"
cl %FLAGS% /LD /Fo"build\x86\\" /Fe"release\miniWindowManagerHook32.dll" src\placement_hook.cpp /link /MACHINE:X86 /IMPLIB:build\x86\miniWindowManagerHook32.lib %SECURITY% user32.lib comctl32.lib ole32.lib uuid.lib
if errorlevel 1 goto archfailed
cl %FLAGS% /Fo"build\x86\\" /Fe"release\miniWindowManagerHookHost32.exe" src\hook_host32.cpp /link /SUBSYSTEM:CONSOLE /MACHINE:X86 %SECURITY% user32.lib ole32.lib uuid.lib
if errorlevel 1 goto archfailed
endlocal & exit /b 0


:archfailed
endlocal & exit /b 1
:missing
echo Visual Studio C++ x64/x86 compiler setup not found. The VC tools and Windows SDK are required.
goto finish
:wrongfolder
echo Place this script in the miniWindowManager source folder.
goto finish
:failed
echo Build failed during %MWM_STAGE%. See output above.
:finish
rem Leave the build directory before waiting for a key.
cd /d "%TEMP%" 2>nul || cd /d "%SystemDrive%\"
echo.
echo Press any key to close this compilation window...
pause >nul
endlocal & exit /b %BUILD_EXIT%
