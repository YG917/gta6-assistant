@echo off
setlocal
call "%~dp0scripts\vs-env.cmd"
if errorlevel 1 exit /b 1
cd /d "%~dp0"
if not exist "build\tests" mkdir "build\tests"
if not exist "build\temp" mkdir "build\temp"
set "TEMP=%~dp0build\temp"
set "TMP=%TEMP%"
for %%T in (regression cover_regression prediction_regression) do (
    cl.exe /nologo /utf-8 /std:c++20 /EHsc /O2 /I. "tests\%%T.cpp" /Fo"build\tests\%%T.obj" /Fe"build\tests\%%T.exe"
    if errorlevel 1 exit /b 1
    "build\tests\%%T.exe"
    if errorlevel 1 exit /b 1
)
exit /b 0
