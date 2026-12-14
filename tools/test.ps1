<#
.SYNOPSIS
  Runs the headless checks. It never opens a window or builds the game/launcher
  targets. With -BootGamePath it also runs the headless boot check on a private
  copy of the game files, using an already built stonekeep.exe.
  With -NavigationOnly it runs the campaign GPS checks through CTest.
  With -BugReportOnly it runs the Bug Report launcher checks and the Worker tests.
  With -SaveEditorOnly it runs the Save Editor checks, the launcher pages that hold it and the floor entrances it uses.
  With -UpdaterOnly it runs the automatic updater checks (no network beyond loopback) and the launcher and text checks.
  With -UpdaterUI it OPENS the launcher on a throwaway installation with a fictitious update served on 127.0.0.1, for a
  manual look at the whole update; -Scenario picks success (default), no-release, up-to-date, server-error,
  bad-checksum, interrupted, cancel or rollback.
  With -NoClipOnly it runs the No Clip checks, the settings, F10 menu and launcher rows that carry it and the GPS checks.
  With -PlatformOnly it runs the platform checks shared with the Linux port and the Linux parity contract.
  With -SceneParity it runs the graphics tests, keeps their pixels and compares them with those of
  tools/test.sh --scene-parity (build/logs/test/scene).
  With -EditionsRoot <folder> it imports every installation found under the folder (read only) into a temporary folder,
  validates and hashes it, and runs the real-VOICES, objective and research checks on each (tools/edition_matrix.py).
#>
[CmdletBinding()]
param(
    [string]$BootGamePath,
    [string]$BootExecutable,
    [switch]$NavigationOnly,
    [switch]$LocalizationOnly,
    [switch]$BugReportOnly,
    [switch]$SaveEditorOnly,
    [switch]$NoClipOnly,
    [switch]$UpdaterOnly,
    [switch]$UpdaterUI,
    [ValidateSet('success', 'no-release', 'up-to-date', 'server-error', 'bad-checksum', 'interrupted', 'cancel', 'rollback')]
    [string]$Scenario = 'success',
    [switch]$PlatformOnly,
    [switch]$SceneParity,
    [string]$EditionsRoot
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

    if ($UpdaterUI) {
        . (Join-Path $PSScriptRoot '_common.ps1')
        . (Join-Path $PSScriptRoot '_updater_ui.ps1')
        Write-Host '== Updater UI (manual) =='
        Initialize-TestBuild
        if ((Invoke-UpdaterUi $testBuildDir $Scenario) -ne 0) { throw 'Updater UI test failed' }
        return
    }

    if ($UpdaterOnly) {
        Write-Host '== Updater =='
        Initialize-TestBuild
        & cmake --build --preset windows-clang64-tests --parallel 2 --target stonekeep_update_tests stonekeep_update_network_tests stonekeep_update_helper_tests stonekeep_download_tests stonekeep_launcher_tests stonekeep_l10n_tests stonekeep_updater_ui
        if ($LASTEXITCODE -ne 0) { throw 'CMake build failed' }
        & ctest --preset windows-clang64-tests --parallel 1 --timeout 120 -R '^(update|update_network|update_helper|download|launcher|l10n)$'
        if ($LASTEXITCODE -ne 0) { throw 'Updater tests failed' }
        $python = Get-Command py -ErrorAction SilentlyContinue
        if ($python) { $pythonExe = 'py'; $pythonArgs = @('-3') }
        else { $pythonExe = 'python'; $pythonArgs = @() }
        & $pythonExe @pythonArgs -B -m unittest discover -s (Join-Path $root 'tests') -p 'test_updater_ui.py' -v
        if ($LASTEXITCODE -ne 0) { throw 'Updater UI script tests failed' }
        git -C $root diff --check
        if ($LASTEXITCODE -ne 0) { throw 'git diff --check failed' }
        Write-Host "Updater tests passed. Log: $log" -ForegroundColor Green
        return
    }

    if ($SceneParity) {
        Write-Host '== Renderer pixels =='
        Initialize-TestBuild
        & cmake --build --preset windows-clang64-tests --parallel 2 --target stonekeep_gfx_tests stonekeep_video_pass_tests
        if ($LASTEXITCODE -ne 0) { throw 'CMake build failed' }
        $scene = Join-Path $logDir 'scene'
        New-Item -ItemType Directory -Force (Join-Path $scene 'windows') | Out-Null
        $env:STONEKEEP_SCENE_DUMP = Join-Path $scene 'windows'
        try {
            & ctest --preset windows-clang64-tests --parallel 1 --timeout 120 -R '^(gfx_scene|video_pass)$'
            if ($LASTEXITCODE -ne 0) { throw 'Graphics tests failed' }
        } finally {
            Remove-Item Env:STONEKEEP_SCENE_DUMP
        }
        if (Test-Path -LiteralPath (Join-Path $scene 'linux\scene.list')) {
            $python = Get-Command py -ErrorAction SilentlyContinue
            if ($python) { $pythonExe = 'py'; $pythonArgs = @('-3') }
            else { $pythonExe = 'python'; $pythonArgs = @() }
            & $pythonExe @pythonArgs -B (Join-Path $PSScriptRoot 'scene_parity.py') (Join-Path $scene 'windows') (Join-Path $scene 'linux') `
                --out (Join-Path $logDir 'scene_parity.json')
            if ($LASTEXITCODE -ne 0) { throw 'The two renderers differ' }
        } else {
            Write-Host 'No Linux pixels to compare: run tools/test.sh --scene-parity first'
        }
        git -C $root diff --check
        if ($LASTEXITCODE -ne 0) { throw 'git diff --check failed' }
        Write-Host "Renderer pixel tests passed. Log: $log" -ForegroundColor Green
        return
    }

    if ($PlatformOnly) {
        Write-Host '== Platform =='
        Initialize-TestBuild
        & cmake --build --preset windows-clang64-tests --parallel 2 --target stonekeep_platform_tests stonekeep_storage_tests stonekeep_launcher_tests stonekeep_gfx_tests stonekeep_video_pass_tests stonekeep_codegen_tests stonekeep_crash_guard_tests
        if ($LASTEXITCODE -ne 0) { throw 'CMake build failed' }
        & ctest --preset windows-clang64-tests --parallel 1 --timeout 120 -R '^(platform|storage|launcher|gfx_scene|video_pass|crash_guard|codegen)$'
        if ($LASTEXITCODE -ne 0) { throw 'Platform tests failed' }
        $python = Get-Command py -ErrorAction SilentlyContinue
        if ($python) { $pythonExe = 'py'; $pythonArgs = @('-3') }
        else { $pythonExe = 'python'; $pythonArgs = @() }
        & $pythonExe @pythonArgs -B -m unittest discover -s (Join-Path $root 'tests') -p 'test_linux_port.py' -v
        if ($LASTEXITCODE -ne 0) { throw 'Linux port Python tests failed' }
        & $pythonExe @pythonArgs -B -m unittest discover -s (Join-Path $root 'tests') -p 'test_edition_matrix.py' -v
        if ($LASTEXITCODE -ne 0) { throw 'Edition matrix Python tests failed' }
        & $pythonExe @pythonArgs -I (Join-Path $PSScriptRoot 'linux_parity_report.py') --check
        if ($LASTEXITCODE -ne 0) { throw 'Linux parity contract is inconsistent or docs/LINUX_PARITY.md is stale' }
        git -C $root diff --check
        if ($LASTEXITCODE -ne 0) { throw 'git diff --check failed' }
        Write-Host "Platform tests passed. Log: $log" -ForegroundColor Green
        return
    }

    if ($EditionsRoot) {
        Write-Host '== Editions =='
        $shared = 'infinite_health|damage_multiplier|melee_flow|door_unlock|noclip|save_editor|launcher|bug_report|present|platform|navigation|navigation_overlay|waypoints'
        Initialize-TestBuild
        & cmake --build --preset windows-clang64-tests --parallel 2 --target stonekeep_validate stonekeep_speech_tests stonekeep_sos_tests stonekeep_l10n_tests `
            stonekeep_objective_tests stonekeep_nav_evidence stonekeep_infinite_health_tests stonekeep_damage_multiplier_tests stonekeep_melee_flow_tests `
            stonekeep_door_unlock_tests stonekeep_noclip_tests stonekeep_save_editor_tests stonekeep_launcher_tests stonekeep_bug_report_tests `
            stonekeep_present_tests stonekeep_platform_tests stonekeep_navigation_tests stonekeep_waypoint_tests stonekeep_update_tests `
            stonekeep_core_tests stonekeep_discovery_tests stonekeep_retail_tests
        if ($LASTEXITCODE -ne 0) { throw 'CMake build failed' }
        & ctest --preset windows-clang64-tests --parallel 1 --timeout 120 -R '^(core|discovery|retail)$'
        if ($LASTEXITCODE -ne 0) { throw 'CTest failed' }
        $python = Get-Command py -ErrorAction SilentlyContinue
        if ($python) { $pythonExe = 'py'; $pythonArgs = @('-3') }
        else { $pythonExe = 'python'; $pythonArgs = @() }
        $work = Join-Path ([IO.Path]::GetTempPath()) ('stonekeep-editions-' + [Guid]::NewGuid().ToString('N'))
        New-Item -ItemType Directory -Path $work | Out-Null
        $research = Join-Path $root 'build\research-venv\Scripts\python.exe'
        $testExes = $testBuildDir.Replace('\', '/')
        $checks = @('--check', "speech=$testExes/stonekeep_speech_tests.exe", '--check', "sos_host=$testExes/stonekeep_sos_tests.exe",
                    '--check', "l10n=$testExes/stonekeep_l10n_tests.exe",
                    '--check', "updater=$testExes/stonekeep_update_tests.exe --imported-edition",
                    '--check', "gps_floors=python -B tests/waypoint_floors.py $testExes/stonekeep_nav_evidence.exe",
                    '--check', "shared=ctest --test-dir $testExes --output-on-failure --timeout 120 -R ^($shared)`$")
        $progression = if (Test-Path $research) { $research.Replace('\', '/') } else { 'python' }
        $checks += @('--check', "objectives_retail=$progression -B tests/objectives_retail.py")
        $checks += @('--check', "gps_progression=$progression -B tests/objectives_progression.py $testExes/stonekeep_objective_tests.exe $testExes/stonekeep_nav_evidence.exe")
        if (Test-Path $research) {
            $venv = $research.Replace('\', '/')
            $checks += @('--check', "noclip=$venv -B -m unittest tests.test_noclip", '--check', "localization=$venv -B -m unittest tests.test_localization",
                         '--check', "campaign=$venv -B -m unittest tests.test_gates",
                         '--check', "movies=$venv -B -m unittest tests.test_movie_decoders",
                         '--check', "cheats=$venv -B -m unittest tests.test_unicorn",
                         '--check', "gps_party=$venv -B tests/party_has_retail.py $testExes/stonekeep_objective_tests.exe")
        }
        & $pythonExe @pythonArgs -B -u (Join-Path $PSScriptRoot 'edition_matrix.py') --validate (Join-Path $testBuildDir 'stonekeep_validate.exe') `
            --editions-root $EditionsRoot --work $work --out (Join-Path (Split-Path $log) 'editions_windows.json') --platform windows @checks | Out-Host
        $matrixExit = $LASTEXITCODE
        Remove-Item -LiteralPath $work -Force
        if ($matrixExit -ne 0) { throw 'Edition tests failed' }
        git -C $root diff --check
        if ($LASTEXITCODE -ne 0) { throw 'git diff --check failed' }
        Write-Host "Edition tests passed. Log: $log" -ForegroundColor Green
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
        & ctest --preset windows-clang64-tests --parallel 1 -R '^(navigation|waypoints|waypoint_floors|objectives|objectives_retail|objectives_progression|objectives_party_unicorn|gates|campaign_.*_unicorn)$'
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
    # The research environment has Unicorn and Capstone; without it those suites are skipped.
    $research = Join-Path $root 'build\research-venv\Scripts\python.exe'
    if (Test-Path -LiteralPath $research) { & $research -B -m unittest discover -s (Join-Path $root 'tests') -p 'test_*.py' -v }
    else { & $pythonExe @pythonArgs -B -m unittest discover -s (Join-Path $root 'tests') -p 'test_*.py' -v }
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
