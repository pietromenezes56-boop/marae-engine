@echo off
set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
  for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find VC\Auxiliary\Build\vcvars64.bat`) do set "VCVARS=%%i"
)
call "%VCVARS%" >nul
if not exist obj\plugin mkdir obj\plugin

rem Builds native Liodas plugins (.dll) that link against the Liodas C API.
rem liodas_host.lib is the import library generated when liodas.exe is linked;
rem the plugin's liodas* calls resolve to the host executable at runtime.

set CFLAGS=/nologo /O2 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /MD /c
set INCS=/I src\include /I src\vm /I src\optional /I cli /I module

cl %CFLAGS% %INCS% /Foobj\plugin\ plugin\engine.c || exit /b 1
link /nologo /DLL /OUT:liodas_modules\engine\engine.dll obj\plugin\engine.obj lib\liodas_host.lib
