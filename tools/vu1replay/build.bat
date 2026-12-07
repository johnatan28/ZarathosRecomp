@echo off
rem Builds vu1replay.exe from the runtime's own VU1 interpreter sources (no game code involved).
rem Same floating-point model and optimization level as the runtime (/O2 /Ob2, /fp:precise).
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if "%PS2RECOMP_DIR%"=="" set PS2RECOMP_DIR=%~dp0..\PS2Recomp
set RT=%PS2RECOMP_DIR%\ps2xRuntime
if "%OUT%"=="" set OUT=%~dp0..\..\build\vu1replay
if not "%~1"=="" set OUT=%~1
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /O2 /Ob2 /Zi /EHsc /std:c++20 /MD /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS ^
  /I"%RT%\include" /I"%RT%\src\lib\vu" ^
  "%~dp0vu1replay.cpp" ^
  "%RT%\src\lib\vu\ps2_vu1_core.cpp" ^
  "%RT%\src\lib\vu\ps2_vu1_lower.cpp" ^
  "%RT%\src\lib\vu\ps2_vu1_upper.cpp" ^
  "%RT%\src\lib\Kernel\HostProfiler.cpp" ^
  /Fo"%OUT%\\" /Fd"%OUT%\vu1replay.pdb" /Fe"%OUT%\vu1replay.exe" /link /DEBUG
exit /b %ERRORLEVEL%
