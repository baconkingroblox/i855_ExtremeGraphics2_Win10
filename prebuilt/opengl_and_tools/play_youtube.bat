@echo off
setlocal EnableDelayedExpansion
cd /d C:\i855play
if "%~1"=="" (
    echo Tip: paste a YouTube URL or local video path ^(or run: play_youtube.bat --res 360 "URL"^).
    set /p "SRC=Enter video file path or YouTube URL: "
    if "!SRC!"=="" exit /b 0
    i855play.exe "!SRC!"
) else (
    i855play.exe %*
)
pause
