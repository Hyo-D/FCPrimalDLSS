@echo off
rem Starts primal_dlaa\get_nvidia_files.ps1, which downloads NVIDIA's files. Both are plain text: read them first if you like.
rem "ExecutionPolicy Bypass" lets Windows run this one script, this one time. It changes no setting.
if not exist "%~dp0primal_dlaa\get_nvidia_files.ps1" (
    echo Extract the whole ZIP into the game's folder "bin" first, then start this file from there.
    echo Extrae primero todo el ZIP en la carpeta "bin" del juego y ejecuta este archivo desde ahi.
    pause
    exit /b 1
)
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%~dp0primal_dlaa\get_nvidia_files.ps1"
pause
