@echo off
rem Builds, tests and packs XvSignal with Visual Studio.
rem   scripts\build_windows.bat vs2022
rem   scripts\build_windows.bat vs2026
rem   scripts\build_windows.bat vs2022 solution     the same with XvSignal_vs2022.sln instead of CMake;
rem                                                 the result is in out\vs2022\Release
rem Set XVSIG_CMAKE for further options, for example -DXVSIG_GPL=ON. scripts\get_libraries.ps1 has to
rem run first if the plugins are wanted. Those of scripts/build_mingw_plugins.sh are added if they are in
rem dist\windows-mingw-plugins.
rem The result is in dist\windows-x64-vs2022 or dist\windows-x64-vs2026. Nothing has to be installed
rem besides Visual Studio with the workload "Desktop development with C++": its own CMake is used.
setlocal
set PRESET=%~1
if "%PRESET%"=="vs2022" set RANGE=[17.0,18.0)
if "%PRESET%"=="vs2026" set RANGE=[18.0,19.0)
if "%RANGE%"=="" (
  echo Usage: %~nx0 vs2022^|vs2026 [solution]
  exit /b 1
)
if "%XVSIG_JOBS%"=="" set XVSIG_JOBS=%NUMBER_OF_PROCESSORS%

set PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%
for /f "usebackq delims=" %%i in (`vswhere.exe -version "%RANGE%" -products * -property installationPath`) do set VS=%%i
if "%VS%"=="" (
  echo Visual Studio for %PRESET% was not found
  exit /b 1
)
set PATH=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%

cd /d "%~dp0.."
if "%~2"=="solution" goto solution
cmake --preset %PRESET% %XVSIG_CMAKE% || exit /b 1
cmake --build --preset %PRESET% -- /m:4 /p:CL_MPCount=%XVSIG_JOBS% /v:minimal /nologo || exit /b 1
if exist dist\windows-mingw-plugins xcopy /e /i /y /q dist\windows-mingw-plugins build-%PRESET%\bin\Release\xvsignal || exit /b 1
ctest --preset %PRESET% -j 8 --timeout 300 || exit /b 1
cmake --install build-%PRESET% --config Release --prefix dist\windows-x64-%PRESET% || exit /b 1
if exist dist\windows-mingw-plugins xcopy /e /i /y /q dist\windows-mingw-plugins dist\windows-x64-%PRESET%\bin\xvsignal || exit /b 1
echo Finished: dist\windows-x64-%PRESET%
exit /b 0

:solution
if "%XVSIG_CONFIG%"=="" set XVSIG_CONFIG=Release
"%VS%\MSBuild\Current\Bin\MSBuild.exe" XvSignal_%PRESET%.sln /m:4 /p:Configuration=%XVSIG_CONFIG% /p:Platform=x64 /p:CL_MPCount=%XVSIG_JOBS% /v:minimal /nologo || exit /b 1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\run_tests.ps1 -Folder out\%PRESET%\%XVSIG_CONFIG% || exit /b 1
echo Finished: out\%PRESET%\%XVSIG_CONFIG%
