<#
.SYNOPSIS
  Downloads the pinned GeneralUser GS SoundFont into third_party\soundfont and checks its SHA-256.
  A build-time step: the game itself never downloads anything.
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$folder = Join-Path (Split-Path -Parent $PSScriptRoot) 'third_party\soundfont'
$manifest = Get-Content -LiteralPath (Join-Path $folder 'manifest.json') -Raw | ConvertFrom-Json
$target = Join-Path $folder $manifest.file

function Test-SoundFont([string]$Path) {
    (Test-Path -LiteralPath $Path -PathType Leaf) -and
        ((Get-Item -LiteralPath $Path).Length -eq $manifest.size) -and
        ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -ieq $manifest.sha256)
}

if (Test-SoundFont $target) {
    Write-Host "SoundFont $($manifest.name) $($manifest.version) is present and matches its SHA-256."
    return
}

$temporary = "$target.download"
Write-Host "Downloading $($manifest.name) $($manifest.version) ($([math]::Round($manifest.size / 1MB, 1)) MB) from $($manifest.url)"
try {
    Invoke-WebRequest -Uri $manifest.url -OutFile $temporary -UseBasicParsing
    if (-not (Test-SoundFont $temporary)) { throw "The download does not match the pinned SHA-256 $($manifest.sha256)." }
    Move-Item -LiteralPath $temporary -Destination $target -Force
}
finally {
    if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary -Force }
}
Write-Host "SoundFont saved to $target"
