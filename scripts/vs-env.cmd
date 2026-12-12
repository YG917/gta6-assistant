@echo off
rem This helper intentionally sets the caller's process environment.
if defined VSCMD_ARG_TGT_ARCH if /I "%VSCMD_ARG_TGT_ARCH%"=="x64" (
    where cl.exe >nul 2>nul
    if not errorlevel 1 exit /b 0
)
if defined VSINSTALLDIR if exist "%VSINSTALLDIR%VC\Auxiliary\Build\vcvars64.bat" (
    call "%VSINSTALLDIR%VC\Auxiliary\Build\vcvars64.bat" >nul
    if errorlevel 1 exit /b 1
    exit /b 0
)
if not exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" (
    echo Visual Studio 2022 C++ build tools were not found. Use an x64 Native Tools prompt.
    exit /b 1
)
for /f "usebackq delims=" %%I in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "ASSISTANT_VS=%%I"
if not defined ASSISTANT_VS (
    echo Install the Desktop development with C++ workload and a Windows SDK.
    exit /b 1
)
call "%ASSISTANT_VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
exit /b %errorlevel%
