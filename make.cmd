@echo off
setlocal
cd /d "%~dp0"
if not defined VSCMD_VER call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist bin\sdk\build\native\include\WebView2.h powershell -NoProfile -ExecutionPolicy Bypass -File scripts\dependencies.ps1 || exit /b 1
if not exist bin\sdk\json.hpp powershell -NoProfile -ExecutionPolicy Bypass -File scripts\dependencies.ps1 || exit /b 1
cl /nologo /EHsc /O2 /utf-8 /std:c++20 /MT /DNOMINMAX /c src\media.cpp /Fobin\media.obj || exit /b 1
set flags=/nologo /EHsc /O2 /utf-8 /std:c++20 /MT /DUNICODE /D_UNICODE /DNOMINMAX /W3 /permissive- /Isrc /Ibin\sdk /Ibin\sdk\build\native\include /bigobj
set libs=windowsapp.lib user32.lib gdi32.lib comctl32.lib shell32.lib shlwapi.lib ole32.lib oleaut32.lib uuid.lib crypt32.lib dwmapi.lib psapi.lib gdiplus.lib winmm.lib advapi32.lib comdlg32.lib version.lib winhttp.lib bcrypt.lib bin\sdk\build\native\x64\WebView2LoaderStatic.lib
if "%1"=="probe" (
cl %flags% tests\probe.cpp bin\media.obj /Fobin\probe.obj /Febin\probe.exe /link %libs%
exit /b
)
if "%1"=="render" (
 cl %flags% tests\render.cpp /Fobin\render.obj /Febin\render.exe /link %libs% || exit /b 1
 bin\render.exe || exit /b 1
 python -X utf8 tests\preview.py || exit /b 1
 exit /b 0
)
if "%1"=="probe-ui" (
 cl %flags% tests\probe_ui.cpp bin\media.obj /Fobin\probe_ui.obj /Febin\probe_ui.exe /link oleacc.lib %libs% || exit /b 1
 exit /b 0
)
if "%1"=="regression" (
 cl %flags% tests\regression.cpp bin\media.obj /Fobin\regression.obj /Febin\regression.exe /link /SUBSYSTEM:CONSOLE %libs% || exit /b 1
 bin\regression.exe || exit /b 1
 exit /b 0
)
if "%1"=="logic" (
 cl %flags% tests\logic.cpp bin\media.obj /Fobin\logic.obj /Febin\logic.exe /link %libs% || exit /b 1
 bin\logic.exe || exit /b 1
 exit /b 0
)
rc /nologo /fo bin\ward.res src\ward.rc || exit /b 1
if "%1"=="release" set flags=%flags% /O2
if not defined CTRLWARD_OUT set CTRLWARD_OUT=bin\release
if not exist "%CTRLWARD_OUT%" mkdir "%CTRLWARD_OUT%"
cl %flags% src\way.cpp bin\media.obj bin\ward.res /Fobin\way.obj /Fe"%CTRLWARD_OUT%\CtrlWard.exe" /link /SUBSYSTEM:WINDOWS %libs%
