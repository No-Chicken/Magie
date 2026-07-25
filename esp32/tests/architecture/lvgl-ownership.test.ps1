Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path $PSScriptRoot 'architecture-gate.psm1') -Force

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$baseline = @(Test-EEBadgeLvglOwnership -ProjectRoot $projectRoot)
if ($baseline.Count -ne 0) {
    throw "Baseline LVGL ownership violations: $($baseline.Code -join ', ')"
}

$fixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-lvgl-owner-' + [Guid]::NewGuid().ToString('N'))
try {
    New-Item -ItemType Directory -Path (Join-Path $fixture 'components/ui') `
        -Force | Out-Null
    Set-Content -LiteralPath (Join-Path $fixture 'components/ui/bad.c') `
        -Encoding utf8 -Value @'
void duplicate_lvgl_worker(void)
{
    lv_timer_handler();
}
'@
    $violations = @(Test-EEBadgeLvglOwnership -ProjectRoot $fixture)
    if ($violations.Count -ne 1 -or
        $violations[0].Code -cne 'DEVICE_CALLS_LV_TIMER_HANDLER') {
        throw 'Duplicate LVGL timer handler was not rejected'
    }
} finally {
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    $fixtureFull = [IO.Path]::GetFullPath($fixture)
    if ($fixtureFull.StartsWith($tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
        (Test-Path -LiteralPath $fixtureFull)) {
        Remove-Item -LiteralPath $fixtureFull -Recurse -Force
    }
}

Write-Output 'EEBADGE_LVGL_OWNERSHIP_OK adapter_worker=1 device_timer_calls=0'
