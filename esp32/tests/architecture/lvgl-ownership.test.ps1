Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path $PSScriptRoot 'architecture-gate.psm1') -Force

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

function Assert-AnimationPlayerLvglFree {
    param([Parameter(Mandatory = $true)][string]$Text)
    if ($Text -match '(?im)^\s*#\s*include\s*[<"][^>"]*lvgl' -or
        $Text -match '\blv_(?:obj|image|timer|display|event|anim)_') {
        throw 'Wallpaper animation player must remain LVGL-free'
    }
}

$playerRoot = Join-Path $projectRoot 'components/wallpaper_animation'
$playerText = (Get-ChildItem -LiteralPath $playerRoot -Recurse -File |
    Where-Object { $_.Extension -in @('.c', '.h') } |
    ForEach-Object { Get-Content -Raw -LiteralPath $_.FullName }) -join "`n"
Assert-AnimationPlayerLvglFree -Text $playerText
$playerMutationRejected = $false
try {
    Assert-AnimationPlayerLvglFree -Text (
        $playerText + "`nvoid bad(void) { lv_image_set_src(0, 0); }")
} catch {
    $playerMutationRejected = $true
}
if (-not $playerMutationRejected) {
    throw 'Wallpaper player LVGL mutation escaped the ownership gate'
}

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

Write-Output 'EEBADGE_LVGL_OWNERSHIP_OK adapter_worker=1 device_timer_calls=0 animation_player_lvgl=0'
