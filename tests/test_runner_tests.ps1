# Checks of tools\_test_runner.ps1 with synthetic steps: small console programs that meet through files in a temporary folder,
# so what may overlap and what may not is proven without relying on how long anything takes. Nothing here reads game data.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '..\tools\_common.ps1')
. (Join-Path $PSScriptRoot '..\tools\_test_history.ps1')
. (Join-Path $PSScriptRoot '..\tools\_progress.ps1')
. (Join-Path $PSScriptRoot '..\tools\_test_runner.ps1')
$failures = 0
$checks = 0
$output = New-Object System.Collections.Generic.List[string]

function Check([bool]$condition, [string]$what) {
    $script:checks++
    if (-not $condition) { $script:failures++; Write-Output "FAIL $what" }
}

# What the runner prints is kept, and part of what is checked.
function Write-Host($Object = '', $ForegroundColor = $null, [switch]$NoNewline) { $script:output.Add("$Object") }
function Write-Step([string]$Text) { $script:output.Add("==> $Text") }

$work = Join-Path ([IO.Path]::GetTempPath()) "stonekeep-test-runner-$PID"
New-Item -ItemType Directory -Force -Path $work | Out-Null
$shell = (Get-Process -Id $PID).Path

# A step that runs PowerShell code in the temporary folder: Enter/Leave hold a named resource nobody else may hold.
function New-Synthetic([string]$Key, [string]$Code, [string]$Lane = 'main', [switch]$Timing, [switch]$Final, $Nominal = $null,
                       [hashtable]$Environment = @{}, [string[]]$Scrub = @(), [string[]]$Targets = @(), [int]$Timeout = 0) {
    $file = Join-Path $work ("$Key.ps1" -replace ' ', '_')
    $prelude = @'
$ErrorActionPreference = 'Stop'
function Enter([string]$Name) { [IO.File]::Open((Join-Path $PSScriptRoot "$Name.lock"), 'CreateNew', 'Write', 'None') }
function Leave($Stream, [string]$Name) { $Stream.Dispose(); Remove-Item -LiteralPath (Join-Path $PSScriptRoot "$Name.lock") }
function Mark([string]$Name) { [IO.File]::WriteAllText((Join-Path $PSScriptRoot "$Name.mark"), 'x') }
function Seen([string]$Name) { Test-Path -LiteralPath (Join-Path $PSScriptRoot "$Name.mark") }
function Await([string]$Name) { $until = [DateTime]::UtcNow.AddSeconds(20); while (-not (Seen $Name)) { if ([DateTime]::UtcNow -gt $until) { throw "$Name never happened" }; [Threading.Thread]::Sleep(20) } }
'@
    [IO.File]::WriteAllText($file, "$prelude`n$Code`nexit 0`n")
    $command = { [pscustomobject]@{ Skip = ''; File = $shell; Arguments = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $file) } }.GetNewClosure()
    Test-Step "synthetic $Key" -Command $command -Key $Key -Lane $Lane -Timing:$Timing -Final:$Final -Nominal $Nominal `
        -Environment $Environment -Scrub $Scrub -Targets $Targets -Timeout $Timeout
}

function Start-Run($Tests, [bool]$Parallel) {
    Get-ChildItem -LiteralPath $work -File | Where-Object { $_.Extension -in '.lock', '.mark' } | Remove-Item -Force
    $script:output.Clear()
    $script:captured = @{}
    $script:skipped = @{}
    $script:exitCodes = @{}
    $script:failed = New-Object System.Collections.Generic.List[string]
    $script:Lanes.Clear()
    $script:FinishedRuns.Clear()
    $script:mode = 'synthetic'
    $script:BuildSeconds = 0
    $script:Clock = [Diagnostics.Stopwatch]::StartNew()
    $script:History = New-TestHistory (Join-Path $work 'history\timings.json')
    $groups = @($Tests | ForEach-Object { New-ProgressGroup (Get-TestName $_) $_.Platform $(if ($Parallel) { $_.Lane } else { 'main' }) ([int]($Parallel -and ($_.Timing -or $_.Final))) $_.Nominal })
    $script:Progress = New-ProgressReporter $groups 0 $false { param([string]$Text, [bool]$NoNewline) Write-Host $Text } 3600
    Invoke-TestList $Tests $Parallel
}

function State([string]$Name) { (Get-ProgressGroup $script:Progress $Name).State }

try {
    # The whole schedule: overlap where it is allowed, and never where it is not.
    $tests = @(
        (New-Synthetic 'm1' "Mark 'm1-runs'; Await 'e1-runs'; Await 'l1-runs'; `$s = Enter 'main'; 'm1 line'; Leave `$s 'main'; Mark 'm1-done'"),
        (New-Synthetic 'e1' "Mark 'e1-runs'; Await 'm1-runs'; Await 'l1-runs'; Await 'm2-done'; foreach (`$i in 1..40) { if (Seen 't1-runs') { throw 't1 did not wait' }; [Threading.Thread]::Sleep(25) }; Mark 'e1-done'; '3 checks, 0 failed'" 'b'),
        (New-Synthetic 't1' "Mark 't1-runs'; foreach (`$n in 'e1', 'l1', 'l2', 'm2') { if (-not (Seen `"`$n-done`")) { throw `"`$n was still running`" } }; `$s = Enter 'main'; 't1 line'; Leave `$s 'main'; Mark 't1-done'" 'main' -Timing),
        (New-Synthetic 'l1' "Mark 'l1-runs'; `$s = Enter 'wsl'; Await 'm1-runs'; Await 'e1-runs'; 'l1 line'; Leave `$s 'wsl'; Mark 'l1-done'" 'd'),
        (New-Synthetic 'l2' "if (-not (Seen 'l1-done')) { throw 'l1 and l2 share a lane' }; `$s = Enter 'wsl'; 'tests passed, 0 tests failed out of 12'; Leave `$s 'wsl'; Mark 'l2-done'" 'd'),
        (New-Synthetic 'm2' "if (-not (Seen 'm1-done')) { throw 'the main list is sequential' }; `$s = Enter 'main'; 'm2 line'; Leave `$s 'main'; Mark 'm2-done'"),
        (New-Synthetic 'f1' "foreach (`$n in 'e1', 'l1', 'l2', 't1', 'm2') { if (-not (Seen `"`$n-done`")) { throw `"`$n had not finished`" } }; 'f1 line'" 'main' -Final)
    )
    Start-Run $tests $true
    Check ($failed.Count -eq 0) "every group passes (failed: $($failed -join ', '); $($output -join ' / '))"
    Check (@($script:Progress.Groups | Where-Object { $_.State -ne 'PASS' }).Count -eq 0) 'and is accounted for'
    Check ($script:LiveNative.Count -eq 0) 'no process is left'
    foreach ($test in $tests) { Check (@($output | Where-Object { $_ -match "^==> (Running the|Finished in the background:) synthetic $($test.Key)`$" }).Count -eq 1) "$($test.Key) is announced once" }
    foreach ($name in 'e1', 'l1', 'l2') {
        $at = $output.IndexOf("==> Finished in the background: synthetic $name")
        Check ($at -ge 0 -and $output.GetRange($at, $output.Count - $at).IndexOf('    PASS') -le 3) "$name's result follows its heading"
    }
    Check ($captured['e1'] -contains '3 checks, 0 failed') 'a background group keeps all of its output'
    $running = @($output | Where-Object { $_ -match '^==> Running the synthetic ' } | ForEach-Object { $_.Split(' ')[-1] }) -join ' '
    Check ($running -eq 'm1 m2 t1 f1') "main list order: $running"
    Check ((Get-ProgressGroup $script:Progress 'l2').Checks -eq 12) 'the check count of a ctest group'
    Check ((Get-ProgressGroup $script:Progress 'e1').Checks -eq 3) 'the check count of a suite'
    Check ((Save-TestHistory $script:History) -and (New-TestHistory $script:History.Path).Groups.Count -eq 7) 'every pass has a duration'
    Check ((New-TestHistory $script:History.Path).Groups.ContainsKey('windows|synthetic|l2')) 'stored under platform, mode and group'

    # A failure in a lane: its whole output, its exit code, and the rest of the lane still runs.
    $tests = @(
        (New-Synthetic 'ok' "Await 'bad-done'; 'ok'"),
        (New-Synthetic 'bad' "'hidden detail'; [Console]::Error.WriteLine('on the error stream'); 'FAIL line 7'; Mark 'bad-done'; exit 3" 'd'),
        (New-Synthetic 'next' "'next'" 'd'),
        (Test-Step 'synthetic skipped' -Command { Skipped 'no such platform' } -Key 'Linux skipped' -Lane 'd'),
        (Test-Step 'synthetic missing' -Command { [pscustomobject]@{ Skip = ''; File = (Join-Path $work 'no-such-program.exe'); Arguments = @() } } -Key 'missing' -Lane 'd')
    )
    Remove-Item -LiteralPath (Join-Path $work 'history') -Recurse -Force
    Start-Run $tests $true
    Check (($failed -join ' ') -eq 'bad missing' -and $exitCodes['bad'] -eq 3) "only the failures fail ($($failed -join ' '))"
    $at = $output.IndexOf('==> Finished in the background: synthetic bad')
    $block = $output.GetRange($at, [Math]::Min(8, $output.Count - $at)) -join "`n"
    foreach ($part in 'hidden detail', 'on the error stream', 'FAIL line 7', '    FAIL: bad (exit code 3, 0x00000003)') { Check ($block.Contains($part)) "the failed group shows '$part'" }
    Check ((State 'next') -eq 'PASS' -and (State 'Linux skipped') -eq 'SKIPPED' -and (State 'missing') -eq 'FAIL' -and $skipped['Linux skipped'] -eq 'no such platform') 'the lane goes on after a failure'
    Check ($output -contains '    SKIPPED: no such platform') 'a skip names its reason'
    $logs = Join-Path $work 'history\failures'
    $badLog = @(Get-Content -LiteralPath (Join-Path $logs 'bad.log') -ErrorAction SilentlyContinue)
    Check ($badLog.Count -gt 0 -and $badLog[0].StartsWith('# bad (exit code 3, 0x00000003)') -and ($badLog -contains 'hidden detail') -and ($badLog -contains 'FAIL line 7')) 'a failed group keeps its whole output'
    Check (@(Get-ChildItem -LiteralPath $logs -File).Name -notcontains 'ok.log' -and @(Get-ChildItem -LiteralPath $logs -File).Name -notcontains 'next.log') 'a group that passed leaves no failure log'
    Check (@($output -like '    output kept in *bad.log').Count -eq 1) 'the failure names where its output is kept'
    $null = Save-TestHistory $script:History
    $stored = @((New-TestHistory $script:History.Path).Groups.Keys | Sort-Object) -join ' '
    Check ($stored -eq 'windows|synthetic|next windows|synthetic|ok') "only passes are timed: $stored"

    # The same steps one after another.
    $tests = @(
        (New-Synthetic 'a' "`$s = Enter 'alone'; 'a'; Leave `$s 'alone'" 'd'),
        (New-Synthetic 'b' "`$s = Enter 'alone'; 'b'; Leave `$s 'alone'" 'b'),
        (New-Synthetic 'c' "`$s = Enter 'alone'; '@@stonekeep-progress checks=5 total=10 estimate=1 detail=half'; 'c'; Leave `$s 'alone'" 'main' -Timing)
    )
    Start-Run $tests $false
    Check ($failed.Count -eq 0 -and $script:Lanes.Count -eq 0 -and (@($script:Progress.Groups | ForEach-Object { $_.Start }) -join ' ') -eq (@($script:Progress.Groups | ForEach-Object { $_.Start } | Sort-Object) -join ' ')) 'sequential mode runs one group at a time, in order'
    Check ((Get-ProgressGroup $script:Progress 'c').Checks -eq 5 -and -not ($captured['c'] -match 'stonekeep-progress')) 'progress lines feed the display and stay out of the output'

    # The environment of a step: what hands game data to a test is removed, a step's own variables are added.
    $env:STONEKEEP_GAME = 'C:\not\a\real\game'
    try {
        $tests = @(
            (New-Synthetic 'scrubbed' "if (`$env:STONEKEEP_GAME) { throw 'the game folder reached the step' }; if (`$env:STONEKEEP_SYNTHETIC -ne 'yes') { throw 'the step variable is missing' }; 'environment ok'" 'main' -Environment @{ STONEKEEP_SYNTHETIC = 'yes' } -Scrub @('STONEKEEP_GAME')),
            (New-Synthetic 'kept' "if (`$env:STONEKEEP_GAME -ne 'C:\not\a\real\game') { throw 'a step that is not scrubbed lost the variable' }; 'kept ok'"),
            (New-Synthetic 'owner' "if (-not `$env:STONEKEEP_RUN_OWNER) { throw 'the child carries no owner mark' }; if ((`$env:WSLENV -split ':') -notcontains 'STONEKEEP_RUN_OWNER/u') { throw 'WSL would not pass the owner mark' }; 'owner ok'")
        )
        Start-Run $tests $false
        Check ($failed.Count -eq 0) "scrub, environment and owner mark ($($failed -join ' '); $($output -join ' / '))"
        Check ($env:STONEKEEP_GAME -eq 'C:\not\a\real\game') 'and the caller keeps its own environment'
    } finally { Remove-Item Env:\STONEKEEP_GAME -ErrorAction SilentlyContinue }

    # A target that did not build blocks the groups that need it, and only those.
    $script:StaleTargets = @('stonekeep_broken_tests')
    $tests = @((New-Synthetic 'needs' "'never runs'" 'main' -Targets @('stonekeep_broken_tests')), (New-Synthetic 'independent' "'runs'" 'main' -Targets @('stonekeep_other_tests')))
    Start-Run $tests $false
    $script:StaleTargets = @()
    Check ($failed.Count -eq 0 -and $skipped['needs'] -like 'blocked: stonekeep_broken_tests did not build' -and (State 'independent') -eq 'PASS' -and -not $captured.ContainsKey('needs')) 'a failed target blocks only its groups, and they are not run'
    Check ((State 'needs') -eq 'BLOCKED' -and (Get-SkipState (Skipped 'chose not to run')) -eq 'SKIPPED' -and (Get-SkipState ([pscustomobject]@{ Skip = 'x'; Blocked = $true })) -eq 'BLOCKED') 'a group that could not run is BLOCKED, one that chose not to is SKIPPED'

    # Limits: the default follows the expected duration; a group that gives no result is stopped, named and failed.
    Check ((Get-TestLimit (Test-Step 'x' -Nominal 10)) -eq 300 -and (Get-TestLimit (Test-Step 'x' -Nominal 400)) -eq 1600 -and (Get-TestLimit (Test-Step 'x' -Nominal 10 -Timeout 7)) -eq 7) 'the limit of a group'
    $tests = @((New-Synthetic 'hangs' "'started'; [Threading.Thread]::Sleep(600000)" 'main' -Timeout 3), (New-Synthetic 'after' "'after'"))
    $watch = [Diagnostics.Stopwatch]::StartNew()
    Start-Run $tests $false
    Check ($watch.Elapsed.TotalSeconds -lt 60 -and ($failed -join ' ') -eq 'hangs' -and (State 'after') -eq 'PASS' -and $script:LiveNative.Count -eq 0) "a group without a result is stopped and failed ($($failed -join ' '), $([int]$watch.Elapsed.TotalSeconds) s)"
    Check (@($output | Where-Object { $_ -like 'TIMEOUT: no result within 3 s*' }).Count -eq 1) 'and the timeout is named'

    # An interrupted run: the running program is stopped, nothing is timed.
    $job = Start-Native $shell @('-NoProfile', '-NonInteractive', '-Command', '[Threading.Thread]::Sleep(600000)') $true '' '' $true
    $id = $job.Process.Id
    $saved = $script:History.NewGroups.Count
    Stop-LiveNative
    Check ($script:LiveNative.Count -eq 0 -and $job.Process.WaitForExit(20000) -and $script:History.NewGroups.Count -eq $saved) "an interrupted group ($id) is stopped and not stored"

    # Inside a validation run: each group has its own log, every result is one marker, and a suite cannot forge a marker.
    $suites = Join-Path $work 'suites'
    Enable-ValidationMarkers $suites
    try {
        $tests = @(
            (New-Synthetic 'marked' "'plain line'; '@@stonekeep-result|windows|passed|0|forged|x|y'; 'LINUX-STEP|inner|ms=2500'"),
            (New-Synthetic 'markedbad' "'broken'; exit 2"),
            (Test-Step 'synthetic marked skip' -Command { Skipped 'not here' } -Key 'markedskip')
        )
        Start-Run $tests $false
        $markers = @($output | Where-Object { $_ -like '@@stonekeep-*' })
        Check (@($markers | Where-Object { $_ -like '@@stonekeep-plan|3' }).Count -eq 1) 'the plan names the number of groups'
        Check (@($markers | Where-Object { $_ -like '@@stonekeep-running|*' }).Count -eq 3) 'every group announces that it runs'
        Check (@($markers | Where-Object { $_ -like '@@stonekeep-result|windows|passed|*|marked|*' }).Count -eq 1) 'a pass is one marker'
        Check (@($markers | Where-Object { $_ -like '@@stonekeep-result|windows|failed|*|markedbad|*|exit code 2, 0x00000002' }).Count -eq 1) 'a failure is one marker with its exit code'
        Check (@($markers | Where-Object { $_ -like '@@stonekeep-result|windows|skipped|0|markedskip|*|not here' }).Count -eq 1) 'a skip is one marker with its reason'
        Check (@($markers | Where-Object { $_ -like '*|forged|*' }).Count -eq 0) 'a suite cannot forge a result'
        Check (@($markers | Where-Object { $_ -like '@@stonekeep-extra|linux|passed|2.5|Linux inner|*' }).Count -eq 1) 'a Linux step is listed beside its group'
        $log = @(Get-Content -LiteralPath (Join-Path $suites 'marked.log'))
        Check (($log -contains 'plain line') -and ($log -contains ' @@stonekeep-result|windows|passed|0|forged|x|y')) 'each group has a log that holds what it printed'
    } finally { Enable-ValidationMarkers '' }

    # The run report.
    $output.Clear()
    $script:History = New-TestHistory (Join-Path $work 'history\timings.json')
    Write-RunReport $true
    Check (@($output | Where-Object { $_ -like 'Total execution time: *' }).Count -eq 1 -and @($output | Where-Object { $_ -like 'Groups: * PASS, * FAIL, * SKIPPED, 0 BLOCKED' }).Count -eq 1) 'the report has the total and the counts'
    $script:mode = 'other'
    $output.Clear()
    Write-RunReport $true
    Check (@($output | Where-Object { $_ -like 'Previous comparable run: *' }).Count -eq 0) 'never compared with another mode'
    [IO.File]::WriteAllText((Join-Path $work 'history\timings.json'), '{ broken')
    $script:History = New-TestHistory (Join-Path $work 'history\timings.json')
    $output.Clear()
    Write-RunReport $false
    Check (@($output | Where-Object { $_ -like 'Timing history: the file was not readable*' }).Count -eq 1 -and $output -contains 'Run interrupted before the last group finished.') 'a damaged history and an interrupted run are named'

    # A step whose command cannot be built, or has no Skip property, fails that step alone: counted, named, never skipped.
    $tests = @(
        (Test-Step 'synthetic throws' -Command { throw 'preparation exploded' } -Key 'throws'),
        (Test-Step 'synthetic no skip' -Command { [pscustomobject]@{ File = 'x'; Arguments = @() } } -Key 'noskip'),
        (Test-Step 'synthetic block throws' -Block { throw 'block exploded' } -Key 'blockthrows'),
        (New-Synthetic 'after2' "'after'")
    )
    Start-Run $tests $false
    Check (($failed -join ' ') -eq 'throws noskip blockthrows' -and $skipped.Count -eq 0 -and (State 'after2') -eq 'PASS') "build failures fail only their step ($($failed -join ' '))"
    Check (@($output | Where-Object { $_ -like '*throws could not be prepared: preparation exploded*' }).Count -ge 1 -and
           @($output | Where-Object { $_ -like '*noskip could not be prepared:*Skip*' }).Count -ge 1) 'and name the cause'
    $tests = @((Test-Step 'synthetic lane throws' -Command { throw 'lane exploded' } -Key 'lanethrows' -Lane 'd'), (New-Synthetic 'lanenext' "'x'" 'd'), (New-Synthetic 'mainstep' "'y'"))
    Start-Run $tests $true
    Check (($failed -join ' ') -eq 'lanethrows' -and (State 'lanenext') -eq 'PASS' -and (State 'mainstep') -eq 'PASS' -and $skipped.Count -eq 0) 'a lane command that cannot be built fails alone and the lane goes on'
} finally {
    Stop-LiveNative
    if ($work.StartsWith([IO.Path]::GetTempPath(), [StringComparison]::OrdinalIgnoreCase) -and (Split-Path -Leaf $work) -like 'stonekeep-test-runner-*') {
        Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
    }
}

if ($failures) { Write-Output "$failures of $checks test runner checks failed"; exit 1 }
Write-Output "test runner tests: $checks checks, 0 failed"
exit 0
