# tools\test.ps1 -UpdaterUI: a manual look at the self-update in a throwaway installation under the temporary folder, with
# a fictitious release served on 127.0.0.1. It opens the launcher, so only a person runs it. Dot-sourced after _common.ps1.

$script:UpdaterUiPrefix = 'stonekeep-updater-ui-'
$script:UpdaterUiMarker = 'updater-ui-test.txt'
$script:UpdaterUiIni = @('[updater_ui]', 'player_setting = keep')
$script:UpdaterUiScenarios = [ordered]@{
    'success' = @('restart complete', 'exit code: 0')
    'no-release' = @('No release has been published yet')
    'up-to-date' = @('No update available')
    'server-error' = @('Update check failed')
    'bad-checksum' = @('does not match its SHA-256 checksum')
    'interrupted' = @('Update error:')
    'cancel' = @('Update download cancelled')
    'rollback' = @('rollback complete', 'previous launcher restarted')
}

function Write-UpdaterUiText([string]$Path, [string]$Text) {
    New-Item -ItemType Directory -Force (Split-Path $Path -Parent) | Out-Null
    [IO.File]::WriteAllText($Path, $Text, (New-Object Text.UTF8Encoding $false))
}

function Get-UpdaterUiFullPath([string]$Path) {
    if ($Path -notmatch '^([A-Za-z]:[\\/]|\\\\)') { throw "Not an absolute path: '$Path'." }
    return [IO.Path]::GetFullPath($Path).TrimEnd('\')
}

function New-UpdaterUiFolder([string]$Parent) {
    $temp = Get-UpdaterUiFullPath $Parent
    $repo = Get-UpdaterUiFullPath $script:RepoRoot
    if (-not (Test-Path -LiteralPath $temp -PathType Container) -or $temp -match '\\\.(git|claude)(\\|$)' -or
        "$temp\".StartsWith("$repo\", [StringComparison]::OrdinalIgnoreCase) -or
        "$repo\".StartsWith("$temp\", [StringComparison]::OrdinalIgnoreCase)) { throw "Unsafe temporary folder '$temp'." }
    $folder = Join-Path $temp ($script:UpdaterUiPrefix + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $folder | Out-Null
    return $folder
}

# Removes only a folder New-UpdaterUiFolder made directly in $Parent, and never through a link.
function Remove-UpdaterUiFolder([string]$Folder, [string]$Parent) {
    if (-not $Folder) { return $false }
    $full = Get-UpdaterUiFullPath $Folder
    $temp = Get-UpdaterUiFullPath $Parent
    if ((Split-Path $full -Leaf) -notmatch "^$($script:UpdaterUiPrefix)[0-9a-f]{32}$" -or (Split-Path $full -Parent) -ne $temp -or
        -not (Test-Path -LiteralPath $full -PathType Container)) { return $false }
    $items = @(Get-Item -LiteralPath $full -Force) + @(Get-ChildItem -LiteralPath $full -Recurse -Force)
    if (@($items | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint }).Count) { return $false }
    for ($attempt = 0; $attempt -lt 20; $attempt++) {
        try { Remove-Item -LiteralPath $full -Recurse -Force -ErrorAction Stop; return $true } catch { Start-Sleep -Milliseconds 250 }
    }
    return $false
}

function Get-UpdaterUiOfferedVersion([string]$Current, [string]$Scenario) {
    if ($Scenario -eq 'up-to-date') { return $Current }
    $parts = $Current.Split('.')
    return '{0}.{1}.{2}' -f $parts[0], $parts[1], ([int]$parts[2] + 1)
}

# The DLLs the test program and FluidSynth load from the toolchain, as tools\build.ps1 stages them.
function Get-UpdaterUiDlls([string[]]$Programs, [string]$SystemBin) {
    $objdump = Join-Path $SystemBin 'llvm-objdump.exe'
    $found = [ordered]@{}
    $queue = [Collections.Generic.Queue[string]]::new()
    foreach ($name in 'SDL3.dll', 'libc++.dll', 'libunwind.dll', 'libwinpthread-1.dll') {
        $found[$name] = Join-Path $SystemBin $name
        $queue.Enqueue($found[$name])
    }
    foreach ($program in $Programs) {
        if ($program -like '*.dll') { $found[(Split-Path $program -Leaf)] = $program }
        $queue.Enqueue($program)
    }
    while ($queue.Count) {
        foreach ($line in & $objdump -p $queue.Dequeue()) {
            if ($line -notmatch 'DLL Name:\s*(\S+)') { continue }
            $name = $Matches[1]
            $candidate = Join-Path $SystemBin $name
            if (-not $found.Contains($name) -and (Test-Path -LiteralPath $candidate -PathType Leaf)) {
                $found[$name] = $candidate
                $queue.Enqueue($candidate)
            }
        }
    }
    return @($found.Values)
}

# Relative path to source file: what an installed release holds, taken from this build and checkout (read only).
function Get-UpdaterUiFiles([string]$BuildDir, [string]$SystemBin) {
    $soundfont = Join-Path $script:RepoRoot 'third_party\soundfont\GeneralUser-GS.sf2'
    if (-not (Test-Path -LiteralPath $soundfont -PathType Leaf)) { & (Join-Path $script:RepoRoot 'tools\fetch-soundfont.ps1') | Out-Host }
    $program = Join-Path $BuildDir 'stonekeep_updater_ui.exe'
    $files = [ordered]@{
        'stonekeep.exe' = $program
        'trg-updater.exe' = Join-Path $BuildDir 'trg-updater.exe'
        'README.txt' = Join-Path $script:RepoRoot 'packaging\README.txt'
        'soundfonts\GeneralUser-GS.sf2' = $soundfont
    }
    $fluidsynth = @(Get-ChildItem -LiteralPath $BuildDir -Filter 'libfluidsynth*.dll' -File | ForEach-Object FullName)
    foreach ($dll in Get-UpdaterUiDlls (@($program) + $fluidsynth) $SystemBin) { $files[(Split-Path $dll -Leaf)] = $dll }
    foreach ($source in $files.Values) { if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { throw "Missing $source." } }
    return $files
}

function Copy-UpdaterUiFiles($Files, [string]$Target) {
    foreach ($name in $Files.Keys) {
        $path = Join-Path $Target $name
        New-Item -ItemType Directory -Force (Split-Path $path -Parent) | Out-Null
        Copy-Item -LiteralPath $Files[$name] -Destination $path
    }
}

function Get-UpdaterUiHashes([string]$Root, [string[]]$Names) {
    $hashes = @{}
    foreach ($name in $Names) {
        $path = Join-Path $Root $name
        $hashes[$name] = if (Test-Path -LiteralPath $path -PathType Leaf) { Get-Sha256 $path } else { '' }
    }
    return $hashes
}

function New-UpdaterUiInstall([string]$Folder, $Files) {
    $install = Join-Path $Folder 'install'
    Copy-UpdaterUiFiles $Files $install
    $player = @('game\prepared\gog-en\updater-ui-player-file.bin', 'game\prepared\retail-en\updater-ui-player-file.bin',
        'user\saves\updater-ui\keep.bin', 'user\backups\saves\updater-ui\keep.bin', 'logs\updater-ui-older.log')
    foreach ($name in $player) { Write-UpdaterUiText (Join-Path $install $name) "synthetic player data: $name`r`n" }
    Write-UpdaterUiText (Join-Path $install 'user\stonekeep.ini') (($script:UpdaterUiIni -join "`r`n") + "`r`n")
    return @{ Path = $install; Player = Get-UpdaterUiHashes $install $player
        Program = Get-UpdaterUiHashes $install @($Files.Keys) }
}

function New-UpdaterUiPackage([string]$Folder, $Files, [string]$Version) {
    $name = "Stonekeep-Recompiled-v$Version-windows-x64"
    $stage = Join-Path $Folder "package\$name"
    Copy-UpdaterUiFiles $Files $stage
    # Bytes after a program's image are ignored by Windows, so the updated launcher runs and differs from the old one.
    $stream = [IO.File]::Open((Join-Path $stage 'stonekeep.exe'), [IO.FileMode]::Append)
    try { $mark = [Text.Encoding]::ASCII.GetBytes("`0updater ui $Version"); $stream.Write($mark, 0, $mark.Length) } finally { $stream.Dispose() }
    Add-Content -LiteralPath (Join-Path $stage 'README.txt') -Value "Updater test package $Version."
    Write-UpdaterUiText (Join-Path $stage "UPDATED-TO-$Version.txt") "Installed by the updater.`r`n"
    $names = @($Files.Keys) + "UPDATED-TO-$Version.txt"

    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $zip = Join-Path $Folder "package\$name.zip"
    $archive = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($entry in $names) {
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, (Join-Path $stage $entry),
                "$name/$($entry.Replace('\', '/'))", [IO.Compression.CompressionLevel]::Fastest)
        }
    } finally { $archive.Dispose() }
    return @{ Zip = $zip; Name = "$name.zip"; Installed = Get-UpdaterUiHashes $stage $names }
}

# The interpreter itself, not the py launcher: stopping that would leave the server running.
function Get-UpdaterUiPython {
    foreach ($candidate in @(@('py', '-3'), @('python'))) {
        if (-not (Get-Command $candidate[0] -ErrorAction SilentlyContinue)) { continue }
        $rest = @($candidate | Select-Object -Skip 1)
        $path = & $candidate[0] @rest -c 'import sys; print(sys.executable)'
        if ($LASTEXITCODE -eq 0 -and $path) { return $path }
    }
    throw 'Python 3 is required.'
}

function Start-UpdaterUiServer([string]$Folder, $Package, [string]$Version, [string]$Scenario, [int]$Minutes, $Seconds) {
    $portFile = Join-Path $Folder 'port.txt'
    $arguments = @('-I', '-u', "`"$(Join-Path $script:RepoRoot 'tools\updater_ui_server.py')`"", '--package', "`"$($Package.Zip)`"",
        '--version', $Version, '--scenario', $Scenario, '--port-file', "`"$portFile`"", '--minutes', ($Minutes + 5))
    if ($null -ne $Seconds) { $arguments += @('--seconds', $Seconds) }
    $process = Start-Process -FilePath (Get-UpdaterUiPython) -ArgumentList $arguments -PassThru -NoNewWindow `
        -RedirectStandardOutput (Join-Path $Folder 'server.out') -RedirectStandardError (Join-Path $Folder 'server.log')
    $deadline = [DateTime]::UtcNow.AddSeconds(15)
    while (-not (Test-Path -LiteralPath $portFile)) {
        if ($process.HasExited -or [DateTime]::UtcNow -ge $deadline) {
            if (-not $process.HasExited) { $process.Kill() }
            throw 'The local release server did not start (server.log).'
        }
        Start-Sleep -Milliseconds 100
    }
    return @{ Process = $process; Url = "http://127.0.0.1:$([int](Get-Content -LiteralPath $portFile -Raw))" }
}

# This run's processes, told apart by its unique folder name: the launcher, the helper and the restarted launcher.
function Get-UpdaterUiProcesses([string]$Folder) {
    $leaf = Split-Path $Folder -Leaf
    @(Get-Process -Name 'stonekeep', 'trg-updater' -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path -like "*\$leaf\*" })
}

function Get-UpdaterUiLogFiles($Context) {
    $launcher = Join-Path $Context.Install.Path 'logs'
    if (Test-Path -LiteralPath $launcher) { Get-ChildItem -LiteralPath $launcher -Filter 'stonekeep_*.log' -File }
    $temp = Join-Path $Context.Folder 'temp'
    if (Test-Path -LiteralPath $temp) { Get-ChildItem -LiteralPath $temp -Recurse -Filter 'trg-updater.log' -File }
}

function Test-UpdaterUiResult($Context) {
    $install = $Context.Install.Path
    $version = $Context.Version
    $result = [ordered]@{}
    if ($Context.Scenario -in 'success', 'bad-checksum', 'interrupted', 'cancel', 'rollback') {
        $log = Join-Path $Context.Folder 'server.log'
        $result['package requested from the local server'] = (Test-Path -LiteralPath $log) -and
            (Get-Content -LiteralPath $log -Raw) -match "GET /download/$([regex]::Escape($Context.Package.Name)) "
    }
    $expected = if ($Context.Scenario -eq 'success') { $Context.Package.Installed } else { $Context.Install.Program }
    $now = Get-UpdaterUiHashes $install @($expected.Keys)
    $same = @($expected.Keys | Where-Object { $now[$_] -ne $expected[$_] }).Count -eq 0
    if ($Context.Scenario -eq 'success') { $result["installation holds every file of the $version package"] = $same }
    else { $result['program files left as they were'] = $same -and -not (Test-Path -LiteralPath (Join-Path $install "UPDATED-TO-$version.txt")) }
    $result['no update leftovers in the installation'] =
        @(Get-ChildItem -LiteralPath $install -Recurse -Force -File | Where-Object { $_.Name -like '.trg-update*' -or $_.Name -eq 'trg-updater.pending' }).Count -eq 0
    $text = @(Get-UpdaterUiLogFiles $Context | ForEach-Object { [IO.File]::ReadAllText($_.FullName) }) -join "`n"
    $result["logs report the '$($Context.Scenario)' outcome"] =
        @($script:UpdaterUiScenarios[$Context.Scenario] | Where-Object { -not $text.Contains($_) }).Count -eq 0
    $player = Get-UpdaterUiHashes $install @($Context.Install.Player.Keys)
    $result['games, saves, backups and earlier log unchanged'] =
        @($Context.Install.Player.Keys | Where-Object { $player[$_] -ne $Context.Install.Player[$_] }).Count -eq 0
    $ini = Join-Path $install 'user\stonekeep.ini'
    $lines = if (Test-Path -LiteralPath $ini -PathType Leaf) { @(Get-Content -LiteralPath $ini) } else { @() }
    $result["player's settings kept"] = @($script:UpdaterUiIni | Where-Object { $lines -notcontains $_ }).Count -eq 0
    return $result
}

# Prints every check and returns the names of those that failed.
function Write-UpdaterUiResult($Context) {
    $result = Test-UpdaterUiResult $Context
    foreach ($name in $result.Keys) {
        if ($result[$name]) { Write-Host "  [ok]   $name" -ForegroundColor Green }
        else { Write-Host "  [FAIL] $name" -ForegroundColor Red }
    }
    return @($result.Keys | Where-Object { -not $result[$_] })
}

# build\logs\updater-ui\NNN keeps the launcher, helper and server logs after the folder is removed.
function Save-UpdaterUiLogs($Context, [string]$Root) {
    $number = 1
    while (Test-Path -LiteralPath (Join-Path $Root ('{0:D3}' -f $number))) { $number++ }
    $target = Join-Path $Root ('{0:D3}' -f $number)
    New-Item -ItemType Directory -Force $target | Out-Null
    $index = 0
    foreach ($file in @(Get-UpdaterUiLogFiles $Context)) {
        $name = if ($file.Name -eq 'trg-updater.log') { $index++; "trg-updater-$index.log" } else { $file.Name }
        Copy-Item -LiteralPath $file.FullName -Destination (Join-Path $target $name)
    }
    $server = Join-Path $Context.Folder 'server.log'
    if (Test-Path -LiteralPath $server) { Copy-Item -LiteralPath $server -Destination $target }
    return $target
}

function Show-UpdaterUiSteps([string]$Folder, [string]$Scenario, [string]$Current, [string]$Version) {
    $steps = switch ($Scenario) {
        'success' { @("banner 'Update available', Version $Version; Release notes opens a local page", "About > Updates: Installed version $Current",
                'UPDATE NOW: progress bar, then verification', 'RESTART TO UPDATE: the launcher closes and opens again by itself',
                "in the reopened launcher, About > Updates: Installed version $Version and no banner", 'close it and wait for the results') }
        'no-release' { @("About > Updates reads 'No release has been published yet.' and there is no banner",
                'Check for updates: it shows that it is checking, then answers the same', 'close the launcher') }
        'up-to-date' { @("About > Updates reads 'You have the latest version.' and there is no banner",
                'Check for updates: it shows that it is checking, then answers the same', 'close the launcher') }
        'server-error' { @('no banner at start (the start check fails quietly)', "About > Updates > Check for updates: 'Update check failed' with RETRY", 'close the launcher') }
        'bad-checksum' { @('UPDATE NOW: the download finishes, then the SHA-256 error is shown', 'close the launcher') }
        'interrupted' { @('UPDATE NOW: the download stops halfway and an error is shown (Retry fails the same way)', 'close the launcher') }
        'cancel' { @('UPDATE NOW, then CANCEL while the bar advances (the download takes 60 s)', 'the update is offered again; do not restart it', 'close the launcher') }
        'rollback' { @('UPDATE NOW, then RESTART TO UPDATE', 'the helper cannot replace one file, restores the others and reopens the old launcher',
                "About > Updates: still Installed version $Current, the update offered again", 'close the reopened launcher') }
    }
    Write-Host ''
    Write-Host "MANUAL UPDATER TEST: $Scenario" -ForegroundColor Green
    Write-Host "  Throwaway installation: $Folder\install"
    Write-Host '  In the launcher that opens now:'
    for ($index = 0; $index -lt $steps.Count; $index++) { Write-Host "    $($index + 1). $($steps[$index])" }
    Write-Host '  Do not use Play, import a game or send a Bug Report here. Ctrl+C abandons the test and keeps its folder.'
    Write-Host '  The update helper has no window of its own: the launcher shows the whole flow.'
    Write-Host ''
}

function Save-UpdaterUiEnvironment {
    $saved = @{}
    foreach ($entry in Get-ChildItem Env:) { $saved[$entry.Name] = $entry.Value }
    return $saved
}

function Restore-UpdaterUiEnvironment($Saved) {
    foreach ($entry in @(Get-ChildItem Env:)) { if (-not $Saved.ContainsKey($entry.Name)) { Remove-Item -LiteralPath "Env:$($entry.Name)" } }
    foreach ($name in $Saved.Keys) { Set-Item -LiteralPath "Env:$name" -Value $Saved[$name] }
}

# Hooks replace the build, the file list, the launch, the process list and the download pace in the script tests.
function Invoke-UpdaterUi([string]$BuildDir, [string]$Scenario = 'success', [hashtable]$Hooks = @{}) {
    if (-not $script:UpdaterUiScenarios.Contains($Scenario)) { throw "Unknown scenario '$Scenario'." }
    $build = if ($Hooks.ContainsKey('Build')) { $Hooks['Build'] } else {
        { param($buildDir)
            & cmake --build --preset windows-clang64-tests --parallel 2 --target trg-updater stonekeep_updater_ui
            if ($LASTEXITCODE -ne 0) { throw 'The build failed.' } }
    }
    $list = if ($Hooks.ContainsKey('Files')) { $Hooks['Files'] } else {
        { param($buildDir) Get-UpdaterUiFiles $buildDir (Join-Path (Get-Msys2Root) 'clang64\bin') }
    }
    $start = if ($Hooks.ContainsKey('Start')) { $Hooks['Start'] } else {
        { param($context) $null = Start-Process -FilePath (Join-Path $context.Install.Path 'stonekeep.exe') -WorkingDirectory $context.Install.Path }
    }
    $processes = if ($Hooks.ContainsKey('Processes')) { $Hooks['Processes'] } else { { param($folder) Get-UpdaterUiProcesses $folder } }
    $parent = if ($Hooks.ContainsKey('Temp')) { $Hooks['Temp'] } else { [IO.Path]::GetTempPath() }
    $limit = if ($Hooks.ContainsKey('Minutes')) { $Hooks['Minutes'] } else { 30 }
    $quiet = if ($Hooks.ContainsKey('QuietSeconds')) { $Hooks['QuietSeconds'] } else { 5 }
    $seconds = if ($Hooks.ContainsKey('Seconds')) { $Hooks['Seconds'] } else { $null }
    $logRoot = if ($Hooks.ContainsKey('Logs')) { $Hooks['Logs'] } else { Join-Path $script:RepoRoot 'build\logs\updater-ui' }

    $saved = Save-UpdaterUiEnvironment
    $folder = $null
    $server = $null
    $lock = $null
    $context = $null
    $passed = $false
    $checked = $false
    # Stays when nothing else sets it: a stopped pipeline runs only the finally block.
    $reason = 'the run was stopped before the checks (Ctrl+C or a closed terminal)'
    try {
        Write-Step 'Building trg-updater and the test launcher (only what is out of date)'
        & $build $BuildDir | Out-Host

        Write-Step 'Preparing the throwaway installation and the fictitious release'
        $folder = New-UpdaterUiFolder $parent
        $files = & $list $BuildDir
        $current = (Get-Content -LiteralPath (Join-Path $script:RepoRoot 'VERSION') -Raw).Trim()
        $version = Get-UpdaterUiOfferedVersion $current $Scenario
        $context = @{ Folder = $folder; Scenario = $Scenario; Version = $version; Install = New-UpdaterUiInstall $folder $files
            Package = New-UpdaterUiPackage $folder $files $version }
        $server = Start-UpdaterUiServer $folder $context.Package $version $Scenario $limit $seconds
        $context.Url = $server.Url
        Write-UpdaterUiText (Join-Path $context.Install.Path $script:UpdaterUiMarker) "$($server.Url)/releases/latest`n$version`n"
        # An open handle without delete sharing: the helper can back the file up but cannot replace it.
        if ($Scenario -eq 'rollback') {
            $lock = [IO.File]::Open((Join-Path $context.Install.Path 'trg-updater.exe'), 'Open', 'Read', 'Read')
        }
        $childTemp = Join-Path $folder 'temp'
        New-Item -ItemType Directory -Path $childTemp | Out-Null

        # The launcher gets no STONEKEEP_ variable of this shell (one could point at the real game) and its own TEMP.
        foreach ($entry in @(Get-ChildItem Env: | Where-Object { $_.Name -like 'STONEKEEP_*' })) { Remove-Item -LiteralPath "Env:$($entry.Name)" }
        $env:TMP = $childTemp
        $env:TEMP = $childTemp
        $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
        Show-UpdaterUiSteps $folder $Scenario $current $version
        & $start $context | Out-Host
        Restore-UpdaterUiEnvironment $saved

        $deadline = [DateTime]::UtcNow.AddMinutes($limit)
        $idleSince = $null
        while ($true) {
            if (@(& $processes $folder).Count) { $idleSince = $null }
            elseif (-not $idleSince) {
                $idleSince = [DateTime]::UtcNow
                Write-Host "  No launcher is running; the checks follow in $quiet s."
            }
            elseif (([DateTime]::UtcNow - $idleSince).TotalSeconds -ge $quiet) { break }
            if ([DateTime]::UtcNow -ge $deadline) { throw "The launcher was still open after $limit minutes." }
            Start-Sleep -Milliseconds 200
        }

        Write-Host ''
        $failed = @(Write-UpdaterUiResult $context)
        $checked = $true
        $passed = $failed.Count -eq 0
        if (-not $passed) { $reason = "failed checks: $($failed -join '; ')" }
    } catch {
        $reason = $_.Exception.Message
        Write-Host "  [FAIL] $reason" -ForegroundColor Red
    } finally {
        Restore-UpdaterUiEnvironment $saved
        if ($lock) { $lock.Dispose() }
        if ($folder) {
            foreach ($process in @(& $processes $folder)) { Stop-Process -InputObject $process -Force -ErrorAction SilentlyContinue }
        }
        if ($server -and -not $server.Process.HasExited) { $server.Process.Kill(); $null = $server.Process.WaitForExit(5000) }
        if ($context) {
            if (-not $checked) {
                Write-Host ''
                Write-Host '  The installation as the run left it:'
                try { $null = Write-UpdaterUiResult $context } catch { Write-Host "  the checks could not run: $($_.Exception.Message)" }
            }
            try { Write-Host "  Logs: $(Save-UpdaterUiLogs $context $logRoot)" } catch { Write-Host "  Logs not copied: $($_.Exception.Message)" }
        }
        if ($folder) {
            if ($passed -and -not (Remove-UpdaterUiFolder $folder $parent)) {
                $passed = $false
                $reason = 'every check passed, but the folder could not be removed (a file in use or a link)'
            }
            if (-not $passed) {
                Write-Host "  The test folder was kept for inspection: $folder"
                Write-Host "  Reason: $reason"
            }
        }
    }
    Write-Host ''
    if ($passed) { Write-Host 'UPDATER UI TEST: AUTOMATIC CHECKS PASSED' -ForegroundColor Green; return 0 }
    Write-Host 'UPDATER UI TEST: FAILED' -ForegroundColor Red
    return 1
}
