# Validates or deploys the Stonekeep Bug Report Worker (server\stonekeep-bug-reports) with the Wrangler already
# installed and signed in on this PC. It installs nothing, never logs in, stores no token and never touches secrets or
# bindings: server\stonekeep-bug-reports\wrangler.toml decides where it goes.
#   .\tools\worker.ps1             wrangler deploy
#   .\tools\worker.ps1 -DryRun     wrangler deploy --dry-run (bundles, uploads nothing)
#   .\tools\worker.ps1 -Check      validates the files, bindings and configuration; no Wrangler
#   .\tools\worker.ps1 -Status     wrangler deployments status
#   .\tools\worker.ps1 -Logs       wrangler tail stonekeep-bug-report
# The admin token is never set here: run
#   npx --no-install wrangler secret put SK_BUG_REPORT_ADMIN_TOKEN
# in server\stonekeep-bug-reports yourself.
param(
    [switch]$DryRun,
    [switch]$Check,
    [switch]$Status,
    [switch]$Logs
)

$ErrorActionPreference = 'Stop'

function Fail([string]$message) {
    [Console]::Error.WriteLine("worker: $message")
    exit 1
}

$repoRoot = Split-Path -Parent $PSScriptRoot
$workerDir = Join-Path $repoRoot 'server\stonekeep-bug-reports'
if (-not (Test-Path -LiteralPath $workerDir -PathType Container)) { Fail "missing folder $workerDir" }

$configFile = Join-Path $workerDir 'wrangler.toml'
$packageFile = Join-Path $workerDir 'package.json'
if (-not (Test-Path -LiteralPath $configFile -PathType Leaf)) { Fail "missing $configFile, the Wrangler configuration" }
if (-not (Test-Path -LiteralPath $packageFile -PathType Leaf)) { Fail "missing $packageFile" }

$config = (Get-Content -Raw -LiteralPath $configFile) -split "`r?`n" | Where-Object { $_.TrimStart() -notmatch '^#' }
$configText = $config -join "`n"
if ($configText -notmatch '(?m)^\s*main\s*=\s*"([^"]+)"') { Fail "$configFile names no main entry" }
$entry = Join-Path $workerDir $Matches[1]
if (-not (Test-Path -LiteralPath $entry -PathType Leaf)) { Fail "missing $entry, the entry point named by wrangler.toml" }

if ($configText -notmatch '(?m)^\s*name\s*=\s*"stonekeep-bug-report"') { Fail "$configFile does not name the stonekeep-bug-report Worker" }
if ($configText -notmatch 'name = "REPORTS"') { Fail "$configFile lost the REPORTS Durable Object binding" }
if ($configText -notmatch 'class_name = "StonekeepReportDesk"') { Fail "$configFile lost the StonekeepReportDesk class binding" }
if ($configText -notmatch '(?m)^\[\[migrations\]\]\r?\ntag = "v1"\r?\nnew_sqlite_classes = \["StonekeepReportDesk"\]') {
    Fail "$configFile lost the v1 SQLite migration"
}
if ($configText -notmatch 'name = "REPORT_LIMITER"') { Fail "$configFile has no edge rate limiter" }
$namespaces = [regex]::Matches($configText, '(?m)^\s*namespace_id\s*=\s*"([^"]*)"')
if ($namespaces.Count -ne 1) { Fail "$configFile must hold exactly one rate-limit namespace_id" }
foreach ($namespace in $namespaces) {
    if ($namespace.Groups[1].Value -notmatch '^[1-9][0-9]{2,8}$') {
        Fail "namespace_id is still '$($namespace.Groups[1].Value)'. Set an integer that no other rate-limit binding in your Cloudflare account uses."
    }
}
if ($configText -match '(?im)^\s*[\w.\-]+\s*=\s*"[^"]*(REPLACE|SET_UNIQUE|TODO|CHANGEME|PLACEHOLDER|YOUR_)[^"]*"') {
    Fail "$configFile still holds a placeholder: $($Matches[0].Trim())"
}

# Every module the entry point imports, directly or not.
$pending = [System.Collections.Generic.Queue[string]]::new()
$seen = @{}
$pending.Enqueue((Resolve-Path -LiteralPath $entry).Path)
while ($pending.Count -gt 0) {
    $file = $pending.Dequeue()
    if ($seen[$file]) { continue }
    $seen[$file] = $true
    foreach ($import in [regex]::Matches((Get-Content -Raw -LiteralPath $file), "from\s+'(\.[^']+)'")) {
        $module = [System.IO.Path]::GetFullPath((Join-Path (Split-Path -Parent $file) $import.Groups[1].Value))
        if (-not (Test-Path -LiteralPath $module -PathType Leaf)) { Fail "missing $module, imported by $file" }
        $pending.Enqueue($module)
    }
}
Write-Host "worker: $configFile is valid, with its Durable Object, migration and files"

if ($Check) {
    Write-Host 'worker: configuration checked; nothing was run.'
    exit 0
}

$node = Get-Command node -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $node) { Fail 'Node.js not found; install Node.js 22 or newer (https://nodejs.org) and open a new terminal' }
$nodeText = (& $node.Source --version 2>$null | Out-String).Trim()
if ($LASTEXITCODE -ne 0 -or $nodeText -notmatch '^v?(\d+)\.(\d+)\.(\d+)') { Fail "cannot read the Node.js version from $($node.Source)" }
if ([version]::new([int]$Matches[1], [int]$Matches[2], [int]$Matches[3]) -lt [version]::new(22, 0, 0)) {
    Fail "Node.js $nodeText is too old; install Node.js 22 or newer"
}

$npx = Get-Command npx -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $npx) { Fail 'npx not found; install Node.js with npm and open a new terminal' }
$wrangler = @('--no-install', 'wrangler')

$arguments = @()
if ($Status) {
    $arguments = @('deployments', 'status')
} elseif ($Logs) {
    $arguments = @('tail', 'stonekeep-bug-report')
} else {
    $arguments = @('deploy')
    if ($DryRun) { $arguments += '--dry-run' }
}

Push-Location -LiteralPath $workerDir
try {
    Write-Host "worker: npx $($wrangler -join ' ') $($arguments -join ' ')"
    & $npx.Source @($wrangler + $arguments)
    $code = $LASTEXITCODE
} finally {
    Pop-Location
}

if ($code -ne 0) {
    [Console]::Error.WriteLine("worker: wrangler exited with code $code")
    exit $code
}
if ($DryRun) {
    Write-Host 'Worker bundle checked (dry run, nothing uploaded).'
} elseif ($Status) {
    Write-Host 'Worker deployment status shown.'
} elseif ($Logs) {
    Write-Host 'Worker log stream closed.'
} else {
    Write-Host 'Worker deployed.'
    Write-Host 'Next: open https://stonekeep-bug-report.saulobenigno.workers.dev/admin and set SK_BUG_REPORT_ADMIN_TOKEN if it is not set yet.'
}
