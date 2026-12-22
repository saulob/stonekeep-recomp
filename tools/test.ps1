<#
.SYNOPSIS
  The headless tests. It never opens a window, plays a sound or starts the game, and it builds only test targets.
  Every group reads synthetic data made by the tests themselves: no original game file, installer, save or personal folder is
  needed or looked for. The one exception is a focus that names real-data groups (ally-health, save-crash, persistence, german-text, french, npc-animation, journal): they read the original game
  of game\prepared (read only, never started; save_load_flow also copies the saves of user\saves), run only when that focus or the group is asked for, and are never part of the
  default focus or -Full, except the French release groups, which those also run when the release is available (SKIPPED
  otherwise). A real-data group whose files or Python packages are missing is BLOCKED, never a pass; the run then
  ends INCOMPLETE (exit code 2). The groups are in tools/test_groups.json, the same list tools/test.sh runs on Linux.

  .\tools\test.ps1                  the current focus (the importer and its test infrastructure) and the quick shared checks
  .\tools\test.ps1 -Full            every self-contained group, the lanes side by side, and the Linux tests through WSL
  .\tools\test.ps1 -FullSequential  the same groups one after another, for diagnosing a failure that may come from running together
  .\tools\test.ps1 -List            the groups of the selection, without building or running anything
  .\tools\test.ps1 -Focus ally-health -Jobs 4   Infinite Ally Health against the original executable (real data, read only)
  .\tools\test.ps1 -Focus save-crash -Jobs 4    saving and loading: the crash of issue 4, whole saves, whole save and load cycles, failed writes (real data, read only)
  .\tools\test.ps1 -Focus persistence -Jobs 4 settings and saves kept between sessions, whole save and load cycles, failed writes, the Bug Report storage lines (real data, read only)
  .\tools\test.ps1 -Focus edition-diagnostics -Jobs 4 the diagnostics of an unknown edition (synthetic media only)
  .\tools\test.ps1 -Focus npc-animation -Jobs 4 which way creatures look while they walk, issue 5 (real data, read only)
  .\tools\test.ps1 -Focus journal -Jobs 4       the journal of SK-22U4S5 and the DOS file seeks (real data, read only)
  .\tools\test.ps1 -Focus german-text -Jobs 4  the German text of issue 1; STONEKEEP_EDITIONS names the folder that holds the original
                                    German release (real data, read only)
  .\tools\test.ps1 -Focus french -Jobs 4       the French edition: imported from its CD and played headless through the first lesson, the
                                    inventory, the journal, every floor, saves and loads; -OriginalReleases names the CD (D:\)
                                    or a folder with the French release (real data, read only)
.PARAMETER Verbose
  Prints every build and test line in the terminal, with the animated progress line. Without it the terminal shows one progress
  area and a report; the complete output is under build\logs\validation (latest\summary.txt, latest\validation.log).
.PARAMETER SkipLinux
  With -Full or -FullSequential, does not run the Linux tests through WSL (tools/test.sh --full in the UbuntuBuild distribution).
.PARAMETER WithLinux
  With -Focus or -Groups, also runs that selection on Linux through WSL, before the Windows groups.
.PARAMETER Focus
  A named selection of groups (importer, navigation, inventory, localization, persistence, bug-report, edition-diagnostics, save-editor,
  noclip, updater, platform, renderer, music, test-infra, ally-health, save-crash, german-text, french, npc-animation, journal).
.PARAMETER Groups
  Exactly these groups, by name.
.PARAMETER NavigationOnly
  The waypoints and objective tracking checks. -LocalizationOnly, -BugReportOnly, -SaveEditorOnly, -NoClipOnly, -UpdaterOnly and -PlatformOnly select
  the focus of the same name; they are the earlier spelling of -Focus.
.PARAMETER Jobs
  Compile jobs and the Linux run's workers, 1 to 4 (default 2; STONEKEEP_TEST_JOBS sets the default).
.PARAMETER UpdaterUI
  OPENS the launcher on a throwaway installation with a fictitious update served on 127.0.0.1, for a manual look at the whole
  update; -Scenario picks success (default), no-release, up-to-date, server-error, bad-checksum, interrupted, cancel or rollback.
.PARAMETER SceneParity
  The graphics tests, keeping their pixels to compare with those of tools/test.sh --scene-parity (build/logs/test/scene).
.PARAMETER OriginalReleases
  The folder of an original release (its CD, or folders holding releases) for the groups that read one; read only. It sets
  STONEKEEP_EDITIONS. The default focus and -Full run the French groups when it, or game\prepared\gog-fr, holds that release, and
  report them SKIPPED otherwise.
.PARAMETER EditionsRoot
  Real-media validation, only when asked: imports every installation found under this folder (read only) into a temporary folder,
  validates and hashes it, and runs the real-data checks on each import (tools/edition_matrix.py). Nothing else looks for the folder.
.PARAMETER EditionsOnly
  With -EditionsRoot, only the sources whose id holds one of these texts (tools/edition_matrix.py --only).
.PARAMETER ResearchGame
  Real-data checks, only when asked: runs them once on this prepared edition folder (game\prepared\<edition>), plus -SceneCaptures
  and -AudioBlocks when given.
.PARAMETER BootGamePath
  With a built stonekeep.exe, also runs the headless boot check on a private copy of this installation.
#>
[CmdletBinding()]
param(
    [switch]$SkipLinux,
    [switch]$WithLinux,
    [switch]$Full,
    [switch]$FullSequential,
    [switch]$List,
    [string]$Focus,
    [string[]]$Groups,
    [switch]$NavigationOnly,
    [switch]$LocalizationOnly,
    [switch]$BugReportOnly,
    [switch]$SaveEditorOnly,
    [switch]$NoClipOnly,
    [switch]$UpdaterOnly,
    [switch]$PlatformOnly,
    [switch]$UpdaterUI,
    [ValidateSet('success', 'no-release', 'up-to-date', 'server-error', 'bad-checksum', 'interrupted', 'cancel', 'rollback')]
    [string]$Scenario = 'success',
    [switch]$SceneParity,
    [string]$EditionsRoot,
    [string]$OriginalReleases,
    [string[]]$EditionsOnly,
    [string]$ResearchGame,
    [string]$SceneCaptures,
    [string]$AudioBlocks,
    [string]$BootGamePath,
    [string]$BootExecutable,
    [ValidateRange(1, 4)]
    [int]$Jobs = 2
)

$Groups = @($Groups | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$script:Clock = [Diagnostics.Stopwatch]::StartNew()
$script:StartClock = [datetime]::Now
. (Join-Path $PSScriptRoot '_common.ps1')
. (Join-Path $PSScriptRoot '_test_history.ps1')
. (Join-Path $PSScriptRoot '_progress.ps1')
. (Join-Path $PSScriptRoot '_test_runner.ps1')
. (Join-Path $PSScriptRoot '_validation.ps1')

$showVerbose = [bool]($PSBoundParameters.ContainsKey('Verbose') -and $PSBoundParameters['Verbose'])
$VerbosePreference = 'SilentlyContinue'
$root = $script:RepoRoot
$env:PATH = "C:\msys64\clang64\bin;$env:PATH"
$env:MSYSTEM = 'CLANG64'
$testBuildDir = Join-Path $root 'build\cmake\tests'
if ($OriginalReleases) {
    if (-not (Test-Path -LiteralPath $OriginalReleases -PathType Container)) { Stop-Tool "-OriginalReleases is not a folder: $OriginalReleases" }
    $env:STONEKEEP_EDITIONS = (Resolve-Path -LiteralPath $OriginalReleases).Path
}
$manifest = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'test_groups.json') -Raw -Encoding UTF8 | ConvertFrom-Json
$script:ScrubbedEnvironment = @($manifest.data_environment)
if (-not $PSBoundParameters.ContainsKey('Jobs') -and $env:STONEKEEP_TEST_JOBS -match '^[1-4]$') { $Jobs = [int]$env:STONEKEEP_TEST_JOBS }

function Get-Option($Object, [string]$Name, $Default = $null) {
    if ($Object.PSObject.Properties[$Name]) { return $Object.$Name }
    return $Default
}

# A configured directory is reused; Ninja regenerates it when CMake inputs change.
function Initialize-TestBuild {
    $cache = Join-Path $testBuildDir 'CMakeCache.txt'
    $configured = (Test-Path -LiteralPath (Join-Path $testBuildDir 'build.ninja')) -and (Test-Path -LiteralPath $cache) -and
        (Select-String -LiteralPath $cache -SimpleMatch 'STONEKEEP_BUILD_TESTS:BOOL=ON' -Quiet)
    if ($configured) { Write-Host 'CMake configuration reused'; return }
    Push-Location -LiteralPath $root
    try { & cmake --preset windows-clang64-tests } finally { Pop-Location }
    if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed' }
}

# KeepGoing builds every target that can be built, so a failed one blocks only the groups that need it.
function Build-TestTargets([string[]]$Targets, [bool]$KeepGoing = $false) {
    Initialize-TestBuild
    Push-Location -LiteralPath $root
    try {
        $extra = if ($KeepGoing) { @('--', '-k', '0') } else { @() }
        if ($Targets.Count) { & cmake --build --preset windows-clang64-tests --parallel $Jobs --target @Targets @extra }
        else { & cmake --build --preset windows-clang64-tests --parallel $Jobs @extra }
        if ($LASTEXITCODE -ne 0) { throw 'CMake build failed' }
    } finally { Pop-Location }
}

function Get-PythonCommand {
    $candidates = @()
    if (Get-Command py -ErrorAction SilentlyContinue) { $candidates += , @('py', '-3') }
    if (Get-Command python -ErrorAction SilentlyContinue) { $candidates += , @('python') }
    $research = Join-Path $root 'build\research-venv\Scripts\python.exe'
    if (Test-Path -LiteralPath $research) { $candidates += , @($research) }
    return $candidates
}

# The Python that runs the checks: the first with the packages tools/requirements.txt names. The research environment is only
# a convenient place for them; a plain `py -3 -m pip install -r tools\requirements.txt` is enough.
function Resolve-Python([bool]$NeedPackages = $true) {
    $probe = if ($NeedPackages) { 'import capstone, pefile, sys; print(sys.executable)' } else { 'import sys; print(sys.executable)' }
    foreach ($candidate in Get-PythonCommand) {
        $exe = $candidate[0]
        $extra = @($candidate | Select-Object -Skip 1)
        $found = & $exe @extra -I -c $probe 2>$null
        if ($LASTEXITCODE -eq 0 -and $found) { return [string]($found | Select-Object -Last 1) }
    }
    return $null
}

function Get-ManifestFocus {
    if ($Focus) { return $Focus }
    foreach ($pair in @(@($NavigationOnly, 'navigation'), @($LocalizationOnly, 'localization'), @($BugReportOnly, 'bug-report'),
                        @($SaveEditorOnly, 'save-editor'), @($NoClipOnly, 'noclip'), @($UpdaterOnly, 'updater'), @($PlatformOnly, 'platform'))) {
        if ($pair[0]) { return $pair[1] }
    }
    return $null
}

function Select-Groups([string]$FocusName) {
    $all = @($manifest.groups | Where-Object { -not (Get-Option $_ 'platforms') -or @($_.platforms) -contains 'windows' })
    if ($Groups) {
        $unknown = @($Groups | Where-Object { $name = $_; -not @($manifest.groups | Where-Object { $_.name -eq $name }) })
        if ($unknown.Count) { Stop-Tool "unknown group: $($unknown -join ', ')" }
        return @($all | Where-Object { $Groups -contains $_.name })
    }
    $defaults = @($all | Where-Object { -not (Get-Option $_ 'real_data' $false) -or (Get-Option $_ 'default_when_available' $false) })
    if ($Full -or $FullSequential) { return $defaults }
    $wanted = Get-Option $manifest.focus $FocusName
    if (-not $wanted) { Stop-Tool "unknown focus '$FocusName'; known: $(@($manifest.focus.PSObject.Properties.Name) -join ', ')" }
    $picked = if ($FocusName -eq $manifest.default_focus) {
        @($defaults | Where-Object { @($wanted) -contains $_.name -or (Get-Option $_ 'real_data' $false) })
    } else {
        @($all | Where-Object { @($wanted) -contains $_.name })
    }
    return @($picked + @($all | Where-Object { Get-Option $_ 'always' $false }))
}

# The Python that can load Unicorn and Capstone for the real-data groups: the research environment first.
function Resolve-UnicornPython([string]$Fallback) {
    $candidates = @((Join-Path $root 'build\research-venv\Scripts\python.exe'), $env:STONEKEEP_RESEARCH_PYTHON, $Fallback)
    foreach ($candidate in $candidates) {
        if (-not $candidate -or -not (Test-Path -LiteralPath $candidate)) { continue }
        & $candidate -I -c 'import unicorn, capstone' 2>$null
        if ($LASTEXITCODE -eq 0) { return $candidate }
    }
    return $null
}

# Why each selected real-data group cannot run here (name -> reason): decided before the build, so a missing generated
# recompilation or Python package blocks the group instead of breaking the build of the others.
function Get-UnmetRequirements($Selected, [string]$Python, [string]$UnicornPython) {
    $unmet = @{}
    foreach ($group in @($Selected | Where-Object { Get-Option $_ 'real_data' $false })) {
        $interpreter = if ((Get-Option $group 'interpreter' '') -eq 'unicorn') { $UnicornPython } else { $Python }
        if (-not $interpreter) {
            $unmet[$group.name] = 'no Python with unicorn and capstone was found (tools\setup.ps1 -Research creates build\research-venv)'
            continue
        }
        foreach ($line in @(& $interpreter -B (Join-Path $PSScriptRoot 'test_groups.py') needs --names $group.name 2>&1)) {
            if ("$line" -match '^([^|]+)\|(.+)$') { $unmet[$Matches[1]] = $Matches[2] }
        }
    }
    return $unmet
}

# A real-data group that the default focus and -Full take: without its files it is skipped there, blocked when asked for.
function Test-OptionalGroup($Group) {
    return [bool]((Get-Option $Group 'default_when_available' $false) -and -not $Groups -and $focusName -in $null, '', $manifest.default_focus)
}

# The commands are closures over locals only: a step's command runs later, in the runner.
function New-GroupStep($Group, [string]$Python, [string]$BuildDir, [bool]$Parallel) {
    $nominal = [int](Get-Option $Group 'nominal' 60)
    $timing = [bool](Get-Option $Group 'timing' $false)
    $lane = if ($Parallel -and -not $timing) { [string](Get-Option $Group 'lane' 'main') } else { 'main' }
    $real = [bool](Get-Option $Group 'real_data' $false)
    $scrub = if ($real) { @($script:ScrubbedEnvironment | Where-Object { $_ -notin 'STONEKEEP_CODE_EXE', 'STONEKEEP_EDITIONS' }) } else { $script:ScrubbedEnvironment }
    $step = @{ Title = $Group.title; Key = $Group.name; Lane = $lane; Nominal = $nominal; Targets = @(Get-Option $Group 'targets' @()); Scrub = $scrub }
    $interpreter = if ((Get-Option $Group 'interpreter' '') -eq 'unicorn' -and $script:UnicornPython) { $script:UnicornPython } else { $Python }
    $requireAll = if ([bool](Get-Option $Group 'essential' $false)) { @('--require-all') } else { @() }
    $reason = $script:Unmet[$Group.name]
    $repo = $root
    $shell = (Get-Process -Id $PID).Path
    switch ($Group.kind) {
        'ctest' {
            $arguments = @('--test-dir', $BuildDir, '--output-on-failure', '--no-tests=error', '--timeout', '120', '--parallel', '1', '-R', ('^(' + (@($Group.tests) -join '|') + ')$'))
            $command = { [pscustomobject]@{ Skip = ''; File = 'ctest'; Arguments = $arguments; WorkingDirectory = $repo } }.GetNewClosure()
        }
        'python' {
            $arguments = @('-B', 'tools/test_groups.py', 'run-python') + $requireAll + @($Group.modules)
            $command = { [pscustomobject]@{ Skip = ''; File = $interpreter; Arguments = $arguments; WorkingDirectory = $repo } }.GetNewClosure()
        }
        'command' {
            $words = @($Group.command | ForEach-Object { $_.Replace('{python}', $Python) })
            $command = { [pscustomobject]@{ Skip = ''; File = $words[0]; Arguments = @($words | Select-Object -Skip 1); WorkingDirectory = $repo } }.GetNewClosure()
        }
        'script' {
            $arguments = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $root (@($Group.windows)[0])))
            $command = { [pscustomobject]@{ Skip = ''; File = $shell; Arguments = $arguments; WorkingDirectory = $repo } }.GetNewClosure()
        }
        'node' {
            $node = Get-Command node -ErrorAction SilentlyContinue
            $nodePath = if ($node) { $node.Source } else { '' }
            $directory = Join-Path $root $Group.directory
            $command = {
                if (-not $nodePath) { return [pscustomobject]@{ Code = 0; Skip = 'Node.js is not installed (a documented development dependency)'; Lines = @() } }
                [pscustomobject]@{ Skip = ''; File = $nodePath; Arguments = @('--test', 'test/*.test.js'); WorkingDirectory = $directory }
            }.GetNewClosure()
        }
        'git' {
            $command = { [pscustomobject]@{ Skip = ''; File = 'git'; Arguments = @('-C', $repo, 'diff', '--check'); WorkingDirectory = $repo } }.GetNewClosure()
        }
        default { Stop-Tool "group $($Group.name) has the unknown kind $($Group.kind)" }
    }
    if ($reason -and (Test-OptionalGroup $Group)) {
        $unavailable = "not available here: $reason"
        $command = { [pscustomobject]@{ Code = 0; Skip = $unavailable; Lines = @() } }.GetNewClosure()
    }
    elseif ($reason) {
        $blocked = "blocked: essential group did not run: $reason"
        $command = { [pscustomobject]@{ Code = 0; Skip = $blocked; Lines = @(); Blocked = $true } }.GetNewClosure()
    }
    return Test-Step @step -Timing:$timing -Command $command
}

# tools/test.sh --full in WSL: its own build directory and Python groups, and the same manifest. The distribution and the
# repository's path in it are looked up once per run.
function New-LinuxStep([bool]$Sequential) {
    $skip = ''
    $distro = ''
    $linuxRoot = ''
    if ($SkipLinux) { $skip = 'skipped with -SkipLinux' }
    elseif (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) { $skip = 'WSL is not installed' }
    else {
        $distro = Find-LinuxDistro
        if ($distro) { $linuxRoot = (& wsl.exe -d $distro --exec wslpath -u $root | Select-Object -First 1).Trim() }
        else { $skip = 'the WSL distribution UbuntuBuild is not registered' }
    }
    $lane = if ($Full -or $FullSequential) { 'd' } else { 'main' }
    $option = if ($Sequential) { '--full-sequential' } else { '--full' }
    if (-not ($Full -or $FullSequential)) { $option = if ($Groups) { "--groups $($Groups -join ',')" } else { "--focus $focusName" } }
    if ($distro -and $env:STONEKEEP_EDITIONS -and (Test-Path -LiteralPath $env:STONEKEEP_EDITIONS -PathType Container)) {
        $releases = (& wsl.exe -d $distro --exec wslpath -u $env:STONEKEEP_EDITIONS | Select-Object -First 1).Trim()
        $option += " --releases '$($releases.Replace("'", "'\''"))'"
    }
    $workers = $Jobs
    $command = {
        if ($skip) { return [pscustomobject]@{ Code = 0; Skip = $skip; Lines = @() } }
        [pscustomobject]@{ Skip = ''; File = 'wsl.exe'
                           Arguments = @('-d', $distro, '--exec', 'bash', '-c',
                               "cd '$linuxRoot' && STONEKEEP_VALIDATION_CHILD=1 STONEKEEP_TEST_PROGRESS=1 bash tools/test.sh $option --jobs $workers 2>&1") }
    }.GetNewClosure()
    return Test-Step "Linux tests (WSL: tools/test.sh $option; skipped with -SkipLinux or without WSL)" -Key 'Linux tests (WSL)' -Lane $lane -Nominal 300 -Timeout 3600 -Command $command
}

$focusName = Get-ManifestFocus
$useDefaultFocus = -not ($Full -or $FullSequential -or $Groups -or $focusName)
if ($useDefaultFocus) { $focusName = $manifest.default_focus }
$selected = @(Select-Groups $focusName)
$parallel = [bool]($Full -and -not $FullSequential)
$runLinux = [bool]($Full -or $FullSequential -or $WithLinux)
$mode = if ($FullSequential) { 'full-sequential' } elseif ($Full) { 'full' } elseif ($Groups) { 'groups' } elseif ($useDefaultFocus) { 'default' } else { $focusName }
if ($List) {
    Write-Host "Mode: $mode ($($selected.Count) groups$(if ($runLinux) { ', and the Linux tests through WSL' }))"
    foreach ($group in $selected) {
        Write-Host ('{0,-28} {1,-8} lane {2,-4} {3}' -f $group.name, $group.kind, (Get-Option $group 'lane' 'main'), $group.title)
    }
    exit 0
}
if ($FullSequential) { $Full = $true }

# By hand the script runs itself as one captured step, with one progress area and a report; -Verbose, CI and a run started by
# another validation keep the plain output. The updater page is the one mode that is meant to be looked at.
if (-not ($UpdaterUI -or $env:STONEKEEP_VALIDATION_CHILD -or $env:CI -or $showVerbose)) {
    exit (Invoke-CompactScript $PSCommandPath $PSBoundParameters 'Tests' 'Tests' 'WINDOWS' 'tests.log')
}
if ($env:STONEKEEP_VALIDATION_SUITES) {
    Enable-ValidationMarkers $env:STONEKEEP_VALIDATION_SUITES
    Remove-Item Env:\STONEKEEP_VALIDATION_SUITES
    $env:STONEKEEP_TEST_ANIMATE = '0'
}

$logDir = Join-Path $root 'build\logs\test'

function Invoke-SceneParity {
    Write-Step 'Renderer pixels'
    Build-TestTargets @('stonekeep_gfx_tests', 'stonekeep_video_pass_tests')
    $scene = Join-Path $logDir 'scene'
    New-Item -ItemType Directory -Force (Join-Path $scene 'windows') | Out-Null
    $env:STONEKEEP_SCENE_DUMP = Join-Path $scene 'windows'
    try {
        & ctest --test-dir $testBuildDir --output-on-failure --no-tests=error --parallel 1 --timeout 120 -R '^(gfx_scene|video_pass)$'
        if ($LASTEXITCODE -ne 0) { throw 'Graphics tests failed' }
    } finally {
        Remove-Item Env:STONEKEEP_SCENE_DUMP
    }
    if (Test-Path -LiteralPath (Join-Path $scene 'linux\scene.list')) {
        $python = Resolve-Python $false
        if (-not $python) { throw 'Python is needed to compare the two renderers' }
        & $python -B (Join-Path $PSScriptRoot 'scene_parity.py') (Join-Path $scene 'windows') (Join-Path $scene 'linux') --out (Join-Path $logDir 'scene_parity.json')
        if ($LASTEXITCODE -ne 0) { throw 'The two renderers differ' }
    } else {
        Write-Host 'No Linux pixels to compare: run tools/test.sh --scene-parity first'
    }
    Write-Host 'Renderer pixel tests passed.' -ForegroundColor Green
}

function Invoke-RealDataValidation {
    $python = Resolve-Python $false
    if (-not $python) { Stop-Tool 'Python is needed for the real-data checks' }
    $research = Join-Path $root 'build\research-venv\Scripts\python.exe'
    $researchPython = if (Test-Path -LiteralPath $research) { $research } else { '' }
    $targets = @('stonekeep_validate')
    foreach ($check in @($manifest.research.checks) + @($manifest.research.capture_checks)) {
        foreach ($target in @(Get-Option $check 'targets' @())) { if ($targets -notcontains $target) { $targets += $target } }
    }
    Write-Step 'Real-data validation (only because it was asked for)'
    Build-TestTargets $targets
    $arguments = @('-B', '-u', (Join-Path $PSScriptRoot 'edition_matrix.py'), '--validate', (Join-Path $testBuildDir 'stonekeep_validate.exe'),
                   '--checks-from', (Join-Path $PSScriptRoot 'test_groups.json'), '--build-dir', $testBuildDir, '--python', $python,
                   '--platform', 'windows')
    if ($researchPython) { $arguments += @('--research-python', $researchPython) }
    if ($SceneCaptures) { $arguments += @('--scene-captures', $SceneCaptures) }
    if ($AudioBlocks) { $arguments += @('--audio-blocks', $AudioBlocks) }
    $arguments += @('--jobs', "$Jobs")
    if ($script:SuiteLogDir) { $arguments += '--markers' }
    $work = $null
    New-Item -ItemType Directory -Force $logDir | Out-Null
    if ($EditionsRoot) {
        if (-not (Test-Path -LiteralPath $EditionsRoot -PathType Container)) { Stop-Tool "-EditionsRoot is not a folder: $EditionsRoot" }
        $work = Join-Path ([IO.Path]::GetTempPath()) ('stonekeep-editions-' + [Guid]::NewGuid().ToString('N'))
        New-Item -ItemType Directory -Path $work | Out-Null
        $only = @($EditionsOnly | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
        foreach ($text in $only) { $arguments += @('--only', $text) }
        $name = if ($only.Count) { 'editions_windows_partial.json' } else { 'editions_windows.json' }
        $arguments += @('--editions-root', $EditionsRoot, '--work', $work, '--out', (Join-Path $logDir $name))
    } else {
        if (-not (Test-Path -LiteralPath $ResearchGame -PathType Container)) { Stop-Tool "-ResearchGame is not a folder: $ResearchGame" }
        $arguments += @('--game', $ResearchGame, '--out', (Join-Path $logDir 'research_windows.json'))
    }
    & $python @arguments | Out-Host
    $matrixExit = $LASTEXITCODE
    if ($work -and (Test-Path -LiteralPath $work) -and -not @(Get-ChildItem -LiteralPath $work -Force)) { Remove-Item -LiteralPath $work -Force }
    if ($matrixExit -ne 0) { throw 'Real-data validation failed' }
    Write-Host 'Real-data validation passed.' -ForegroundColor Green
}

# What the self-contained groups ignore, said once so a variable left in the environment is never mistaken for an input.
$present = @($script:ScrubbedEnvironment | Where-Object { [Environment]::GetEnvironmentVariable($_) })
if ($present.Count -and -not ($EditionsRoot -or $ResearchGame)) {
    Write-Host "Ignored by the self-contained groups: $($present -join ', ')" -ForegroundColor DarkGray
}

if ($UpdaterUI) {
    . (Join-Path $PSScriptRoot '_updater_ui.ps1')
    Write-Step 'Updater UI (manual)'
    Initialize-TestBuild
    if ((Invoke-UpdaterUi $testBuildDir $Scenario) -ne 0) { Stop-Tool 'Updater UI test failed' }
    exit 0
}

if ($SceneParity) {
    try { Invoke-SceneParity } catch { Write-Host "ERROR: $($_.Exception.Message)" -ForegroundColor Red; exit 1 }
    exit 0
}

if ($EditionsRoot -or $ResearchGame) {
    try { Invoke-RealDataValidation } catch { Write-Host "ERROR: $($_.Exception.Message)" -ForegroundColor Red; exit 1 }
    exit 0
}

$python = Resolve-Python $true
$needsPython = @($selected | Where-Object { $_.kind -in 'python', 'command' -and -not (Get-Option $_ 'real_data' $false) }).Count -gt 0
if ($needsPython -and -not $python) {
    Stop-Tool 'No Python with capstone and pefile was found. Install the development dependencies once: py -3 -m pip install -r tools\requirements.txt'
}
if (-not $python) { $python = Resolve-Python $false }
if (-not $python) { $python = (Get-PythonCommand | Select-Object -First 1 | ForEach-Object { $_[0] }) }
$script:UnicornPython = if (@($selected | Where-Object { Get-Option $_ 'real_data' $false }).Count) { Resolve-UnicornPython $python } else { $null }
# The recompilation the real-data groups compile is generated again here when the lifter changed, so no separate build is needed.
$realNames = @($selected | Where-Object { Get-Option $_ 'real_data' $false } | ForEach-Object { $_.name })
if ($python -and $realNames.Count) {
    & $python -B (Join-Path $PSScriptRoot 'test_groups.py') lift --names ($realNames -join ',')
}
$script:Unmet = Get-UnmetRequirements $selected $python $script:UnicornPython

$targets = @()
foreach ($group in $selected) {
    if ($script:Unmet.ContainsKey($group.name) -or ($Full -and -not (Get-Option $group 'real_data' $false))) { continue }
    foreach ($target in @(Get-Option $group 'targets' @())) { if ($targets -notcontains $target) { $targets += $target } }
}
# The full run builds the preset, which leaves out what only real-data groups need.
$realTargets = @(if ($Full) { $targets })
if ($Full) { $targets = @() }

$failed = New-Object System.Collections.Generic.List[string]
$captured = @{}
$skipped = @{}
$exitCodes = @{}
$buildFailed = $false
if ($Full -or $targets.Count) {
    Write-Step "Building the test targets ($(if ($targets.Count) { $targets.Count } else { 'all' })), $Jobs jobs"
    try {
        Build-TestTargets $targets $true
        if ($realTargets.Count) { Build-TestTargets $realTargets $true }
    } catch { $buildFailed = $true }
}
if ($buildFailed) {
    Write-Host 'Test build failed: the groups of the targets that did not build are blocked.' -ForegroundColor Red
    $names = @($selected | ForEach-Object { Get-Option $_ 'targets' @() } | Select-Object -Unique)
    $script:StaleTargets = @(Get-StaleTargets $testBuildDir $names)
    $failed.Add('test build')
    $exitCodes['test build'] = 1
    Write-Marker "@@stonekeep-extra|windows|failed|0|test build||cmake did not build every test target"
}
$script:BuildSeconds = $script:Clock.Elapsed.TotalSeconds

$tests = @($selected | ForEach-Object { New-GroupStep $_ $python $testBuildDir $parallel })
if ($runLinux) { $tests = @(New-LinuxStep ([bool]$FullSequential)) + $tests }
$script:History = New-TestHistory (Join-Path $root 'build\test-history\timings.json')
$interactive = Test-InteractiveConsole
$progressGroups = @($tests | ForEach-Object {
        $estimate = Get-DurationEstimate $script:History $_.Platform $mode (Get-TestName $_) $_.Nominal
        New-ProgressGroup (Get-TestName $_) $_.Platform $(if ($parallel) { $_.Lane } else { 'main' }) ([int]($parallel -and ($_.Timing -or $_.Final))) $estimate.Seconds $estimate.Known $estimate.Previous
    })
$script:Progress = New-ProgressReporter $progressGroups 0 $interactive {
    param([string]$Text, [bool]$NoNewline)
    if ($NoNewline) { Write-Host $Text -NoNewline } else { Write-Host $Text }
} 0 $script:StartClock
Write-Host $(if ($interactive) { 'Progress: animated line (set STONEKEEP_TEST_ANIMATE=0 for plain lines)' } else { 'Progress: plain RUNNING lines every 30 s (set STONEKEEP_TEST_ANIMATE=1 to force the animated line)' }) -ForegroundColor DarkGray

$finishedRun = $false
try {
    Invoke-TestList $tests $parallel
    $finishedRun = $true
} finally {
    Stop-LiveNative
    Clear-ProgressLine $script:Progress
    Write-Host ''
    Write-RunReport $finishedRun
}

if ($BootGamePath) {
    Write-Step 'Headless boot check (real game files, because -BootGamePath was given)'
    $bootArgs = @{ GamePath = $BootGamePath }
    if ($BootExecutable) { $bootArgs.Executable = $BootExecutable }
    & (Join-Path $PSScriptRoot 'boot_check.ps1') @bootArgs
    if ($LASTEXITCODE -ne 0) { $failed.Add('headless boot check') }
}
foreach ($name in $skipped.Keys) {
    if ($skipped[$name] -like 'blocked:*') { Write-Host "BLOCKED: $name ($($skipped[$name]); the group did not run and is not counted as PASS)" -ForegroundColor Red }
    else { Write-Host "SKIPPED: $name ($($skipped[$name]); a skipped group did not run and is not counted as PASS)" -ForegroundColor Yellow }
}
if ($failed.Count) {
    Write-Host ('FAILED: ' + ($failed -join ', ')) -ForegroundColor Red
    exit 1
}
$essentialBlocked = @($skipped.Keys | Where-Object { $skipped[$_] -like 'blocked: essential*' })
if ($essentialBlocked.Count) {
    Write-Host ('INCOMPLETE: essential checks did not run (' + ($essentialBlocked -join ', ') + '); every group that ran passed, but the feature is NOT validated.') -ForegroundColor Red
    exit 2
}
$realRan = @($selected | Where-Object { (Get-Option $_ 'real_data' $false) -and -not $script:Unmet.ContainsKey($_.name) })
if ($realRan.Count) {
    Write-Host "Tests passed ($mode). The real-data groups ($(@($realRan | ForEach-Object { $_.name }) -join ', ')) read the original executable, read only; the others read only synthetic data." -ForegroundColor Green
    exit 0
}
Write-Host "Self-contained tests passed ($mode). Only synthetic data was read; real-data checks: .\tools\test.ps1 -EditionsRoot <folder> or -ResearchGame <folder>." -ForegroundColor Green
exit 0
