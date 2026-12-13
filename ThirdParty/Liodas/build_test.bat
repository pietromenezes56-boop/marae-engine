@echo off
set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
  for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find VC\Auxiliary\Build\vcvars64.bat`) do set "VCVARS=%%i"
)
call "%VCVARS%" >nul
set CFLAGS=/nologo /O2 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /DLIODAS_TEST_BUILTIN_MODULES /c
set INCS=/I src\include /I src\vm /I src\optional /I test /I cli /I module /I deps\libuv\include /I deps\libuv\src
if not exist obj\test mkdir obj\test
if not exist obj\module mkdir obj\module
if not exist obj\libuv mkdir obj\libuv

rem libuv (needed by the built-in io/os/scheduler/timer/worker modules)
set CFLAGS_IO=%CFLAGS% /Os
cl %CFLAGS_IO% %INCS% /Foobj\libuv\ deps\libuv\src\*.c || exit /b 1
cl %CFLAGS_IO% %INCS% /Foobj\libuv\ deps\libuv\src\win\*.c || exit /b 1

rem test runner + api tests + built-in module registry and implementations
cl %CFLAGS% %INCS% /Foobj\test\ test\main.c test\test.c test\cli_stubs.c test\api\*.c || exit /b 1
cl %CFLAGS% %INCS% /Foobj\module\ cli\modules.c || exit /b 1
cl %CFLAGS_IO% %INCS% /Foobj\module\ module\io.c module\json.c module\os.c module\scheduler.c module\timer.c module\repl.c module\worker.c || exit /b 1
link /nologo /OUT:bin\liodas_test.exe obj\test\*.obj obj\vm\*.obj obj\optional\*.obj obj\libuv\*.obj obj\module\*.obj ^
  msvcrt.lib imm32.lib winmm.lib version.lib wldap32.lib ws2_32.lib psapi.lib iphlpapi.lib userenv.lib advapi32.lib user32.lib
