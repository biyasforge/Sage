@echo off
setlocal
rem Downloads a Whisper speech-recognition model for Sage into
rem Documents\My Games\Skyrim Special Edition\Sage\models
for /f "usebackq delims=" %%D in (`powershell -NoProfile -Command "[Environment]::GetFolderPath('MyDocuments')"`) do set "DOCS=%%D"
set "MODELS=%DOCS%\My Games\Skyrim Special Edition\Sage\models"
if not exist "%MODELS%" mkdir "%MODELS%"

echo ============================================================
echo  Sage voice model download
echo  Folder: %MODELS%
echo ============================================================
echo  1 = base   (148 MB, fast, good)          [recommended]
echo  2 = small  (190 MB, slower, more accurate, better with accents)
echo.
set /p CHOICE=Type 1 or 2 and press Enter: 

if "%CHOICE%"=="2" (
    set "FILE=ggml-small-q5_1.bin"
) else (
    set "FILE=ggml-base.bin"
)
echo Downloading %FILE% ...
curl.exe -L --fail --retry 3 -o "%MODELS%\%FILE%" "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/%FILE%"
if errorlevel 1 (
    echo.
    echo DOWNLOAD FAILED. Check your internet connection and try again.
    pause
    exit /b 1
)
echo.
echo Done: %MODELS%\%FILE%
if "%FILE%"=="ggml-small-q5_1.bin" (
    echo In the game, open SKSE Menu Framework, Sage, Settings, and set "Model file" to %FILE%
    echo (or set sWhisperModel=models\%FILE% in Sage.ini^)
)
pause
