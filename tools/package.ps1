<#
.SYNOPSIS
  Packages the Release build as dist\<asset>-v<version>-windows-x64 (folder, ZIP and .zip.sha256). Local only: nothing is
  published, tagged or uploaded.
.DESCRIPTION
  The names come from config\release.json and the version from VERSION. Builds with tools\build.ps1 -Configuration Release
  unless -SkipBuild, then copies the staged build\stage-release (stonekeep.exe, the MSYS2 runtime DLLs it loads, FluidSynth,
  the SoundFont and the licences) with README.txt. Nothing of the player or of the game is packaged: the staged folder and
  the ZIP are checked against packaging\README.md's list before the .sha256 is written. The unstripped program and
  FluidSynth are kept in dist\<name>-symbols, which is never packaged.
.PARAMETER SkipBuild
  Packages the existing build\stage-release.
.PARAMETER Clean
  Passes -Clean to tools\build.ps1.
.EXAMPLE
  .\tools\package.ps1
  .\tools\package.ps1 -SkipBuild
#>
#Requires -Version 7.0
[CmdletBinding()]
param(
    [switch]$SkipBuild,
    [switch]$Clean
)

. (Join-Path $PSScriptRoot '_common.ps1')

function Stop-Tool([string]$Text) { Write-Host "ERROR: $Text" -ForegroundColor Red; exit 1 }

$root = $script:RepoRoot
$release = Get-Content -LiteralPath (Join-Path $root 'config\release.json') -Raw | ConvertFrom-Json
$version = (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw).Trim()
if ($version -notmatch '^[0-9]+\.[0-9]+\.[0-9]+$') { Stop-Tool "VERSION is not MAJOR.MINOR.PATCH: '$version'" }
$name = "$($release.asset_prefix)-v$version-$($release.windows_suffix)"
$stageBuild = Join-Path $root 'build\stage-release'
$dist = Join-Path $root 'dist'
$stage = Join-Path $dist $name
$zip = Join-Path $dist "$name.zip"
$sha = "$zip.sha256"
$symbols = Join-Path $dist "$name-symbols"
$builtBinaries = $release.program, 'libfluidsynth-3.dll', 'libnukedopl3.dll'

# Names and extensions that belong to the player, the game or the developer (packaging\README.md).
$forbiddenNames = '^(game|user|logs|cache|build|prepared|savegame|config|staging|scene_capture_\d+|sk\.exe|voices|master|\.git|\.claude|__pycache__|research-venv)$'
$forbiddenExtensions = '^\.(dmp|pdb|debug|log|ini|sav|hmp|mve|bin|cue|iso|zip|py|ps1|c|cpp|h|o|a|obj|lib|tmp|bak)$'

$localText = @($root, $root.Replace('\', '/'), 'DEBUG_SAULO', 'VisualStudio\repos', 'Decomp_Downloads')
# Each needle as ASCII and as UTF-16LE, so a path stored as wide text is found too.
$localNeedles = foreach ($text in $localText) { $text; [Text.Encoding]::Latin1.GetString([Text.Encoding]::Unicode.GetBytes($text)) }

function Test-Package([string]$Folder) {
    $problems = New-Object System.Collections.Generic.List[string]
    $base = (Resolve-Path -LiteralPath $Folder).Path
    foreach ($item in Get-ChildItem -LiteralPath $base -Recurse -Force) {
        $relative = $item.FullName.Substring($base.Length + 1)
        if ($item.Name -match $forbiddenNames) { $problems.Add("forbidden name: $relative") }
        if (-not $item.PSIsContainer -and $item.Extension -match $forbiddenExtensions) { $problems.Add("forbidden file type: $relative") }
        if (-not $item.PSIsContainer -and $item.Length -lt 64MB) {
            $text = [Text.Encoding]::Latin1.GetString([IO.File]::ReadAllBytes($item.FullName))
            foreach ($needle in $localNeedles) {
                if ($text.Contains($needle)) { $problems.Add("local path '$($needle.Replace("`0", ''))' in $relative"); break }
            }
            if ($item.Name -in $builtBinaries -and $text.Contains('.debug_info')) { $problems.Add("debug information in $relative") }
        }
    }
    foreach ($leaf in $release.program, 'trg-updater.exe', 'README.txt', 'soundfonts\GeneralUser-GS.sf2', 'licenses\THIRD-PARTY-NOTICES.txt',
            'licenses\LICENSE.txt', 'licenses\GeneralUser-GS-License.txt', 'licenses\miniz\LICENSE') {
        if (-not (Test-Path -LiteralPath (Join-Path $base $leaf) -PathType Leaf)) { $problems.Add("missing: $leaf") }
    }
    return $problems
}

# What -SkipBuild must not hide: sources newer than the program, and a staged program that is not the Release build's.
function Get-StaleBuildProblems {
    $buildDir = Join-Path $root 'build\cmake\clang64-release'
    $ninja = Join-Path (Get-Msys2Root) 'clang64\bin\ninja.exe'
    if (-not (Test-Path -LiteralPath $ninja -PathType Leaf)) { return @("missing $ninja") }
    if (-not (Test-Path -LiteralPath (Join-Path $buildDir 'build.ninja') -PathType Leaf)) { return @("no Release build in $buildDir") }
    $problems = New-Object System.Collections.Generic.List[string]
    # ninja -n stops at the CONFIGURE_DEPENDS glob check, so the manifest is updated first and a copy of it is dry-run.
    & $ninja -C $buildDir build.ninja 2>&1 | Out-Null
    if ($LASTEXITCODE -ne 0) { return @('the build manifest could not be brought up to date') }
    $manifest = [IO.Path]::GetTempFileName()
    try {
        Copy-Item -LiteralPath (Join-Path $buildDir 'build.ninja') -Destination $manifest -Force
        $plan = & $ninja -C $buildDir -f $manifest -n stonekeep trg-updater 2>&1 | Out-String
        if ($LASTEXITCODE -ne 0) { $problems.Add('the pending work of the Release build could not be read') }
        elseif ($plan -match '(?m)^\s*\[[0-9]+/[0-9]+\]') { $problems.Add('the Release build has pending work: its inputs changed after it was built') }
    } finally { Remove-Item -LiteralPath $manifest -Force -ErrorAction SilentlyContinue }
    foreach ($leaf in $release.program, 'trg-updater.exe') {
        $built = Join-Path $buildDir $leaf
        $staged = Join-Path $stageBuild $leaf
        if (-not ((Test-Path -LiteralPath $built -PathType Leaf) -and (Test-Path -LiteralPath $staged -PathType Leaf))) { $problems.Add("missing $leaf in the Release build or in build\stage-release") }
        elseif ((Get-FileHash -LiteralPath $built -Algorithm SHA256).Hash -ne (Get-FileHash -LiteralPath $staged -Algorithm SHA256).Hash) {
            $problems.Add("build\stage-release\$leaf is not the Release build's $leaf")
        }
    }
    return $problems.ToArray()
}

if (-not $SkipBuild) {
    Write-Step 'Building the Release program (tools\build.ps1 -Configuration Release)'
    $arguments = @{ Configuration = 'Release' }
    if ($Clean) { $arguments.Clean = $true }
    & (Join-Path $PSScriptRoot 'build.ps1') @arguments
    if ($LASTEXITCODE -ne 0) { Stop-Tool "tools\build.ps1 failed with exit code $LASTEXITCODE" }
}
$program = Join-Path $stageBuild $release.program
if (-not (Test-Path -LiteralPath $program -PathType Leaf)) { Stop-Tool "missing ${program}: build Release first or drop -SkipBuild" }
if ((Get-Item -LiteralPath $program).LastWriteTime -lt (Get-Item -LiteralPath (Join-Path $root 'VERSION')).LastWriteTime) {
    Stop-Tool "$program is older than VERSION: build again so the version in the program is the packaged one"
}
$stale = @(Get-StaleBuildProblems)
if ($stale.Count) { Stop-Tool ("the Release build is not current (run without -SkipBuild): " + ($stale -join '; ')) }

Write-Step "Staging $name"
foreach ($old in $stage, $zip, $sha, $symbols) {
    if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Recurse -Force }
}
New-Item -ItemType Directory -Force -Path $stage | Out-Null
foreach ($item in Get-ChildItem -LiteralPath $stageBuild -Force) {
    if ($item.Name -match $forbiddenNames) { continue }
    Copy-Item -LiteralPath $item.FullName -Destination $stage -Recurse
}
Copy-Item -LiteralPath (Join-Path $root 'packaging\README.txt') -Destination (Join-Path $stage 'README.txt')
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $stage 'licenses\LICENSE.txt')
Copy-Item -LiteralPath (Join-Path $root 'NOTICE') -Destination (Join-Path $stage 'licenses\NOTICE.txt')
foreach ($component in @(@('Dear-ImGui', 'third_party\imgui\LICENSE.txt'), @('nanosvg', 'third_party\nanosvg\LICENSE.txt'),
        @('pcrecomp', 'third_party\pcrecomp\LICENSE'), @('TRG-Launcher', 'third_party\trg-launcher\LICENSE'), @('miniz', 'third_party\miniz\LICENSE'))) {
    $source = Join-Path $root $component[1]
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { Stop-Tool "Missing licence file: $source" }
    New-Item -ItemType Directory -Force -Path (Join-Path $stage "licenses\$($component[0])") | Out-Null
    Copy-Item -LiteralPath $source -Destination (Join-Path $stage "licenses\$($component[0])")
}

Write-Step 'Moving the debug information out of the package'
$objcopy = Join-Path (Get-Msys2Root) 'clang64\bin\llvm-objcopy.exe'
if (-not (Test-Path -LiteralPath $objcopy -PathType Leaf)) { Stop-Tool "Missing $objcopy" }
New-Item -ItemType Directory -Force -Path $symbols | Out-Null
foreach ($leaf in $builtBinaries) {
    $binary = Join-Path $stage $leaf
    Copy-Item -LiteralPath $binary -Destination $symbols
    & $objcopy --strip-debug $binary
    if ($LASTEXITCODE -ne 0) { Stop-Tool "llvm-objcopy failed for $leaf" }
}

Write-Step 'Checking the staged folder'
$problems = @(Test-Package $stage)
if ($problems.Count) { $problems | ForEach-Object { Write-Host "  $_" -ForegroundColor Red }; Stop-Tool 'the staged folder failed its check' }

Write-Step "Writing $name.zip"
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
try {
    $base = (Resolve-Path -LiteralPath $stage).Path
    foreach ($file in Get-ChildItem -LiteralPath $base -Recurse -File | Sort-Object FullName) {
        $entry = "$name/" + $file.FullName.Substring($base.Length + 1).Replace('\', '/')
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $entry, [IO.Compression.CompressionLevel]::Optimal)
    }
} finally { $archive.Dispose() }

Write-Step 'Checking the ZIP'
$check = Join-Path $dist "$name.check"
if (Test-Path -LiteralPath $check) { Remove-Item -LiteralPath $check -Recurse -Force }
Expand-Archive -LiteralPath $zip -DestinationPath $check
$problems = @(Test-Package (Join-Path $check $name))
Remove-Item -LiteralPath $check -Recurse -Force
if ($problems.Count) { $problems | ForEach-Object { Write-Host "  $_" -ForegroundColor Red }; Remove-Item -LiteralPath $zip -Force; Stop-Tool 'the ZIP failed its check' }

$hash = Get-Sha256 $zip
[IO.File]::WriteAllText($sha, "$hash  $name.zip`n", (New-Object Text.UTF8Encoding($false)))
Write-Host "  $zip"
Write-Host "  SHA-256 $hash"
Write-Host 'Local only: nothing was published, tagged or uploaded.'
