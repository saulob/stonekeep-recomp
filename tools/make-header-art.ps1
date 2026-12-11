# Regenerates assets/launcher/header-art.png from the painting (needs ffmpeg on PATH).
param(
    [string]$Source = '',
    [int]$BandTop = 70,
    [int]$BandRows = 360,
    [double]$FadeStart = 0.48,
    [double]$FadeEnd = 0.70,
    [string]$Output = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (-not $Source) { $Source = Join-Path $root 'Portal Azul no Corredor de Pedra.png' }
if (-not $Output) { $Output = Join-Path $root 'assets\launcher\header-art.png' }
$inv = [System.Globalization.CultureInfo]::InvariantCulture
$fs, $fe = $FadeStart.ToString($inv), $FadeEnd.ToString($inv)
# Smoothstep alpha: transparent on the left (the band is padded there), opaque from FadeEnd on.
$u = "clip((X/W-$fs)/($fe-$fs),0,1)"
$graph = "[0]crop=iw:${BandRows}:0:${BandTop},format=rgba,scale=-2:432:flags=lanczos,pad=3840:432:ow-iw:0:color=0x00000000," +
         "geq=r='r(X,Y)':g='g(X,Y)':b='b(X,Y)':a='255*$u*$u*(3-2*$u)'[out]"
& ffmpeg -v error -y -i $Source -filter_complex $graph -map '[out]' -frames:v 1 `
    -pix_fmt rgba -compression_level 9 -bitexact $Output
if ($LASTEXITCODE -ne 0) { throw 'ffmpeg failed' }
