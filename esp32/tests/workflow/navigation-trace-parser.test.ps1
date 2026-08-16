Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$parser=Join-Path $projectRoot 'tools/parse_navigation_trace.py'
$python=(Get-Command python.exe -ErrorAction Stop).Source
$temp=Join-Path $env:TEMP ('nav-parser-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $temp | Out-Null
function New-ValidTrace([int]$Qualified,[int]$Applied,[int]$Rejected,
    [int]$GestureBase=1,[int]$Session=7) {
    $lines=[Collections.Generic.List[string]]::new()
    for($ordinal=1;$ordinal-le $Qualified;$ordinal++) {
        $g=$GestureBase+$ordinal-1
        $isRejected=$ordinal-gt $Applied
        $outcome=if($isRejected){'rejected_full'}elseif($ordinal-eq 1){'submitted_ready'}else{'queued_ready'}
        $lines.Add("EEBADGE_NAV_GESTURE session=$Session gesture=$g dir=1 outcome=$outcome")
        if($isRejected){continue}
        $request=1000+$ordinal; $digest='{0:x8}' -f $ordinal
        $lines.Add("EEBADGE_NAV_SUBMIT session=$Session gesture=$g request=$request digest=$digest")
        $lines.Add("EEBADGE_NAV_TASK session=$Session request=$request digest=$digest result=accepted reason=none")
        $lines.Add("EEBADGE_NAV_TASK session=$Session request=$request digest=$digest result=applied reason=none")
        $lines.Add("EEBADGE_NAV_PRESENT session=$Session gesture=$g request=$request result=completed")
    }
    $queued=$Applied-1
    $lines.Add("EEBADGE_NAV_SUMMARY qualified=$Qualified submitted=1 queued=$queued rejected=$Rejected task_applied=$Applied task_rejected=0 task_degraded=0 presented=$Applied pending=0")
    return @($lines)
}
function Write-Lines([string]$Name,[string[]]$Lines) {
    $path=Join-Path $temp "$Name.log"
    [IO.File]::WriteAllLines($path,$Lines,[Text.UTF8Encoding]::new($false)); return $path
}
function Invoke-Parser([string]$Path,[int]$Q,[int]$A,[int]$R,[bool]$Pass) {
    $oldEap=$ErrorActionPreference
    try {
        $ErrorActionPreference='Continue'
        & $python $parser --input $Path --qualified $Q --applied $A --rejected $R *> $null
        $exit=$LASTEXITCODE
    } finally {
        $ErrorActionPreference=$oldEap
    }
    if($Pass-and $exit-ne 0){throw "Expected parser PASS: $Path"}
    if(-not $Pass-and $exit-eq 0){throw "Expected parser FAIL: $Path"}
}
$hostSource=Join-Path $projectRoot 'tests/host'
$hostBuild=Join-Path $projectRoot '.cache/host-tests/app-events'
& cmake -S $hostSource -B $hostBuild -G 'MinGW Makefiles' `
    "-DEEBADGE_PROJECT_ROOT=$projectRoot" *> $null
if($LASTEXITCODE-ne 0){throw 'Real trace host configure failed'}
& cmake --build $hostBuild --target app_interaction_bindings_test *> $null
if($LASTEXITCODE-ne 0){throw 'Real trace host build failed'}
$captureExecutable=Join-Path $hostBuild 'app_interaction_bindings_test.exe'
function Invoke-RealCapture(
    [string]$Mode,[int]$Qualified,[int]$Applied,[int]$Rejected) {
    $capturePath=Join-Path $temp "real-production-$Mode.log"
    $oldCapture=[Environment]::GetEnvironmentVariable('EEBADGE_NAV_TRACE_CAPTURE_ONLY')
    try {
        $env:EEBADGE_NAV_TRACE_CAPTURE_ONLY=$Mode
        & $captureExecutable 2>&1 | Set-Content -LiteralPath $capturePath -Encoding UTF8
        if($LASTEXITCODE-ne 0){throw "Real trace producer fixture failed: $Mode"}
    } finally {
        if($null-eq $oldCapture){Remove-Item Env:EEBADGE_NAV_TRACE_CAPTURE_ONLY -ErrorAction SilentlyContinue}
        else{$env:EEBADGE_NAV_TRACE_CAPTURE_ONLY=$oldCapture}
    }
    Invoke-Parser $capturePath $Qualified $Applied $Rejected $true
    return @(Get-Content -LiteralPath $capturePath)
}
$animationFirst=Invoke-RealCapture animation-first 1 1 0
$workerFirst=Invoke-RealCapture worker-first 1 1 0
$laterLocalReject=Invoke-RealCapture later-local-reject 1 0 1
$animationPresent=[Array]::FindIndex($animationFirst,[Predicate[string]]{param($line)$line -match 'EEBADGE_NAV_PRESENT '})
$animationApplied=[Array]::FindIndex($animationFirst,[Predicate[string]]{param($line)$line -match 'result=applied '})
$workerPresent=[Array]::FindIndex($workerFirst,[Predicate[string]]{param($line)$line -match 'EEBADGE_NAV_PRESENT '})
$workerApplied=[Array]::FindIndex($workerFirst,[Predicate[string]]{param($line)$line -match 'result=applied '})
if($animationPresent-lt 0-or $animationPresent-ge $animationApplied){throw 'Animation-first producer order not captured'}
if($workerApplied-lt 0-or $workerApplied-ge $workerPresent){throw 'Worker-first producer order not captured'}
if(@($laterLocalReject|Where-Object{$_ -match 'result=applied '}).Count-ne 0 -or
   @($laterLocalReject|Where-Object{$_ -match 'EEBADGE_NAV_SUBMIT '}).Count-ne 1 -or
   -not ($laterLocalReject|Where-Object{$_ -match 'PROJECTION session=\d+ .*navigation_request=0 '})) {
    throw 'Later-local-reject producer profile is incomplete'
}
$normal=New-ValidTrace 20 20 0
$overflow=New-ValidTrace 34 33 1
Invoke-Parser (Write-Lines normal $normal) 20 20 0 $true
Invoke-Parser (Write-Lines overflow $overflow) 34 33 1 $true
$terminalBeforeFinal=@(
    'EEBADGE_NAV_GESTURE session=17 gesture=81 dir=1 outcome=submitted_ready',
    'EEBADGE_NAV_SUBMIT session=17 gesture=81 request=91 digest=00000091',
    'EEBADGE_NAV_TASK session=17 request=91 digest=00000091 result=accepted reason=none',
    'EEBADGE_NAV_PRESENT session=17 gesture=81 request=91 result=completed',
    'EEBADGE_NAV_SUMMARY qualified=1 submitted=1 queued=0 rejected=0 task_applied=1 task_rejected=0 task_degraded=0 presented=1 pending=0',
    'EEBADGE_NAV_TASK session=17 request=91 digest=00000091 result=applied reason=none',
    'EEBADGE_NAV_SUMMARY qualified=1 submitted=1 queued=0 rejected=0 task_applied=1 task_rejected=0 task_degraded=0 presented=1 pending=0'
)
Invoke-Parser (Write-Lines terminal-before-final-summary $terminalBeforeFinal) 1 1 0 $true
$badPresentedPrefix=@($terminalBeforeFinal)
$badPresentedPrefix[4]=$badPresentedPrefix[4] -replace 'presented=1 pending=0','presented=0 pending=1'
Invoke-Parser (Write-Lines summary-presented-prefix $badPresentedPrefix) 1 1 0 $false
$nonOneBase=New-ValidTrace 20 20 0 4001 9
Invoke-Parser (Write-Lines non-one-gesture-base $nonOneBase) 20 20 0 $true
$multipleSummary=@($normal[0..4]) +
    'EEBADGE_NAV_SUMMARY qualified=1 submitted=1 queued=0 rejected=0 task_applied=1 task_rejected=0 task_degraded=0 presented=1 pending=0' +
    @($normal[5..($normal.Count-1)])
Invoke-Parser (Write-Lines multiple-consistent-summaries $multipleSummary) 20 20 0 $true
$withProjection=@($normal[0..2]) +
    'I (12346) wallpaper_nav: EEBADGE_NAV_PROJECTION session=7 generation=3 navigation_request=1001 worker_request=44 status=ready reason=none' +
    @($normal[3..($normal.Count-1)])
Invoke-Parser (Write-Lines session-projection-prefix $withProjection) 20 20 0 $true
$prefixed=@($normal|ForEach-Object{"I (12345) wallpaper_nav: $_"})
Invoke-Parser (Write-Lines esp-log-prefix $prefixed) 20 20 0 $true
$duplicateTask=@($normal); $duplicateTask=$duplicateTask[0..2]+$duplicateTask[2]+$duplicateTask[3..($duplicateTask.Count-1)]
Invoke-Parser (Write-Lines duplicate-task $duplicateTask) 20 20 0 $false
$missingPresent=@($normal|Where-Object{$_-notmatch 'PRESENT session=7 gesture=10 '})
Invoke-Parser (Write-Lines missing-present $missingPresent) 20 20 0 $false
$rejectedSubmit = @(
    $overflow[0..($overflow.Count - 2)]
    'EEBADGE_NAV_SUBMIT session=7 gesture=34 request=1034 digest=00000022'
    $overflow[-1]
)
Invoke-Parser (Write-Lines rejected-submit $rejectedSubmit) 34 33 1 $false
$reordered=@($normal); $a=[Array]::IndexOf($reordered,
    'EEBADGE_NAV_TASK session=7 request=1001 digest=00000001 result=accepted reason=none')
$b=$a+1; $swap=$reordered[$a]; $reordered[$a]=$reordered[$b]; $reordered[$b]=$swap
Invoke-Parser (Write-Lines reordered $reordered) 20 20 0 $false
$missingGesture=@($normal|Where-Object{$_-notmatch 'GESTURE session=7 gesture=10 '})
Invoke-Parser (Write-Lines missing-gesture $missingGesture) 20 20 0 $false
$duplicateGesture = @($normal[0]) + @($normal)
Invoke-Parser (Write-Lines duplicate-gesture $duplicateGesture) 20 20 0 $false
$badOutcome=@($normal)
$badOutcome[0]=$badOutcome[0] -replace 'submitted_ready$','accepted'
Invoke-Parser (Write-Lines malformed-outcome $badOutcome) 20 20 0 $false
$sessionMismatch=@($normal)
$sessionMismatch[1]=$sessionMismatch[1] -replace 'session=7','session=8'
Invoke-Parser (Write-Lines session-tuple-mismatch $sessionMismatch) 20 20 0 $false
$taskSessionMismatch=@($normal)
$taskSessionMismatch[2]=$taskSessionMismatch[2] -replace 'session=7','session=8'
Invoke-Parser (Write-Lines task-session-mismatch $taskSessionMismatch) 20 20 0 $false
$digestMismatch=@($normal)
$digestMismatch[2]=$digestMismatch[2] -replace 'digest=00000001','digest=ffffffff'
Invoke-Parser (Write-Lines task-digest-mismatch $digestMismatch) 20 20 0 $false
$orphanTask=@($normal[0..($normal.Count-2)]) +
    'EEBADGE_NAV_TASK session=7 request=9999 digest=ffffffff result=applied reason=none' +
    $normal[-1]
Invoke-Parser (Write-Lines orphan-task $orphanTask) 20 20 0 $false
$orphanPresent=@($normal[0..($normal.Count-2)]) +
    'EEBADGE_NAV_PRESENT session=7 gesture=9999 request=9999 result=completed' +
    $normal[-1]
Invoke-Parser (Write-Lines orphan-present $orphanPresent) 20 20 0 $false
$submitBeforeGesture=@($normal)
$swap=$submitBeforeGesture[0];$submitBeforeGesture[0]=$submitBeforeGesture[1]
$submitBeforeGesture[1]=$swap
Invoke-Parser (Write-Lines submit-before-gesture $submitBeforeGesture) 20 20 0 $false
$globalFifo=@($normal[0],$normal[5]) + @($normal[6..9]) +
    @($normal[1..4]) + @($normal[10..($normal.Count-1)])
Invoke-Parser (Write-Lines global-fifo-reorder $globalFifo) 20 20 0 $false
$badProfile=@($normal)
$badProfile[-1]=$badProfile[-1] -replace 'submitted=1 queued=19','submitted=2 queued=18'
Invoke-Parser (Write-Lines submitted-queued-profile $badProfile) 20 20 0 $false
$orphanProjection=@($normal[0..($normal.Count-2)]) +
    'EEBADGE_NAV_PROJECTION session=7 generation=9 navigation_request=9999 worker_request=2 status=ready reason=none' +
    $normal[-1]
Invoke-Parser (Write-Lines orphan-projection $orphanProjection) 20 20 0 $false
$malformedPrefix=@($normal)
$malformedPrefix[0]='I (12345) wallpaper_nav: EEBADGE_NAV_GESTURE session=7 gesture=1 dir=0 outcome=submitted_ready'
Invoke-Parser (Write-Lines malformed-prefixed-line $malformedPrefix) 20 20 0 $false
$appliedWithoutAccepted=@($normal|Where-Object{$_-ne 'EEBADGE_NAV_TASK session=7 request=1001 digest=00000001 result=accepted reason=none'})
Invoke-Parser (Write-Lines applied-without-accepted $appliedWithoutAccepted) 20 20 0 $false
$taskRejected=@(
    'EEBADGE_NAV_GESTURE session=14 gesture=61 dir=1 outcome=submitted_ready',
    'EEBADGE_NAV_SUBMIT session=14 gesture=61 request=81 digest=00000081',
    'EEBADGE_NAV_TASK session=14 request=81 digest=00000081 result=rejected reason=busy',
    'EEBADGE_NAV_SUMMARY qualified=1 submitted=1 queued=0 rejected=0 task_applied=0 task_rejected=1 task_degraded=0 presented=0 pending=0'
)
Invoke-Parser (Write-Lines task-rejected $taskRejected) 1 0 0 $false
$taskDegraded=@(
    'EEBADGE_NAV_GESTURE session=15 gesture=62 dir=1 outcome=submitted_ready',
    'EEBADGE_NAV_SUBMIT session=15 gesture=62 request=82 digest=00000082',
    'EEBADGE_NAV_TASK session=15 request=82 digest=00000082 result=degraded reason=worker_timeout',
    'EEBADGE_NAV_SUMMARY qualified=1 submitted=1 queued=0 rejected=0 task_applied=0 task_rejected=0 task_degraded=1 presented=0 pending=0'
)
Invoke-Parser (Write-Lines task-degraded $taskDegraded) 1 0 0 $false
$unknownRefresh=@('EEBADGE_NAV_PROJECTION session=999 generation=1 navigation_request=0 worker_request=1 status=ready reason=none') + @($normal)
Invoke-Parser (Write-Lines unknown-refresh-session $unknownRefresh) 20 20 0 $false
$duplicateRealPresent=@($animationFirst)
$realPresentIndex=[Array]::FindIndex($duplicateRealPresent,[Predicate[string]]{param($line)$line -match 'EEBADGE_NAV_PRESENT '})
$duplicateRealPresent=$duplicateRealPresent[0..$realPresentIndex]+$duplicateRealPresent[$realPresentIndex]+$duplicateRealPresent[($realPresentIndex+1)..($duplicateRealPresent.Count-1)]
Invoke-Parser (Write-Lines duplicate-real-present $duplicateRealPresent) 1 1 0 $false
Remove-Item -LiteralPath $temp -Recurse -Force
Write-Output 'EEBADGE_NAVIGATION_TRACE_PARSER_OK real=3 pass=7 mutations=23 prefix=esp_logi'
