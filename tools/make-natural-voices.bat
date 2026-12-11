@echo off
setlocal enabledelayedexpansion
rem Builds "Sage - Natural Voices 1.0.0.zip" for Nexus (optional file).
rem Downloads the sherpa-onnx runtime (Apache-2.0) and the Kokoro 1.0 voice model (Apache-2.0, 54 voices,
rem English + French, Spanish, Italian, Portuguese, Hindi, Japanese, Chinese).
rem To add more models (for example a Piper voice), put their unpacked folders in tools\natural-voices-extra.
set "VERSION=v1.13.8"
set "RUNTIME=sherpa-onnx-%VERSION%-win-x64-shared-MT-Release"
set "MODEL=kokoro-int8-multi-lang-v1_0"
set "HERE=%~dp0"
set "EXTRA=%HERE%natural-voices-extra"
set "STAGE=%TEMP%\sage-natural-voices"
set "OUT=%HERE%..\dist\Sage - Natural Voices 1.0.0.zip"
set "DEST=%STAGE%\SKSE\Plugins\Sage\Voices"

if exist "%STAGE%" rmdir /s /q "%STAGE%"
mkdir "%DEST%\runtime"
mkdir "%STAGE%\dl"

echo Downloading the sherpa-onnx runtime (%VERSION%, about 25 MB)...
curl.exe -L --fail --retry 3 -o "%STAGE%\dl\runtime.tar.bz2" "https://github.com/k2-fsa/sherpa-onnx/releases/download/%VERSION%/%RUNTIME%.tar.bz2" || (echo Download failed & pause & exit /b 1)
tar -xjf "%STAGE%\dl\runtime.tar.bz2" -C "%STAGE%\dl" || (echo Could not unpack the runtime & pause & exit /b 1)
copy /y "%STAGE%\dl\%RUNTIME%\lib\sherpa-onnx-c-api.dll" "%DEST%\runtime\" >nul || (echo sherpa-onnx-c-api.dll missing & pause & exit /b 1)
copy /y "%STAGE%\dl\%RUNTIME%\lib\onnxruntime.dll" "%DEST%\runtime\" >nul || (echo onnxruntime.dll missing & pause & exit /b 1)
copy /y "%STAGE%\dl\%RUNTIME%\lib\onnxruntime_providers_shared.dll" "%DEST%\runtime\" >nul
curl.exe -L --fail --retry 3 -o "%DEST%\runtime\LICENSE-sherpa-onnx.txt" "https://raw.githubusercontent.com/k2-fsa/sherpa-onnx/%VERSION%/LICENSE"

echo Downloading the Kokoro voice model (about 130 MB)...
curl.exe -L --fail --retry 3 -o "%STAGE%\dl\model.tar.bz2" "https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/%MODEL%.tar.bz2" || (echo Download failed & pause & exit /b 1)
tar -xjf "%STAGE%\dl\model.tar.bz2" -C "%DEST%" || (echo Could not unpack the model & pause & exit /b 1)

if exist "%EXTRA%" (
  for /d %%D in ("%EXTRA%\*") do (
    echo Adding %%~nxD
    xcopy /e /i /q /y "%%~fD" "%DEST%\%%~nxD" >nul
  )
)

rmdir /s /q "%STAGE%\dl"
if not exist "%HERE%..\dist" mkdir "%HERE%..\dist"
if exist "%OUT%" del "%OUT%"
echo Packing...
pushd "%STAGE%"
tar -a -c -f "%OUT%" SKSE || (popd & echo Packing failed & pause & exit /b 1)
popd
rmdir /s /q "%STAGE%"
echo.
echo Done: %OUT%
echo Upload it on Nexus as an optional file named "Sage - Natural Voices".
pause
