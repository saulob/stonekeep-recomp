# Forwards every argument to the root build.ps1.
& (Join-Path (Split-Path -Parent $PSScriptRoot) 'build.ps1') @args
exit $LASTEXITCODE
