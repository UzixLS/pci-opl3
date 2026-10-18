@echo off
setlocal
cd /d "%~dp0"
if not defined WATCOM set WATCOM=C:\Dev\ow
set PATH=%WATCOM%\binnt;%PATH%
set INCLUDE=%WATCOM%\h;%WATCOM%\h\nt
call build.bat
if errorlevel 1 exit /b 1
if not exist build mkdir build
wcc386 -zq -bt=nt -3s -mf -dHOST_TEST -w4 -we -fo=build\core_test.obj core.c
if errorlevel 1 exit /b 1
wcc386 -zq -bt=nt -3s -mf -i=. -w4 -we -fo=build\test_core.obj tests\test_core.c
if errorlevel 1 exit /b 1
wlink option quiet system nt name build\test_core.exe file build\core_test.obj,build\test_core.obj
if errorlevel 1 exit /b 1
build\test_core.exe
if errorlevel 1 exit /b 1
rem The following test uses the unmodified production objects just built above.
wasm -zq -3p -fo=build\callers.obj tests\callers.asm
if errorlevel 1 exit /b 1
wcc386 -zq -bt=nt -3s -mf -i=. -w4 -we -fo=build\test_thunks.obj tests\test_thunks.c
if errorlevel 1 exit /b 1
wlink option quiet system nt name build\test_thunks.exe file build\test_thunks.obj,build\callers.obj,build\entry.obj,build\core.obj
if errorlevel 1 exit /b 1
build\test_thunks.exe
if errorlevel 1 exit /b 1
if not defined PYTHON set PYTHON=python
"%PYTHON%" tests\verify_vxd.py dist\PCIOPL3.VXD
if errorlevel 1 exit /b 1
"%PYTHON%" tests\test_image.py
exit /b %errorlevel%
