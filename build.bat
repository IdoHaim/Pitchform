@echo off
setlocal EnableDelayedExpansion
cd /d "%~dp0"
title Pitchform - build

echo.
echo  ==========================================
echo    Pitchform - building the VST3 plugin
echo  ==========================================
echo.

rem --- find CMake and Git (on PATH, or the copies that come with Visual Studio) ---
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
)
if not defined VSPATH (
    echo [X] Visual Studio with "Desktop development with C++" was not found.
    echo     Install Visual Studio Community and tick "Desktop development with C++".
    goto fail
)
echo [OK] Visual Studio: !VSPATH!

where cmake >nul 2>nul
if errorlevel 1 set "PATH=!VSPATH!\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;!PATH!"
where git >nul 2>nul
if errorlevel 1 set "PATH=!VSPATH!\Common7\IDE\CommonExtensions\Microsoft\TeamFoundation\Team Explorer\Git\cmd;!PATH!"

where cmake >nul 2>nul || (echo [X] CMake not found. In the Visual Studio Installer, add "C++ CMake tools for Windows". & goto fail)
where git   >nul 2>nul || (echo [X] Git not found. Install it from https://git-scm.com/download/win and run this again. & goto fail)
echo [OK] CMake and Git found
echo.

rem --- configure (first run downloads JUCE, takes a few minutes) ---
echo Preparing the project...
cmake -B build -A x64
if errorlevel 1 goto fail

rem --- build ---
echo.
echo Building (this can take a few minutes the first time)...
cmake --build build --config Release --target Pitchform_VST3
if errorlevel 1 goto fail

set "OUT=%~dp0build\Pitchform_artefacts\Release\VST3\Pitchform.vst3"
if not exist "%OUT%" goto fail

rem --- installer (if Inno Setup is installed) ---
set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if not exist "!ISCC!" set "ISCC=%ProgramFiles%\Inno Setup 6\ISCC.exe"
if exist "!ISCC!" (
    echo.
    echo Creating the installer...
    "!ISCC!" /Q installer\Pitchform.iss
    if not errorlevel 1 (
        echo [OK] Installer created: %~dp0build\installer
        echo      Send that Setup file to anyone - they just double-click it.
        start "" "%~dp0build\installer"
    )
) else (
    echo.
    echo [i] To also get a Setup.exe you can send to others, install Inno Setup
    echo     from https://jrsoftware.org/isdl.php and run build.bat again.
)

rem --- install ---
set "DEST=%CommonProgramFiles%\VST3\Pitchform.vst3"
echo.
echo Installing to "%DEST%"...
xcopy /E /I /Y /Q "%OUT%" "%DEST%" >nul 2>nul
if errorlevel 1 (
    echo.
    echo [!] Built, but couldn't copy it to the VST3 folder ^(needs administrator^).
    echo     Right-click build.bat and choose "Run as administrator",
    echo     or copy this folder yourself:
    echo       %OUT%
    echo     into:
    echo       %CommonProgramFiles%\VST3\
    goto done
)

echo.
echo  ==========================================
echo    Done! Pitchform is installed.
echo    In Ableton: Options ^> Preferences ^> Plug-Ins,
echo    turn on "Use VST3 Plug-In System Folders" and click Rescan.
echo  ==========================================
goto done

:fail
echo.
echo [X] The build stopped. Send the text above to Claude to fix it.

:done
echo.
pause
