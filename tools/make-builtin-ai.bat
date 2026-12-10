@echo off
setlocal enabledelayedexpansion
rem Builds "Sage - Built-in AI 1.0.0.zip" for Nexus from two downloads placed in tools\builtin-ai-input:
rem   1. the llama.cpp Windows release zip (the one whose name contains "win" and "vulkan" and "x64")
rem   2. the model file Qwen3.5-4B-Q4_K_M.gguf
set "HERE=%~dp0"
set "IN=%HERE%builtin-ai-input"
set "STAGE=%TEMP%\sage-builtin-ai"
set "OUT=%HERE%..\dist\Sage - Built-in AI 1.0.0.zip"
set "DEST=%STAGE%\SKSE\Plugins\Sage\BuiltinAI"

if not exist "%IN%" mkdir "%IN%"
set "LLAMAZIP="
for %%F in ("%IN%\*win*vulkan*x64*.zip") do set "LLAMAZIP=%%~fF"
set "MODEL="
for %%F in ("%IN%\*.gguf") do set "MODEL=%%~fF"
if not defined LLAMAZIP (
  echo Put the llama.cpp Windows Vulkan x64 zip in: %IN%
  pause & exit /b 1
)
if not defined MODEL (
  echo Put Qwen3.5-4B-Q4_K_M.gguf in: %IN%
  pause & exit /b 1
)

echo Preparing files...
if exist "%STAGE%" rmdir /s /q "%STAGE%"
mkdir "%DEST%"
powershell -NoProfile -Command "Expand-Archive -LiteralPath '%LLAMAZIP%' -DestinationPath '%STAGE%\llama' -Force" || (echo Could not unpack the llama.cpp zip & pause & exit /b 1)
set "SERVER="
for /r "%STAGE%\llama" %%F in (llama-server.exe) do if exist "%%F" set "SERVER=%%~dpF"
if not defined SERVER (
  echo llama-server.exe was not found in the llama.cpp zip. Is it the right download?
  pause & exit /b 1
)
copy /y "%SERVER%llama-server.exe" "%DEST%\" >nul
copy /y "%SERVER%*.dll" "%DEST%\" >nul
for %%L in ("%SERVER%LICENSE*") do copy /y "%%~fL" "%DEST%\" >nul
copy /y "%MODEL%" "%DEST%\" >nul
copy /y "%HERE%builtin-ai\*.txt" "%DEST%\" >nul

if not exist "%HERE%..\dist" mkdir "%HERE%..\dist"
if exist "%OUT%" del "%OUT%"
echo Packing (about 3 GB, this takes a moment)...
pushd "%STAGE%"
tar -a -c -f "%OUT%" SKSE || (popd & echo Packing failed & pause & exit /b 1)
popd
rmdir /s /q "%STAGE%"
echo.
echo Done: %OUT%
pause
