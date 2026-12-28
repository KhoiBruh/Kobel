# Builds the shared C runtime object (build/kobel_rt.obj) once when missing
# or older than runtime/kobel_rt.{c,h}, so LLVM-C linking uses lld-link directly.
#
#   powershell -ExecutionPolicy Bypass -File scripts/build_rt.ps1
#   powershell -ExecutionPolicy Bypass -File scripts/build_rt.ps1 -Force

param(
    [switch]$Force,
    [string]$Cc = "clang-cl"
)

$ErrorActionPreference = "Stop"

$rtC = "runtime/kobel_rt.c"
$rtH = "runtime/kobel_rt.h"
$outDir = "build"
$outObj = "build/kobel_rt.obj"

if (-not (Test-Path $outDir)) {
    New-Item -ItemType Directory -Path $outDir | Out-Null
}

$needBuild = $Force -or -not (Test-Path $outObj)
if (-not $needBuild) {
    $objTime = (Get-Item $outObj).LastWriteTimeUtc
    $srcTime = (Get-Item $rtC).LastWriteTimeUtc
    $hdrTime = (Get-Item $rtH).LastWriteTimeUtc
    if ($srcTime -gt $objTime -or $hdrTime -gt $objTime) {
        $needBuild = $true
    }
}

if (-not $needBuild) {
    Write-Host "[OK] $outObj is up to date" -ForegroundColor DarkGray
    exit 0
}

Write-Host "=== build_rt ($rtC -> $outObj)" -ForegroundColor Cyan
$env:TMP = (Resolve-Path $outDir).Path
$env:TEMP = $env:TMP
& $Cc /c /nologo /O2 /MT /Iruntime "/Fo$outObj" $rtC
if ($LASTEXITCODE -ne 0) {
    Write-Host "[ERROR] Failed to compile $rtC (exit $LASTEXITCODE)" -ForegroundColor Red
    exit $LASTEXITCODE
}
Write-Host "[OK] Built $outObj" -ForegroundColor Green
