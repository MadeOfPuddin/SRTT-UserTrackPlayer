@echo off
rem build.bat           -> build\UserTrackPlayer.asi (32-bit)
rem build.bat selftest  -> also build\uttest.exe (offline checks of the music library and decoders)
rem Needs Visual Studio 2022 or its Build Tools with the C++ x86 tools.
setlocal
cd /d "%~dp0"
call :vcvars || exit /b 1
if not exist build mkdir build
if not exist build\tests mkdir build\tests
set SH=third_party\safetyhook_zydis
cl.exe /nologo /c /O2 /W0 /D_CRT_SECURE_NO_WARNINGS /DSTB_VORBIS_NO_PUSHDATA_API /Fobuild\stb_vorbis.obj third_party\stb_vorbis.c || exit /b 1
cl.exe /nologo /c /O2 /W0 /I %SH% /Fobuild\Zydis.obj %SH%\Zydis.c || exit /b 1
cl.exe /nologo /c /O2 /W3 /Fobuild\d3dvt.obj src\d3dvt.c || exit /b 1
cl.exe /nologo /LD /O2 /EHsc /MT /W3 /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /DNOMINMAX /std:c++latest /I %SH% ^
  /Fobuild\ /Fe:build\UserTrackPlayer.dll ^
  src\user_track_player.cpp src\library.cpp src\decode.cpp src\icons.cpp src\d3dhook.cpp %SH%\safetyhook.cpp ^
  build\stb_vorbis.obj build\Zydis.obj build\d3dvt.obj /link /MACHINE:X86 ^
  mfplat.lib mfreadwrite.lib mfuuid.lib ole32.lib shell32.lib propsys.lib normaliz.lib user32.lib gdi32.lib windowscodecs.lib shlwapi.lib || exit /b 1
copy /y build\UserTrackPlayer.dll build\UserTrackPlayer.asi >nul
echo built build\UserTrackPlayer.asi
if /i not "%~1"=="selftest" exit /b 0
cl.exe /nologo /O2 /EHsc /MT /W3 /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /DNOMINMAX /std:c++latest /I src /Fobuild\tests\ /Fe:build\uttest.exe ^
  tests\uttest.cpp src\library.cpp src\decode.cpp src\icons.cpp build\stb_vorbis.obj /link /MACHINE:X86 ^
  mfplat.lib mfreadwrite.lib mfuuid.lib ole32.lib shell32.lib propsys.lib normaliz.lib user32.lib gdi32.lib windowscodecs.lib shlwapi.lib mf.lib || exit /b 1
echo built build\uttest.exe
exit /b 0

:vcvars
where cl.exe >nul 2>nul && exit /b 0
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSDIR="
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR for %%p in ("%ProgramFiles%" "%ProgramFiles(x86)%") do for %%e in (Enterprise Professional Community BuildTools) do (
  if not defined VSDIR if exist "%%~p\Microsoft Visual Studio\2022\%%e\VC\Auxiliary\Build\vcvarsall.bat" set "VSDIR=%%~p\Microsoft Visual Studio\2022\%%e"
)
if not defined VSDIR (
  echo Visual Studio C++ build tools not found.
  exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul
exit /b 0
