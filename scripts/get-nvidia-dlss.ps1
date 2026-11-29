param(
    [string]$StreamlineTag = 'v2.14.16',
    [string]$To = '',
    [switch]$LatestDlss
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$slRoot = if ($To) { $To } else { Join-Path $repoRoot 'streamline' }
$binDir = Join-Path $slRoot 'bin\x64'
$requiredDlls = @('sl.interposer.dll','sl.common.dll','sl.dlss_g.dll','sl.reflex.dll','sl.pcl.dll','nvngx_dlssg.dll')
$optionalDlls = @('sl.dlss.dll','nvngx_dlss.dll')
$allDlls = $requiredDlls + $optionalDlls

function Get-File([string]$Url, [string]$Dest) {
    New-Item -ItemType Directory -Force (Split-Path $Dest) | Out-Null
    $part = "$Dest.part"
    if (Get-Command curl.exe -ErrorAction SilentlyContinue) {
        & curl.exe --location --fail --silent --show-error --progress-bar --output $part $Url
        if ($LASTEXITCODE -ne 0) { Remove-Item $part -ErrorAction SilentlyContinue; throw "Failed to download $Url" }
    } else {
        Invoke-WebRequest -Uri $Url -OutFile $part -UseBasicParsing -ErrorAction Stop
    }
    Move-Item $part $Dest -Force
}

function Get-Range([string]$Url, [long]$First, [long]$Last) {
    $req = [Net.HttpWebRequest]::Create($Url)
    $req.UserAgent = 'kyty-get-nvidia-dlss'
    $req.AddRange($First, $Last)
    $resp = $req.GetResponse()
    try {
        if ([int]$resp.StatusCode -ne 206) { throw 'Server does not support HTTP range requests' }
        $ms = New-Object IO.MemoryStream
        $resp.GetResponseStream().CopyTo($ms)
        , $ms.ToArray()
    } finally { $resp.Close() }
}

function Get-FromZip([string]$Url, [string]$WantRegex, [string]$Into) {
    $head = [Net.HttpWebRequest]::Create($Url); $head.Method = 'HEAD'; $head.UserAgent = 'kyty-get-nvidia-dlss'
    $resp = $head.GetResponse(); $realUrl = $resp.ResponseUri.AbsoluteUri; $len = $resp.ContentLength; $resp.Close()
    $tailLen = [Math]::Min($len, 2MB)
    $tail = Get-Range $realUrl ($len - $tailLen) ($len - 1)
    $end = -1
    for ($i = $tail.Length - 22; $i -ge 0; $i--) {
        if ($tail[$i] -eq 0x50 -and $tail[$i+1] -eq 0x4b -and $tail[$i+2] -eq 5 -and $tail[$i+3] -eq 6) { $end = $i; break }
    }
    if ($end -lt 0) { throw 'No ZIP central directory found' }
    $dirSize = [BitConverter]::ToUInt32($tail, $end + 12)
    $dirAt   = [BitConverter]::ToUInt32($tail, $end + 16)
    if ($dirAt -eq [uint32]::MaxValue) { throw 'ZIP64 not supported in range mode' }
    $dir = if ($dirAt -ge $len - $tailLen) {
        $from = [int]($dirAt - ($len - $tailLen)); , $tail[$from..($from + $dirSize - 1)]
    } else { Get-Range $realUrl $dirAt ($dirAt + $dirSize - 1) }
    $got = 0; $at = 0
    while ($at + 46 -le $dir.Length -and [BitConverter]::ToUInt32($dir, $at) -eq 0x02014b50) {
        $method   = [BitConverter]::ToUInt16($dir, $at + 10)
        $packed   = [BitConverter]::ToUInt32($dir, $at + 20)
        $size     = [BitConverter]::ToUInt32($dir, $at + 24)
        $nameLen  = [BitConverter]::ToUInt16($dir, $at + 28)
        $extraLen = [BitConverter]::ToUInt16($dir, $at + 30)
        $noteLen  = [BitConverter]::ToUInt16($dir, $at + 32)
        $headerAt = [BitConverter]::ToUInt32($dir, $at + 42)
        $name = [Text.Encoding]::UTF8.GetString($dir, $at + 46, $nameLen)
        $at += 46 + $nameLen + $extraLen + $noteLen
        if ($name -notmatch $WantRegex) { continue }
        $piece = Get-Range $realUrl $headerAt ($headerAt + 30 + $nameLen + 2048 + $packed - 1)
        if ([BitConverter]::ToUInt32($piece, 0) -ne 0x04034b50) { throw "Missing local header for $name" }
        $dataAt = 30 + [BitConverter]::ToUInt16($piece, 26) + [BitConverter]::ToUInt16($piece, 28)
        $out = [IO.MemoryStream]::new()
        if ($method -eq 0) { $out.Write($piece, $dataAt, [int]$packed) }
        elseif ($method -eq 8) {
            $in = [IO.MemoryStream]::new($piece, $dataAt, [int]$packed)
            $z  = [IO.Compression.DeflateStream]::new($in, [IO.Compression.CompressionMode]::Decompress)
            $z.CopyTo($out); $z.Close()
        } else { throw "Unsupported compression method $method for $name" }
        $rel = ($name -replace '^.*?(?=(bin/x64/|license\.txt$))', '') -replace '/', '\'
        $dest = Join-Path $Into $rel
        New-Item -ItemType Directory -Force (Split-Path $dest) | Out-Null
        [IO.File]::WriteAllBytes($dest, $out.ToArray())
        Write-Host ("  extracted {0} ({1:N1} MB)" -f $rel, ($size / 1MB))
        $got++
    }
    return $got
}

Write-Host "NVIDIA Streamline $StreamlineTag (github.com/NVIDIA-RTX/Streamline) -> $binDir"
$missing = @($allDlls | Where-Object { -not (Test-Path (Join-Path $binDir $_)) })
if (-not $missing) {
    Write-Host "  All Streamline / DLSS DLLs are already present in $binDir."
} else {
    $url = "https://github.com/NVIDIA-RTX/Streamline/releases/download/$StreamlineTag/streamline-sdk-$StreamlineTag.zip"
    $names = ($allDlls | ForEach-Object { [regex]::Escape($_) }) -join '|'
    $want = "(^|/)bin/x64/($names|[^/]*license[^/]*\.txt)$|^([^/]+/)?license\.txt$"
    try { [void](Get-FromZip $url $want $slRoot) }
    catch { Write-Host "  Range extract failed ($($_.Exception.Message)); downloading full archive..." }
    if (@($requiredDlls | Where-Object { -not (Test-Path (Join-Path $binDir $_)) })) {
        $zip = Join-Path $slRoot "streamline-sdk-$StreamlineTag.zip"
        Get-File $url $zip
        $tmp = Join-Path $slRoot '_unpacked'
        Expand-Archive -Path $zip -DestinationPath $tmp -Force
        $found = Get-ChildItem $tmp -Recurse -Filter 'sl.interposer.dll' |
            Where-Object { $_.FullName -match '\\bin\\x64\\sl\.interposer\.dll$' -and $_.FullName -notmatch '\\development\\' } |
            Select-Object -First 1
        if (-not $found) { throw 'Streamline archive did not contain bin\x64\sl.interposer.dll' }
        $top = Split-Path (Split-Path (Split-Path $found.FullName))
        New-Item -ItemType Directory -Force $binDir | Out-Null
        Get-ChildItem (Join-Path $top 'bin\x64') -File |
            Where-Object { $allDlls -contains $_.Name -or $_.Name -match 'license.*\.txt$' } |
            Copy-Item -Destination $binDir -Force
        Copy-Item (Join-Path $top 'license.txt') $slRoot -Force -ErrorAction SilentlyContinue
        Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
        Remove-Item $zip -Force -ErrorAction SilentlyContinue
    }
}

if ($LatestDlss) {
    Write-Host "Updating nvngx_dlss.dll from github.com/NVIDIA/DLSS..."
    $dlssUrl = 'https://raw.githubusercontent.com/NVIDIA/DLSS/main/lib/Windows_x86_64/rel/nvngx_dlss.dll'
    Get-File $dlssUrl (Join-Path $binDir 'nvngx_dlss.dll')
    Write-Host "  updated bin\x64\nvngx_dlss.dll"
}

$stillMissing = @($requiredDlls | Where-Object { -not (Test-Path (Join-Path $binDir $_)) })
if ($stillMissing) {
    Write-Error "Missing required NVIDIA DLL(s) in ${binDir}: $($stillMissing -join ', ')"
    exit 1
}

Write-Host ""
Write-Host "Verified all required NVIDIA Streamline / DLSS Frame Generation DLLs in:"
Write-Host "  $binDir"
foreach ($d in $allDlls) {
    $f = Join-Path $binDir $d
    if (Test-Path $f) {
        $mb = (Get-Item $f).Length / 1MB
        Write-Host ("  [OK] {0,-22} {1,6:N2} MB" -f $d, $mb)
    } else {
        Write-Host ("  [--] {0,-22} (optional, not present)" -f $d)
    }
}
