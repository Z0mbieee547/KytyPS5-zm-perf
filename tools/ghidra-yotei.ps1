<#
.SYNOPSIS
  REA-style headless Ghidra 12.2 query CLI for Ghost of Yotei (PPSA26344) eboot.elf.
  Ghidra image base = 0x00100000 -> addresses match Kyty _Patches/PPSA26344.json offsets 1-to-1.
#>
param(
    [Parameter(Mandatory=$true, Position=0)]
    [string]$Command,
    [Parameter(ValueFromRemainingArguments=$true)]
    [string[]]$QueryArgs
)

$ErrorActionPreference = 'Stop'
$env:JAVA_HOME = 'E:\Tools\JDK25'
$headless = 'E:\Tools\ghidra_12.2_PUBLIC\support\analyzeHeadless.bat'
$projDir  = 'E:\Tools\GhidraProjects\PPSA26344'
$scripts  = Join-Path $projDir 'scripts'

$allArgs = @(
    $projDir, 'PPSA26344',
    '-process', 'eboot.elf',
    '-noanalysis',
    '-readOnly',
    '-scriptPath', $scripts,
    '-postScript', 'QueryYotei.java', $Command
) + $QueryArgs

$output = & $headless @allArgs 2>&1
$yoteiLines = $output | Where-Object { $_ -match '\[YOTEI\]' }
if ($yoteiLines) {
    foreach ($line in $yoteiLines) {
        $s = $line -replace '^.*\[YOTEI\]\s?', ''
        $s -replace '\s+\(GhidraScript\)\s*$', ''
    }
} else {
    Write-Host 'ERROR: Ghidra query produced no [YOTEI] output. Raw tail:' -ForegroundColor Red
    $output | Select-Object -Last 30
    exit 1
}