Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$modal = Get-Content -Raw -LiteralPath (Join-Path $projectRoot (
    'components/ui/pages/ui_wallpaper_rebind_modal.c'))
$globalSettings = Get-Content -Raw -LiteralPath (Join-Path $projectRoot (
    'components/ui/pages/ui_global_settings_sheet.c'))
$uiSource = Get-Content -Raw -LiteralPath (Join-Path $projectRoot (
    'components/ui/ui.c'))
$controller = Get-Content -Raw -LiteralPath (Join-Path $projectRoot (
    'components/ui/apps/wallpaper/wallpaper_controller.c'))
$wallpaperView = Get-Content -Raw -LiteralPath (Join-Path $projectRoot (
    'components/ui/apps/wallpaper/wallpaper_view.c'))
$wallpaperHeader = Get-Content -Raw -LiteralPath (Join-Path $projectRoot (
    'components/ui/apps/wallpaper/wallpaper_view.h'))

foreach ($token in @(
    'lv_obj_create(lv_layer_top())',
    'ui_metrics_width()',
    'ui_metrics_height()',
    'LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE',
    'lv_button_create(pane)',
    'APP_UI_CMD_WALLPAPER_REBIND_CANCEL',
    'LV_OBJ_FLAG_HIDDEN',
    'lv_obj_move_foreground(s_overlay)',
    'lv_obj_delete(s_overlay)',
    'Pair new device',
    'Confirm on your phone'
)) {
    if (-not $modal.Contains($token)) {
        throw "Wallpaper pairing popup is missing: $token"
    }
}
if ($modal -notmatch (
        '(?s)static\s+bool\s+state_visible\s*\(.*?' +
        'APP_UI_WALLPAPER_REBIND_ARMED.*?' +
        'APP_UI_WALLPAPER_REBIND_PAIRING.*?' +
        'rebind_seconds_remaining\s*>=\s*1U.*?' +
        'rebind_seconds_remaining\s*<=\s*30U.*?' +
        'passkey_valid\s*\(\s*state->passkey_text\s*\)')) {
    throw 'Wallpaper pairing popup does not validate typed pairing values'
}
foreach ($forbidden in @(
    'APP_UI_CMD_HOLD_BEGIN',
    'APP_UI_CMD_HOLD_RELEASE',
    'APP_UI_CMD_HOLD_CANCEL',
    'ui_global_settings_sheet_set_modal_blocked',
    'ui_global_settings_bridge_prepare_wallpaper_modal',
    'WALLPAPER_SELECT',
    'WALLPAPER_NEXT_PAGE',
    'WALLPAPER_PREVIOUS_PAGE',
    'WALLPAPER_RADIO_START',
    'wallpaper_repository',
    'bsp_wallpaper',
    'lv_timer_'
)) {
    if ($modal.Contains($forbidden)) {
        throw "Wallpaper pairing popup crossed its value-only boundary: $forbidden"
    }
}
if (($wallpaperView + $wallpaperHeader + $controller) -match
        's_pairing_overlay|wallpaper_view_pairing_t|' +
        'pairing_overlay_event_cb') {
    throw 'Single Wallpaper view/controller still owns the pairing popup'
}
foreach ($forbidden in @('status = "Pairing"', '"Code %.6s"')) {
    if ($controller.Contains($forbidden)) {
        throw "Wallpaper still renders the pairing code inline: $forbidden"
    }
}
if ($uiSource -notmatch (
        '(?s)app_registry_route_state\s*\(\s*&(?:msg|message)\s*\).*?' +
        'if\s*\(\s*(?:msg|message)\.type\s*==\s*APP_UI_STATE_WALLPAPER\s*\).*?' +
        'ui_wallpaper_rebind_modal_state\s*\(\s*&(?:msg|message)\s*\)')) {
    throw 'Pairing popup is not routed independently of the active page'
}
if ($controller -notmatch
        '(?s)management_obscured\s*\([^)]*\)\s*\{.*?return\s+s_settings_obscured\s*;' -or
    $controller -match
        '(?s)wallpaper_controller_state\s*\([^)]*\).*?WALLPAPER_NAV_PREEMPT_REBIND_MODAL') {
    throw 'Pairing popup must not obscure or preempt Wallpaper navigation'
}

& (Join-Path (Split-Path -Parent $PSScriptRoot) (
    'bsp/display-performance.test.ps1'))

Write-Output (
    'EEBADGE_WALLPAPER_PAIRING_POPUP_OK parent=layer_top input=nonblocking ' +
    'cancel=typed route=global ownership=balanced')
