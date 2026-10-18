@echo off
setlocal
cd /d "%~dp0"
if not defined WATCOM set WATCOM=C:\Dev\ow
set PATH=%WATCOM%\binnt;%PATH%
set INCLUDE=%WATCOM%\h;%WATCOM%\h\nt
if not exist build mkdir build
if not exist dist mkdir dist
wasm -zq -3p -fo=build\entry.obj entry.asm
if errorlevel 1 goto failed
wcc386 -zq -bt=nt -3s -mf -s -zl -zls -of -w4 -we -fo=build\core.obj core.c
if errorlevel 1 goto failed
wlink @pciopl3.lnk
if errorlevel 1 goto failed
copy /y PCIOPL3.INF dist\PCIOPL3.INF >nul
if errorlevel 1 goto failed
copy /y INSTALL.TXT dist\INSTALL.TXT >nul
if errorlevel 1 goto failed
copy /y SBEMUL.REG dist\SBEMUL.REG >nul
if errorlevel 1 goto failed
wcc386 -zq -bt=nt -3s -mf -w4 -we -fo=build\pcistat.obj pcistat.c
if errorlevel 1 goto failed
wlink option quiet system nt name dist\PCISTAT.EXE file build\pcistat.obj library advapi32.lib,version.lib
if errorlevel 1 goto failed
set INCLUDE=%WATCOM%\h
wcl -zq -bt=dos -ms -0 -w4 -we -fo=build\opltest.obj -fe=dist\OPLTEST.EXE opltest.c
if errorlevel 1 goto failed
wcl -zq -bt=dos -ms -0 -w4 -we -fo=build\pciload.obj -fe=dist\PCILOAD.EXE pciload.c
if errorlevel 1 goto failed
echo Built dist\PCIOPL3.VXD, PCIOPL3.INF, OPLTEST.EXE, PCISTAT.EXE, PCILOAD.EXE, SBEMUL.REG and INSTALL.TXT.
exit /b 0
:failed
echo Build failed.
exit /b 1
