<#
.SYNOPSIS
  Builds Stonekeep Recompiled from the user's own SK.EXE (MSYS2 CLANG64, CMake + Ninja). -Run starts the launcher.
.DESCRIPTION
  Finds and verifies the original SK.EXE, regenerates src\recomp\gen only when SK.EXE or the lifter changed
  (build\stamps\lift.stamp), configures CMake only when needed, builds, and stages the executables with the MSYS2
  runtime DLLs they load into build\stage. No game data is ever copied there.
  Each run writes one log, build\logs\build\build_NNN.log (next number, never reused).
.PARAMETER GamePath
  Folder with the original SK.EXE. Defaults to STONEKEEP_GAME; when neither is set it is discovered from the launcher
  settings (game.source, then the imported install), the GOG registry entry and the usual GOG library folders.
.PARAMETER Run
  After a successful build, starts build\stage\stonekeep_launcher.exe detached and returns. The game is started by
  the launcher, never by this script.
.PARAMETER Clean
  Removes build\cmake\clang64, build\stage and the generation stamp first (so the C is regenerated too).
.PARAMETER Target
  all, game (stonekeep.exe) or launcher (stonekeep_launcher.exe).
.PARAMETER SkipLift
  Reuses src\recomp\gen as it is; SK.EXE is not needed.
.PARAMETER ForceLift
  Regenerates the C even when the stamp matches (the function catalog is rebuilt only if its own inputs changed).
.PARAMETER Configuration
  CMake build type: RelWithDebInfo (default), Release or Debug.
.PARAMETER Jobs
  Parallel build jobs; 0 lets Ninja decide.
.PARAMETER NoStage
  Leaves the outputs in build\cmake\clang64 (no build\stage, so -Run is unavailable).
.PARAMETER InstallDeps
  Installs the missing MSYS2 packages and Python modules instead of only printing the commands.
.EXAMPLE
  .\build.ps1
  .\build.ps1 -Run
  .\build.ps1 -GamePath "<folder with SK.EXE>" -Clean
#>
#Requires -Version 7.0
[CmdletBinding()]
param(
    [string]$GamePath = $env:STONEKEEP_GAME,
    [switch]$Run,
    [Alias('Rebuild')][switch]$Clean,
    [ValidateSet('all', 'game', 'launcher')][string]$Target = 'all',
    [Alias('NoLift')][switch]$SkipLift,
    [switch]$ForceLift,
    [ValidateSet('RelWithDebInfo', 'Release', 'Debug')][string]$Configuration = 'RelWithDebInfo',
    [int]$Jobs = 0,
    [switch]$NoStage,
    [switch]$InstallDeps
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$script:Root = (Resolve-Path -LiteralPath $PSScriptRoot).ProviderPath.TrimEnd('\')
$script:BuildRoot = Join-Path $script:Root 'build'
$script:BuildDir = Join-Path $script:BuildRoot 'cmake\clang64'
$script:StageDir = Join-Path $script:BuildRoot 'stage'
$script:StampFile = Join-Path $script:BuildRoot 'stamps\lift.stamp'
$script:CatalogStampFile = Join-Path $script:BuildRoot 'stamps\catalog.stamp'
$script:GenDir = Join-Path $script:Root 'src\recomp\gen'
$script:Msys = if ($env:MSYS2_ROOT) { $env:MSYS2_ROOT } else { 'C:\msys64' }
$script:MsysBin = Join-Path $script:Msys 'clang64\bin'
$script:Steps = [System.Collections.Generic.List[object]]::new()
$script:StepNote = ''
$script:LogPath = $null

$PacmanPackages = 'mingw-w64-clang-x86_64-toolchain mingw-w64-clang-x86_64-cmake mingw-w64-clang-x86_64-ninja mingw-w64-clang-x86_64-sdl3'
$PipArguments = @('-m', 'pip', 'install', '-r', 'tools\requirements.txt')

function Write-Step([string]$Text) { Write-Host "==> $Text" -ForegroundColor Cyan }
function Write-Note([string]$Text) { Write-Host "    $Text" }
function Write-Warn([string]$Text) { Write-Host "  [warn] $Text" -ForegroundColor Yellow }
function Set-StepNote([string]$Text) { $script:StepNote = $Text }

function Format-Duration([TimeSpan]$Span) {
    if ($Span.TotalMinutes -ge 1) { return '{0}m {1:00}s' -f [int]$Span.TotalMinutes, $Span.Seconds }
    return '{0:0.0}s' -f $Span.TotalSeconds
}

function Invoke-Step([string]$Name, [scriptblock]$Body) {
    Write-Step $Name
    $script:StepNote = ''
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $result = 'failed'
    try { & $Body; $result = 'ok' }
    finally {
        $watch.Stop()
        if ($result -eq 'ok' -and $script:StepNote -like 'skipped*') { $result = 'skipped' }
        $script:Steps.Add([pscustomobject]@{ Step = $Name; Result = $result; Time = $watch.Elapsed; Note = $script:StepNote })
    }
}

# Merges stderr into the host output so the transcript records native tool output; returns the exit code.
function Invoke-Logged([string]$Exe, [string[]]$Arguments) {
    $ErrorActionPreference = 'Continue'
    & $Exe @Arguments 2>&1 | ForEach-Object { Write-Host "$_" }
    return $LASTEXITCODE
}

function Start-BuildLog {
    $dir = Join-Path $script:BuildRoot 'logs\build'
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $last = 0
    foreach ($file in @(Get-ChildItem -LiteralPath $dir -Filter 'build_*.log')) {
        if ($file.Name -match '^build_(\d+)\.log$') { $last = [Math]::Max($last, [int]$Matches[1]) }
    }
    for ($number = $last + 1; $number -lt $last + 1000; $number++) {
        $candidate = Join-Path $dir ('build_{0:D3}.log' -f $number)
        try { [IO.File]::Open($candidate, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::Read).Dispose() }
        catch [IO.IOException] { continue }
        Start-Transcript -LiteralPath $candidate -Append -Force | Out-Null
        $script:LogPath = $candidate
        return
    }
    Write-Warn 'No free build log number; this run is not logged.'
}

function Stop-BuildLog {
    if (-not $script:LogPath) { return }
    try { Stop-Transcript | Out-Null } catch { }
}

function Read-Ini([string]$Path) {
    $ini = @{}
    $section = ''
    foreach ($line in [IO.File]::ReadAllLines($Path)) {
        $text = $line.Trim()
        if (-not $text -or $text.StartsWith(';') -or $text.StartsWith('#')) { continue }
        if ($text -match '^\[(.+)\]$') {
            $section = $Matches[1].Trim().ToLowerInvariant()
            if (-not $ini.ContainsKey($section)) { $ini[$section] = @{} }
            continue
        }
        $equals = $text.IndexOf('=')
        if ($equals -lt 1) { continue }
        if (-not $ini.ContainsKey($section)) { $ini[$section] = @{} }
        $ini[$section][$text.Substring(0, $equals).Trim().ToLowerInvariant()] = $text.Substring($equals + 1).Trim()
    }
    return $ini
}

function Get-IniValue($Ini, [string]$Section, [string]$Key) {
    if ($Ini.ContainsKey($Section) -and $Ini[$Section].ContainsKey($Key)) { return $Ini[$Section][$Key] }
    return $null
}

function Get-Sha256([string]$Path) {
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

# Line endings are normalized so a checkout with CRLF does not look like a changed lifter.
function Get-TextSha256([string]$Path) {
    $text = [IO.File]::ReadAllText($Path).Replace("`r`n", "`n")
    $bytes = [Text.Encoding]::UTF8.GetBytes($text)
    return ([BitConverter]::ToString([Security.Cryptography.SHA256]::HashData($bytes)) -replace '-', '').ToLowerInvariant()
}

function Get-StringSha256([string]$Text) {
    $bytes = [Text.Encoding]::UTF8.GetBytes($Text)
    return ([BitConverter]::ToString([Security.Cryptography.SHA256]::HashData($bytes)) -replace '-', '').ToLowerInvariant()
}

function Get-Fingerprint([string]$ExeSha256, [string[]]$RelativePaths) {
    $lines = [System.Collections.Generic.List[string]]::new()
    $lines.Add("exe:$ExeSha256")
    foreach ($relative in ($RelativePaths | Sort-Object -Unique)) {
        $lines.Add("$($relative.ToLowerInvariant()):$(Get-TextSha256 (Join-Path $script:Root $relative))")
    }
    return Get-StringSha256 ($lines -join "`n")
}

function Get-RelativeFiles([string]$Directory, [string]$Filter) {
    $full = Join-Path $script:Root $Directory
    if (-not (Test-Path -LiteralPath $full -PathType Container)) { return @() }
    $prefix = $script:Root + '\'
    return @(Get-ChildItem -LiteralPath $full -Filter $Filter -File -Recurse |
        Where-Object { $_.FullName -notmatch '\\__pycache__\\' } |
        ForEach-Object { $_.FullName.Substring($prefix.Length) })
}

# The catalog depends on the disassembler and the LE reader; the C additionally on the lifter and run_lift.py
# (which carries the OVERRIDES table).
function Get-CatalogInputs {
    $files = @(Get-RelativeFiles 'third_party\pcrecomp\tools\le' '*.py')
    $files += @(Get-RelativeFiles 'third_party\pcrecomp\tools\disasm' '*.py')
    $files += 'third_party\pcrecomp\UPSTREAM_COMMIT'
    return $files
}

function Get-LiftInputs {
    $files = @(Get-CatalogInputs)
    $files += @(Get-RelativeFiles 'third_party\pcrecomp\tools\lift' '*.py')
    $files += @(Get-RelativeFiles 'tools\stonekeep' '*')
    $files += 'tools\run_lift.py'
    return $files
}

function Read-Stamp {
    $stamp = @{}
    if (-not (Test-Path -LiteralPath $script:StampFile -PathType Leaf)) { return $stamp }
    foreach ($line in [IO.File]::ReadAllLines($script:StampFile)) {
        $equals = $line.IndexOf('=')
        if ($equals -gt 0) { $stamp[$line.Substring(0, $equals)] = $line.Substring($equals + 1) }
    }
    return $stamp
}

function Get-GeneratedCount {
    if (-not (Test-Path -LiteralPath $script:GenDir -PathType Container)) { return 0 }
    $files = @(Get-ChildItem -LiteralPath $script:GenDir -File | Where-Object { $_.Name -like 'recomp_*.c' -or $_.Name -eq 'image_data.c' })
    return $files.Count
}

# Anything removed by this script must be a strict descendant of <repo>\build.
function Resolve-RemovablePath([string]$Path) {
    if ([string]::IsNullOrWhiteSpace($Path) -or $Path.Trim() -in '.', '..') { throw "Refusing to remove '$Path'." }
    $full = [IO.Path]::GetFullPath($Path).TrimEnd('\')
    $buildPrefix = $script:BuildRoot + '\'
    if (-not $full.StartsWith($buildPrefix, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to remove '$full': it is not inside $script:BuildRoot."
    }
    $relative = $full.Substring($script:Root.Length + 1).Split('\')
    if ($relative | Where-Object { $_ -in '.git', '.claude', '.', '..', '' }) { throw "Refusing to remove '$full'." }
    foreach ($candidate in $script:BuildRoot, $full) {
        if ((Test-Path -LiteralPath $candidate) -and ((Get-Item -LiteralPath $candidate -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Refusing to remove '$full': a link is involved."
        }
    }
    return $full
}

function Remove-BuildOutput([string]$Path) {
    $full = Resolve-RemovablePath $Path
    if (Test-Path -LiteralPath $full) {
        Write-Note "removing $full"
        Remove-Item -LiteralPath $full -Recurse -Force
    }
}

function Find-Python {
    $launcher = Get-Command py -ErrorAction SilentlyContinue
    if ($launcher) { return @{ Exe = $launcher.Source; Args = @('-3') } }
    $python = Get-Command python -ErrorAction SilentlyContinue
    if ($python) { return @{ Exe = $python.Source; Args = @() } }
    return $null
}

function Test-PythonModules {
    $python = Find-Python
    if (-not $python) { return $false }
    & $python.Exe @($python.Args) -c 'import capstone, pefile' 2>$null | Out-Null
    return ($LASTEXITCODE -eq 0)
}

function Get-ToolchainProblems {
    $problems = @()
    if (-not (Test-Path -LiteralPath (Join-Path $script:Msys 'usr\bin\bash.exe'))) { return @("MSYS2 not found at $script:Msys") }
    foreach ($tool in 'clang.exe', 'clang++.exe', 'cmake.exe', 'ninja.exe', 'SDL3.dll') {
        if (-not (Test-Path -LiteralPath (Join-Path $script:MsysBin $tool))) { $problems += "missing $tool in $script:MsysBin" }
    }
    if (-not (Test-Path -LiteralPath (Join-Path $script:Msys 'clang64\lib\cmake\SDL3\SDL3Config.cmake'))) {
        $problems += 'SDL3 CMake package (mingw-w64-clang-x86_64-sdl3) not found'
    }
    return $problems
}

function Assert-Toolchain {
    $problems = @(Get-ToolchainProblems)
    if ($problems.Count -gt 0 -and $InstallDeps -and (Test-Path -LiteralPath (Join-Path $script:Msys 'usr\bin\bash.exe'))) {
        Write-Note 'installing MSYS2 packages'
        $env:MSYSTEM = 'CLANG64'
        $env:CHERE_INVOKING = '1'
        $code = Invoke-Logged (Join-Path $script:Msys 'usr\bin\bash.exe') @('-lc', "pacman -S --needed --noconfirm $PacmanPackages")
        if ($code -ne 0) { throw 'pacman failed' }
        $problems = @(Get-ToolchainProblems)
    }
    if ($problems.Count -eq 0) { return }
    $problems | ForEach-Object { Write-Host "  [miss] $_" -ForegroundColor Red }
    throw ("MSYS2 CLANG64 toolchain incomplete. Install MSYS2 (https://www.msys2.org), then in a MSYS2 CLANG64 shell run:`n" +
        "  pacman -S --needed $PacmanPackages`nor rerun with -InstallDeps.")
}

function Assert-Python {
    if (Test-PythonModules) { return }
    if ($InstallDeps) {
        $python = Find-Python
        if (-not $python) { throw 'Python 3 not found. Install it from https://www.python.org/downloads/ and rerun.' }
        Write-Note 'installing Python modules'
        $code = Invoke-Logged $python.Exe (@($python.Args) + $PipArguments)
        if ($code -ne 0) { throw 'pip install failed' }
        if (Test-PythonModules) { return }
    }
    throw "Python 3 with capstone and pefile is required to regenerate the recompilation. Run:`n  py -3 -m pip install -r tools\requirements.txt`nor rerun with -InstallDeps."
}

function Get-KnownExeHashes {
    $path = Join-Path $script:Root 'config\game_versions.ini'
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing $path" }
    $ini = Read-Ini $path
    $hashes = @($ini.Values | ForEach-Object { if ($_.ContainsKey('exe_sha256')) { $_['exe_sha256'].ToLowerInvariant() } })
    if ($hashes.Count -eq 0) { throw "$path lists no exe_sha256." }
    return @{ Hashes = $hashes; Ini = $ini }
}

function Get-DiscoveredSources {
    $sources = [System.Collections.Generic.List[string]]::new()
    $userData = Join-Path $env:LOCALAPPDATA 'Stonekeep Recompiled'
    $settings = Join-Path $userData 'settings.ini'
    if (Test-Path -LiteralPath $settings -PathType Leaf) {
        $ini = Read-Ini $settings
        foreach ($key in 'source', 'path') {
            $value = Get-IniValue $ini 'game' $key
            if ($value) { $sources.Add($value.Trim('"')) }
        }
    }
    $known = Get-KnownExeHashes
    foreach ($section in $known.Ini.Values) {
        if ($section.ContainsKey('game_id')) {
            foreach ($hive in 'HKLM:\SOFTWARE\WOW6432Node\GOG.com\Games', 'HKLM:\SOFTWARE\GOG.com\Games') {
                $item = Get-ItemProperty -LiteralPath (Join-Path $hive $section['game_id']) -ErrorAction SilentlyContinue
                if ($item -and $item.PSObject.Properties['PATH']) { $sources.Add([string]$item.PATH) }
            }
        }
    }
    $libraries = @('GOG Games', 'GOG Galaxy\Games', 'Games', 'Program Files (x86)\GOG Galaxy\Games', 'Program Files\GOG Galaxy\Games')
    foreach ($drive in [IO.DriveInfo]::GetDrives() | Where-Object { $_.DriveType -eq 'Fixed' -and $_.IsReady }) {
        foreach ($library in $libraries) { $sources.Add((Join-Path $drive.RootDirectory.FullName "$library\Stonekeep")) }
    }
    $sources.Add((Join-Path $userData 'install'))
    return $sources
}

function Resolve-Original {
    $known = Get-KnownExeHashes
    $explicit = -not [string]::IsNullOrWhiteSpace($GamePath)
    $sources = if ($explicit) { @($GamePath) } else { @(Get-DiscoveredSources) }
    $rejected = @()
    foreach ($source in $sources) {
        foreach ($exe in @(Get-ExeCandidates $source)) {
            $hash = Get-Sha256 $exe
            if ($known.Hashes -contains $hash) {
                return @{ Dir = (Get-InstallRoot $exe); Exe = $exe; Sha256 = $hash; Known = $known; Source = $(if ($explicit) { 'GamePath/STONEKEEP_GAME' } else { 'discovered' }) }
            }
            $rejected += "$exe (SHA-256 $hash)"
        }
    }
    if ($explicit -and -not $rejected) { throw "SK.EXE not found in '$GamePath'." }
    $message = "No supported SK.EXE found. Expected SHA-256 $($known.Hashes -join ', ') (config\game_versions.ini)."
    if ($rejected) { $message += "`nUnsupported: $($rejected -join '; ')" }
    else { $message += "`nPass -GamePath <folder with SK.EXE> or set STONEKEEP_GAME." }
    throw $message
}

function Get-ExeCandidates([string]$Folder) {
    if (-not $Folder) { return @() }
    $path = $Folder.Trim()
    if (Test-Path -LiteralPath $path -PathType Leaf) { $path = Split-Path -Parent $path }
    return @('SK.EXE', 'PATCH\SK_V12.EXE' | ForEach-Object { Join-Path $path $_ } |
        Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | ForEach-Object { (Get-Item -LiteralPath $_).FullName })
}

function Get-InstallRoot([string]$Exe) {
    $dir = Split-Path -Parent $Exe
    if ((Split-Path -Leaf $dir) -ieq 'PATCH') { return Split-Path -Parent $dir }
    return $dir
}

function Test-KeyFile([string]$Root, [string]$Entry) {
    $part = $Entry.Split('|')
    $path = Join-Path $Root $part[0].Replace('/', '\')
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { return $false }
    if ((Get-Item -LiteralPath $path).Length -ne [int64]$part[1]) { return $false }
    return (-not $part[2]) -or ((Get-Sha256 $path) -ieq $part[2])
}

# Shared executables are told apart by their data, as sk::ValidateSource does; only the identified edition is judged.
function Test-OriginalInstall($Original) {
    $root = $Original.Dir
    $editions = @($Original.Known.Ini.GetEnumerator() | Where-Object {
        $_.Value['exe_sha256'] -ieq $Original.Sha256 -and $_.Value['supported'] -ne '0' -and $_.Value.ContainsKey('required') })
    $prepared = Join-Path $root 'install.ini'
    $installed = if (Test-Path -LiteralPath $prepared -PathType Leaf) { Get-IniValue (Read-Ini $prepared) 'install' 'name' } else { $null }
    $best = $null
    $bestScore = 0
    foreach ($edition in $editions) {
        $keys = @($edition.Value['key_files'].Split(';') | Where-Object { $_ })
        $score = 0
        foreach ($key in $keys) { if (Test-KeyFile $root $key) { $score += $(if ($key -eq $keys[0]) { 1 } else { 2 }) } }
        if ($installed -and "$($edition.Value['name']) v$($edition.Value['version'])" -ieq $installed) { $score += 0.5 }
        if ($score -gt $bestScore) { $best = $edition; $bestScore = $score }
    }
    $result = @{ Edition = $null; Kind = $(if ($installed) { 'prepared' } else { 'original' }); Problems = @() }
    if (-not $best) {
        $result.Problems = @("The data in $root matches none of the supported editions that use this SK.EXE ($(($editions | ForEach-Object { $_.Value['name'] }) -join ', ')).")
        return $result
    }
    $result.Edition = $best.Key
    $name = $best.Value['name']
    $missing = @($best.Value['required'].Split('|') | Where-Object { -not (Test-Path -LiteralPath (Join-Path $root $_.Replace('/', '\'))) })
    $differs = @($best.Value['key_files'].Split(';') | Where-Object { $_ } | Where-Object { $_.Split('|')[0] -notin $missing } |
        Where-Object { -not (Test-KeyFile $root $_) } | ForEach-Object { $_.Split('|')[0] })
    if ($missing) { $result.Problems += "$name is incomplete: $($missing -join ', ') missing from $root. Copy them from the original game folder, or import it again with the launcher." }
    if ($differs) { $result.Problems += "$name has files that differ from the supported release: $($differs -join ', ') in $root." }
    return $result
}

function Show-Original($Original) {
    Write-Note "SK.EXE:  $($Original.Exe) ($($Original.Source))"
    Write-Note "SHA-256: $($Original.Sha256) (supported)"
    foreach ($problem in (Test-OriginalInstall $Original).Problems) { Write-Warn $problem }
}

function Test-LiftCurrent([string]$Fingerprint) {
    $stamp = Read-Stamp
    return ($stamp.ContainsKey('fingerprint') -and $stamp['fingerprint'] -eq $Fingerprint -and
        $stamp.ContainsKey('files') -and $stamp['files'] -eq [string](Get-GeneratedCount) -and
        (Test-Path -LiteralPath (Join-Path $script:GenDir 'recomp_dispatch.c') -PathType Leaf))
}

function Invoke-Lift($Original) {
    $fingerprint = Get-Fingerprint $Original.Sha256 (Get-LiftInputs)
    $catalog = Get-Fingerprint $Original.Sha256 (Get-CatalogInputs)
    $stamp = Read-Stamp
    $catalogFile = Join-Path $script:BuildRoot 'analysis\sk_funcs.json'
    $catalogStamp = if (Test-Path -LiteralPath $script:CatalogStampFile -PathType Leaf) { [IO.File]::ReadAllText($script:CatalogStampFile).Trim() } else { '' }
    $rebuildCatalog = -not (Test-Path -LiteralPath $catalogFile) -or $catalogStamp -ne $catalog

    if (-not $ForceLift -and (Test-LiftCurrent $fingerprint)) {
        Set-StepNote "skipped: generated code is current ($($stamp['files']) files, stamp matches)"
        Write-Note $script:StepNote
        return
    }
    Assert-Python
    Remove-BuildOutput $script:StampFile
    $python = Find-Python
    $env:PYTHONUNBUFFERED = '1'
    $env:PYTHONIOENCODING = 'utf-8'
    $arguments = @($python.Args) + @((Join-Path $script:Root 'tools\run_lift.py'), '--exe', $Original.Exe)
    if ($rebuildCatalog) { $arguments += '--force' }
    $code = Invoke-Logged $python.Exe $arguments
    if ($code -ne 0) { throw "run_lift.py failed (exit $code)" }
    if (-not (Test-Path -LiteralPath (Join-Path $script:GenDir 'recomp_dispatch.c'))) { throw 'run_lift.py did not produce recomp_dispatch.c' }

    $count = Get-GeneratedCount
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $script:StampFile) | Out-Null
    [IO.File]::WriteAllLines($script:StampFile, @(
            "fingerprint=$fingerprint", "files=$count",
            "sk_sha256=$($Original.Sha256)", "generated=$((Get-Date).ToUniversalTime().ToString('o'))"))
    [IO.File]::WriteAllText($script:CatalogStampFile, $catalog)
    Set-StepNote "$count generated files"
}

function Test-Configured {
    $cache = Join-Path $script:BuildDir 'CMakeCache.txt'
    if (-not ((Test-Path -LiteralPath (Join-Path $script:BuildDir 'build.ninja')) -and (Test-Path -LiteralPath $cache))) { return $false }
    $game = if ($Target -eq 'launcher') { 'OFF' } else { 'ON' }
    $launcher = if ($Target -eq 'game') { 'OFF' } else { 'ON' }
    foreach ($entry in "CMAKE_BUILD_TYPE:STRING=$Configuration", "STONEKEEP_BUILD_GAME:BOOL=$game", "STONEKEEP_BUILD_LAUNCHER:BOOL=$launcher") {
        if (-not (Select-String -LiteralPath $cache -SimpleMatch $entry -Quiet)) { return $false }
    }
    return $true
}

function Invoke-Configure {
    if (Test-Configured) { Set-StepNote 'skipped: build directory already configured'; Write-Note $script:StepNote; return }
    $game = if ($Target -eq 'launcher') { 'OFF' } else { 'ON' }
    $launcher = if ($Target -eq 'game') { 'OFF' } else { 'ON' }
    $code = Invoke-Logged 'cmake' @('-S', $script:Root, '--preset', 'windows-clang64', "-DCMAKE_BUILD_TYPE=$Configuration",
        "-DSTONEKEEP_BUILD_GAME=$game", "-DSTONEKEEP_BUILD_LAUNCHER=$launcher")
    if ($code -ne 0) { throw 'CMake configure failed' }
}

function Get-Targets {
    switch ($Target) {
        'game' { return @('stonekeep') }
        'launcher' { return @('stonekeep_launcher') }
        default { return @('stonekeep', 'stonekeep_launcher') }
    }
}

function Invoke-Compile {
    $arguments = @('--build', $script:BuildDir, '--target') + (Get-Targets)
    if ($Jobs -gt 0) { $arguments += @('--parallel', [string]$Jobs) }
    $code = Invoke-Logged 'cmake' $arguments
    if ($code -ne 0) { throw 'Build failed' }
    foreach ($targetName in Get-Targets) {
        $exe = Join-Path $script:BuildDir "$targetName.exe"
        if (-not (Test-Path -LiteralPath $exe)) { throw "Missing $exe" }
    }
}

function Get-ImportedDlls([string]$Exe, [string]$Objdump) {
    foreach ($line in & $Objdump -p $Exe) { if ($line -match 'DLL Name:\s*(\S+)') { $Matches[1] } }
}

# The DLLs the executables load from the MSYS2 bin directory, directly or through one another.
function Get-RuntimeDlls([string[]]$Executables) {
    $baseline = 'SDL3.dll', 'libc++.dll', 'libunwind.dll', 'libwinpthread-1.dll'
    $found = [ordered]@{}
    foreach ($name in $baseline) {
        if (Test-Path -LiteralPath (Join-Path $script:MsysBin $name)) { $found[$name.ToLowerInvariant()] = Join-Path $script:MsysBin $name }
    }
    $objdump = Join-Path $script:MsysBin 'llvm-objdump.exe'
    if (-not (Test-Path -LiteralPath $objdump)) {
        Write-Warn 'llvm-objdump.exe not found; staging only the standard runtime DLLs.'
        return $found.Values
    }
    $queue = [System.Collections.Generic.Queue[string]]::new()
    $Executables | ForEach-Object { $queue.Enqueue($_) }
    foreach ($path in @($found.Values)) { $queue.Enqueue($path) }
    $visited = @{}
    while ($queue.Count -gt 0) {
        $current = $queue.Dequeue()
        if ($visited.ContainsKey($current)) { continue }
        $visited[$current] = $true
        foreach ($name in Get-ImportedDlls $current $objdump) {
            $candidate = Join-Path $script:MsysBin $name
            if (Test-Path -LiteralPath $candidate -PathType Leaf) {
                $found[$name.ToLowerInvariant()] = $candidate
                $queue.Enqueue($candidate)
            }
        }
    }
    return $found.Values
}

function Copy-IfChanged([string]$Source, [string]$Destination) {
    $item = Get-Item -LiteralPath $Source
    if (Test-Path -LiteralPath $Destination -PathType Leaf) {
        $existing = Get-Item -LiteralPath $Destination
        if ($existing.Length -eq $item.Length -and (Get-Sha256 $Destination) -eq (Get-Sha256 $Source)) { return $false }
    }
    Copy-Item -LiteralPath $Source -Destination $Destination -Force
    return $true
}

function Assert-NotRunning {
    $prefixes = @($script:StageDir, $script:BuildDir) | ForEach-Object { $_ + '\' }
    $running = @(Get-Process -Name 'stonekeep', 'stonekeep_launcher' -ErrorAction SilentlyContinue | Where-Object {
            $path = $null
            try { $path = $_.Path } catch { }
            $path -and ($prefixes | Where-Object { $path.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) })
        })
    if ($running.Count -gt 0) { throw "Close $($running.ProcessName -join ', ') (PID $($running.Id -join ', ')) before building: its files are in use." }
}

# The DLLs this build produces itself (FluidSynth, built from its pinned source).
function Get-BuiltDlls {
    Get-ChildItem -LiteralPath $script:BuildDir -Filter 'libfluidsynth*.dll' -File | ForEach-Object { $_.FullName }
}

# The Enhanced music's SoundFont and the licences of what ships with it, fetched and checked by tools\fetch-soundfont.ps1.
function Get-MusicFiles {
    $folder = Join-Path $script:Root 'third_party\soundfont'
    & (Join-Path $script:Root 'tools\fetch-soundfont.ps1')
    @{ Source = Join-Path $folder 'GeneralUser-GS.sf2'; Destination = 'soundfonts\GeneralUser-GS.sf2' }
    foreach ($license in Get-ChildItem -LiteralPath (Join-Path $script:Root 'packaging\licenses') -File) {
        @{ Source = $license.FullName; Destination = "licenses\$($license.Name)" }
    }
    @{ Source = Join-Path $folder 'LICENSE-GeneralUser-GS.txt'; Destination = 'licenses\GeneralUser-GS-License.txt' }
}

function Invoke-Stage {
    New-Item -ItemType Directory -Force -Path $script:StageDir | Out-Null
    $executables = @(Get-Targets | ForEach-Object { Join-Path $script:BuildDir "$_.exe" })
    $copied = 0
    $current = 0
    foreach ($source in $executables + @(Get-RuntimeDlls $executables) + @(Get-BuiltDlls)) {
        if (Copy-IfChanged $source (Join-Path $script:StageDir (Split-Path -Leaf $source))) { $copied++ } else { $current++ }
    }
    foreach ($file in @(Get-MusicFiles)) {
        $destination = Join-Path $script:StageDir $file.Destination
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $destination) | Out-Null
        if (Copy-IfChanged $file.Source $destination) { $copied++ } else { $current++ }
    }
    Set-StepNote "$copied copied, $current already current"
    Write-Note "$($script:StepNote) in $script:StageDir"
}

function Show-Summary([string]$Outcome, [TimeSpan]$Total) {
    Write-Host ''
    Write-Host "Summary ($Outcome, total $(Format-Duration $Total))" -ForegroundColor Cyan
    foreach ($step in $script:Steps) {
        $line = '  {0,-26} {1,-8} {2,8}' -f $step.Step, $step.Result, (Format-Duration $step.Time)
        if ($step.Note) { $line += "  $($step.Note)" }
        Write-Host $line
    }
}

$total = [Diagnostics.Stopwatch]::StartNew()
$exitCode = 0
$location = Get-Location
try {
    Set-Location -LiteralPath $script:Root
    Start-BuildLog
    Write-Host "Build log:     $script:LogPath"
    Write-Host "Configuration: $Configuration, target $Target"
    Write-Host "Started:       $((Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))"

    if ($Run -and $NoStage) { throw '-Run starts the staged launcher; it cannot be combined with -NoStage.' }
    if ($Run -and $Target -eq 'game') { throw '-Run starts the launcher; use -Target all or launcher.' }
    if ($SkipLift -and $ForceLift) { throw '-SkipLift and -ForceLift contradict each other.' }

    $env:PATH = "$script:MsysBin;$env:PATH"
    $env:MSYSTEM = 'CLANG64'
    $needsLift = $Target -ne 'launcher'

    Invoke-Step 'Toolchain' { Assert-Toolchain; Write-Note "MSYS2 CLANG64 at $script:Msys" }

    if ($Clean) {
        Invoke-Step 'Clean' {
            Remove-BuildOutput $script:BuildDir
            Remove-BuildOutput $script:StageDir
            Remove-BuildOutput $script:StampFile
        }
    }

    if ($needsLift) {
        if ($SkipLift) {
            Invoke-Step 'Original files' {
                if (-not (Test-Path -LiteralPath (Join-Path $script:GenDir 'recomp_dispatch.c'))) {
                    throw 'src\recomp\gen is missing; run without -SkipLift.'
                }
                Set-StepNote 'skipped: -SkipLift'
            }
            Invoke-Step 'Generate recompilation' { Set-StepNote 'skipped: -SkipLift'; Write-Note $script:StepNote }
        }
        else {
            Invoke-Step 'Original files' { $script:Original = Resolve-Original; Show-Original $script:Original }
            Invoke-Step 'Generate recompilation' { Invoke-Lift $script:Original }
        }
    }

    Assert-NotRunning
    Invoke-Step 'Configure' { Invoke-Configure }
    Invoke-Step "Build ($((Get-Targets) -join ', '))" { Invoke-Compile }
    if ($NoStage) { Write-Note "outputs in $script:BuildDir" }
    else { Invoke-Step 'Stage' { Invoke-Stage } }

    $outputDir = if ($NoStage) { $script:BuildDir } else { $script:StageDir }
    Show-Summary 'success' $total.Elapsed
    foreach ($targetName in Get-Targets) { Write-Host "Output:  $(Join-Path $outputDir "$targetName.exe")" -ForegroundColor Green }
    Write-Host "Log:     $script:LogPath"

    if ($Run) {
        $launcher = Join-Path $script:StageDir 'stonekeep_launcher.exe'
        $process = Start-Process -FilePath $launcher -WorkingDirectory $script:StageDir -PassThru
        Write-Host "Started: $launcher (PID $($process.Id))" -ForegroundColor Green
    }
}
catch {
    $exitCode = 1
    Show-Summary 'failed' $total.Elapsed
    Write-Host "error: $($_.Exception.Message)" -ForegroundColor Red
    if ($script:LogPath) { Write-Host "Log:   $script:LogPath" }
}
finally {
    Set-Location -LiteralPath $location.Path
    Stop-BuildLog
}
exit $exitCode
