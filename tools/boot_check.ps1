<#
.SYNOPSIS
  Headless boot check. Copies the original game files into a new private folder
  under the system temporary directory, runs the built stonekeep.exe without a
  window or sound device, and fails when no lit frame is produced or the Interplay logo
  movie (38.5 s of sound) does not play for its full length. Never touches the original installation or the repository,
  never opens a window, and leaves the private folder for inspection.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$GamePath,
    [string]$Executable,
    [int]$Seconds = 45,
    [int]$MinimumLitPixels = 20000,
    [int]$MinimumAudioPeak = 4000,
    [int]$MinimumSoundSeconds = 35
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$env:PATH = "C:\msys64\clang64\bin;$env:PATH"

function New-PrivateWorkDirectory {
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    $repoRoot = [IO.Path]::GetFullPath($root).TrimEnd('\') + '\'
    if ($tempRoot.StartsWith($repoRoot, [StringComparison]::OrdinalIgnoreCase) -or
        $repoRoot.StartsWith($tempRoot.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw "the temporary directory overlaps the repository: $tempRoot"
    }
    $work = Join-Path $tempRoot ('stonekeep-boot-check-' + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $work | Out-Null
    return $work
}

if (-not $Executable) { $Executable = Join-Path $root 'build\cmake\clang64\stonekeep.exe' }
if (-not (Test-Path -LiteralPath $Executable)) { throw "game executable not found: $Executable" }
if (-not (Test-Path -LiteralPath (Join-Path $GamePath 'SK.EXE'))) { throw "SK.EXE not found in $GamePath" }

$work = New-PrivateWorkDirectory
$game = Join-Path $work 'game'
New-Item -ItemType Directory -Force $game | Out-Null
robocopy $GamePath $game /E /XD DOSBOX cloud_saves PATCH savegame /XF unins* *.lnk /NFL /NDL /NJH /NJS /NP | Out-Null
if ($LASTEXITCODE -ge 8) { throw 'copy of the game files failed' }

$frames = Join-Path $work 'frames'
$wav = Join-Path $work 'mix.wav'
& $Executable --headless --game $game --settings (Join-Path $work 'settings.ini') --seconds $Seconds `
    --frames-dir $frames --capture-interval-ms 100 --audio-wav $wav
if ($LASTEXITCODE -ne 0) { throw "game exited with $LASTEXITCODE" }

& py -3 (Join-Path $PSScriptRoot 'frame_check.py') $frames $MinimumLitPixels
if ($LASTEXITCODE -ne 0) { throw 'no lit frame: the framebuffer stayed black' }
& py -3 (Join-Path $PSScriptRoot 'wav_check.py') $wav $MinimumAudioPeak $MinimumSoundSeconds
if ($LASTEXITCODE -ne 0) { throw 'the intro sound stayed silent' }
if (Get-Command ffmpeg -ErrorAction SilentlyContinue) {
    & py -3 (Join-Path $PSScriptRoot 'mve_check.py') (Join-Path $game 'CD\MOVIES\IPLOGOH.MVE') $frames $work
    if ($LASTEXITCODE -ne 0) { throw 'the movie frames differ from the reference decode' }
} else {
    Write-Host 'ffmpeg not found: movie frames were not compared with a reference decode.' -ForegroundColor Yellow
}
Write-Host "Boot check passed. Private folder: $work" -ForegroundColor Green
