<#
.SYNOPSIS
  Runs the headless checks. It never opens a window or builds the game/launcher
  targets. With -BootGamePath it also runs the headless boot check on a private
  copy of the game files, using an already built stonekeep.exe.
  With -NavigationOnly it runs the campaign GPS checks through CTest.
  With -BugReportOnly it runs the Bug Report launcher checks and the Worker tests.
  With -SaveEditorOnly it runs the Save Editor checks, the launcher pages that hold it and the floor entrances it uses.
  With -NoClipOnly it runs the No Clip checks, the settings, F10 menu and launcher rows that carry it and the GPS checks.
#>
[CmdletBinding()]
param(
    [string]$BootGamePath,
    [string]$BootExecutable,
    [switch]$NavigationOnly,
    [switch]$LocalizationOnly,
    [switch]$BugReportOnly,
    [switch]$SaveEditorOnly,
    [switch]$NoClipOnly
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$env:PATH = "C:\msys64\clang64\bin;$env:PATH"
$env:MSYSTEM = 'CLANG64'

$testBuildDir = Join-Path $root 'build\cmake\tests'

# A configured directory is reused; Ninja regenerates it when CMake inputs change.
function Initialize-TestBuild {
    $cache = Join-Path $testBuildDir 'CMakeCache.txt'
    $configured = (Test-Path -LiteralPath (Join-Path $testBuildDir 'build.ninja')) -and (Test-Path -LiteralPath $cache) -and
        (Select-String -LiteralPath $cache -SimpleMatch 'STONEKEEP_BUILD_TESTS:BOOL=ON' -Quiet)
    if ($configured) { Write-Host 'CMake configuration reused'; return }
    & cmake --preset windows-clang64-tests
    if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed' }
}

$logDir = Join-Path $root 'build\logs\test'
New-Item -ItemType Directory -Force $logDir | Out-Null
$index = 1
while (Test-Path (Join-Path $logDir ('test_{0:D3}.log' -f $index))) { $index++ }
$log = Join-Path $logDir ('test_{0:D3}.log' -f $index)
Start-Transcript -Path $log | Out-Null

try {
    if ($LocalizationOnly) {
        Write-Host '== Localization =='
        Initialize-TestBuild
        & cmake --build --preset windows-clang64-tests --parallel 2 --target stonekeep_l10n_tests stonekeep_exit_text_tests stonekeep_movie_clock_tests stonekeep_objective_tests stonekeep_present_tests stonekeep_launcher_tests stonekeep_save_editor_tests
        if ($LASTEXITCODE -ne 0) { throw 'CMake build failed' }
        & ctest --preset windows-clang64-tests --parallel 1 -R '^(l10n|exit_text|movie_clock|present|launcher|save_editor|objectives|localization_unicorn)$'
        if ($LASTEXITCODE -ne 0) { throw 'Localization tests failed' }
        git -C $root diff --check
        if ($LASTEXITCODE -ne 0) { throw 'git diff --check failed' }
        Write-Host "Localization tests passed. Log: $log" -ForegroundColor Green
        return
    }

    if ($NoClipOnly) {
        Write-Host '== No Clip =='
        Initialize-TestBuild
        & cmake --build --preset windows-clang64-tests --parallel 2 --target stonekeep_noclip_tests stonekeep_core_tests stonekeep_present_tests stonekeep_launcher_tests stonekeep_l10n_tests stonekeep_waypoint_tests
        if ($LASTEXITCODE -ne 0) { throw 'CMake build failed' }
        & ctest --preset windows-clang64-tests --parallel 1 --timeout 120 -R '^(noclip|core|present|launcher|l10n|waypoints)$'
        if ($LASTEXITCODE -ne 0) { throw 'No Clip tests failed' }
        $python = Get-Command py -ErrorAction SilentlyContinue
        if ($python) { $pythonExe = 'py'; $pythonArgs = @('-3') }
        else { $pythonExe = 'python'; $pythonArgs = @() }
        & $pythonExe @pythonArgs -B -m unittest discover -s (Join-Path $root 'tests') -p 'test_noclip.py' -v
        if ($LASTEXITCODE -ne 0) { throw 'No Clip Python tests failed' }
        git -C $root diff --check
        if ($LASTEXITCODE -ne 0) { throw 'git diff --check failed' }
        Write-Host "No Clip tests passed. Log: $log" -ForegroundColor Green
        return
    }

    if ($SaveEditorOnly) {
        Write-Host '== Save Editor =='
        Initialize-TestBuild
        & cmake --build --preset windows-clang64-tests --parallel 2 --target stonekeep_save_editor_tests stonekeep_launcher_tests stonekeep_l10n_tests stonekeep_objective_tests
        if ($LASTEXITCODE -ne 0) { throw 'CMake build failed' }
        & ctest --preset windows-clang64-tests --parallel 1 --timeout 120 -R '^(save_editor|launcher|l10n|objectives|objectives_retail)$'
        if ($LASTEXITCODE -ne 0) { throw 'Save Editor tests failed' }
        git -C $root diff --check
        if ($LASTEXITCODE -ne 0) { throw 'git diff --check failed' }
        Write-Host "Save Editor tests passed. Log: $log" -ForegroundColor Green
        return
    }

    if ($NavigationOnly) {
        Write-Host '== Campaign GPS =='
        Initialize-TestBuild
        & cmake --build --preset windows-clang64-tests --parallel 2 --target stonekeep_navigation_tests stonekeep_waypoint_tests stonekeep_objective_tests stonekeep_gates_tests stonekeep_nav_evidence
        if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
        & ctest --preset windows-clang64-tests --parallel 1 -R '^(navigation|waypoints|waypoint_floors|objectives|objectives_retail|objectives_progression|gates|campaign_.*_unicorn)$'
        if ($LASTEXITCODE -ne 0) { throw 'Campaign GPS tests failed' }
        git -C $root diff --check
        if ($LASTEXITCODE -ne 0) { throw 'git diff --check failed' }
        Write-Host "Campaign GPS tests passed. Log: $log" -ForegroundColor Green
        return
    }

    if ($BugReportOnly) {
        Write-Host '== Bug Report =='
        Initialize-TestBuild
        & cmake --build --preset windows-clang64-tests --parallel 2 --target stonekeep_bug_report_tests stonekeep_launcher_tests
        if ($LASTEXITCODE -ne 0) { throw 'CMake build failed' }
        & ctest --preset windows-clang64-tests --parallel 1 -R '^(bug_report|launcher)$'
        if ($LASTEXITCODE -ne 0) { throw 'Bug Report tests failed' }
        & (Join-Path $PSScriptRoot 'worker.ps1') -Check
        if ($LASTEXITCODE -ne 0) { throw 'worker.ps1 -Check failed' }
        $node = Get-Command node -ErrorAction SilentlyContinue
        if (-not $node) { throw 'Node.js is required for the Bug Report Worker tests' }
        Push-Location (Join-Path $root 'server\stonekeep-bug-reports')
        try {
            & node --test 'test/*.test.js'
            if ($LASTEXITCODE -ne 0) { throw 'Bug Report Worker tests failed' }
        } finally {
            Pop-Location
        }
        git -C $root diff --check
        if ($LASTEXITCODE -ne 0) { throw 'git diff --check failed' }
        Write-Host "Bug Report tests passed. Log: $log" -ForegroundColor Green
        return
    }

    $python = Get-Command py -ErrorAction SilentlyContinue
    if ($python) { $pythonExe = 'py'; $pythonArgs = @('-3') }
    else { $pythonExe = 'python'; $pythonArgs = @() }

    Write-Host '== Python identity tests =='
    & $pythonExe @pythonArgs -B -m unittest discover -s (Join-Path $root 'tests') -p 'test_*.py' -v
    if ($LASTEXITCODE -ne 0) { throw 'Python tests failed' }

    Write-Host '== Application icon =='
    & $pythonExe @pythonArgs (Join-Path $PSScriptRoot 'make-app-icon.py') --check
    if ($LASTEXITCODE -ne 0) { throw 'The application icon does not match its SVG and the launcher colours' }

    Write-Host '== SoundFont =='
    & (Join-Path $PSScriptRoot 'fetch-soundfont.ps1')

    Write-Host '== CMake test targets =='
    Initialize-TestBuild
    & cmake --build --preset windows-clang64-tests
    if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
    if ($BootGamePath) {
        $env:STONEKEEP_HMP = Join-Path $BootGamePath 'CD\IDATA\TESTMIDI.HMP'
        $voices = Join-Path $BootGamePath 'CD\DATA\VOICES'
        if (Test-Path -LiteralPath $voices) { $env:STONEKEEP_VOICES = $voices }
    }
    & ctest --preset windows-clang64-tests
    if ($LASTEXITCODE -ne 0) { throw 'CTest failed' }

    $node = Get-Command node -ErrorAction SilentlyContinue
    if ($node) {
        Write-Host '== Bug Report Worker =='
        Push-Location (Join-Path $root 'server\stonekeep-bug-reports')
        try {
            & node --test 'test/*.test.js'
            if ($LASTEXITCODE -ne 0) { throw 'Bug Report Worker tests failed' }
        } finally {
            Pop-Location
        }
    }

    if ($BootGamePath) {
        Write-Host '== Headless boot check =='
        $bootArgs = @{ GamePath = $BootGamePath }
        if ($BootExecutable) { $bootArgs.Executable = $BootExecutable }
        & (Join-Path $PSScriptRoot 'boot_check.ps1') @bootArgs
    }

    Write-Host '== git diff --check =='
    git -C $root diff --check
    if ($LASTEXITCODE -ne 0) { throw 'git diff --check failed' }

    Write-Host "Tests passed. Log: $log" -ForegroundColor Green
}
finally {
    Stop-Transcript | Out-Null
}
