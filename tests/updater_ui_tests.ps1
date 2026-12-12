# Headless checks of tools\_updater_ui.ps1: synthetic files, no build, no window. Run by tests\test_updater_ui.py.
. (Join-Path $PSScriptRoot '..\tools\_common.ps1')
. (Join-Path $PSScriptRoot '..\tools\_updater_ui.ps1')

$script:Failures = 0
function Assert-That([string]$Name, [bool]$Condition) {
    if ($Condition) { return }
    $script:Failures++
    Write-Host "FAIL $Name" -ForegroundColor Red
}
function Test-Refused([scriptblock]$Action) { try { & $Action | Out-Null; return $false } catch { return $true } }

$sandbox = Join-Path ([IO.Path]::GetTempPath()) ('stonekeep-updater-ui-tests-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $sandbox | Out-Null
$repository = $script:RepoRoot
$junction = $null
try {
    # Folder safety, against a stand-in repository so nothing here can reach the real one.
    $script:RepoRoot = Join-Path $sandbox 'repo'
    $temp = Join-Path $sandbox 'temp'
    foreach ($path in "$($script:RepoRoot)\.git", "$sandbox\.git", "$sandbox\.claude", $temp) { New-Item -ItemType Directory -Force $path | Out-Null }
    foreach ($bad in '', 'relative', (Join-Path $sandbox 'missing'), $script:RepoRoot, "$($script:RepoRoot)\.git", $sandbox, "$sandbox\.git",
        "$sandbox\.claude") {
        Assert-That "refuses the temporary folder '$bad'" (Test-Refused { New-UpdaterUiFolder $bad })
    }
    $made = New-UpdaterUiFolder $temp
    Assert-That 'makes its folder directly in the temporary folder' ((Split-Path $made -Parent) -eq $temp)
    foreach ($bad in '', $temp, $script:RepoRoot, $sandbox, (Join-Path $temp 'other')) {
        Assert-That "never removes '$bad'" (-not (Remove-UpdaterUiFolder $bad $temp))
    }
    Assert-That 'never removes its folder from another parent' (-not (Remove-UpdaterUiFolder $made $sandbox))
    $outside = Join-Path $sandbox 'outside'
    Write-UpdaterUiText (Join-Path $outside 'keep.txt') 'keep'
    $junction = Join-Path $made 'link'
    New-Item -ItemType Junction -Path $junction -Target $outside | Out-Null
    Assert-That 'never removes through a link' (-not (Remove-UpdaterUiFolder $made $temp) -and (Test-Path -LiteralPath "$outside\keep.txt"))
    [IO.Directory]::Delete($junction)
    $junction = $null
    Assert-That 'removes its own folder' ((Remove-UpdaterUiFolder $made $temp) -and -not (Test-Path -LiteralPath $made))
    $script:RepoRoot = $repository

    Assert-That 'offers the next patch version' ((Get-UpdaterUiOfferedVersion '0.1.0' 'success') -eq '0.1.1')
    Assert-That 'offers the same version when up to date' ((Get-UpdaterUiOfferedVersion '0.1.0' 'up-to-date') -eq '0.1.0')

    # Whole runs: the real preparation, server and checks around a stand-in for the launcher and its helper.
    $sources = Join-Path $sandbox 'sources'
    $fake = [ordered]@{}
    foreach ($name in 'stonekeep.exe', 'trg-updater.exe', 'README.txt', 'SDL3.dll', 'soundfonts\GeneralUser-GS.sf2') {
        Write-UpdaterUiText (Join-Path $sources $name) "synthetic $name"
        $fake[$name] = Join-Path $sources $name
    }
    $hooks = @{ Build = { param($buildDir) }; Files = { param($buildDir) $fake }; Processes = { param($folder) }
        Temp = $temp; Logs = (Join-Path $sandbox 'logs'); Minutes = 1; QuietSeconds = 0; Seconds = 0 }
    $script:Seen = @{}
    function Write-FakeLog($Context, [string]$Text) { Write-UpdaterUiText (Join-Path $Context.Install.Path 'logs\stonekeep_001.log') $Text }
    function Receive-FakePackage($Context) {
        $file = Join-Path $Context.Folder 'temp\update.zip'
        Invoke-WebRequest -UseBasicParsing -Uri "$($Context.Url)/download/$($Context.Package.Name)" -OutFile $file
        return $file
    }
    function Install-FakePackage($Context) {
        $unpacked = Join-Path $Context.Folder 'temp\unpacked'
        Expand-Archive -LiteralPath (Receive-FakePackage $Context) -DestinationPath $unpacked
        Copy-Item -Path (Join-Path (Get-ChildItem -LiteralPath $unpacked -Directory)[0].FullName '*') -Destination $Context.Install.Path -Recurse -Force
    }

    $env:STONEKEEP_GAME_DIR = 'a folder of this shell'
    $hooks.Start = { param($context)
        $script:Seen.Game = $env:STONEKEEP_GAME_DIR
        $script:Seen.Temp = $env:TEMP
        $script:Seen.Folder = $context.Folder
        $script:Seen.Url = $context.Url
        $script:Seen.Marker = @(Get-Content -LiteralPath (Join-Path $context.Install.Path $script:UpdaterUiMarker))
        Install-FakePackage $context
        Write-FakeLog $context 'ok'
        Write-UpdaterUiText (Join-Path $context.Folder 'temp\trg-update-x\trg-updater.log') "restart complete`nexit code: 0`n" }
    Assert-That 'a complete update passes' ((Invoke-UpdaterUi '' 'success' $hooks) -eq 0)
    Assert-That 'the launcher gets no STONEKEEP_ variable' (-not $script:Seen.Game)
    Assert-That 'the launcher gets its own TEMP' ($script:Seen.Temp -eq (Join-Path $script:Seen.Folder 'temp'))
    Assert-That 'the shell keeps its own variables' ($env:STONEKEEP_GAME_DIR -eq 'a folder of this shell')
    Remove-Item Env:STONEKEEP_GAME_DIR
    Assert-That 'the marker names the loopback server and the version' (
        $script:Seen.Marker[0] -match '^http://127\.0\.0\.1:\d+/releases/latest$' -and $script:Seen.Marker.Count -eq 2)
    Assert-That 'a passed run removes its folder' (-not (Test-Path -LiteralPath $script:Seen.Folder))
    Assert-That 'the logs are kept' (@(Get-ChildItem -LiteralPath $hooks.Logs -Recurse -Filter 'trg-updater-1.log').Count -eq 1)
    Assert-That 'the server is stopped' (Test-Refused { Invoke-WebRequest -UseBasicParsing -TimeoutSec 5 -Uri "$($script:Seen.Url)/notes" })

    $hooks.Start = { param($context)
        $script:Seen.Folder = $context.Folder
        $null = Receive-FakePackage $context
        Write-FakeLog $context 'updater: Update download cancelled' }
    Assert-That 'a cancelled download passes' ((Invoke-UpdaterUi '' 'cancel' $hooks) -eq 0)

    $hooks.Start = { param($context)
        $helper = Join-Path $context.Install.Path 'trg-updater.exe'
        $script:Seen.Locked = Test-Refused { Move-Item -LiteralPath $helper -Destination "$helper.moved" -ErrorAction Stop }
        $null = Receive-FakePackage $context
        Write-FakeLog $context "rollback complete`nprevious launcher restarted" }
    Assert-That 'a rolled back update passes' ((Invoke-UpdaterUi '' 'rollback' $hooks) -eq 0)
    Assert-That 'rollback holds the file the helper must replace' $script:Seen.Locked

    $hooks.Start = { param($context)
        $script:Seen.Folder = $context.Folder
        Install-FakePackage $context
        Write-UpdaterUiText (Join-Path $context.Install.Path 'user\saves\updater-ui\keep.bin') 'changed'
        Write-FakeLog $context "restart complete`nexit code: 0" }
    Assert-That 'a changed save fails the run' ((Invoke-UpdaterUi '' 'success' $hooks) -eq 1)
    Assert-That 'a failed run keeps its folder' (Test-Path -LiteralPath $script:Seen.Folder)

    $hooks.Start = { param($context) Write-FakeLog $context 'nothing happened' }
    Assert-That 'a closed launcher without the outcome fails' ((Invoke-UpdaterUi '' 'no-release' $hooks) -eq 1)
}
finally {
    $script:RepoRoot = $repository
    if ($junction -and (Test-Path -LiteralPath $junction)) { [IO.Directory]::Delete($junction) }
    $full = [IO.Path]::GetFullPath($sandbox)
    if ((Split-Path $full -Leaf) -match '^stonekeep-updater-ui-tests-[0-9a-f]{32}$' -and
        -not (@(Get-ChildItem -LiteralPath $full -Recurse -Force | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint }).Count)) {
        Remove-Item -LiteralPath $full -Recurse -Force
    }
}
if ($script:Failures) { Write-Host "$($script:Failures) updater UI script checks failed"; exit 1 }
Write-Host 'updater UI script checks passed'
exit 0
