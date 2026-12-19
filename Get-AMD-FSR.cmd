@echo off
rem Downloads the official signed AMD FidelityFX SDK v2.4.0 Vulkan Frame Generation DLLs (~35 MB)
rem directly from AMD GPUOpen GitHub releases into the local gitignored fsr\ folder.
rem Automatically enables FSR 4.0.2 ML FG on RX 9000 GPUs and FSR 3.1.6 FG on all other Vulkan 1.2 GPUs.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\get-amd-fsr.ps1" %*
echo.
pause
