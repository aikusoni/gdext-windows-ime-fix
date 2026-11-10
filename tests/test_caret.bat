@echo off
setlocal
if not defined VCVARS64 set "VCVARS64=C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars64.bat"
call "%VCVARS64%" >nul || exit /b 1
cd /d "%~dp0\.."
if not exist build mkdir build
cl /nologo /utf-8 /W4 /WX /O1 /MT /Fobuild\test_caret.obj /Febuild\test_caret.exe tests\test_caret.c user32.lib imm32.lib || exit /b 1
build\test_caret.exe
exit /b %errorlevel%
