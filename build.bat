@echo off
setlocal
cd /d "%~dp0"
set "ROOT=%~dp0"
set "LOG=%~dp0build-log.txt"

echo ============================================================
echo  Sage build
echo  First build downloads and compiles libraries: 30-50 minutes.
echo  Everything is written to build-log.txt in this folder.
echo  Leave this window open until it says BUILD OK or BUILD FAILED.
echo ============================================================

echo Sage build started %date% %time% > "%LOG%"
call :main >> "%LOG%" 2>&1
if errorlevel 1 (
    echo.
    echo BUILD FAILED. Details are in build-log.txt
    echo BUILD FAILED %date% %time% >> "%LOG%"
    pause
    exit /b 1
)
echo BUILD OK %date% %time% >> "%LOG%"
echo.
echo BUILD OK. The new DLL is in the "out" folder.
pause
exit /b 0

:main
set "VSDEV=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat"
if not exist "%VSDEV%" (
    echo ERROR: Visual Studio 2022 Build Tools not found at "%VSDEV%"
    exit /b 1
)
echo [1/7] Setting up the Visual Studio C++ environment
call "%VSDEV%" -arch=x64 -host_arch=x64 || exit /b 1
where git || (echo ERROR: git not found & exit /b 1)
where cl
where cmake
where ninja

echo [2/7] Getting CommonLibSSE-NG (alandtse/CommonLibVR, ng branch)
if not exist "extern" mkdir extern
if not exist "extern\CommonLibVR\CMakeLists.txt" if exist "..\tcb\extern\CommonLibVR\CMakeLists.txt" (
    echo Reusing the shared CommonLib copy from ..\tcb
    mklink /J extern\CommonLibVR "..\tcb\extern\CommonLibVR"
)
if not exist "extern\CommonLibVR\CMakeLists.txt" (
    call :retry git clone --filter=blob:none -b ng https://github.com/alandtse/CommonLibVR.git extern\CommonLibVR || exit /b 1
    git -C extern\CommonLibVR checkout 44bd2e0d0db718e396f59831542d69c91355ec53 || exit /b 1
    git -C extern\CommonLibVR submodule update --init --depth 1 || exit /b 1
) else (
    echo already present
)

echo [3/7] Getting whisper.cpp v1.9.3 (speech recognition)
if not exist "extern\whisper.cpp\CMakeLists.txt" (
    call :retry git clone --depth 1 -b v1.9.3 https://github.com/ggml-org/whisper.cpp.git extern\whisper.cpp || exit /b 1
) else (
    echo already present
)

echo [4/7] Getting vcpkg (full download, so it does not need GitHub again for every library)
if not exist "vcpkg\.git" if exist "..\tcb\vcpkg\vcpkg.exe" if exist "..\tcb\vcpkg\.tcb-full-clone" (
    echo Reusing the shared vcpkg from ..\tcb
    mklink /J vcpkg "..\tcb\vcpkg"
)
if exist "vcpkg\.git" if not exist "vcpkg\.tcb-full-clone" (
    echo Removing the earlier partial vcpkg download
    rmdir /s /q vcpkg
)
if not exist "vcpkg\.git" (
    call :retry git clone https://github.com/microsoft/vcpkg.git vcpkg || exit /b 1
    echo full> "vcpkg\.tcb-full-clone"
)
if not exist "vcpkg\vcpkg.exe" (
    call vcpkg\bootstrap-vcpkg.bat -disableMetrics || exit /b 1
) else (
    echo vcpkg ready
)

echo [5/7] Configuring (vcpkg installs libraries here; this is the slow part)
call :retry call :configure || exit /b 1

echo [6/7] Compiling
cmake --build build || exit /b 1

echo [7/7] Copying the result to "out"
if not exist out mkdir out
copy /y build\Sage.dll out\ || exit /b 1
if exist build\Sage.pdb copy /y build\Sage.pdb out\
exit /b 0

:retry
rem Runs the given command up to 3 times, 20 seconds apart (for network hiccups).
set /a TRY=1
:retry_loop
%*
if not errorlevel 1 exit /b 0
if %TRY% GEQ 3 (
    echo Command failed 3 times: %*
    exit /b 1
)
echo Attempt %TRY% failed, retrying in 20 seconds...
set /a TRY+=1
ping -n 21 127.0.0.1 >nul
goto retry_loop

:configure
rem A failed configure leaves a broken cache behind: start the build folder clean unless a
rem previous configure fully succeeded (build.ninja exists).
if not exist "build\build.ninja" if exist "build" rmdir /s /q build
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=%ROOT%vcpkg\scripts\buildsystems\vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows-static-md -DVCPKG_HOST_TRIPLET=x64-windows-static-md
exit /b %errorlevel%
