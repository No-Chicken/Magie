Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$modal = Get-Content -Raw -LiteralPath (Join-Path $projectRoot (
    'components/ui/pages/ui_wallpaper_rebind_modal.c'))
$wallpaperRoot = Get-Content -Raw -LiteralPath (Join-Path $projectRoot (
    'components/ui/apps/wallpaper/wallpaper_root.c'))
$globalSettings = Get-Content -Raw -LiteralPath (Join-Path $projectRoot (
    'components/ui/pages/ui_global_settings_sheet.c'))
$uiSource = Get-Content -Raw -LiteralPath (Join-Path $projectRoot (
    'components/ui/ui.c'))
$controller = Get-Content -Raw -LiteralPath (Join-Path $projectRoot (
    'components/ui/apps/wallpaper/wallpaper_controller.c'))
$managementView = Get-Content -Raw -LiteralPath (Join-Path $projectRoot (
    'components/ui/apps/wallpaper/wallpaper_view.c'))
$managementHeader = Get-Content -Raw -LiteralPath (Join-Path $projectRoot (
    'components/ui/apps/wallpaper/wallpaper_view.h'))

foreach ($token in @(
    'lv_obj_create(lv_layer_top())',
    'ui_metrics_width()',
    'ui_metrics_height()',
    'lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE)',
    'lv_obj_move_foreground(s_overlay)',
    'lv_obj_delete(s_overlay)',
    'Pair new device',
    'Confirm this code on your phone'
)) {
    if (-not $modal.Contains($token)) {
        throw "Wallpaper global pairing modal is missing: $token"
    }
}
if ($modal -notmatch (
        '(?s)static\s+bool\s+state_visible\s*\(.*?' +
        'APP_UI_WALLPAPER_REBIND_ARMED.*?' +
        'APP_UI_WALLPAPER_REBIND_PAIRING.*?' +
        'rebind_seconds_remaining\s*>=\s*1U.*?' +
        'rebind_seconds_remaining\s*<=\s*30U.*?' +
        'passkey_valid\s*\(\s*state->passkey_text\s*\)')) {
    throw 'Wallpaper global modal does not validate typed pairing values'
}
$modalEventMatch = [regex]::Match(
    $modal,
    '(?s)static\s+void\s+overlay_event_cb\s*\(.*?' +
        '(?=static\s+lv_obj_t\s*\*\s*create_label)')
if (-not $modalEventMatch.Success) {
    throw 'Wallpaper global modal event boundary is missing'
}
$modalEvent = $modalEventMatch.Value
foreach ($command in @(
    'APP_UI_CMD_HOLD_BEGIN',
    'APP_UI_CMD_HOLD_RELEASE',
    'APP_UI_CMD_HOLD_CANCEL'
)) {
    if (-not $modal.Contains($command)) {
        throw "Wallpaper global modal hold lifecycle is missing: $command"
    }
}
foreach ($forbidden in @(
    'WALLPAPER_SELECT',
    'WALLPAPER_NEXT_PAGE',
    'WALLPAPER_PREVIOUS_PAGE',
    'WALLPAPER_RADIO_START',
    'wallpaper_repository',
    'bsp_wallpaper',
    'lv_timer_'
)) {
    if (($forbidden -like 'WALLPAPER_*' -and
         $modalEvent.Contains($forbidden)) -or
        ($forbidden -notlike 'WALLPAPER_*' -and
         $modal.Contains($forbidden))) {
        throw "Wallpaper global modal crossed its value-only boundary: $forbidden"
    }
}
if ($modal -notmatch
        '(?s)REBIND_MODAL_MOVE_CANCEL_PX\s+\\?\s*' +
        'GESTURE_ROUTER_DIRECTION_LOCK_PX.*?' +
        'dx\s*>=\s*REBIND_MODAL_MOVE_CANCEL_PX.*?' +
        'dy\s*>=\s*REBIND_MODAL_MOVE_CANCEL_PX.*?' +
        'cancel_hold\s*\(\s*\)') {
    throw 'Wallpaper global modal move-cancel threshold regressed'
}
if (($managementView + $managementHeader + $controller) -match
        's_pairing_overlay|wallpaper_view_pairing_t|' +
        'pairing_overlay_event_cb') {
    throw 'Wallpaper management view/controller still owns the pairing modal'
}
foreach ($forbidden in @('status = "Pairing"', '"Code %.6s"')) {
    if ($controller.Contains($forbidden)) {
        throw "Wallpaper still renders the pairing code inline: $forbidden"
    }
}
if ($uiSource -notmatch (
        '(?s)if\s*\(\s*msg\.type\s*==\s*APP_UI_STATE_WALLPAPER\s*\)' +
        '.*?app_registry_route_state\s*\(\s*&msg\s*\).*?' +
        'ui_wallpaper_rebind_modal_state\s*\(\s*&msg\s*\).*?' +
        'wallpaper_root_set_rebind_visible\s*\(')) {
    throw 'Global modal is not routed independently of the active page'
}
if ($modal -notmatch
        'ui_global_settings_sheet_set_modal_blocked\s*\(\s*true\s*\)' -or
    $wallpaperRoot -notmatch
        '(?s)wallpaper_root_set_rebind_visible\s*\(.*?update_obscured\s*\(\s*\)') {
    throw 'Visible global modal does not obscure the active Wallpaper presentation'
}
if ($globalSettings -notmatch
        '(?s)ui_global_settings_sheet_set_modal_blocked\s*\(.*?cancel_gesture\s*\(\s*true\s*\).*?LV_OBJ_FLAG_HIDDEN') {
    throw 'Rebind modal does not cancel and hide global Settings input first'
}

& (Join-Path (Split-Path -Parent $PSScriptRoot) (
    'bsp/display-performance.test.ps1'))

Write-Output (
    'EEBADGE_WALLPAPER_PAIRING_MODAL_OK parent=layer_top input=blocked ' +
    'exit=hold-only route=global ownership=balanced')
