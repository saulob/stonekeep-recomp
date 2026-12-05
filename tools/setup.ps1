<#
.SYNOPSIS
  Checks the tools needed for a Windows x64 build and prints what is missing.
.PARAMETER Research
  Creates or updates the reverse-engineering tools' own Python environment and exits. Global packages are not touched.
.PARAMETER ResearchVenv
  Puts that environment in another folder instead of build\research-venv.
#>
[CmdletBinding()]
param([switch]$Research, [string]$ResearchVenv)

if ($Research) {
    $bootstrap = @('-I', '-B', (Join-Path $PSScriptRoot 'unicorn/setup_env.py'))
    if ($PSBoundParameters.ContainsKey('ResearchVenv')) { $bootstrap += @('--venv', $ResearchVenv) }
    if (Get-Command 'py' -ErrorAction SilentlyContinue) { py -3 @bootstrap }
    elseif ($IsLinux -or $IsMacOS) { python3 @bootstrap }
    else { python @bootstrap }
    exit $LASTEXITCODE
}

$missing = @()
foreach ($tool in 'cmake', 'ninja', 'clang', 'clang++', 'git') {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) { $missing += $tool }
}
if (-not (Get-Command 'py' -ErrorAction SilentlyContinue) -and -not (Get-Command 'python' -ErrorAction SilentlyContinue)) {
    $missing += 'python'
}

if ($missing.Count -gt 0) {
    Write-Host 'Missing tools:' -ForegroundColor Yellow
    $missing | ForEach-Object { Write-Host "  $_" }
    Write-Host ''
    Write-Host 'The supported Windows toolchain is MSYS2 CLANG64:'
    Write-Host '  pacman -S --needed mingw-w64-clang-x86_64-toolchain mingw-w64-clang-x86_64-cmake mingw-w64-clang-x86_64-ninja mingw-w64-clang-x86_64-sdl3'
    Write-Host '  py -3 -m pip install -r tools\requirements.txt'
    exit 1
}

Write-Host 'Toolchain found.' -ForegroundColor Green
py -3 -m pip show capstone pefile 2>$null | Select-String 'Name|Version'
