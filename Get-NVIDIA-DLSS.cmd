@echo off
rem Downloads the official NVIDIA Streamline SDK + DLSS Frame Generation DLLs (~70 MB)
rem directly from NVIDIA's GitHub releases into the local gitignored streamline\bin\x64 folder.
rem These are proprietary NVIDIA files under NVIDIA's licenses and are never committed to git.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\get-nvidia-dlss.ps1" %*
echo.
pause
