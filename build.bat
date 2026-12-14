@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"

set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
  echo [ERR] vcvars64.bat not found: "%VCVARS%"
  exit /b 1
)
call "%VCVARS%" >nul
if errorlevel 1 (
  echo [ERR] failed to initialize MSVC environment
  exit /b 1
)

if not exist build mkdir build

rc /nologo /fo build\app.res src\app.rc
if errorlevel 1 (
  echo [ERR] resource compile failed
  exit /b 1
)

set "SRC=src\main.cpp src\gfx.cpp src\video.cpp src\wallpaper.cpp src\player.cpp src\ui.cpp src\settings.cpp src\i18n.cpp"
set "LIBS=d3d11.lib dxgi.lib d3dcompiler.lib mfplat.lib mf.lib mfreadwrite.lib mfuuid.lib d2d1.lib dwrite.lib dwmapi.lib shell32.lib ole32.lib oleaut32.lib advapi32.lib user32.lib gdi32.lib dbghelp.lib"

if /i "%1"=="debug" (
  set "CFG=/Od /Zi /MTd /DDEBUG /D_DEBUG"
  set "OUT=build\LiveWallpaper_d.exe"
  set "LNK=/DEBUG"
) else (
  set "CFG=/O2 /Oi /MT /DNDEBUG"
  set "OUT=build\LiveWallpaper.exe"
  set "LNK="
)

cl /nologo /MP /std:c++17 /W3 /EHsc /utf-8 !CFG! ^
   /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS ^
   /DWINVER=0x0A00 /D_WIN32_WINNT=0x0A00 ^
   /Isrc !SRC! build\app.res ^
   /Fe:"!OUT!" /Fo:build\ ^
   /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /MAP:"build\LiveWallpaper.map" !LNK! !LIBS!

if errorlevel 1 (
  echo [ERR] build failed
  exit /b 1
)
echo [OK] !OUT!
endlocal
