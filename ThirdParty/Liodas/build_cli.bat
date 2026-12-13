@echo off
set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
  for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find VC\Auxiliary\Build\vcvars64.bat`) do set "VCVARS=%%i"
)
call "%VCVARS%" >nul
if not exist obj\libuv mkdir obj\libuv
if not exist obj\vm mkdir obj\vm
if not exist obj\cli mkdir obj\cli
if not exist obj\module mkdir obj\module

set CFLAGS=/nologo /O2 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /DLIODAS_API_DLLEXPORT /c
set INCS=/I src\include /I src\vm /I src\optional /I cli /I module /I deps\libuv\include /I deps\libuv\src

rem libuv (I/O bound: /Os keeps the binary small without slowing the VM)
set CFLAGS_IO=%CFLAGS% /Os
cl %CFLAGS_IO% %INCS% /Foobj\libuv\ deps\libuv\src\*.c || exit /b 1
cl %CFLAGS_IO% %INCS% /Foobj\libuv\ deps\libuv\src\win\*.c || exit /b 1

rem liodas VM, compiled directly into the exe with dllexport so that native
rem plugins (engine.dll etc.) can link against its C API via liodas_host.lib
cl %CFLAGS% %INCS% /Foobj\vm\ src\vm\*.c src\optional\*.c || exit /b 1

rem CLI + built-in modules + plugin loader
cl %CFLAGS% %INCS% /Foobj\cli\ cli\main.c cli\vm.c cli\modules.c cli\path.c cli\plugin.c || exit /b 1
cl %CFLAGS_IO% %INCS% /Foobj\module\ module\io.c module\json.c module\os.c module\scheduler.c module\timer.c module\repl.c module\worker.c || exit /b 1

link /nologo /OUT:bin\liodas.exe obj\libuv\*.obj obj\vm\*.obj obj\cli\*.obj obj\module\*.obj ^
  msvcrt.lib imm32.lib winmm.lib version.lib wldap32.lib ws2_32.lib psapi.lib iphlpapi.lib userenv.lib advapi32.lib user32.lib ^
  /OPT:NOREF /IMPLIB:lib\liodas_host.lib
