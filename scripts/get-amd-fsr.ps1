param(
    [string]$TargetDir = ""
)
$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$RepoRoot = Split-Path -Parent $PSScriptRoot
$BaseUrl  = "https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/v2.4.0/Kits/FidelityFX/signedbin"
$Files = @(
    "amd_fidelityfx_loader_vk.dll",
    "amd_fidelityfx_framegeneration_vk.dll"
)

if ([string]::IsNullOrWhiteSpace($TargetDir)) {
    $Targets = @(
        (Join-Path $RepoRoot "fsr")
    )
    if (Test-Path (Join-Path $RepoRoot "_Build\windows")) {
        $Targets += (Join-Path $RepoRoot "_Build\windows\fsr")
    }
    if (Test-Path (Join-Path $RepoRoot "_Build\windows\install")) {
        $Targets += (Join-Path $RepoRoot "_Build\windows\install\fsr")
    }
} else {
    $Targets = @($TargetDir)
}

$PrimaryDir = $Targets[0]
New-Item -ItemType Directory -Force -Path $PrimaryDir | Out-Null

foreach ($f in $Files) {
    $dst = Join-Path $PrimaryDir $f
    $url = "$BaseUrl/$f"
    Write-Host "Downloading $f from AMD GPUOpen FidelityFX SDK v2.4.0..."
    Invoke-WebRequest -Uri $url -OutFile $dst -UseBasicParsing
    $sz = (Get-Item $dst).Length
    Write-Host "  Saved $dst ($sz bytes)"
}

for ($i = 1; $i -lt $Targets.Count; $i++) {
    $dir = $Targets[$i]
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    foreach ($f in $Files) {
        Copy-Item -Force (Join-Path $PrimaryDir $f) (Join-Path $dir $f)
    }
    Write-Host "Synced AMD FSR Vulkan DLLs to $dir"
}

Write-Host "Done! AMD FSR Frame Generation (Vulkan) is ready."
