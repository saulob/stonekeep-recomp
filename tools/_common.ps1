# Shared helpers, dot-sourced by tools\build.ps1.
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$script:RepoRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).ProviderPath.TrimEnd('\')
$script:BuildLogPath = $null

function Write-Step([string]$Text) { Write-Host "==> $Text" -ForegroundColor Cyan }
function Write-Note([string]$Text) { Write-Host "    $Text" }
function Write-Warn([string]$Text) { Write-Host "  [warn] $Text" -ForegroundColor Yellow }

function Format-Duration([TimeSpan]$Span) {
    if ($Span.TotalMinutes -ge 1) { return '{0}m {1:00}s' -f [int]$Span.TotalMinutes, $Span.Seconds }
    return '{0:0.0}s' -f $Span.TotalSeconds
}

function Get-Sha256([string]$Path) {
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Get-Msys2Root {
    $candidates = @($env:MSYS2_ROOT, 'C:\msys64', 'D:\msys64') | Where-Object { $_ }
    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath (Join-Path $candidate 'usr\bin\bash.exe')) { return $candidate }
    }
    return $null
}

# Runs a native tool with stdout and stderr merged into the host output, which the build log records;
# a native tool's own console output is not transcribed. Returns the tool's exit code.
function Invoke-Logged([string]$Exe, [string[]]$Arguments) {
    $ErrorActionPreference = 'Continue'
    & $Exe @Arguments 2>&1 | ForEach-Object { Write-Host "$_" }
    return $LASTEXITCODE
}

# build\logs\build\build_NNN.log, reserved with CreateNew so a number is never reused.
function Start-BuildLog([string]$Project, [string]$Configuration, [string]$Mode) {
    $dir = Join-Path $script:RepoRoot 'build\logs\build'
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $last = 0
    foreach ($file in @(Get-ChildItem -LiteralPath $dir -Filter 'build_*.log')) {
        if ($file.Name -match '^build_(\d+)\.log$') { $last = [Math]::Max($last, [int]$Matches[1]) }
    }
    $path = $null
    for ($number = $last + 1; $number -lt $last + 1000; $number++) {
        $candidate = Join-Path $dir ('build_{0:D3}.log' -f $number)
        try {
            [IO.File]::Open($candidate, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::Read).Dispose()
            $path = $candidate
            break
        }
        catch [IO.IOException] { }
    }
    if (-not $path) { Write-Warn 'No free build log number; this run is not logged.'; return }
    try { Start-Transcript -LiteralPath $path -Append -Force | Out-Null }
    catch { Write-Warn "Build log unavailable: $($_.Exception.Message)"; return }
    $script:BuildLogPath = $path
    Write-Host "Build log:     $path"
    Write-Host "Project:       $Project"
    Write-Host "Configuration: $Configuration"
    Write-Host "Mode:          $Mode"
    Write-Host "Started:       $((Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))"
}

function Stop-BuildLog([int]$ExitCode) {
    if (-not $script:BuildLogPath) { return }
    $script:BuildLogPath = $null
    Write-Host "Finished:      $((Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))"
    Write-Host "Result:        $(if ($ExitCode -eq 0) { 'success' } else { 'failure' }), exit code $ExitCode"
    try { Stop-Transcript | Out-Null } catch { }
}

# Content decides: a different length or SHA-256 means the destination is stale.
function Copy-IfChanged([string]$Source, [string]$Destination) {
    if ((Test-Path -LiteralPath $Destination -PathType Leaf) -and
        (Get-Item -LiteralPath $Destination).Length -eq (Get-Item -LiteralPath $Source).Length -and
        (Get-Sha256 $Destination) -eq (Get-Sha256 $Source)) { return $false }
    Copy-Item -LiteralPath $Source -Destination $Destination -Force
    return $true
}

function Stop-Tool([string]$Text) {
    Write-Host "ERROR: $Text" -ForegroundColor Red
    exit 1
}

# The WSL distribution that builds and tests the Linux side: STONEKEEP_WSL_DISTRO, else DcpFocalBuild (Ubuntu 20.04, the release
# environment), else the first one with clang and CMake. $null when there is none.
function Find-LinuxDistro {
    if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) { return $null }
    $names = @(& wsl.exe -l -q 2>$null | ForEach-Object { ($_ -replace "`0", '').Trim() } | Where-Object { $_ })
    $preferred = @($env:STONEKEEP_WSL_DISTRO, 'DcpFocalBuild') | Where-Object { $_ -and $names -contains $_ }
    foreach ($name in @($preferred) + @($names | Where-Object { $preferred -notcontains $_ })) {
        & wsl.exe -d $name --exec bash -c 'command -v clang >/dev/null && command -v cmake >/dev/null && command -v ninja >/dev/null' 2>$null
        if ($LASTEXITCODE -eq 0) { return $name }
    }
    return $null
}
