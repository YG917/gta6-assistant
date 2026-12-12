@echo off
setlocal
call "%~dp0scripts\vs-env.cmd"
if errorlevel 1 exit /b 1
cd /d "%~dp0"
if not exist "build\dll" mkdir "build\dll"
if not exist "build\release" mkdir "build\release"
if not exist "build\temp" mkdir "build\temp"
set "TEMP=%~dp0build\temp"
set "TMP=%TEMP%"
cl.exe /nologo /utf-8 /std:c++20 /O2 /Oi /Zi /EHsc /MD /DNDEBUG /LD ^
    /I"." /I"imgui" /Fo"build\\dll\\" /Fd"build\dll\GTA6Assistant.pdb" ^
    dll_main.cpp assistant_ui.cpp imgui\imgui.cpp imgui\imgui_draw.cpp ^
    imgui\imgui_tables.cpp imgui\imgui_widgets.cpp ^
    imgui\imgui_impl_win32.cpp imgui\imgui_impl_dx12.cpp ^
    /link /DEBUG /INCREMENTAL:NO /IMPLIB:"build\release\GTA6Assistant.lib" ^
    /PDB:"build\release\GTA6Assistant.pdb" /PDBALTPATH:GTA6Assistant.pdb /OUT:"build\release\GTA6Assistant.dll"
if errorlevel 1 exit /b 1
echo Build complete: build\release\GTA6Assistant.dll
echo To install, close the game and run install.ps1 -LarpRoot "your Larp folder".
exit /b 0
