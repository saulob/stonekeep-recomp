<#
.SYNOPSIS
  Builds Stonekeep Recompiled incrementally from the user's own SK.EXE (MSYS2 CLANG64, CMake + Ninja). -Run starts stonekeep.exe.
.DESCRIPTION
  Finds and verifies the original SK.EXE, regenerates src\recomp\gen only when SK.EXE or the lifter changed
  (build\stamps\lift.stamp), configures CMake only when needed, lets Ninja rebuild what is stale, and stages the
  executable with the MSYS2 runtime DLLs it loads. No game data is ever copied there.
  Each run writes one log, build\logs\build\build_NNN.log (next number, never reused). The game's own run log is
  build\logs\stonekeep_NNN.log.
.PARAMETER GamePath
  Folder with the original SK.EXE. Defaults to STONEKEEP_GAME; when neither is set it is discovered from the launcher
  settings (game.source, user\stonekeep.ini in the repository, then the previous version's settings), the editions already prepared
  under game\prepared, the GOG registry entry, the usual GOG library folders and the previous version's install folders.
.PARAMETER Run
  After a successful build, starts the staged stonekeep.exe (the launcher is part of that program), waits for it and
  exits with its exit code.
.PARAMETER Clean
  Removes only the CMake build directory of the selected configuration, then builds it again. The generated C, the stage,
  game\prepared, user and the logs are kept.
.PARAMETER SkipLift
  Reuses src\recomp\gen as it is; SK.EXE is not needed.
.PARAMETER ForceLift
  Regenerates the C even when the stamp matches (the function catalog is rebuilt only if its own inputs changed).
.PARAMETER Configuration
  RelWithDebInfo (default, build\cmake\clang64), Release (build\cmake\clang64-release) or Debug (build\cmake\clang64-debug).
.PARAMETER Jobs
  Parallel build jobs; 0 lets Ninja decide.
.PARAMETER NoStage
  Leaves the outputs in the build directory (no stage, so -Run is unavailable).
.PARAMETER InstallDeps
  Installs the missing MSYS2 packages and Python modules instead of only printing the commands.
.EXAMPLE
  .\tools\build.ps1
  .\tools\build.ps1 -Run
  .\tools\build.ps1 -GamePath "<folder with SK.EXE>"
#>
#Requires -Version 7.0
[CmdletBinding()]
param(
    [string]$GamePath = $env:STONEKEEP_GAME,
    [switch]$Run,
    [Alias('Rebuild')][switch]$Clean,
    [Alias('NoLift')][switch]$SkipLift,
    [switch]$ForceLift,
    [ValidateSet('RelWithDebInfo', 'Release', 'Debug')][string]$Configuration = 'RelWithDebInfo',
    [int]$Jobs = 0,
    [switch]$NoStage,
    [switch]$InstallDeps
)

. (Join-Path $PSScriptRoot '_common.ps1')

$script:Root = $script:RepoRoot
$script:BuildRoot = Join-Path $script:Root 'build'
$script:ConfigSuffix = switch ($Configuration) { 'Release' { '-release' } 'Debug' { '-debug' } default { '' } }
$script:BuildDir = Join-Path $script:BuildRoot "cmake\clang64$script:ConfigSuffix"
$script:StageDir = Join-Path $script:BuildRoot "stage$script:ConfigSuffix"
$script:StampFile = Join-Path $script:BuildRoot 'stamps\lift.stamp'
$script:CatalogStampFile = Join-Path $script:BuildRoot 'stamps\catalog.stamp'
$script:GenDir = Join-Path $script:Root 'src\recomp\gen'
$script:Msys = if (Get-Msys2Root) { Get-Msys2Root } else { 'C:\msys64' }
$script:MsysBin = Join-Path $script:Msys 'clang64\bin'
$script:Steps = [System.Collections.Generic.List[object]]::new()
$script:StepNote = ''
$script:Fingerprint = ''
$script:DiscoveryDepth = 5
$script:DiscoveryFolders = 20000

$PacmanPackages = 'mingw-w64-clang-x86_64-toolchain mingw-w64-clang-x86_64-cmake mingw-w64-clang-x86_64-ninja mingw-w64-clang-x86_64-sdl3'
$PipArguments = @('-m', 'pip', 'install', '-r', (Join-Path $script:Root 'tools\requirements.txt'))

function Set-StepNote([string]$Text) { $script:StepNote = $Text }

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

# Anything removed by this script must be a strict descendant of <repo>\build\cmake or the lift stamp folder.
function Resolve-RemovablePath([string]$Path) {
    if ([string]::IsNullOrWhiteSpace($Path) -or $Path.Trim() -in '.', '..') { throw "Refusing to remove '$Path'." }
    $full = [IO.Path]::GetFullPath($Path).TrimEnd('\')
    $allowed = @((Join-Path $script:BuildRoot 'cmake'), (Join-Path $script:BuildRoot 'stamps')) | ForEach-Object { $_ + '\' }
    if (-not ($allowed | Where-Object { $full.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) })) {
        throw "Refusing to remove '$full': it is not inside $script:BuildRoot\cmake or $script:BuildRoot\stamps."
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

# A release's own executable, then the official 1.2 one where it keeps it (also_exe = path|size|sha256;...).
function Get-CatalogExecutables($Section) {
    $hashes = @()
    if ($Section.ContainsKey('exe_sha256')) { $hashes += $Section['exe_sha256'].ToLowerInvariant() }
    if ($Section.ContainsKey('also_exe')) {
        foreach ($entry in $Section['also_exe'].Split(';')) {
            $part = $entry.Split('|')
            if ($part.Count -ge 3 -and $part[2].Trim()) { $hashes += $part[2].Trim().ToLowerInvariant() }
        }
    }
    return $hashes
}

function Get-KnownExeHashes {
    $path = Join-Path $script:Root 'config\game_versions.ini'
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing $path" }
    $ini = Read-Ini $path
    # Only the executable whose code the port recompiles (code_sha256) can be lifted; a release's own executable and the
    # releases this port does not run are named so a rejected executable is explained.
    $supported = @($ini.Values | Where-Object { $_.ContainsKey('exe_sha256') -and $_['supported'] -ne '0' })
    $hashes = @($supported | ForEach-Object { if ($_.ContainsKey('code_sha256')) { $_['code_sha256'].ToLowerInvariant() } else { $_['exe_sha256'].ToLowerInvariant() } } |
        Select-Object -Unique)
    $unsupported = @{}
    foreach ($section in $supported) {
        foreach ($hash in (Get-CatalogExecutables $section)) {
            if ($hashes -notcontains $hash -and -not $unsupported.ContainsKey($hash)) {
                $unsupported[$hash] = "$($section['name']) identified; the recompilation is lifted from the official 1.2 executable (SK.EXE of GOG.com English, or PATCH\SK_V12.EXE)"
            }
        }
    }
    foreach ($section in $ini.Values) {
        if ($section.ContainsKey('exe_sha256') -and $section['supported'] -eq '0' -and $hashes -notcontains $section['exe_sha256'].ToLowerInvariant()) {
            $unsupported[$section['exe_sha256'].ToLowerInvariant()] = "$($section['name']): not supported by this port"
        }
    }
    if ($hashes.Count -eq 0) { throw "$path lists no exe_sha256." }
    return @{ Hashes = $hashes; Ini = $ini; Unsupported = $unsupported }
}

# Where the port keeps its data in development (src\core\paths.cpp): game\prepared and user\ in the repository, unless
# STONEKEEP_PORTABLE_DIR, STONEKEEP_GAME_DIR or STONEKEEP_USER_DIR say otherwise. A clean never touches them.
function Get-DataLayout {
    $portable = $env:STONEKEEP_PORTABLE_DIR
    $root = if ($portable) { $portable } else { $script:Root }
    $user = if ($env:STONEKEEP_USER_DIR) { $env:STONEKEEP_USER_DIR } else { Join-Path $root 'user' }
    $game = if ($env:STONEKEEP_GAME_DIR) { $env:STONEKEEP_GAME_DIR } else { Join-Path $root 'game\prepared' }
    return @{ Root = $root; User = $user; Prepared = $game; Settings = (Join-Path $user 'stonekeep.ini') }
}

function Get-DiscoveredSources {
    $sources = [System.Collections.Generic.List[string]]::new()
    $layout = Get-DataLayout
    foreach ($settings in @($layout.Settings)) {
        if ($settings -and (Test-Path -LiteralPath $settings -PathType Leaf)) {
            $ini = Read-Ini $settings
            foreach ($key in 'source', 'path') {
                $value = Get-IniValue $ini 'game' $key
                if ($value) { $sources.Add($value.Trim('"')) }
            }
        }
    }
    foreach ($edition in @(Get-ChildItem -LiteralPath $layout.Prepared -Directory -ErrorAction SilentlyContinue)) { $sources.Add($edition.FullName) }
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
    return $sources
}

function Resolve-Original {
    $known = Get-KnownExeHashes
    $explicit = -not [string]::IsNullOrWhiteSpace($GamePath)
    $sources = if ($explicit) { @($GamePath) } else { @(Get-DiscoveredSources) }
    $rejected = @()
    $seen = @{}
    $fallback = $null
    foreach ($source in $sources) {
        if (-not $source) { continue }
        $limit = $source.Trim()
        if (Test-Path -LiteralPath $limit -PathType Leaf) { $limit = Split-Path -Parent $limit }
        foreach ($exe in @(Get-ExeCandidates $source)) {
            $hash = Get-Sha256 $exe
            if ($known.Hashes -notcontains $hash) {
                $rejected += "$exe (SHA-256 $hash$(if ($known.Unsupported.ContainsKey($hash)) { ', ' + $known.Unsupported[$hash] }))"
                continue
            }
            $dir = Get-InstallRoot $exe
            if ($seen.ContainsKey((Get-PathKey $dir))) { continue }
            $seen[(Get-PathKey $dir)] = $true
            $original = @{ Dir = $dir; Exe = $exe; Sha256 = $hash; Known = $known; Cd = (Get-CdRoot $dir $limit)
                           Source = $(if ($explicit) { 'GamePath/STONEKEEP_GAME' } else { 'discovered' }) }
            if ((Test-OriginalInstall $original).Problems.Count -eq 0) { return $original }
            if (-not $fallback) { $fallback = $original }
        }
    }
    if ($fallback) { return $fallback }
    if ($explicit -and -not $rejected) { throw "No SK.EXE or PATCH\SK_V12.EXE in '$GamePath' or its subfolders (up to $script:DiscoveryDepth levels)." }
    $message = "No supported SK.EXE found. Expected SHA-256 $($known.Hashes -join ', ') (config\game_versions.ini)."
    if ($rejected) { $message += "`nUnsupported: $($rejected -join '; ')" }
    else { $message += "`nPass -GamePath <folder with SK.EXE> or set STONEKEEP_GAME." }
    throw $message
}

function Get-PathKey([string]$Path) { return [IO.Path]::GetFullPath($Path).TrimEnd('\', '/').ToLowerInvariant() }

function Test-InsideFolder([string]$Path, [string]$Folder) {
    $key = Get-PathKey $Path
    $base = Get-PathKey $Folder
    return $key -eq $base -or $key.StartsWith($base + '\')
}

# The folders of a selection as sk::DiscoverInstallations walks them: five levels, never outside the folder (a link is
# followed only when it leads inside it), nothing visited twice, bounded.
function Get-SearchFolders([string]$Folder) {
    $root = [IO.Path]::GetFullPath($Folder).TrimEnd('\', '/')
    $visited = [System.Collections.Generic.HashSet[string]]::new()
    [void]$visited.Add((Get-PathKey $root))
    $pending = [System.Collections.Generic.Queue[object]]::new()
    $pending.Enqueue(@($root, 0))
    $result = [System.Collections.Generic.List[string]]::new()
    while ($pending.Count -gt 0 -and $result.Count -lt $script:DiscoveryFolders) {
        $item = $pending.Dequeue()
        $result.Add($item[0])
        if ($item[1] -ge $script:DiscoveryDepth) { continue }
        $children = try { @([IO.DirectoryInfo]::new($item[0]).GetDirectories() | Sort-Object Name) } catch { @() }
        foreach ($child in $children) {
            $path = $child.FullName
            if ($child.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                $linked = try { $child.ResolveLinkTarget($true) } catch { $null }
                if (-not $linked -or -not (Test-InsideFolder $linked.FullName $root)) { continue }
                $path = $linked.FullName
            }
            if ($visited.Add((Get-PathKey $path))) { $pending.Enqueue(@($path, ($item[1] + 1))) }
        }
    }
    return $result.ToArray()
}

# SK.EXE anywhere in the selection, and SK_V12.EXE where Interplay's patch puts it (a PATCH folder), shallowest first.
function Get-ExeCandidates([string]$Folder) {
    if (-not $Folder) { return @() }
    $path = $Folder.Trim()
    if (Test-Path -LiteralPath $path -PathType Leaf) { $path = Split-Path -Parent $path }
    if (-not (Test-Path -LiteralPath $path -PathType Container)) { return @() }
    $found = [System.Collections.Generic.List[string]]::new()
    foreach ($dir in (Get-SearchFolders $path)) {
        $files = try { @([IO.DirectoryInfo]::new($dir).GetFiles()) } catch { @() }
        foreach ($file in $files) {
            $name = $file.Name.ToLowerInvariant()
            if ($name -eq 'sk.exe') { $found.Add($file.FullName) }
            elseif ($name -eq 'sk_v12.exe' -and (Split-Path -Leaf $dir) -ieq 'PATCH' -and (Test-InsideFolder (Split-Path -Parent $dir) $path)) { $found.Add($file.FullName) }
        }
    }
    return $found.ToArray()
}

function Get-InstallRoot([string]$Exe) {
    $dir = Split-Path -Parent $Exe
    $leaf = Split-Path -Leaf $dir
    if ((Split-Path -Leaf $Exe) -ieq 'SK_V12.EXE' -and $leaf -ieq 'PATCH') { return Split-Path -Parent $dir }
    # A localized executable of the CD (CD\DATA\SK.EXE): the install is the folder that holds the CD.
    if ($leaf -ieq 'DATA' -and (Split-Path -Leaf (Split-Path -Parent $dir)) -ieq 'CD') { return Split-Path -Parent (Split-Path -Parent $dir) }
    return $dir
}

# The CD's folder: CD beside the executable, or in a folder above it inside the selection, the first one that has DATA.
function Get-CdRoot([string]$Root, [string]$Limit) {
    $folders = @()
    $folder = $Root
    while ($folder -and (Test-InsideFolder $folder $Limit)) {
        $cd = Get-ChildItem -LiteralPath $folder -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -ieq 'CD' } | Select-Object -First 1
        if ($cd) { $folders += $cd.FullName }
        $parent = Split-Path -Parent $folder
        if (-not $parent -or $parent -eq $folder) { break }
        $folder = $parent
    }
    foreach ($cd in $folders) {
        if (Get-ChildItem -LiteralPath $cd -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -ieq 'DATA' }) { return $cd }
    }
    if ($folders.Count -gt 0) { return $folders[0] }
    return (Join-Path $Root 'CD')
}

# Catalog entries that start with CD/ live in the CD's folder, which is not always inside the install's.
function Resolve-EntryPath([string]$Root, [string]$Cd, [string]$Entry) {
    $relative = $Entry.Replace('/', '\')
    if ($Cd -and $relative -imatch '^CD(\\|$)') { return Join-Path $Cd $relative.Substring([Math]::Min(3, $relative.Length)) }
    return Join-Path $Root $relative
}

function Test-KeyFile([string]$Root, [string]$Entry, [string]$Cd = '') {
    $part = $Entry.Split('|')
    $path = Resolve-EntryPath $Root $Cd $part[0]
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { return $false }
    if ((Get-Item -LiteralPath $path).Length -ne [int64]$part[1]) { return $false }
    return (-not $part[2]) -or ((Get-Sha256 $path) -ieq $part[2])
}

# Shared executables are told apart by their data, as sk::ValidateRoots does; only the identified edition is judged.
function Test-OriginalInstall($Original) {
    $root = $Original.Dir
    $cd = if ($Original.ContainsKey('Cd')) { $Original.Cd } else { '' }
    $editions = @($Original.Known.Ini.GetEnumerator() | Where-Object {
        $_.Value['supported'] -ne '0' -and $_.Value.ContainsKey('required') -and (Get-CatalogExecutables $_.Value) -contains $Original.Sha256.ToLowerInvariant() })
    $prepared = Join-Path $root 'install.ini'
    $installed = if (Test-Path -LiteralPath $prepared -PathType Leaf) { Get-IniValue (Read-Ini $prepared) 'install' 'name' } else { $null }
    $best = $null
    $bestScore = 0
    $variants = @($editions | Where-Object {
        $_.Value['variant_of'] -and $_.Value['variant_marker'] -and (Test-KeyFile $root $_.Value['variant_marker'] $cd) })
    foreach ($edition in $editions) {
        if ($edition.Value['variant_of'] -and $edition -notin $variants) { continue }
        if ($variants | Where-Object { $_.Value['variant_of'] -eq $edition.Key }) { continue }
        $keys = @($edition.Value['key_files'].Split(';') | Where-Object { $_ })
        $score = 0
        foreach ($key in $keys) { if (Test-KeyFile $root $key $cd) { $score += $(if ($key -eq $keys[0]) { 1 } else { 2 }) } }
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
    $missing = @($best.Value['required'].Split('|') | Where-Object { -not (Test-Path -LiteralPath (Resolve-EntryPath $root $cd $_)) })
    $differs = @($best.Value['key_files'].Split(';') | Where-Object { $_ } | Where-Object { $_.Split('|')[0] -notin $missing } |
        Where-Object { -not (Test-KeyFile $root $_ $cd) } | ForEach-Object { $_.Split('|')[0] })
    if ($missing) {
        $note = if ($missing -imatch '^CD/') { " A CD kept only as an ISO or BIN/CUE image is read by the launcher's import; this script checks folders only." } else { '' }
        $result.Problems += "$name is incomplete: $($missing -join ', ') missing from $root. Copy them from the original game folder, or import it again with the launcher.$note"
    }
    if ($differs) { $result.Problems += "$name has files that differ from the supported release: $($differs -join ', ') in $root." }
    return $result
}

function Show-Original($Original) {
    Write-Note "SK.EXE:  $($Original.Exe) ($($Original.Source))"
    Write-Note "Install: $($Original.Dir)"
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
    $script:Fingerprint = $fingerprint
    $catalog = Get-Fingerprint $Original.Sha256 (Get-CatalogInputs)
    $stamp = Read-Stamp
    $catalogFile = Join-Path $script:BuildRoot 'analysis\sk_funcs.json'
    $catalogStamp = if (Test-Path -LiteralPath $script:CatalogStampFile -PathType Leaf) { [IO.File]::ReadAllText($script:CatalogStampFile).Trim() } else { '' }
    $rebuildCatalog = -not (Test-Path -LiteralPath $catalogFile) -or $catalogStamp -ne $catalog

    if (-not $ForceLift -and (Test-LiftCurrent $fingerprint)) {
        Set-StepNote "skipped: generated code is current ($($stamp['files']) files, fingerprint $($fingerprint.Substring(0, 12)))"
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
    foreach ($entry in "CMAKE_BUILD_TYPE:STRING=$Configuration", 'STONEKEEP_BUILD_GAME:BOOL=ON') {
        if (-not (Select-String -LiteralPath $cache -SimpleMatch $entry -Quiet)) { return $false }
    }
    return $true
}

# An existing build directory is configured again only when its type or game option differs; Ninja regenerates it
# itself when CMakeLists.txt or another configure input changes.
function Invoke-Configure {
    if (Test-Configured) { Set-StepNote 'skipped: build directory already configured (Ninja regenerates it when CMake inputs change)'; Write-Note $script:StepNote; return }
    $options = @("-DCMAKE_BUILD_TYPE=$Configuration", '-DSTONEKEEP_BUILD_GAME=ON')
    $arguments = if ($Configuration -eq 'RelWithDebInfo') { @('-S', $script:Root, '--preset', 'windows-clang64') + $options }
        else { @('-S', $script:Root, '-B', $script:BuildDir, '-G', 'Ninja', '-DCMAKE_C_COMPILER=clang', '-DCMAKE_CXX_COMPILER=clang++') + $options }
    $code = Invoke-Logged 'cmake' $arguments
    if ($code -ne 0) { throw 'CMake configure failed' }
}

function Get-Targets { return @('stonekeep', 'trg-updater') }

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
function Get-RuntimeDlls([string[]]$Executables, [string[]]$BuiltDlls = @()) {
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
    foreach ($path in @($found.Values) + $BuiltDlls) { $queue.Enqueue($path) }
    $built = @($BuiltDlls | ForEach-Object { (Split-Path -Leaf $_).ToLowerInvariant() })
    $visited = @{}
    while ($queue.Count -gt 0) {
        $current = $queue.Dequeue()
        if ($visited.ContainsKey($current)) { continue }
        $visited[$current] = $true
        foreach ($name in Get-ImportedDlls $current $objdump) {
            $candidate = Join-Path $script:MsysBin $name
            if ($built -notcontains $name.ToLowerInvariant() -and (Test-Path -LiteralPath $candidate -PathType Leaf)) {
                $found[$name.ToLowerInvariant()] = $candidate
                $queue.Enqueue($candidate)
            }
        }
    }
    return $found.Values
}

function Assert-NotRunning {
    $prefixes = @($script:StageDir, $script:BuildDir) | ForEach-Object { $_ + '\' }
    $running = @(Get-Process -Name 'stonekeep' -ErrorAction SilentlyContinue | Where-Object {
            $path = $null
            try { $path = $_.Path } catch { }
            $path -and ($prefixes | Where-Object { $path.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) })
        })
    if ($running.Count -gt 0) { throw "Close $($running.ProcessName -join ', ') (PID $($running.Id -join ', ')) before building: its files are in use." }
}

# The DLLs this build produces itself (FluidSynth and Nuked-OPL3, built from their pinned sources).
function Get-BuiltDlls {
    foreach ($filter in 'libfluidsynth*.dll', 'libnukedopl3.dll') {
        Get-ChildItem -LiteralPath $script:BuildDir -Filter $filter -File | ForEach-Object { $_.FullName }
    }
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
    $builtDlls = @(Get-BuiltDlls)
    foreach ($source in $executables + @(Get-RuntimeDlls $executables $builtDlls) + $builtDlls) {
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

function Start-Game([string]$Game) {
    $started = Get-Date
    $process = Start-Process -FilePath $Game -WorkingDirectory (Split-Path -Parent $Game) -Wait -PassThru
    $code = $process.ExitCode
    Write-Host "stonekeep.exe exit code $code"
    $logs = Join-Path $script:BuildRoot 'logs'
    $session = Get-ChildItem -LiteralPath $logs -Filter 'stonekeep_*.log' -File -ErrorAction SilentlyContinue |
        Where-Object { $_.LastWriteTime -ge $started } | Sort-Object LastWriteTime | Select-Object -Last 1
    if ($session) { Write-Host "Run log: $($session.FullName)" }
    return $code
}

$total = [Diagnostics.Stopwatch]::StartNew()
$exitCode = 0
$game = $null
try {
    Start-BuildLog 'stonekeep' $Configuration $(if ($Clean) { 'complete (-Clean)' } else { 'incremental' })

    if ($Run -and $NoStage) { throw '-Run starts the staged stonekeep.exe; it cannot be combined with -NoStage.' }
    if ($SkipLift -and $ForceLift) { throw '-SkipLift and -ForceLift contradict each other.' }

    $env:PATH = "$script:MsysBin;$env:PATH"
    $env:MSYSTEM = 'CLANG64'

    Invoke-Step 'Toolchain' { Assert-Toolchain; Write-Note "MSYS2 CLANG64 at $script:Msys" }

    if ($Clean) {
        Invoke-Step 'Clean' { Remove-BuildOutput $script:BuildDir }
    }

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

    Assert-NotRunning
    Invoke-Step 'Configure' { Invoke-Configure }
    Invoke-Step "Build ($((Get-Targets) -join ', '))" { Invoke-Compile }
    if ($NoStage) { Write-Note "outputs in $script:BuildDir" }
    else { Invoke-Step 'Stage' { Invoke-Stage } }

    $outputDir = if ($NoStage) { $script:BuildDir } else { $script:StageDir }
    Show-Summary 'success' $total.Elapsed
    if ($script:Fingerprint) { Write-Host "Fingerprint: $script:Fingerprint" }
    foreach ($targetName in Get-Targets) { Write-Host "Output:  $(Join-Path $outputDir "$targetName.exe")" -ForegroundColor Green }
    Write-Host "Log:     $script:BuildLogPath"
    if ($Run) { $game = Join-Path $script:StageDir 'stonekeep.exe' }
}
catch {
    $exitCode = 1
    Show-Summary 'failed' $total.Elapsed
    Write-Host "error: $($_.Exception.Message)" -ForegroundColor Red
    if ($script:BuildLogPath) { Write-Host "Log:   $script:BuildLogPath" }
}
finally {
    Stop-BuildLog $exitCode
}
if ($exitCode -eq 0 -and $game) { $exitCode = Start-Game $game }
exit $exitCode
