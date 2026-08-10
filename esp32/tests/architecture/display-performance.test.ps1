Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$viewHeaderPath = Join-Path $projectRoot (
    'components/ui/apps/wallpaper/wallpaper_view.h')
$viewPath = Join-Path $projectRoot (
    'components/ui/apps/wallpaper/wallpaper_view.c')
$controllerPath = Join-Path $projectRoot (
    'components/ui/apps/wallpaper/wallpaper_controller.c')
$viewHeader = Get-Content -Raw -LiteralPath $viewHeaderPath
$view = Get-Content -Raw -LiteralPath $viewPath
$controller = Get-Content -Raw -LiteralPath $controllerPath

foreach ($token in @(
    'wallpaper_view_pairing_t',
    'bool visible;',
    'uint8_t seconds_remaining;',
    'char passkey[APP_UI_WALLPAPER_PASSKEY_BYTES];',
    'wallpaper_view_pairing_t pairing;'
)) {
    if (-not $viewHeader.Contains($token)) {
        throw "Wallpaper pairing render contract is missing: $token"
    }
}

foreach ($token in @(
    's_pairing_overlay',
    'Pair new device',
    'Confirm this code on your phone',
    'pairing_overlay_event_cb',
    'register_pairing_overlay_events',
    'lv_obj_move_foreground(s_pairing_overlay)',
    'lv_obj_delete(s_pairing_overlay)',
    's_data.pairing.visible'
)) {
    if (-not $view.Contains($token)) {
        throw "Wallpaper dedicated pairing modal is missing: $token"
    }
}
$pairingEventMatch = [regex]::Match(
    $view,
    '(?s)static\s+void\s+reset_pairing_hold\s*\(.*?' +
    '(?=static\s+void\s+register_pairing_overlay_events)')
if (-not $pairingEventMatch.Success) {
    throw 'Wallpaper pairing overlay event boundary is missing'
}
$pairingEvent = $pairingEventMatch.Value
foreach ($token in @(
    'hold_begin',
    'hold_release',
    'hold_cancel'
)) {
    if (-not $pairingEvent.Contains($token)) {
        throw "Wallpaper pairing exit lifecycle is missing: $token"
    }
}
foreach ($forbiddenCallback in @(
    'swipe_begin',
    'transition_complete',
    'transition_cancel',
    'delete_reveal',
    'delete_tap',
    'delete_close',
    'preview_request',
    'preview_close',
    'frame_draw_complete',
    'interaction_complete'
)) {
    if ($pairingEvent.Contains($forbiddenCallback)) {
        throw (
            'Wallpaper pairing overlay invokes a gallery callback: ' +
            $forbiddenCallback)
    }
}
if ($view -match '\bs_pairing_(?:timer|deadline|candidate|message)\b') {
    throw 'Wallpaper modal must remain value-only and timer-free'
}

foreach ($token in @(
    'data.pairing.visible',
    'data.pairing.seconds_remaining',
    'data.pairing.passkey',
    '!data.pairing.visible'
)) {
    if (-not $controller.Contains($token)) {
        throw "Wallpaper controller pairing mapping is missing: $token"
    }
}
foreach ($forbidden in @(
    'status = "Pairing"',
    '"Code %.6s"'
)) {
    if ($controller.Contains($forbidden)) {
        throw "Wallpaper still renders the pairing code inline: $forbidden"
    }
}

& (Join-Path (Split-Path -Parent $PSScriptRoot) (
    'bsp/display-performance.test.ps1'))

Write-Output (
    'EEBADGE_WALLPAPER_PAIRING_MODAL_OK ' +
    'overlay=fixed input=blocked exit=hold-only ownership=balanced')
