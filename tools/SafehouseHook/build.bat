@echo off
rem Builds dinput8.dll (SafehouseHook) and deploys it to ..\..\beta
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist obj mkdir obj
cl.exe /nologo /LD /O2 /MT /W3 /EHa- /Foobj\ dinput8.cpp user32.lib /link /DEF:dinput8.def /IMPLIB:obj\dinput8.lib /OUT:dinput8.dll || exit /b 1
copy /y dinput8.dll ..\..\beta\dinput8.dll >nul || exit /b 1
echo OK: deployed to beta\dinput8.dll
