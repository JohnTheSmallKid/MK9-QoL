@echo off
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set VS=%%i
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
if not exist "%~dp0build" mkdir "%~dp0build"
cl /nologo /O2 /EHsc /W4 /Fe"%~dp0build\swf_layout_check.exe" /Fo"%~dp0build\\" "%~dp0swf_check.cpp" "%~dp0..\src\swf_patch.cpp"
