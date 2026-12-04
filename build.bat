@echo off
rem Builds mk9_qol.asi (32-bit) with the Visual Studio 2022 Build Tools.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSPATH="
for /f "usebackq delims=" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH (
    echo Visual Studio Build Tools not found.
    exit /b 1
)
call "%VSPATH%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul || exit /b 1

cd /d "%~dp0"
set "SDL=third_party\SDL3-3.4.22"
if not exist build mkdir build
cl /nologo /O2 /MT /W4 /EHsc /LD /I "%SDL%\include" ^
   src\main.cpp src\config.cpp src\log.cpp src\display.cpp src\gamepads.cpp src\prompts.cpp ^
   src\script.cpp src\gfx.cpp src\swf_patch.cpp src\options_menu.cpp src\pause_menu.cpp ^
   /Fobuild\ /Febuild\mk9_qol.asi ^
   /link /NOLOGO user32.lib dwmapi.lib advapi32.lib "%SDL%\lib\x86\SDL3.lib" delayimp.lib /DELAYLOAD:SDL3.dll || exit /b 1
copy /y "%SDL%\lib\x86\SDL3.dll" build\SDL3.dll >nul
echo Built build\mk9_qol.asi
