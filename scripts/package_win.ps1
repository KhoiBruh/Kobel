# Packages a self-contained Windows x64 preview bundle of Kobel:
#   dist/kobel-preview-win-x64/
#     kobel.exe         (built with -O2 via LLVM-C backend)
#     LLVM-C.dll        (LLVM-C runtime library)
#     lld-link.exe      (COFF linker)
#     lib/std/          (Kobel standard library)
#     README.txt        (quick-start notes)
#   dist/kobel-preview-win-x64.zip
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File scripts/package_win.ps1
#   powershell -ExecutionPolicy Bypass -File scripts/package_win.ps1 -LlvmBin D:\LLVM\bin -Version 1.0.0-alpha.1

param(
    [string]$Compiler = "build/kobel.exe",
    [string]$LlvmBin = "D:\LLVM\bin",
    [string]$Version = "1.0.0-alpha.1",
    [string]$OutRoot = "dist/kobel-preview-win-x64"
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path $Compiler)) {
    Write-Host "[ERROR] Compiler not found: $Compiler" -ForegroundColor Red
    exit 1
}
$llvmDll = Join-Path $LlvmBin "LLVM-C.dll"
$lldExe = Join-Path $LlvmBin "lld-link.exe"
if (-not (Test-Path $llvmDll)) {
    Write-Host "[ERROR] Missing $llvmDll" -ForegroundColor Red
    exit 1
}
if (-not (Test-Path $lldExe)) {
    Write-Host "[ERROR] Missing $lldExe" -ForegroundColor Red
    exit 1
}

if (Test-Path $OutRoot) {
    Remove-Item -Recurse -Force $OutRoot
}
New-Item -ItemType Directory -Path $OutRoot | Out-Null

Write-Host "=== [1/4] Building optimized kobel.exe (-O2)..." -ForegroundColor Cyan
$outExe = Join-Path $OutRoot "kobel.exe"
& $Compiler "src/main.kb" -O2 -o $outExe
if ($LASTEXITCODE -ne 0) {
    Write-Host "[ERROR] Failed to build preview kobel.exe (exit $LASTEXITCODE)" -ForegroundColor Red
    exit $LASTEXITCODE
}

Write-Host "=== [2/4] Copying LLVM-C.dll, lld-link.exe, and lib/std..." -ForegroundColor Cyan
Copy-Item $llvmDll $OutRoot
Copy-Item $lldExe $OutRoot
$outLib = Join-Path $OutRoot "lib"
New-Item -ItemType Directory -Path $outLib | Out-Null
Copy-Item -Recurse "lib/std" (Join-Path $outLib "std")

Write-Host "=== [3/4] Writing README.txt..." -ForegroundColor Cyan
$readme = @"
Kobel Compiler v$Version (Windows x64 Preview)
================================================

Bundled contents:
  - kobel.exe       Self-hosted Kobel compiler (LLVM-C API backend, -O2)
  - LLVM-C.dll      LLVM-C runtime library
  - lld-link.exe    COFF linker (no clang-cl required for LLVM backend)
  - lib/std/        Kobel standard library

Quick start:
  1. Add this folder to your PATH (or invoke .\kobel.exe directly).
  2. Open a Developer Command Prompt / shell with MSVC CRT & Windows SDK
     LIB paths configured (libcmt, libvcruntime, libucrt, kernel32).
  3. Commands:
       kobel version
       kobel build
       kobel test [filter]
       kobel pack [dir] [-o out.kblib]
       kobel <source.kb> [-o exe] [-O0|-O1|-O2|-O3] [-emit-ll out.ll] [-I dir]
"@
Set-Content -Path (Join-Path $OutRoot "README.txt") -Value $readme -Encoding UTF8

Write-Host "=== [4/4] Creating zip archive..." -ForegroundColor Cyan
$zipPath = "$OutRoot.zip"
if (Test-Path $zipPath) {
    Remove-Item -Force $zipPath
}
Compress-Archive -Path "$OutRoot/*" -DestinationPath $zipPath -CompressionLevel Optimal

$dirBytes = (Get-ChildItem -Recurse -File $OutRoot | Measure-Object -Property Length -Sum).Sum
$zipBytes = (Get-Item $zipPath).Length
Write-Host ""
Write-Host ("[OK] Preview directory: {0} ({1:N1} MB)" -f $OutRoot, ($dirBytes / 1MB)) -ForegroundColor Green
Write-Host ("[OK] Preview archive:   {0} ({1:N1} MB)" -f $zipPath, ($zipBytes / 1MB)) -ForegroundColor Green
