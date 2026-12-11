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
echo  Better models understand you better, but Sage answers later.
echo  They run on your processor. You can also download them in game:
echo  SKSE Menu Framework, Sage, Settings, Voice input.
echo.
echo  1 = Base            148 MB  fast, good for clear English or French  [recommended]
echo  2 = Small           190 MB  more accurate, better with accents, about 2x slower
echo  3 = Tiny             78 MB  fastest, often mishears names (slow PCs only)
echo  4 = Medium          539 MB  much more accurate, several seconds per question
echo  5 = Large v3 Turbo  574 MB  most accurate in every language, slow (8+ core CPUs)
echo.
set /p CHOICE=Type 1, 2, 3, 4 or 5 and press Enter: 

set "FILE=ggml-base.bin"
if "%CHOICE%"=="2" set "FILE=ggml-small-q5_1.bin"
if "%CHOICE%"=="3" set "FILE=ggml-tiny.bin"
if "%CHOICE%"=="4" set "FILE=ggml-medium-q5_0.bin"
if "%CHOICE%"=="5" set "FILE=ggml-large-v3-turbo-q5_0.bin"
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
if not "%FILE%"=="ggml-base.bin" (
    echo In the game, open SKSE Menu Framework, Sage, Settings, Voice input, and select this model
    echo (or set sWhisperModel=models\%FILE% in Sage.ini^)
)
pause
