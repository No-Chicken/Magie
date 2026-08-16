Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$parser=Join-Path $projectRoot 'tools/parse_navigation_trace.py'
$python=(Get-Command python.exe -ErrorAction Stop).Source
$temp=Join-Path $env:TEMP ('nav-parser-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $temp | Out-Null
function New-ValidTrace([int]$Qualified,[int]$Applied,[int]$Rejected) {
    $lines=[Collections.Generic.List[string]]::new()
    for($g=1;$g-le $Qualified;$g++) {
        $isRejected=$g-gt $Applied
        $outcome=if($isRejected){'rejected_full'}elseif($g-eq 1){'submitted_ready'}else{'queued_ready'}
        $lines.Add("EEBADGE_NAV_GESTURE session=7 gesture=$g dir=1 outcome=$outcome")
        if($isRejected){continue}
        $request=1000+$g; $digest='{0:x8}' -f $g
        $lines.Add("EEBADGE_NAV_SUBMIT session=7 gesture=$g request=$request digest=$digest")
        $lines.Add("EEBADGE_NAV_TASK session=7 request=$request digest=$digest result=accepted reason=none")
        $lines.Add("EEBADGE_NAV_TASK session=7 request=$request digest=$digest result=applied reason=none")
        $lines.Add("EEBADGE_NAV_PRESENT session=7 gesture=$g request=$request result=completed")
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
$normal=New-ValidTrace 20 20 0
$overflow=New-ValidTrace 34 33 1
Invoke-Parser (Write-Lines normal $normal) 20 20 0 $true
Invoke-Parser (Write-Lines overflow $overflow) 34 33 1 $true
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
Remove-Item -LiteralPath $temp -Recurse -Force
Write-Output 'EEBADGE_NAVIGATION_TRACE_PARSER_OK pass=3 mutations=6 prefix=esp_logi'
