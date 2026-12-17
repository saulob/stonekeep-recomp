<#
.SYNOPSIS
  Prepares a complete release in dist\: the Windows x64 ZIP and the Linux x86_64 AppImage, each with its .sha256 file.
  Local only: nothing is published, tagged or uploaded.
.DESCRIPTION
  Runs tools\package.ps1 for Windows, then tools/package-release-linux.sh through wsl.exe for the AppImage (the Linux
  packaging itself is tools/package-linux.sh). Both run even if the first fails, so one run shows every problem; the release
  counts as prepared only when both artifacts exist and their .sha256 files match. Names come from config\release.json and
  the version from VERSION.

  The Linux side builds in the WSL2 distribution UbuntuBuild: Ubuntu 20.04, the AppImage's glibc baseline, provisioned once
  for all projects (ubuntu-build/docs/MIGRATION.md; ub-doctor checks it). The distribution is used as it is and never
  changed by this script. tools/package-release-linux.sh enters ub-run itself (project stonekeep, configuration release).

  The reviewed AppImage runtime is cache\appimage-runtime\runtime-x86_64 when it has the SHA-256 pinned in
  patches\appimage-runtime\baseline.env; otherwise tools/import-appimage-runtime.sh looks for it in the shared runtime store
  of UbuntuBuild and in the WSL packaging caches of the sibling projects, and tools/build-appimage-runtime.sh builds it and
  refuses any other SHA-256.
.PARAMETER Clean
  Clean build for both platforms.
.PARAMETER SkipBuild
  Package the existing builds of both platforms.
.PARAMETER WslDistro
  The WSL distribution to build in (default UbuntuBuild).
.EXAMPLE
  .\tools\package-release.ps1
#>
#Requires -Version 7.0
[CmdletBinding()]
param(
    [switch]$Clean,
    [switch]$SkipBuild,
    [string]$WslDistro = 'UbuntuBuild'
)

. (Join-Path $PSScriptRoot '_common.ps1')

$root = $script:RepoRoot
$release = Get-Content -LiteralPath (Join-Path $root 'config\release.json') -Raw | ConvertFrom-Json
$version = (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw).Trim()
$dist = Join-Path $root 'dist'
$windowsName = "$($release.asset_prefix)-v$version-$($release.windows_suffix)"
$linuxName = "$($release.asset_prefix)-v$version-$($release.linux_suffix)"
$windowsFiles = @("$windowsName.zip", "$windowsName.zip.sha256")
$linuxFiles = @("$linuxName.AppImage", "$linuxName.AppImage.sha256")

function Test-Checksum([string]$Artifact, [string]$Checksum) {
    $line = (Get-Content -LiteralPath $Checksum -TotalCount 1)
    if ($line -notmatch '^([0-9a-f]{64})  (.+)$') { return "$(Split-Path $Checksum -Leaf) is not '<sha256>  <file name>'" }
    if ($Matches[2] -ne (Split-Path $Artifact -Leaf)) { return "$(Split-Path $Checksum -Leaf) names $($Matches[2])" }
    if ((Get-Sha256 $Artifact) -ne $Matches[1]) { return "$(Split-Path $Checksum -Leaf) does not match the file" }
    return $null
}

function Test-Artifacts([string[]]$Files) {
    $problems = New-Object System.Collections.Generic.List[string]
    foreach ($file in $Files) {
        if (-not (Test-Path -LiteralPath (Join-Path $dist $file) -PathType Leaf)) { $problems.Add("missing: $file") }
    }
    if ($problems.Count -eq 0) {
        $problem = Test-Checksum (Join-Path $dist $Files[0]) (Join-Path $dist $Files[1])
        if ($problem) { $problems.Add($problem) }
    }
    return $problems
}

function Remove-Artifacts([string[]]$Files) {
    foreach ($file in $Files) { Remove-Item -LiteralPath (Join-Path $dist $file) -ErrorAction SilentlyContinue }
}

function Get-PinnedRuntimeSha256 {
    $line = Get-Content -LiteralPath (Join-Path $root 'patches\appimage-runtime\baseline.env') | Where-Object { $_ -match '^RUNTIME_SHA256=' }
    return ($line -replace '^RUNTIME_SHA256=', '').Trim()
}

$results = [ordered]@{ 'Windows package' = $false; 'Linux AppImage' = $false }
$notes = New-Object System.Collections.Generic.List[string]

Write-Step "Stonekeep Recompiled $version - release packages (local only)"
New-Item -ItemType Directory -Force $dist | Out-Null

Write-Step 'Windows x64 ZIP (tools\package.ps1)'
Remove-Artifacts $windowsFiles
$windowsArgs = @()
if ($Clean) { $windowsArgs += '-Clean' }
if ($SkipBuild) { $windowsArgs += '-SkipBuild' }
$powershell = (Get-Process -Id $PID).Path
& $powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'package.ps1') @windowsArgs
$windowsProblems = @()
if ($LASTEXITCODE -ne 0) { $windowsProblems += "tools\package.ps1 failed (exit $LASTEXITCODE)" }
else { $windowsProblems = @(Test-Artifacts $windowsFiles) }
$results['Windows package'] = ($windowsProblems.Count -eq 0)
foreach ($problem in $windowsProblems) { $notes.Add("Windows: $problem") }

Write-Step "Linux x86_64 AppImage (tools/package-release-linux.sh in WSL $WslDistro)"
Remove-Artifacts $linuxFiles
$linuxProblems = @()
if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) {
    $linuxProblems += 'wsl.exe was not found. The AppImage is built in the WSL2 distribution UbuntuBuild (ubuntu-build/docs/MIGRATION.md).'
} else {
    $wslArgs = @('-d', $WslDistro)
    $repoWsl = (& wsl.exe @wslArgs --exec /usr/bin/wslpath -a -u $root | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or -not $repoWsl) {
        $linuxProblems += "The WSL distribution $WslDistro cannot be started. UbuntuBuild is provisioned once for all projects (ubuntu-build/docs/MIGRATION.md; check it with ub-doctor)."
    } else {
        $pinned = Get-PinnedRuntimeSha256
        $runtime = Join-Path $root 'cache\appimage-runtime\runtime-x86_64'
        $runtimeWsl = ''
        if ((Test-Path -LiteralPath $runtime -PathType Leaf) -and (Get-Sha256 $runtime) -ne $pinned) {
            Write-Warn "Removing ${runtime}: its SHA-256 is not the pinned $pinned"
            Remove-Item -LiteralPath $runtime -Force
        }
        if (-not (Test-Path -LiteralPath $runtime -PathType Leaf)) {
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $runtime) | Out-Null
            $target = (& wsl.exe @wslArgs --exec /usr/bin/wslpath -a -u $runtime | Out-String).Trim()
            & wsl.exe @wslArgs --exec /bin/bash "$repoWsl/tools/import-appimage-runtime.sh" $pinned $target | Out-Host
        }
        if (Test-Path -LiteralPath $runtime -PathType Leaf) {
            $runtimeWsl = (& wsl.exe @wslArgs --exec /usr/bin/wslpath -a -u $runtime | Out-String).Trim()
            Write-Host "AppImage runtime: $runtime (the pinned SHA-256 $pinned)"
        } else {
            Write-Warn 'AppImage runtime: no reviewed copy found; tools/build-appimage-runtime.sh builds one and refuses it unless it has the pinned SHA-256.'
        }
        $linuxArgs = @()
        if ($Clean) { $linuxArgs += '--clean' }
        if ($SkipBuild) { $linuxArgs += '--skip-build' }
        & wsl.exe @wslArgs --exec /usr/bin/env "STONEKEEP_APPIMAGE_RUNTIME=$runtimeWsl" /bin/bash "$repoWsl/tools/package-release-linux.sh" @linuxArgs
        if ($LASTEXITCODE -ne 0) { $linuxProblems += "tools/package-release-linux.sh failed (exit $LASTEXITCODE)" }
        else { $linuxProblems = @(Test-Artifacts $linuxFiles) }
    }
}
$results['Linux AppImage'] = ($linuxProblems.Count -eq 0)
foreach ($problem in $linuxProblems) { $notes.Add("Linux: $problem") }

Write-Host ''
foreach ($key in $results.Keys) {
    if ($results[$key]) { Write-Host ("{0}: OK" -f $key) -ForegroundColor Green }
    else { Write-Host ("{0}: FAILED" -f $key) -ForegroundColor Red }
}
if ($results.Values -contains $false) {
    Write-Host ''
    foreach ($note in $notes) { Write-Host "  $note" -ForegroundColor Red }
    Write-Host ''
    Write-Host 'RELEASE NOT PREPARED' -ForegroundColor Red
    exit 1
}
Write-Host ''
Write-Host 'RELEASE PREPARED (nothing was published)' -ForegroundColor Green
foreach ($file in $windowsFiles + $linuxFiles) { Write-Host "  $(Join-Path $dist $file)" }
if (Test-Path -LiteralPath (Join-Path $dist "$linuxName-symbols")) { Write-Host "  Symbols (not for release): $(Join-Path $dist "$linuxName-symbols")" }
