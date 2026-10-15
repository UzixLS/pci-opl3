@set WATCOM=C:\Dev\ow
@set PATH=%WATCOM%\binnt;%PATH%

wasm -zq -0 -fo=pciopl3.obj pciopl3.asm && ^
wlink option quiet format dos com name pciopl3.com file pciopl3.obj
