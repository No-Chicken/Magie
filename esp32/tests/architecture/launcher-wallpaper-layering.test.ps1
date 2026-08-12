Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$uiRoot = Join-Path $projectRoot 'components/ui'
$bspRoot = Join-Path $projectRoot 'components/bsp_eebadge'
$launcher = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'pages/ui_page_launcher.c')
$startup = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'pages/ui_page_startup.c')
$uiKconfigPath = Join-Path $uiRoot 'Kconfig'
$uiKconfig = if (Test-Path -LiteralPath $uiKconfigPath) {
    Get-Content -Raw -LiteralPath $uiKconfigPath
} else {
    ''
}
$controller = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_controller.c')
$controllerHeader = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_controller.h')
$view = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_view.c')
$viewHeader = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_view.h')
$homePage = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'pages/ui_page_home.c')
$homeWallpaper = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'pages/ui_page_home_wallpaper.c')
$assetRegistry = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'assets/wallpaper/wallpaper_asset_registry.c')
$rebindModal = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'pages/ui_wallpaper_rebind_modal.c')
$uiSource = Get-Content -Raw -LiteralPath (Join-Path $uiRoot 'ui.c')
$bspWallpaperHeaderPath = Join-Path $bspRoot 'include/bsp_wallpaper_image.h'
$bspWallpaperSourcePath = Join-Path $bspRoot 'bsp_wallpaper_image.c'
$bspHeaderPath = Join-Path $bspRoot 'include/bsp_eebadge.h'
$bspSourcePath = Join-Path $bspRoot 'bsp_eebadge.c'
$bspCmake = Get-Content -Raw -LiteralPath (
    Join-Path $bspRoot 'CMakeLists.txt')
$uiCmake = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'CMakeLists.txt')
$bspHeader = if (Test-Path -LiteralPath $bspHeaderPath) {
    Get-Content -Raw -LiteralPath $bspHeaderPath
} else {
    ''
}
$bspSource = if (Test-Path -LiteralPath $bspSourcePath) {
    Get-Content -Raw -LiteralPath $bspSourcePath
} else {
    ''
}
$bspWallpaperHeader = Get-Content -Raw -LiteralPath (
    $bspWallpaperHeaderPath)
$bspWallpaperSource = Get-Content -Raw -LiteralPath (
    $bspWallpaperSourcePath)

function Get-WallpaperTimerContractViolations {
    param(
        [Parameter(Mandatory = $true)][string]$Controller
    )

    $violations = [Collections.Generic.List[string]]::new()
    if ($Controller -notmatch (
            '(?s)generation\s*!=\s*s_cache\.generation.*?return\s*;')) {
        $violations.Add('TIMER_GENERATION_FENCE')
    }
    if ($Controller -notmatch (
            '(?m)^#define\s+' +
            'WALLPAPER_CACHE_WARM_FRAME_DELAY_MS\s+20U\s*$')) {
        $violations.Add('TIMER_DELAY_CONSTANT')
    }
    if ($Controller -notmatch (
            'lv_timer_create\s*\(\s*cache_warm_timer_cb\s*,\s*' +
            'WALLPAPER_CACHE_WARM_FRAME_DELAY_MS\s*,')) {
        $violations.Add('TIMER_CREATE_DELAY')
    }
    if ($Controller -notmatch (
            '(?s)static\s+void\s+cancel_cache_warm\s*' +
            '\(\s*void\s*\)\s*\{\s*' +
            'if\s*\(\s*s_cache_warm_timer\s*!=\s*NULL\s*\)\s*\{\s*' +
            'lv_timer_del\s*\(\s*s_cache_warm_timer\s*\)\s*;\s*' +
            's_cache_warm_timer\s*=\s*NULL\s*;\s*\}\s*' +
            's_cache\.warm_scheduled\s*=\s*false\s*;\s*\}')) {
        $violations.Add('TIMER_CANCEL_BODY')
    }
    if ($Controller -notmatch (
            '(?s)s_cache_warm_timer_generation\s*=\s*s_cache\.generation.*?' +
            'cache_warm_next\s*\(\s*\(void\s*\*\)\s*' +
            '\(uintptr_t\)generation\s*\)')) {
        $violations.Add('TIMER_GENERATION_HANDOFF')
    }
    return @($violations)
}

if ($launcher -notmatch '\bapp_registry_(?:count|at)\b' -or
    $launcher -match 'wallpaper_(?:controller|view)|task_|domain/') {
    throw 'Launcher must use only public App descriptors'
}
if ($launcher -notmatch '\blv_indev_wait_release\s*\(') {
    throw 'Launcher swipe must suppress the trailing click before changing cards'
}
if ($launcher -notmatch 'LV_OBJ_FLAG_GESTURE_BUBBLE' -or
    $launcher -notmatch 'lv_obj_set_style_clip_corner\s*\(\s*s_surface\s*,\s*true') {
    throw 'Launcher surface must preserve the reviewed round-screen input boundary'
}
if ($controller -notmatch '\bapp_ui_command_post\b' -or
    $controller -match '#\s*include\s*[<"]wallpaper_state|wallpaper_repository|providers/') {
    throw 'Wallpaper controller must communicate only through typed events'
}
if ($uiKconfig -notmatch (
        '(?s)config\s+EEBADGE_WALLPAPER_AUTOSTART_DIAGNOSTICS.*?' +
        'depends\s+on\s+EEBADGE_DISPLAY_DIAGNOSTICS.*?default\s+n') -or
    $startup -notmatch (
        '(?m)^#define\s+WALLPAPER_AUTOSTART_DELAY_MS\s+5000U\s*$') -or
    $startup -notmatch (
        '(?s)wallpaper_autostart_cb.*?' +
        'lv_lib_pm_goto_root_ex\s*\(\s*"wallpaper".*?' +
        'lv_lib_pm_goto_root_ex\s*\(\s*"home".*?' +
        'lv_timer_create\s*\(\s*wallpaper_autostart_cb\s*,\s*' +
        'WALLPAPER_AUTOSTART_DELAY_MS\s*,.*?' +
        'lv_timer_set_repeat_count\s*\(.*?,\s*1\s*\)')) {
    throw 'Wallpaper diagnostic autostart must be explicit and production-off'
}
if ($controller -match '#\s*include\s*[<"]esp_timer\.h[>"]' -and
    $uiCmake -notmatch '(?s)\bPRIV_REQUIRES\b[^)]*\besp_timer\b') {
    throw 'Wallpaper Controller timer use lacks a private esp_timer dependency'
}
if ($view -match 'app_events|app_ui_command|wallpaper_state|wallpaper_repository') {
    throw 'Wallpaper View crosses into Controller or business state'
}
$uiWallpaper = $controller + "`n" + $view + "`n" + $viewHeader +
    "`n" + $homeWallpaper + "`n" + $rebindModal +
    "`n" + $assetRegistry
if ($uiWallpaper -match (
        '(?i)#\s*include\s*[<"][^>"]*' +
        '(?:storage|repository|transfer|protocol|nimble|nvs|spiffs|' +
        'providers?|services?)[^>"]*[>"]')) {
    throw 'Wallpaper UI includes a provider, service, protocol, or storage leaf'
}
if ($controller -notmatch '#\s*include\s*[<"]bsp_wallpaper_image\.h[>"]' -or
    $controller -notmatch '\bbsp_wallpaper_image_load_rgb565\s*\(' -or
    $controller -notmatch '\bbsp_wallpaper_image_release\s*\(') {
    throw 'Wallpaper Controller does not own the BSP image lifetime'
}
if ($view -match '\bbsp_wallpaper_image_(?:load_rgb565|release)\s*\(' -or
    $view -match '\bblob_key\b') {
    throw 'Wallpaper View performs Flash I/O or interprets repository keys'
}
foreach ($contract in @(
    'void\s*\*\s*pixels\s*;',
    'size_t\s+bytes\s*;',
    'lv_image_dsc_t\s+descriptor\s*;',
    'esp_err_t\s+bsp_wallpaper_image_load_rgb565\s*\(',
    'void\s+bsp_wallpaper_image_release\s*\('
)) {
    if ($bspWallpaperHeader -notmatch $contract) {
        throw "BSP Wallpaper image contract missing: $contract"
    }
}
foreach ($token in @(
    'BSP_WALLPAPER_RGB565_BYTES',
    '434312',
    'heap_caps_malloc',
    'MALLOC_CAP_SPIRAM',
    'MALLOC_CAP_8BIT',
    'eebadge_directory_context_init',
    'eebadge_directory_blob_store',
    'eebadge_blob_list',
    'eebadge_blob_read',
    'LV_COLOR_FORMAT_RGB565',
    'memset(image, 0, sizeof(*image))'
)) {
    if (-not (
            $bspWallpaperHeader + $bspWallpaperSource
        ).Contains($token)) {
        throw "BSP Wallpaper validation/ownership missing: $token"
    }
}
if ($bspWallpaperSource -notmatch (
        '(?s)"wp_".*?"\.bin".*?' +
        'BSP_WALLPAPER_BLOB_KEY_BYTES.*?' +
        "blob_key\[index\]\s*<\s*'0'.*?" +
        "blob_key\[index\]\s*>\s*'9'") -or
    $bspWallpaperSource -notmatch (
        '(?s)reported_size\s*!=\s*BSP_WALLPAPER_RGB565_BYTES.*?' +
        'return\s+ESP_FAIL')) {
    throw 'BSP Wallpaper accepts a noncanonical key or non-exact blob'
}
if ($bspCmake -notmatch 'bsp_wallpaper_image\.c' -or
    $bspCmake -notmatch '(?s)PRIV_REQUIRES.*?eebadge_storage') {
    throw 'BSP Wallpaper image source is not bound to the storage leaf'
}
foreach ($shape in @(
    'wallpaper_cache_entry_t\s+entries\s*\[\s*3U\s*\]\s*;',
    'uint32_t\s+desired_item_ids\s*\[\s*3U\s*\]\s*;',
    'uint8_t\s+desired_count\s*;',
    'uint8_t\s+warm_cursor\s*;',
    'uint32_t\s+generation\s*;',
    'bool\s+warming\s*;',
    'bool\s+warm_scheduled\s*;',
    'bool\s+any_failed\s*;',
    'const\s+lv_image_dsc_t\s*\*\s*descriptor\s*;'
)) {
    if ($controllerHeader -notmatch $shape) {
        throw "Wallpaper bounded full-cache contract missing: $shape"
    }
}
if ($controllerHeader -match '\bwallpaper_image_slot_t\b' -or
    $controllerHeader -notmatch
        'BSP_WALLPAPER_RGB565_BYTES\s*==\s*434312U') {
    throw 'Wallpaper cache bounds or retired two-slot type regressed'
}
if ($controller -notmatch (
        '(?s)static\s+bool\s+cache_state_is_bounded\s*\(.*?' +
        'state->carousel\.previous\.valid.*?' +
        'state->carousel\.current\.valid.*?' +
        'state->carousel\.next\.valid')) {
    throw 'Wallpaper cache must accept only the typed three-slot carousel window'
}
foreach ($identityFence in @(
    '(?m)^#define\s+WALLPAPER_CAROUSEL_SLOTS\s+3U\s*$',
    'entry->item_id\s*!=\s*item->item_id',
    'entry->blob_key\s*,\s*item->blob_key'
)) {
    if ($controller -notmatch $identityFence) {
        throw "Wallpaper identity-set fence missing: $identityFence"
    }
}
if ($controller -match '\bAPP_UI_WALLPAPER_PAGE_ITEMS\b' -or
    $controller -match '\bpage_offset\b|\bitem_count\b') {
    throw 'Wallpaper controller retained the legacy full-page identity set'
}
if ($controller -match
        '\bwallpaper_view_render_(?:gallery|fullscreen)\b' -or
    $view -match '\bwallpaper_view_render_(?:gallery|fullscreen)\b') {
    throw 'Wallpaper device UI retains gallery/fullscreen presentation'
}
foreach ($lifetime in @(
    'cache_release_entry\s*\(',
    'cache_release_all\s*\(',
    'cache_release_stale_after_render\s*\(',
    'schedule_cache_warm\s*\(',
    'cancel_cache_warm\s*\(',
    'lv_timer_create\s*\(',
    'lv_timer_del\s*\('
)) {
    if ($controller -notmatch $lifetime) {
        throw "Wallpaper full-cache lifetime missing: $lifetime"
    }
}
if ($controller -notmatch (
        '(?s)if\s*\(\s*entry->custom\s*\).*?else\s*\{.*?' +
        'wallpaper_asset_registry_find\s*\(\s*item->blob_key\s*\)') -or
    $controller -notmatch (
        '(?s)if\s*\(\s*entry->custom\s*&&.*?' +
        'bsp_wallpaper_image_release')) {
    throw 'Registry/custom image ownership branches are not explicit'
}
if ($controller -notmatch (
        '(?s)if\s*\(\s*lv_lib_pm_transition_active\s*\(\s*\)\s*\).*?' +
        'schedule_cache_warm\s*\(\s*\).*?return\s*;')) {
    throw 'Management cache does not defer warming until Home releases its surfaces'
}
$timerViolations = @(
    Get-WallpaperTimerContractViolations -Controller $controller)
if ($timerViolations.Count -ne 0 -or
    $controller -notmatch (
        '(?s)cancel_cache_warm\s*\(\s*\)\s*;.*?' +
        '\+\+s_cache\.generation\s*;.*?' +
        'cache_release_all\s*\(\s*\)\s*;')) {
    throw (
        'Wallpaper timer cache fencing or lifecycle cancellation is missing: ' +
        ($timerViolations -join ','))
}
$zeroDelayMutation = $controller.Replace(
    'WALLPAPER_CACHE_WARM_FRAME_DELAY_MS, NULL)',
    '0U, NULL)')
if ($zeroDelayMutation -ceq $controller -or
    @(Get-WallpaperTimerContractViolations `
        -Controller $zeroDelayMutation) -cnotcontains
        'TIMER_CREATE_DELAY') {
    throw 'Wallpaper zero-delay timer mutation was not rejected'
}
$zeroDelayConstantMutation = $controller.Replace(
    '#define WALLPAPER_CACHE_WARM_FRAME_DELAY_MS 20U',
    '#define WALLPAPER_CACHE_WARM_FRAME_DELAY_MS 0U')
if ($zeroDelayConstantMutation -ceq $controller -or
    @(Get-WallpaperTimerContractViolations `
        -Controller $zeroDelayConstantMutation) -cnotcontains
        'TIMER_DELAY_CONSTANT') {
    throw 'Wallpaper zero-delay constant mutation was not rejected'
}
$brokenCancelMutation = $controller.Replace(
    'lv_timer_del(s_cache_warm_timer);',
    '(void)s_cache_warm_timer;') + @'

static void decoy_timer_delete(void)
{
    lv_timer_del(s_cache_warm_timer);
}
'@
if ($brokenCancelMutation -ceq $controller -or
    @(Get-WallpaperTimerContractViolations `
        -Controller $brokenCancelMutation) -cnotcontains
        'TIMER_CANCEL_BODY') {
    throw 'Wallpaper broken timer cancellation mutation was not rejected'
}
foreach ($borrowed in @(
    'const\s+lv_image_dsc_t\s*\*\s*current_image\s*;',
    'const\s+lv_image_dsc_t\s*\*\s*neighbor_image\s*;',
    'wallpaper_view_neighbor_t\s*\*\s*neighbor',
    'bool\s+cache_loading\s*;',
    'bool\s+input_enabled\s*;'
)) {
    if ($viewHeader -notmatch $borrowed) {
        throw "Wallpaper borrowed render contract missing: $borrowed"
    }
}
if ($controller -notmatch (
        '(?s)\.current_image\s*=.*?current->descriptor.*?' +
        '\.neighbor_image\s*=.*?neighbor->descriptor') -or
    $controller -notmatch (
        '(?s)\.cache_loading\s*=\s*s_cache\.warming.*?' +
        '\.input_enabled\s*=')) {
    throw 'Wallpaper borrowed descriptors or input gate are not rendered'
}
foreach ($interactionFence in @(
    'wallpaper_view_interaction_active',
    'wallpaper_view_apply_semantic_ack',
    'wallpaper_view_semantic_ack_t',
    's_deferred_state_valid',
    'interaction_complete',
    'deactivate_session',
    's_reentry_requires_newer'
)) {
    if (-not $uiWallpaper.Contains($interactionFence)) {
        throw "Wallpaper atomic interaction/session fence missing: $interactionFence"
    }
}
if ($controller -notmatch (
        '(?s)wallpaper_view_interaction_active\s*\(\s*\).*?' +
        's_deferred_state\s*=\s*\*message\s*;.*?' +
        'apply_interaction_semantic_ack\s*\(\s*message\s*\)\s*;.*?' +
        'return\s*;') -or
    $controller -notmatch (
        '(?s)cache_find_ready\s*\(\s*target->item_id\s*\).*?' +
        'post_command\s*\(.*?' +
        'neighbor->image\s*=\s*entry->descriptor')) {
    throw 'Wallpaper interaction fence or ready-neighbor command admission regressed'
}
if ($controller -notmatch (
        '(?s)if\s*\(\s*!s_session_active\s*\)\s*\{\s*return\s*;') -or
    $controller -notmatch (
        '(?s)s_reentry_requires_newer.*?' +
        'state_sequence_after\s*\(')) {
    throw 'Wallpaper leave/destroy/direct-exit stale-state fence regressed'
}
foreach ($gesture in @(
    'WALLPAPER_VIEW_DIRECTION_LOCK_PX GESTURE_ROUTER_DIRECTION_LOCK_PX',
    'WALLPAPER_VIEW_SETTLE_MS 220U',
    'wallpaper_view_drag_begin',
    'wallpaper_view_drag_update',
    'LV_EVENT_PRESSING'
)) {
    if (-not $uiWallpaper.Contains($gesture)) {
        throw "Wallpaper finger-follow contract missing: $gesture"
    }
}
foreach ($delete in @(
    'APP_UI_CMD_WALLPAPER_DELETE_REVEAL',
    'APP_UI_CMD_WALLPAPER_DELETE_ARM',
    'APP_UI_CMD_WALLPAPER_DELETE_CLOSE',
    'APP_UI_CMD_WALLPAPER_DELETE',
    'APP_UI_WALLPAPER_DELETE_PENDING',
    'APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING'
)) {
    if (-not $controller.Contains($delete)) {
        throw "Wallpaper delete interaction missing: $delete"
    }
}
foreach ($copy in @(
    '"Pair new device"',
    '"Confirm this code on your phone"',
    '"Transferring"',
    '"Storage full"', '"Wallpaper unavailable"',
    '"No wallpapers"', '"Add from EEPaki"'
)) {
    if (-not $uiWallpaper.Contains($copy)) {
        throw "Wallpaper bounded English UI state missing: $copy"
    }
}
foreach ($token in @(
    'ui_wallpaper_rebind_modal_state',
    'lv_obj_create(lv_layer_top())',
    'lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE)',
    'lv_obj_move_foreground(s_overlay)',
    'lv_obj_delete(s_overlay)',
    'APP_UI_CMD_HOLD_BEGIN',
    'APP_UI_CMD_HOLD_RELEASE',
    'APP_UI_CMD_HOLD_CANCEL'
)) {
    if (-not $rebindModal.Contains($token)) {
        throw "Wallpaper global pairing-modal boundary missing: $token"
    }
}
if ($viewHeader -notmatch '#include\s+"gesture_router\.h"' -or
    (Get-Content -Raw -LiteralPath (
        Join-Path $uiRoot 'common/gesture_router.h')) -notmatch
        'GESTURE_ROUTER_DIRECTION_LOCK_PX\s+12') {
    throw 'Wallpaper gesture lock is not backed by the shared 12px arena threshold'
}
foreach ($forbiddenPairingCopy in @(
    'status = "Pairing"',
    '"Code %.6s"'
)) {
    if ($controller.Contains($forbiddenPairingCopy)) {
        throw (
            'Wallpaper pairing code escaped the dedicated modal: ' +
            $forbiddenPairingCopy)
    }
}
if ($rebindModal -notmatch (
        '(?s)APP_UI_WALLPAPER_REBIND_ARMED.*?' +
        'APP_UI_WALLPAPER_REBIND_PAIRING.*?' +
        'rebind_seconds_remaining\s*>=\s*1U.*?' +
        'rebind_seconds_remaining\s*<=\s*30U.*?' +
        'passkey_valid\s*\(\s*state->passkey_text\s*\)')) {
    throw 'Wallpaper global modal can expose an invalid pairing value'
}
if (($controller + $view + $viewHeader + $controllerHeader) -match
        's_pairing_overlay|wallpaper_view_pairing_t|pairing_overlay_event_cb') {
    throw 'Wallpaper management controller/view still owns the pairing modal'
}
if ($uiSource -notmatch (
        '(?s)ui_page_home_state\s*\(\s*&msg\s*\).*?' +
        'ui_wallpaper_rebind_modal_state\s*\(\s*&msg\s*\).*?' +
        'app_registry_route_state\s*\(\s*&msg\s*\)')) {
    throw 'Wallpaper resident Home/modal state must route before the active app'
}
if ($controller -notmatch (
        '(?s)transfer_total_bytes\s*==\s*0U.*?' +
        '\(uint64_t\).*?transfer_received_bytes.*?/\s*' +
        '(?:state->)?transfer_total_bytes')) {
    throw 'Wallpaper transfer progress lacks zero/overflow guards'
}
$homeBuild = [regex]::Match(
    $homeWallpaper,
    '(?s)bool\s+ui_page_home_wallpaper_build\s*\(.*?' +
        '(?=void\s+ui_page_home_wallpaper_destroy)')
if (-not $homeBuild.Success -or
    -not $homeBuild.Value.Contains(
        'APP_UI_CMD_WALLPAPER_CATALOG_REQUEST') -or
    $homeBuild.Value -match
        'APP_UI_CMD_OPEN_APP|APP_UI_CMD_WALLPAPER_RADIO_START') {
    throw 'Home mount must request only the resident Wallpaper catalog'
}
if (($homePage + $homeWallpaper) -match
        '\bWALLPAPER_COUNT\b|\bs_wallpaper_idx\b|\bwallpaper_at\s*\(') {
    throw 'Home retained its legacy hard-coded wallpaper carousel'
}
foreach ($asset in @(
    '&wallpaper_asset_eepaki',
    '&img_wallpaper_1',
    '&img_wallpaper_2',
    '&img_wallpaper_3'
)) {
    if (-not $assetRegistry.Contains($asset)) {
        throw "Wallpaper built-in asset registry is incomplete: $asset"
    }
}
if ([regex]::Matches(
        $assetRegistry, '\{"builtin/[^"\r\n]+",\s*&').Count -ne 4) {
    throw 'Wallpaper asset registry must contain exactly four stable built-ins'
}
foreach ($source in @(
    'assets/wallpaper/wallpaper_asset_registry.c',
    'common/ui_page_lifecycle.c',
    'pages/ui_page_home_wallpaper.c',
    'pages/ui_wallpaper_rebind_modal.c'
)) {
    if (-not $uiCmake.Contains($source)) {
        throw "Task 7 UI source is not registered: $source"
    }
}
$managementEnter = [regex]::Match(
    $controller,
    '(?s)void\s+wallpaper_controller_enter\s*\(.*?' +
        '(?=void\s+wallpaper_controller_leave)')
$managementLeave = [regex]::Match(
    $controller,
        '(?s)void\s+wallpaper_controller_leave\s*\(.*?' +
        '(?=static\s+void\s+apply_state_message)')
$radioStopHelper = [regex]::Match(
    $controller,
    '(?s)static\s+bool\s+post_radio_stop\s*\(.*?' +
        '(?=static\s+void\s+radio_stop_retry_timer_cb)')
if (-not $managementEnter.Success -or
    $managementEnter.Value -notmatch
        '(?s)APP_UI_CMD_OPEN_APP.*?APP_UI_CMD_WALLPAPER_RADIO_START' -or
    -not $managementLeave.Success -or
    $managementLeave.Value -notmatch
        '(?s)post_radio_stop.*?APP_UI_CMD_CLOSE_APP' -or
    -not $radioStopHelper.Success -or
    $radioStopHelper.Value -notmatch
        'APP_UI_CMD_WALLPAPER_RADIO_STOP') {
    throw 'Wallpaper management does not explicitly own its radio lifecycle'
}
foreach ($event in @(
    'LV_EVENT_PRESSED',
    'LV_EVENT_RELEASED',
    'LV_EVENT_PRESS_LOST',
    'LV_EVENT_INDEV_RESET',
    'LV_EVENT_CANCEL'
)) {
    if (-not $view.Contains($event)) {
        throw "Wallpaper accepted hold lifecycle regressed: $event"
    }
}
if ($controller -notmatch
    '\blv_lib_pm_pop_ex\s*\(\s*LV_LIB_PM_TRANSITION_RIGHT' -or
    $controller -notmatch
    '\blv_lib_pm_goto_root_ex\s*\(\s*"home"') {
    throw 'Wallpaper hold-complete exit must pop right or fall back to Home'
}
if ($view -match 'LV_EVENT_GESTURE') {
    throw 'Wallpaper View retains a legacy gesture bypass'
}
foreach ($compositorToken in @(
    'wallpaper_rgb565_blit.h',
    'wallpaper_rgb565_copy_rect_under_nonzero_swapped',
    'LV_IMAGE_FLAGS_USER1',
    'bsp_display_disc_row_span',
    'bsp_display_set_rgb565_pre_submit_callback',
    'compose_rgb565_before_submit'
)) {
    if (-not $view.Contains($compositorToken)) {
        throw "Wallpaper direct RGB565 compositor missing: $compositorToken"
    }
}
if ($view -match (
        'LV_EVENT_DRAW_MAIN|lv_draw_layer_alloc_buf|' +
        'lv_draw_dispatch_wait_for_request|lv_draw_wait_for_finish')) {
    throw 'Wallpaper compositor retains the overwritten draw-event path'
}
foreach ($hookToken in @(
    'bsp_display_rgb565_pre_submit_cb_t',
    'bsp_display_set_rgb565_pre_submit_callback'
)) {
    if (-not $bspHeader.Contains($hookToken)) {
        throw "BSP pre-submit hook contract missing: $hookToken"
    }
}
if ($bspSource -notmatch (
        '(?s)s_rgb565_pre_submit_callback\s*\(.*?' +
        'bsp_display_mask_outside_disc_rgb565\s*\(')) {
    throw 'BSP must composite RGB565 before applying the physical disc mask'
}
if (-not $uiCmake.Contains('apps/wallpaper/wallpaper_rgb565_blit.c')) {
    throw 'Wallpaper RGB565 compositor is not registered in the UI component'
}

Write-Output (
    'EEBADGE_LAUNCHER_WALLPAPER_OK layering=1 structure=typed-3-slot ' +
    'home=resident modal=global assets=4 input_hooks=1 layout_evidence=structural')
