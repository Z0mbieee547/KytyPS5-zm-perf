param([switch]$Trace)
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$repoRootFwd = $repoRoot -replace '\\', '/'
$env:KYTY_LIVE_FILE = Join-Path $repoRoot '_Build\live.txt'
$env:KYTY_DLSS_FG = '0'
$env:KYTY_SHADER_PRECOMPILE = '1'
$env:KYTY_SHADER_PRECOMPILE_THREADS = '24'
$env:KYTY_GPL = '1'
$env:KYTY_CPU_SCHEDULING = 'pcore'
if ($Trace) {
    $env:KYTY_TRACE_CHUNK_LEAD = '1'
    $env:KYTY_TRACE_SLOW_FRAMES = '1'
    $env:KYTY_TRACE_FRAMETIME = '1'
} else {
    Remove-Item Env:KYTY_TRACE_CHUNK_LEAD,Env:KYTY_TRACE_SLOW_FRAMES,Env:KYTY_TRACE_FRAMETIME -ErrorAction SilentlyContinue
}
$logOut = Join-Path $repoRoot '_Build\bench_live.out'
$logErr = Join-Path $repoRoot '_Build\bench_live.log'
Remove-Item $logOut,$logErr,$env:KYTY_LIVE_FILE -ErrorAction SilentlyContinue
$winDir = Join-Path $repoRoot '_Build\windows'
$exe = Join-Path $winDir 'kyty_emulator.exe'
$argStr = "--screen-width 2560 --screen-height 1440 --user-name Kyty --user-id 1000 --controller-volume 50 --controller-vibration 100 --present-mode Mailbox --gpu 0 --readback-linear-images true --no-splash --skip-notice-screen --tessellation --vblank-frequency 120 --console-language 1 --vulkan-validation false --shader-validation false --shader-optimization-type Performance --shader-log-direction Silent --shader-log-folder _Shaders --command-buffer-dump false --command-buffer-dump-folder _Buffers --printf-direction Silent --printf-output-file _kyty.txt --spirv-debug-printf false --redzone --game `"E:/Ghost of Yotei/PPSA26344-app/eboot.bin`" --game-patch `"$repoRootFwd/_Build/windows/_Patches/PPSA26344.json`""
Start-Process -FilePath $exe -ArgumentList $argStr -WorkingDirectory $winDir -RedirectStandardOutput $logOut -RedirectStandardError $logErr
