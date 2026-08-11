Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$statePath = Join-Path $projectRoot (
    'components/app_events/include/eebadge/events/ui_state.h')
$commandPath = Join-Path $projectRoot (
    'components/app_events/include/eebadge/events/ui_command.h')
$taskPaths = @(
    (Join-Path $projectRoot 'components/app/tasks/task_wallpaper.h'),
    (Join-Path $projectRoot 'components/app/tasks/task_wallpaper.c')
)
$domainPath = Join-Path $projectRoot (
    'components/app/domain/wallpaper/wallpaper_state.h')
$workerPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_io_worker.c')
$wallpaperControllerHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_controller.h'))
$wallpaperController = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_controller.c'))
$wallpaperViewHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_view.h'))
$wallpaperView = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_view.c'))
$wallpaperRepositoryHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/app/providers/storage/wallpaper/wallpaper_repository.h'))
$wallpaperRepository = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/app/providers/storage/wallpaper/wallpaper_repository.c'))

function Get-WallpaperContractViolations {
    param(
        [Parameter(Mandatory = $true)][string]$State,
        [Parameter(Mandatory = $true)][string]$Command
    )

    $violations = [Collections.Generic.List[string]]::new()
    foreach ($macro in @(
        @('APP_UI_WALLPAPER_PAGE_ITEMS', '4U'),
        @('APP_UI_WALLPAPER_NAME_BYTES', '32U'),
        @('APP_UI_WALLPAPER_BLOB_KEY_BYTES', '32U'),
        @('APP_UI_WALLPAPER_PASSKEY_BYTES', '7U')
    )) {
        if ($State -notmatch (
                "(?m)^#define\s+$($macro[0])\s+$($macro[1])\s*$")) {
            $violations.Add("MACRO_$($macro[0])")
        }
    }

    $item = [regex]::Match(
        $State,
        '(?s)typedef\s+struct\s*\{(?<body>.*?)\}\s*app_ui_wallpaper_item_t\s*;')
    if (-not $item.Success) {
        $violations.Add('ITEM_MISSING')
    } else {
        if ($item.Groups['body'].Value.Contains('*')) {
            $violations.Add('ITEM_POINTER')
        }
        foreach ($shape in @(
            'uint32_t\s+item_id\s*;',
            'uint8_t\s+kind\s*;',
            'uint8_t\s+available\s*;',
            'uint8_t\s+media_kind\s*;',
            'uint8_t\s+package_version\s*;',
            'uint16_t\s+frame_count\s*;',
            'uint32_t\s+duration_ticks\s*;',
            'char\s+name\s*\[\s*APP_UI_WALLPAPER_NAME_BYTES\s*\]\s*;',
            'char\s+blob_key\s*\[\s*APP_UI_WALLPAPER_BLOB_KEY_BYTES\s*\]\s*;'
        )) {
            if ($item.Groups['body'].Value -notmatch $shape) {
                $violations.Add("ITEM_SHAPE_$shape")
            }
        }
    }

    $wallpaper = [regex]::Match(
        $State,
        '(?s)typedef\s+struct\s*\{(?<body>.*?)\}\s*app_ui_wallpaper_state_t\s*;')
    if (-not $wallpaper.Success) {
        $violations.Add('STATE_MISSING')
    } else {
        if ($wallpaper.Groups['body'].Value.Contains('*')) {
            $violations.Add('STATE_POINTER')
        }
        foreach ($shape in @(
            'uint32_t\s+playback_item_id\s*;',
            'uint32_t\s+playback_request_sequence\s*;',
            'app_ui_wallpaper_playback_permission_t\s+' +
                'playback_permission\s*;',
            'uint16_t\s+rebind_error_code\s*;',
            'uint8_t\s+rebind_state\s*;',
            'uint8_t\s+rebind_seconds_remaining\s*;'
        )) {
            if ($wallpaper.Groups['body'].Value -notmatch $shape) {
                $violations.Add("STATE_SHAPE_$shape")
            }
        }
        if ($wallpaper.Groups['body'].Value -notmatch
            'app_ui_wallpaper_item_t\s+items\s*\[\s*APP_UI_WALLPAPER_PAGE_ITEMS\s*\]\s*;') {
            $violations.Add('STATE_ITEMS_SHAPE')
        }
        if ($wallpaper.Groups['body'].Value -notmatch (
                'uint8_t\s+transition_active\s*;\s*' +
                'uint16_t\s+rebind_error_code\s*;\s*' +
                'uint8_t\s+rebind_state\s*;\s*' +
                'uint8_t\s+rebind_seconds_remaining\s*;\s*$')) {
            $violations.Add('STATE_REBIND_NOT_APPEND_ONLY')
        }
    }

    $rebindEnum = [regex]::Match(
        $State,
        '(?s)typedef\s+enum\s*\{(?<body>.*?)\}\s*' +
            'app_ui_wallpaper_rebind_state_t\s*;')
    if (-not $rebindEnum.Success) {
        $violations.Add('REBIND_ENUM_MISSING')
    } else {
        foreach ($mapping in @(
            @('IDLE', '0'),
            @('ARMED', '1'),
            @('PAIRING', '2'),
            @('SUCCEEDED', '3'),
            @('TERMINAL', '4')
        )) {
            if ($rebindEnum.Groups['body'].Value -notmatch (
                    'APP_UI_WALLPAPER_REBIND_' + $mapping[0] +
                    '\s*=\s*' + $mapping[1] + '\s*(?:,|$)')) {
                $violations.Add("REBIND_ENUM_$($mapping[0])")
            }
        }
    }

    if ($State -match '\bselected_index\b|\bslot\b' -or
        $Command -match '\bselected_index\b|\bslot\b|wallpaper_select\s*\.\s*index') {
        $violations.Add('INDEX_OR_SLOT_API')
    }
    return @($violations)
}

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

$state = Get-Content -Raw -LiteralPath $statePath
$command = Get-Content -Raw -LiteralPath $commandPath
$baseline = @(Get-WallpaperContractViolations -State $state -Command $command)
if ($baseline.Count -ne 0) {
    throw "Wallpaper value contract violations: $($baseline -join ', ')"
}
foreach ($version in @(
    @('APP_UI_MSG_VERSION', '10U'),
    @('APP_UI_COMMAND_VERSION', '6U')
)) {
    if ($state + $command -notmatch (
            "(?m)^#define\s+$($version[0])\s+$($version[1])\s*$")) {
        throw "Animated wallpaper version missing: $($version[0])"
    }
}
foreach ($errorPattern in @(
    'APP_UI_WALLPAPER_ERROR_DELETE_FAILED\s*=\s*0x8001',
    'APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE\s*=\s*0x8002'
)) {
    if ($state -notmatch $errorPattern) {
        throw "Animated wallpaper UI error mapping missing: $errorPattern"
    }
}
foreach ($commandName in @(
    'APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST',
    'APP_UI_CMD_WALLPAPER_PLAYBACK_STOP'
)) {
    if ($command -notmatch "\b$commandName\b") {
        throw "Animated wallpaper command missing: $commandName"
    }
}

$pointerMutation = $state.Replace(
    'char name[APP_UI_WALLPAPER_NAME_BYTES];',
    'char *name;')
if (@(Get-WallpaperContractViolations `
        -State $pointerMutation -Command $command) -cnotcontains
    'ITEM_POINTER') {
    throw 'Pointer mutation was not rejected'
}

$sizeMutation = $state.Replace(
    '#define APP_UI_WALLPAPER_NAME_BYTES 32U',
    '#define APP_UI_WALLPAPER_NAME_BYTES 33U')
if (@(Get-WallpaperContractViolations `
        -State $sizeMutation -Command $command) -cnotcontains
    'MACRO_APP_UI_WALLPAPER_NAME_BYTES') {
    throw 'Size mutation was not rejected'
}

$itemsMutation = $state.Replace(
    'app_ui_wallpaper_item_t items[APP_UI_WALLPAPER_PAGE_ITEMS];',
    'app_ui_wallpaper_item_t *items;')
$itemsViolations = @(Get-WallpaperContractViolations `
    -State $itemsMutation -Command $command)
if ($itemsViolations -cnotcontains 'STATE_POINTER' -or
    $itemsViolations -cnotcontains 'STATE_ITEMS_SHAPE') {
    throw 'State pointer mutation was not rejected'
}

$rebindPointerMutation = $state.Replace(
    'uint16_t rebind_error_code;',
    'uint16_t *rebind_error_code;')
if ($rebindPointerMutation -ceq $state -or
    @(Get-WallpaperContractViolations `
        -State $rebindPointerMutation -Command $command) -cnotcontains
    'STATE_POINTER') {
    throw 'Rebind pointer mutation was not rejected'
}

$taskHeader = Get-Content -Raw -LiteralPath $taskPaths[0]
$task = ($taskPaths | ForEach-Object {
    Get-Content -Raw -LiteralPath $_
}) -join "`n"
$domain = Get-Content -Raw -LiteralPath $domainPath
$taskBleResult = [regex]::Match(
    $taskHeader,
    '(?s)typedef\s+struct\s*\{(?<body>.*?)\}\s*' +
        'task_wallpaper_ble_result_t\s*;')
if (-not $taskBleResult.Success -or
    $taskBleResult.Groups['body'].Value.Contains('*') -or
    $taskBleResult.Groups['body'].Value -notmatch (
        'char\s+passkey_text\s*\[\s*APP_UI_WALLPAPER_PASSKEY_BYTES\s*\]\s*;\s*' +
        'uint16_t\s+rebind_error_code\s*;\s*' +
        'uint8_t\s+rebind_state\s*;\s*' +
        'uint8_t\s+rebind_seconds_remaining\s*;\s*$')) {
    throw 'Wallpaper BLE result must append pointer-free rebind values'
}
$domainState = [regex]::Match(
    $domain,
    '(?s)typedef\s+struct\s*\{(?<body>.*?)\}\s*wallpaper_state_t\s*;')
if (-not $domainState.Success -or
    $domainState.Groups['body'].Value.Contains('*') -or
    $domainState.Groups['body'].Value -notmatch (
        'uint32_t\s+hold_elapsed_ms\s*;\s*' +
        'uint16_t\s+rebind_error_code\s*;\s*' +
        'uint8_t\s+rebind_state\s*;\s*' +
        'uint8_t\s+rebind_seconds_remaining\s*;\s*$')) {
    throw 'Wallpaper domain state must append pointer-free rebind values'
}
if (($state + $taskHeader + $domain) -match
        '(?i)#\s*include\s*[<"]wallpaper_(?:rebind_service|ble_transport)\.h[>"]') {
    throw 'Public Wallpaper value headers expose service or transport details'
}
$worker = Get-Content -Raw -LiteralPath $workerPath
foreach ($requiredPlayback in @(
    'TASK_WALLPAPER_WORKER_PLAYBACK_START',
    'TASK_WALLPAPER_WORKER_PLAYBACK_STOP',
    'TASK_WALLPAPER_RESULT_PLAYBACK_GATE',
    'playback_request_sequence',
    'APP_UI_WALLPAPER_PLAYBACK_PENDING',
    'WALLPAPER_ANIMATION_FRAME_BYTES',
    '434312U',
    'WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES',
    '768U',
    'wallpaper_animation_validate',
    'wallpaper_repository_commit_verified_media_staging',
    'wallpaper_transfer_service_set_playback_active'
)) {
    if (-not ($task + $worker).Contains($requiredPlayback)) {
        throw "Animated wallpaper handshake missing: $requiredPlayback"
    }
}
foreach ($forbidden in @(
    'task_wallpaper_take_status_ready',
    'status_ready',
    'pending_status',
    'pending_grant_token',
    'grant_token',
    'transfer_id',
    'next_offset'
)) {
    if ($task -match "\b$forbidden\b") {
        throw "Wallpaper business task retains transport field: $forbidden"
    }
}
foreach ($required in @(
    '#include <stdatomic.h>',
    'atomic_load_explicit',
    'atomic_store_explicit',
    'memory_order_acquire',
    'memory_order_release',
    'session_epoch',
    'task_wallpaper_worker_command_is_current',
    'at most one in-flight',
    'eventual teardown'
)) {
    if (-not $task.Contains($required)) {
        throw "Wallpaper SPSC contract missing: $required"
    }
}
if ($task -notmatch '_Atomic\s+uint64_t\s+session_epoch\s*;') {
    throw 'Wallpaper session epoch must be atomic uint64_t'
}
if ($task -notmatch '_Atomic\s+bool\s+session_open\s*;') {
    throw 'Wallpaper session-open flag must be atomic'
}

foreach ($shape in @(
    'wallpaper_cache_entry_t\s+entries\s*\[\s*APP_UI_WALLPAPER_PAGE_ITEMS\s*\]\s*;',
    'uint32_t\s+desired_item_ids\s*\[\s*APP_UI_WALLPAPER_PAGE_ITEMS\s*\]\s*;',
    'uint8_t\s+desired_count\s*;',
    'uint8_t\s+warm_cursor\s*;',
    'uint32_t\s+generation\s*;',
    'bool\s+warming\s*;',
    'bool\s+warm_scheduled\s*;',
    'bool\s+any_failed\s*;'
)) {
    if ($wallpaperControllerHeader -notmatch $shape) {
        throw "Wallpaper bounded cache shape missing: $shape"
    }
}
if ($wallpaperControllerHeader -match '\bwallpaper_image_slot_t\b' -or
    $wallpaperControllerHeader -notmatch
        'APP_UI_WALLPAPER_PAGE_ITEMS\s*==\s*4U' -or
    $wallpaperControllerHeader -notmatch
        'BSP_WALLPAPER_RGB565_BYTES\s*==\s*434312U') {
    throw 'Wallpaper cache bounds or retired two-slot type regressed'
}
if ($wallpaperRepositoryHeader -notmatch (
        '(?m)^#define\s+WALLPAPER_REPOSITORY_BUILTIN_COUNT\s+1U\s*$') -or
    $wallpaperRepository -notmatch
        'config->custom_capacity\s*=\s*WALLPAPER_MANIFEST_MAX_ITEMS\s*;') {
    throw 'Wallpaper durable repository must remain one built-in plus eight custom'
}
if ($wallpaperController -notmatch (
        '(?s)state->total_count\s*>\s*APP_UI_WALLPAPER_PAGE_ITEMS.*?' +
        'state->page_offset\s*!=\s*0U.*?' +
        'state->item_count\s*!=\s*state->total_count')) {
    throw 'Wallpaper full cache must reject paging or partial identity sets'
}
foreach ($identityFence in @(
    'built_in_count\s*>\s*1U',
    'custom_count\s*>\s*3U',
    'item->item_id\s*==\s*prior->item_id',
    'item->blob_key\s*,\s*prior->blob_key'
)) {
    if ($wallpaperController -notmatch $identityFence) {
        throw "Wallpaper full-cache identity fence missing: $identityFence"
    }
}
if ($wallpaperController -match
        'built_in_count\s*(?:!=\s*1U|==\s*0U|<\s*1U)' -or
    $wallpaperController -match (
        'items\s*\[\s*0U?\s*\]\s*\.\s*kind\s*!=\s*' +
        'APP_UI_WALLPAPER_ITEM_BUILT_IN')) {
    throw 'Wallpaper visible cache must allow zero built-ins and any order'
}
$timerViolations = @(
    Get-WallpaperTimerContractViolations `
        -Controller $wallpaperController)
if ($timerViolations.Count -ne 0) {
    throw (
        'Wallpaper generation-fenced timer cancellation regressed: ' +
        ($timerViolations -join ','))
}
$zeroDelayMutation = $wallpaperController.Replace(
    'WALLPAPER_CACHE_WARM_FRAME_DELAY_MS, NULL)',
    '0U, NULL)')
if ($zeroDelayMutation -ceq $wallpaperController -or
    @(Get-WallpaperTimerContractViolations `
        -Controller $zeroDelayMutation) -cnotcontains
        'TIMER_CREATE_DELAY') {
    throw 'Wallpaper zero-delay timer mutation was not rejected'
}
$zeroDelayConstantMutation = $wallpaperController.Replace(
    '#define WALLPAPER_CACHE_WARM_FRAME_DELAY_MS 20U',
    '#define WALLPAPER_CACHE_WARM_FRAME_DELAY_MS 0U')
if ($zeroDelayConstantMutation -ceq $wallpaperController -or
    @(Get-WallpaperTimerContractViolations `
        -Controller $zeroDelayConstantMutation) -cnotcontains
        'TIMER_DELAY_CONSTANT') {
    throw 'Wallpaper zero-delay constant mutation was not rejected'
}
$brokenCancelMutation = $wallpaperController.Replace(
    'lv_timer_del(s_cache_warm_timer);',
    '(void)s_cache_warm_timer;') + @'

static void decoy_timer_delete(void)
{
    lv_timer_del(s_cache_warm_timer);
}
'@
if ($brokenCancelMutation -ceq $wallpaperController -or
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
    if ($wallpaperViewHeader -notmatch $borrowed) {
        throw "Wallpaper borrowed View value missing: $borrowed"
    }
}
if ($wallpaperView -match
        '\bbsp_wallpaper_image_(?:load_rgb565|release)\s*\(' -or
    $wallpaperView -match '\bblob_key\b' -or
    $wallpaperController -notmatch (
        '(?s)\.current_image\s*=.*?current->descriptor.*?' +
        '\.neighbor_image\s*=.*?neighbor->descriptor')) {
    throw 'Wallpaper View must borrow descriptors without image ownership'
}
foreach ($atomicFence in @(
    'wallpaper_view_interaction_active',
    'wallpaper_view_apply_semantic_ack',
    'wallpaper_view_semantic_ack_t',
    's_deferred_state_valid',
    'interaction_complete',
    'deactivate_session',
    's_reentry_requires_newer'
)) {
    if (-not (
        $wallpaperController +
        $wallpaperViewHeader +
        $wallpaperView).Contains($atomicFence)) {
        throw "Wallpaper atomic interaction/session fence missing: $atomicFence"
    }
}
foreach ($behavior in @(
    'WALLPAPER_VIEW_DIRECTION_LOCK_PX 12',
    'WALLPAPER_VIEW_SETTLE_MS 220U'
)) {
    if (-not $wallpaperViewHeader.Contains($behavior)) {
        throw "Wallpaper gesture value missing: $behavior"
    }
}
Write-Output (
    'EEBADGE_WALLPAPER_VALUE_CONTRACT_OK abi=exact pointer_free=1 ' +
    'adversarial=6 spsc=atomic epoch=uint64 structure=bounded-full-cache ' +
    'capacity=3-custom/4-total borrowed=1 timer-fenced=20ms values=locked')
