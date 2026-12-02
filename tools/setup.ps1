<#
.SYNOPSIS
  Checks the tools needed for a Windows x64 build and prints what is missing.
#>
[CmdletBinding()]
param()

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
