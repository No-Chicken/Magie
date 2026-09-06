# Historical audit: original path tests/architecture/wallpaper-value-contract.test.ps1; retired 2026-09-06.
throw 'RETIRED_LAUNCHER_AUDIT: this historical audit requires deleted Launcher UI. Use tests/run-tests.ps1 -Suite all for the current product.'

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$statePath = Join-Path $projectRoot (
    'components/app_bridge/include/eebadge/events/ui_state.h')
$commandPath = Join-Path $projectRoot (
    'components/app_bridge/include/eebadge/events/ui_command.h')
$navigationPath = Join-Path $projectRoot (
    'components/app_bridge/include/eebadge/events/wallpaper_navigation.h')
$navigationSourcePath = Join-Path $projectRoot (
    'components/app_bridge/wallpaper_navigation.c')
$appEventsTestPath = Join-Path $projectRoot 'tests/host/app_bridge_test.c'
$singleOwnerGatePath = Join-Path $projectRoot (
    'tests/architecture/wallpaper-single-owner-navigation.test.ps1')
$taskPaths = @(
    (Join-Path $projectRoot 'components/app/tasks/task_wallpaper.h'),
    (Join-Path $projectRoot 'components/app/tasks/task_wallpaper.c')
)
$domainPath = Join-Path $projectRoot (
    'components/app/domain/wallpaper/wallpaper_state.h')
$workerPath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_io_worker.c')
$animationHeaderPath = Join-Path $projectRoot (
    'components/wallpaper_animation/include/eebadge/wallpaper_animation.h')
$wallpaperControllerHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_controller.h'))
$wallpaperController = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_controller.c'))
$wallpaperApp = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_app.c'))
$wallpaperRuntimeHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_runtime.h'))
$wallpaperRuntime = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_runtime.c'))
$wallpaperViewHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_view.h'))
$wallpaperView = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_view.c'))
$gestureRouterHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/common/gesture_router.h')
$wallpaperRepositoryHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/app/providers/storage/wallpaper/wallpaper_repository.h'))
$wallpaperRepository = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/app/providers/storage/wallpaper/wallpaper_repository.c'))
$animationHeader = Get-Content -Raw -LiteralPath $animationHeaderPath

function Get-WallpaperContractViolations {
    param(
        [Parameter(Mandatory = $true)][string]$State,
        [Parameter(Mandatory = $true)][string]$Command
    )

    $violations = [Collections.Generic.List[string]]::new()
    foreach ($macro in @(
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
            'uint32_t\s+byte_length\s*;',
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
            'app_ui_wallpaper_carousel_state_t\s+carousel\s*;',
            'uint32_t\s+playback_item_id\s*;',
            'uint32_t\s+playback_request_sequence\s*;',
            'app_ui_wallpaper_playback_permission_t\s+' +
                'playback_permission\s*;',
            'uint16_t\s+rebind_error_code\s*;',
            'uint8_t\s+rebind_state\s*;',
            'uint8_t\s+rebind_seconds_remaining\s*;',
            'app_ui_wallpaper_navigation_state_t\s+navigation\s*;'
        )) {
            if ($wallpaper.Groups['body'].Value -notmatch $shape) {
                $violations.Add("STATE_SHAPE_$shape")
            }
        }
        if ($wallpaper.Groups['body'].Value -notmatch (
                'uint8_t\s+delete_state\s*;\s*' +
                'uint16_t\s+rebind_error_code\s*;\s*' +
                'uint8_t\s+rebind_state\s*;\s*' +
                'uint8_t\s+rebind_seconds_remaining\s*;\s*' +
                'app_ui_wallpaper_navigation_state_t\s+navigation\s*;\s*$')) {
            $violations.Add('STATE_REBIND_NOT_APPEND_ONLY')
        }
    }

    $slot = [regex]::Match(
        $State,
        '(?s)typedef\s+struct\s*\{(?<body>[^{}]*' +
            'app_ui_wallpaper_item_t\s+item\s*;[^{}]*)\}\s*' +
            'app_ui_wallpaper_slot_t\s*;')
    if (-not $slot.Success -or $slot.Groups['body'].Value.Contains('*') -or
        $slot.Groups['body'].Value -notmatch 'uint16_t\s+visible_index\s*;' -or
        $slot.Groups['body'].Value -notmatch 'uint8_t\s+valid\s*;') {
        $violations.Add('SLOT_SHAPE')
    }
    $carousel = [regex]::Match(
        $State,
        '(?s)typedef\s+struct\s*\{(?<body>[^{}]*' +
            'app_ui_wallpaper_slot_t\s+previous\s*;[^{}]*)\}\s*' +
            'app_ui_wallpaper_carousel_state_t\s*;')
    if (-not $carousel.Success -or
        $carousel.Groups['body'].Value.Contains('*')) {
        $violations.Add('CAROUSEL_SHAPE')
    } else {
        foreach ($shape in @(
            'uint32_t\s+catalog_revision\s*;',
            'uint32_t\s+selected_item_id\s*;',
            'uint16_t\s+selected_visible_index\s*;',
            'uint16_t\s+total_count\s*;',
            'app_ui_wallpaper_slot_t\s+previous\s*;',
            'app_ui_wallpaper_slot_t\s+current\s*;',
            'app_ui_wallpaper_slot_t\s+next\s*;'
        )) {
            if ($carousel.Groups['body'].Value -notmatch $shape) {
                $violations.Add("CAROUSEL_SHAPE_$shape")
            }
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

    if ($State -match '\bselected_index\b' -or
        $Command -match '\bselected_index\b|wallpaper_select\s*\.\s*index') {
        $violations.Add('LEGACY_INDEX_API')
    }
    return @($violations)
}

function Get-WallpaperTimerContractViolations {
    param(
        [Parameter(Mandatory = $true)][string]$Runtime
    )

    $violations = [Collections.Generic.List[string]]::new()
    if ($Runtime -notmatch (
            '(?s)cache_warm_timer_generation\s*!=\s*' +
            'runtime->image_cache\.generation.*?return\s*;')) {
        $violations.Add('TIMER_GENERATION_FENCE')
    }
    if ($Runtime -notmatch (
            '(?m)^#define\s+' +
            'WALLPAPER_RUNTIME_WARM_DELAY_MS\s+20U\s*$')) {
        $violations.Add('TIMER_DELAY_CONSTANT')
    }
    if ($Runtime -notmatch (
            'lv_timer_create\s*\(\s*warm_timer_cb\s*,\s*' +
            'WALLPAPER_RUNTIME_WARM_DELAY_MS\s*,')) {
        $violations.Add('TIMER_CREATE_DELAY')
    }
    if ($Runtime -notmatch (
            '(?s)if\s*\(\s*runtime->cache_warm_timer\s*!=\s*NULL\s*\)' +
            '\s*\{\s*lv_timer_del\s*\(\s*runtime->cache_warm_timer\s*\)' +
            '\s*;\s*runtime->cache_warm_timer\s*=\s*NULL\s*;\s*' +
            'runtime->image_cache\.warm_scheduled\s*=\s*false\s*;')) {
        $violations.Add('TIMER_CANCEL_BODY')
    }
    if ($Runtime -notmatch (
            '(?s)runtime->cache_warm_timer_generation\s*=\s*' +
            'runtime->image_cache\.generation.*?' +
            'lv_timer_create\s*\(\s*warm_timer_cb')) {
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
    @('APP_UI_MSG_VERSION', '12U'),
    @('APP_UI_COMMAND_VERSION', '8U')
)) {
    if ($state + $command -notmatch (
            "(?m)^#define\s+$($version[0])\s+$($version[1])\s*$")) {
        throw "Animated wallpaper version missing: $($version[0])"
    }
}

$navigationHeader = Get-Content -Raw -LiteralPath $navigationPath
$navigationSource = Get-Content -Raw -LiteralPath $navigationSourcePath
$appEventsTest = Get-Content -Raw -LiteralPath $appEventsTestPath
$commandMappings = @(
    @('APP_UI_CMD_WALLPAPER_CORRUPT', '24'),
    @('APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN', '28'),
    @('APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END', '29'),
    @('APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT', '30'),
    @('APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS', '31'),
    @('APP_UI_CMD_WALLPAPER_REBIND_CANCEL', '32'),
    @('APP_UI_CMD_COUNT', '33')
)
function Get-WallpaperCommandValueViolations {
    param([Parameter(Mandatory = $true)][string]$Text)
    $violations = [Collections.Generic.List[string]]::new()
    foreach ($mapping in $commandMappings) {
        if ($Text -notmatch (
            '\b' + $mapping[0] + '\s*=\s*' + $mapping[1] + '\b')) {
            $violations.Add($mapping[0])
        }
    }
    return @($violations)
}
$commandValueViolations = @(Get-WallpaperCommandValueViolations -Text $command)
if ($commandValueViolations.Count -ne 0) {
    throw "Wallpaper command value missing: $($commandValueViolations -join ', ')"
}
foreach ($mutation in @(
    ($command -replace (
        'APP_UI_CMD_WALLPAPER_CORRUPT\s*=\s*24',
        'APP_UI_CMD_WALLPAPER_CORRUPT = 23')),
    ($command -replace 'APP_UI_CMD_COUNT', 'APP_UI_CMD_COUNT_REMOVED')
)) {
    if (@(Get-WallpaperCommandValueViolations -Text $mutation).Count -eq 0) {
        throw 'Wallpaper command ABI mutation escaped the value-contract gate'
    }
}
foreach ($record in @(
    'app_ui_wallpaper_navigation_session_command_t',
    'app_ui_wallpaper_navigation_command_t',
    'app_ui_wallpaper_navigation_status_command_t',
    'app_ui_wallpaper_committed_selection_t',
    'app_ui_wallpaper_navigation_receipt_t',
    'app_ui_wallpaper_projection_state_t',
    'app_ui_wallpaper_navigation_query_state_t',
    'app_ui_wallpaper_navigation_state_t'
)) {
    $recordMatch = [regex]::Match(
        $state + "`n" + $command,
        '(?s)typedef\s+struct\s*\{(?<body>[^{}]*)\}\s*' +
            [regex]::Escape($record) + '\s*;')
    if (-not $recordMatch.Success -or
        $recordMatch.Groups['body'].Value.Contains('*')) {
        throw "Wallpaper navigation record is missing or pointer-owned: $record"
    }
}
foreach ($shape in @(
    'uint8_t\s+reserved\s*\[\s*7\s*\]\s*;',
    'uint8_t\s+reserved\s*\[\s*4\s*\]\s*;',
    'uint8_t\s+reason\s*,\s*reserved\s*;',
    'uint8_t\s+projecting\s*,\s*result\s*,\s*reason\s*,\s*observed_reason\s*,\s*reserved\s*;',
    'uint8_t\s+result\s*,\s*reason\s*,\s*reserved\s*\[\s*2\s*\]\s*;'
)) {
    if ($state + "`n" + $command -notmatch $shape) {
        throw "Wallpaper navigation reserved-byte contract missing: $shape"
    }
}
foreach ($enumContract in @(
    'APP_UI_WALLPAPER_NAV_NONE\s*=\s*0[\s\S]*APP_UI_WALLPAPER_NAV_DEGRADED',
    'APP_UI_WALLPAPER_NAV_REASON_NONE\s*=\s*0[\s\S]*APP_UI_WALLPAPER_NAV_REASON_FACTORY_RESET',
    'APP_UI_WALLPAPER_NAV_QUERY_NONE\s*=\s*0[\s\S]*APP_UI_WALLPAPER_NAV_QUERY_SESSION_MISMATCH',
    'APP_UI_WALLPAPER_SELECTION_INITIAL\s*=\s*0[\s\S]*APP_UI_WALLPAPER_SELECTION_REORDER',
    'APP_UI_WALLPAPER_PROJECTION_NONE\s*=\s*0[\s\S]*APP_UI_WALLPAPER_PROJECTION_DEGRADED'
)) {
    if ($state -notmatch $enumContract) {
        throw "Wallpaper navigation enum range missing: $enumContract"
    }
}
foreach ($layout in @(
    'sizeof\(app_ui_wallpaper_navigation_session_command_t\)\s*==\s*8U',
    'sizeof\(app_ui_wallpaper_navigation_command_t\)\s*==\s*32U',
    'sizeof\(app_ui_wallpaper_navigation_status_command_t\)\s*==\s*24U',
    'offsetof\(app_ui_wallpaper_navigation_command_t,\s*session_epoch\)\s*==\s*0U',
    'offsetof\(app_ui_wallpaper_navigation_command_t,\s*source_item_id\)\s*==\s*8U',
    'offsetof\(app_ui_wallpaper_navigation_command_t,\s*target_item_id\)\s*==\s*12U',
    'offsetof\(app_ui_wallpaper_navigation_command_t,\s*source_catalog_revision\)\s*==\s*16U',
    'offsetof\(app_ui_wallpaper_navigation_command_t,\s*source_visible_index\)\s*==\s*20U',
    'offsetof\(app_ui_wallpaper_navigation_command_t,\s*target_visible_index\)\s*==\s*22U',
    'offsetof\(app_ui_wallpaper_navigation_command_t,\s*direction\)\s*==\s*24U',
    'sizeof\(app_ui_wallpaper_committed_selection_t\)\s*==\s*16U',
    'sizeof\(app_ui_wallpaper_navigation_receipt_t\)\s*==\s*40U',
    'sizeof\(app_ui_wallpaper_projection_state_t\)\s*==\s*24U',
    'sizeof\(app_ui_wallpaper_navigation_query_state_t\)\s*==\s*32U',
    'sizeof\(app_ui_wallpaper_navigation_state_t\)\s*==\s*120U',
    'offsetof\(app_ui_wallpaper_state_t,\s*navigation\)\s*==\s*320U',
    'sizeof\(app_ui_wallpaper_state_t\)\s*==\s*440U',
    'sizeof\(app_ui_command_t\)\s*==\s*56U',
    'sizeof\(app_ui_msg_t\)\s*==\s*464U'
)) {
    if ($appEventsTest -notmatch $layout) {
        throw "Wallpaper navigation ABI assertion missing: $layout"
    }
}
if ($navigationHeader -notmatch
        '\bapp_wallpaper_navigation_payload_digest\s*\(' -or
    $navigationHeader -notmatch
        '\bapp_wallpaper_navigation_command_payload_valid\s*\(' -or
    $navigationSource -notmatch '\b2166136261U\b' -or
    $navigationSource -notmatch '\b16777619U\b' -or
    $navigationSource -match
        '(?s)payload_digest.*?sizeof\s*\(\s*\*?\s*payload\s*\)') {
    throw 'Wallpaper navigation shared digest is missing or hashes struct padding'
}
foreach ($vector in @('0x6fee536a', '0x7a121514')) {
    if ($appEventsTest -notmatch [regex]::Escape($vector)) {
        throw "Wallpaper navigation digest golden vector missing: $vector"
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
    'APP_UI_CMD_WALLPAPER_PLAYBACK_STOP',
    'APP_UI_CMD_WALLPAPER_CATALOG_REQUEST',
    'APP_UI_CMD_WALLPAPER_RADIO_START',
    'APP_UI_CMD_WALLPAPER_RADIO_STOP'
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

$carouselMutation = $state.Replace(
    'app_ui_wallpaper_carousel_state_t carousel;',
    'app_ui_wallpaper_carousel_state_t *carousel;')
$carouselViolations = @(Get-WallpaperContractViolations `
    -State $carouselMutation -Command $command)
if ($carouselMutation -ceq $state -or
    $carouselViolations -cnotcontains 'STATE_POINTER') {
    throw 'Carousel pointer mutation was not rejected'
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
        'uint8_t\s+rebind_seconds_remaining\s*;\s*' +
        'app_ui_wallpaper_navigation_state_t\s+navigation\s*;\s*$')) {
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
    'TASK_WALLPAPER_WORKER_REBIND_CANCEL',
    'TASK_WALLPAPER_RESULT_PLAYBACK_GATE',
    'playback_request_sequence',
    'APP_UI_WALLPAPER_PLAYBACK_PENDING',
    'WALLPAPER_ANIMATION_FRAME_BYTES',
    '434312U',
    'wallpaper_animation_validate',
    'wallpaper_repository_commit_verified_media_staging',
    'wallpaper_transfer_service_set_playback_active'
)) {
    if (-not ($task + $worker).Contains($requiredPlayback)) {
        throw "Animated wallpaper handshake missing: $requiredPlayback"
    }
}
foreach ($rawV2Value in @(
    'WALLPAPER_ANIMATION_FORMAT_VERSION 2U',
    'WALLPAPER_ANIMATION_FRAME_BYTES UINT32_C(434312)',
    'WALLPAPER_ANIMATION_MIN_FRAMES 2U',
    'WALLPAPER_ANIMATION_MAX_FRAMES 12U')) {
    if (-not $animationHeader.Contains($rawV2Value)) {
        throw "Wallpaper raw EEPA v2 value missing: $rawV2Value"
    }
}
foreach ($retiredAnimationValue in @(
    'tile_scratch', 'changed_tile', 'dense_threshold',
    'decode_prefetched', 'PackBits')) {
    if ($animationHeader -match [regex]::Escape($retiredAnimationValue)) {
        throw "Wallpaper value contract retained compression residue: $retiredAnimationValue"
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
    'catalog_epoch',
    'radio_epoch',
    'task_wallpaper_catalog_epoch_is_current',
    'task_wallpaper_radio_epoch_is_current'
)) {
    if (-not $task.Contains($required)) {
        throw "Wallpaper SPSC contract missing: $required"
    }
}
if ($task -notmatch '_Atomic\s+uint64_t\s+catalog_epoch\s*;' -or
    $task -notmatch '_Atomic\s+uint64_t\s+radio_epoch\s*;') {
    throw 'Wallpaper catalog/radio epochs must be separate atomic uint64_t values'
}
if ($task -notmatch '_Atomic\s+bool\s+catalog_open\s*;' -or
    $task -notmatch '_Atomic\s+bool\s+radio_open\s*;') {
    throw 'Wallpaper catalog/radio open flags must be separate atomics'
}

$normalizedProjection = [regex]::Match(
    $taskHeader,
    '(?s)typedef\s+struct\s*\{(?<body>[^{}]*)\}\s*' +
        'task_wallpaper_normalized_projection_result_t\s*;')
if (-not $normalizedProjection.Success -or
    $normalizedProjection.Groups['body'].Value.Contains('*')) {
    throw 'Wallpaper normalized projection result is missing or pointer-owned'
}
foreach ($field in @(
    'worker_request_sequence',
    'projection_generation',
    'validated_catalog_revision',
    'requested_item_id',
    'selected_item_id',
    'replacement_item_id',
    'requested_former_visible_index',
    'selected_visible_index',
    'replacement_visible_index',
    'total_count',
    'custom_capacity',
    'normalization_reason',
    'reserved',
    'previous',
    'current',
    'next'
)) {
    if ($normalizedProjection.Groups['body'].Value -notmatch
            ('\b' + $field + '\b')) {
        throw "Wallpaper normalized projection field missing: $field"
    }
}
foreach ($workerIdentity in @(
    'uint32_t\s+request_sequence\s*;',
    'uint32_t\s+projection_generation\s*;',
    'uint32_t\s+navigation_request_sequence\s*;',
    'uint16_t\s+selected_visible_index\s*;'
)) {
    if ($taskHeader -notmatch $workerIdentity) {
        throw "Wallpaper worker projection identity missing: $workerIdentity"
    }
}
foreach ($projectionFence in @(
    '(?m)^#define\s+TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS\s+1500U\s*$',
    '(?m)^#define\s+TASK_WALLPAPER_NAV_PROJECTION_MAX_ATTEMPTS\s+3U\s*$',
    'navigation_projection_started_ms',
    'navigation_projection_exhausted_generation',
    'navigation_projection_exhausted_worker_sequence',
    'reserve_worker_slot',
    'publish_accepted_receipt',
    'publish_conflict_observation',
    'app_wallpaper_navigation_payload_digest'
)) {
    if ($task -notmatch $projectionFence) {
        throw "Wallpaper Task-owned navigation fence missing: $projectionFence"
    }
}
if ($taskHeader -notmatch
        'task_wallpaper_normalized_projection_result_t\s+normalized_projection\s*;' -or
    $task -match '\.payload\.catalog\s*=') {
    throw 'Wallpaper worker result retained the pre-normalized catalog payload'
}

foreach ($shape in @(
    'wallpaper_cache_entry_t\s+entries\s*\[\s*WALLPAPER_RUNTIME_CACHE_SLOTS\s*\]\s*;',
    'uint32_t\s+desired_item_ids\s*\[\s*WALLPAPER_RUNTIME_CACHE_SLOTS\s*\]\s*;',
    'uint8_t\s+desired_count\s*;',
    'uint8_t\s+warm_cursor\s*;',
    'uint32_t\s+generation\s*;',
    'bool\s+warming\s*;',
    'bool\s+warm_scheduled\s*;',
    'bool\s+any_failed\s*;'
)) {
    if ($wallpaperRuntimeHeader -notmatch $shape) {
        throw "Wallpaper bounded cache shape missing: $shape"
    }
}
if ($wallpaperRuntimeHeader -match '\bwallpaper_image_slot_t\b' -or
    $wallpaperRuntimeHeader -notmatch
        '(?m)^#define\s+WALLPAPER_RUNTIME_CACHE_SLOTS\s+3U\s*$') {
    throw 'Wallpaper cache bounds or retired two-slot type regressed'
}
if ($wallpaperRepositoryHeader -notmatch (
        '(?m)^#define\s+WALLPAPER_REPOSITORY_BUILTIN_COUNT\s+4U\s*$') -or
    $wallpaperRepository -notmatch
        'config->custom_capacity\s*=\s*WALLPAPER_MANIFEST_MAX_ITEMS\s*;') {
    throw 'Wallpaper repository must expose four built-ins plus dynamic custom capacity'
}
if ($wallpaperRuntime -notmatch
        '(?s)static\s+bool\s+bounded_state\s*\(.*?' +
        'state->carousel\.previous\.valid.*?' +
        'state->carousel\.current\.valid.*?' +
        'state->carousel\.next\.valid') {
    throw 'Wallpaper cache must consume the typed three-slot carousel window'
}
foreach ($identityFence in @(
    '(?m)^#define\s+WALLPAPER_RUNTIME_CACHE_SLOTS\s+3U\s*$',
    'entry->item_id\s*!=\s*item->item_id',
    'entry->blob_key\s*,\s*item->blob_key'
)) {
    if (($wallpaperRuntimeHeader + "`n" + $wallpaperRuntime) -notmatch $identityFence) {
        throw "Wallpaper full-cache identity fence missing: $identityFence"
    }
}
if (($wallpaperController + $wallpaperRuntime) -match
        '\bAPP_UI_WALLPAPER_PAGE_ITEMS\b|\bpage_offset\b') {
    throw 'Wallpaper controller retained the legacy full-page cache contract'
}
if ([regex]::Matches(
        $wallpaperApp, 'static\s+const\s+lv_lib_pm_page_t').Count -ne 1 -or
    $wallpaperApp -notmatch '\.name\s*=\s*"wallpaper"' -or
    $wallpaperController -notmatch '\bwallpaper_controller_visit_active\s*\(') {
    throw 'Wallpaper values are not scoped to one active app page visit'
}
foreach ($invalidationFence in @(
    'TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED',
    'TASK_WALLPAPER_CATALOG_INVALIDATED_RESERVE_EVICTION',
    'TASK_WALLPAPER_CATALOG_INVALIDATED_COMMIT',
    'TASK_WALLPAPER_CATALOG_INVALIDATED_FACTORY_RESET',
    'wallpaper_io_catalog_invalidation_latch',
    'publish_catalog_invalidation'
)) {
    if (-not ($task + $worker).Contains($invalidationFence)) {
        throw "Wallpaper catalog invalidation fence missing: $invalidationFence"
    }
}
if ($task -notmatch (
        '(?s)static\s+void\s+schedule_catalog_refresh\s*\(.*?' +
        'if\s*\(\s*!enqueue_catalog_request\s*\(.*?' +
        'catalog_refresh_pending\s*=\s*true') -or
    $task -notmatch (
        '(?s)static\s+bool\s+retry_catalog_refresh\s*\(.*?' +
        '!enqueue_catalog_request\s*\(.*?return\s+false\s*;.*?' +
        'catalog_refresh_pending\s*=\s*false') -or
    $task -notmatch (
        '(?s)bool\s+task_wallpaper_tick\s*\(.*?' +
        'retry_catalog_refresh\s*\(\s*task\s*,\s*now_ms\s*\)') -or
    $task -notmatch (
        '(?s)TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED.*?' +
        'latest_catalog_request_sequence\s*=\s*0U\s*;.*?' +
        'schedule_catalog_refresh')) {
    throw 'Task-side catalog refresh is not retryable under command backpressure'
}
if ($worker -notmatch (
        '(?s)static\s+bool\s+wallpaper_io_catalog_invalidation_publish\s*\(.*?' +
        '!emit\s*\(.*?return\s+false\s*;.*?' +
        'wallpaper_io_catalog_invalidation_delivered') -or
    $worker -notmatch (
        '(?s)static\s+bool\s+publish_catalog_invalidation\s*\(.*?' +
        'wallpaper_io_catalog_invalidation_publish.*?' +
        'emit_catalog_invalidation_result') -or
    $worker -notmatch (
        '(?s)static\s+void\s+worker_task\s*\(.*?' +
        'publish_catalog_invalidation\s*\(\s*worker\s*\)') -or
    $worker -notmatch (
        '(?s)static\s+bool\s+wallpaper_io_storage_begin_adapter\s*\(.*?' +
        'revision_before.*?wallpaper_repository_reserve.*?' +
        'revision_after.*?wallpaper_io_catalog_invalidation_latch') -or
    $worker -notmatch (
        '(?s)static\s+void\s+publish_transfer_state\s*\(.*?' +
        'wallpaper_io_catalog_committed_status_complete.*?' +
        'wallpaper_repository_catalog_revision.*?' +
        'emit_catalog_invalidation_result') -or
    $worker -notmatch (
        '(?s)static\s+void\s+' +
        'wallpaper_io_catalog_committed_status_complete\s*\(.*?' +
        'WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT.*?' +
        'wallpaper_io_catalog_commit_delivery_complete') -or
    $worker -notmatch (
        '(?s)static\s+bool\s+' +
        'wallpaper_io_commit_verified_media_observing_revision\s*\(.*?' +
        'revision_before.*?wallpaper_io_commit_verified_media.*?' +
        'revision_after.*?WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT') -or
    $worker -notmatch (
        '(?s)static\s+wallpaper_repository_commit_result_t\s+' +
        'wallpaper_io_storage_commit_repository_observing_revision\s*\(.*?' +
        'revision_before.*?' +
        'wallpaper_repository_commit_verified_.*?_staging_result.*?' +
        'revision_after.*?WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT') -or
    $worker -notmatch (
        '(?s)wallpaper_io_storage_commit_adapter\s*\(.*?' +
        'wallpaper_io_storage_commit_repository_observing_revision.*?' +
        'WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_PRESERVED.*?' +
        'WALLPAPER_TRANSFER_STORAGE_COMMIT_FAILED_STAGING_UNCONFIRMED') -or
    $worker -notmatch (
        '(?s)static\s+wallpaper_status_frame_t\s+' +
        'wallpaper_io_handle_commit_event\s*\(.*?' +
        'wallpaper_transfer_service_commit.*?' +
        'emit_wire.*?emit_transfer.*?' +
        'wallpaper_io_catalog_commit_response_complete') -or
    $worker -notmatch (
        '(?s)static\s+void\s+handle_control_frame\s*\(.*?' +
        'frame\.opcode\s*==\s*WALLPAPER_OP_COMMIT.*?' +
        'wallpaper_io_handle_commit_event.*?' +
        'commit_event_publish_transfer.*?' +
        'emit_catalog_invalidation_result') -or
    $worker -notmatch (
        '(?s)static\s+bool\s+perform_factory_reset\s*\(.*?' +
        'wallpaper_repository_factory_reset.*?' +
        'WALLPAPER_IO_CATALOG_INVALIDATED_FACTORY_RESET')) {
    throw 'Worker catalog invalidation is not latched and retried until delivery'
}
$timerViolations = @(
    Get-WallpaperTimerContractViolations `
        -Runtime $wallpaperRuntime)
if ($timerViolations.Count -ne 0) {
    throw (
        'Wallpaper generation-fenced timer cancellation regressed: ' +
        ($timerViolations -join ','))
}
$zeroDelayMutation = $wallpaperRuntime.Replace(
    'WALLPAPER_RUNTIME_WARM_DELAY_MS, runtime)',
    '0U, runtime)')
if ($zeroDelayMutation -ceq $wallpaperRuntime -or
    @(Get-WallpaperTimerContractViolations `
        -Runtime $zeroDelayMutation) -cnotcontains
        'TIMER_CREATE_DELAY') {
    throw 'Wallpaper zero-delay timer mutation was not rejected'
}
$zeroDelayConstantMutation = $wallpaperRuntime.Replace(
    '#define WALLPAPER_RUNTIME_WARM_DELAY_MS 20U',
    '#define WALLPAPER_RUNTIME_WARM_DELAY_MS 0U')
if ($zeroDelayConstantMutation -ceq $wallpaperRuntime -or
    @(Get-WallpaperTimerContractViolations `
        -Runtime $zeroDelayConstantMutation) -cnotcontains
        'TIMER_DELAY_CONSTANT') {
    throw 'Wallpaper zero-delay constant mutation was not rejected'
}
$brokenCancelMutation = $wallpaperRuntime.Replace(
    'lv_timer_del(runtime->cache_warm_timer);',
    '(void)runtime->cache_warm_timer;') + @'

static void decoy_timer_delete(void)
{
    lv_timer_del(runtime->cache_warm_timer);
}
'@
if ($brokenCancelMutation -ceq $wallpaperRuntime -or
    @(Get-WallpaperTimerContractViolations `
        -Runtime $brokenCancelMutation) -cnotcontains
        'TIMER_CANCEL_BODY') {
    throw 'Wallpaper broken timer cancellation mutation was not rejected'
}
foreach ($borrowed in @(
    'const\s+lv_image_dsc_t\s*\*\s*current_image\s*;',
    'const\s+lv_image_dsc_t\s*\*\s*neighbor_image\s*;',
    'wallpaper_navigation_preview_t\s*\*\s*preview',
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
        '(?s)wallpaper_runtime_resolve_neighbor\s*\(.*?' +
        '&preview->neighbor')) {
    throw 'Wallpaper View must borrow descriptors without image ownership'
}
foreach ($atomicFence in @(
    'wallpaper_view_interaction_active',
    'wallpaper_view_present_queued',
    'navigation_preview',
    'navigation_release',
    'navigation_presentation_terminal',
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
    'WALLPAPER_VIEW_DIRECTION_LOCK_PX GESTURE_ROUTER_DIRECTION_LOCK_PX',
    'WALLPAPER_VIEW_SETTLE_MS 220U'
)) {
    if (-not $wallpaperViewHeader.Contains($behavior)) {
        throw "Wallpaper gesture value missing: $behavior"
    }
}
if ($wallpaperViewHeader -notmatch '#include\s+"gesture_router\.h"' -or
    $gestureRouterHeader -notmatch 'GESTURE_ROUTER_DIRECTION_LOCK_PX\s+12') {
    throw 'Wallpaper gesture lock is not backed by the shared 12px arena threshold'
}
if($command -notmatch 'APP_UI_CMD_COUNT\s*=\s*33' -or
   $state -notmatch 'app_ui_wallpaper_navigation_state_t\s+navigation'){
 throw 'final navigation value contract missing'
}
$abiFences = @(
    @($state, 'sizeof\s*\(\s*app_ui_wallpaper_carousel_state_t\s*\)\s*==\s*276U'),
    @($state, 'offsetof\s*\(\s*app_ui_wallpaper_state_t\s*,\s*navigation\s*\)\s*==\s*320U'),
    @($state, 'sizeof\s*\(\s*app_ui_wallpaper_state_t\s*\)\s*==\s*440U'),
    @($state, 'sizeof\s*\(\s*app_ui_msg_t\s*\)\s*==\s*464U'),
    @($command, 'sizeof\s*\(\s*app_ui_command_t\s*\)\s*==\s*56U')
)
foreach ($fence in $abiFences) {
    foreach ($assertion in @('static_assert', '_Static_assert')) {
        if ($fence[0] -notmatch (
                '(?<![A-Za-z0-9_])' + [regex]::Escape($assertion) +
                '\s*\(\s*' + $fence[1])) {
            throw "Firmware ABI fence missing: $assertion($($fence[1]))"
        }
    }
}
$appEventsTest = Get-Content -Raw -LiteralPath $appEventsTestPath
if ($appEventsTest -notmatch (
        'app_ui_command_t\s+expected\s*\[' +
        '\s*APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY\s*\]') -or
    $appEventsTest -notmatch (
        'memcmp\s*\(\s*&taken\s*,\s*&expected\s*\[\s*i\s*\]\s*,' +
        '\s*sizeof\s*\(\s*taken\s*\)\s*\)\s*==\s*0')) {
    throw 'Navigation lane FIFO must byte-compare eight full commands'
}
$singleOwnerGate = Get-Content -Raw -LiteralPath $singleOwnerGatePath
foreach ($coverage in @(
        'Test-RetiredTextFilePath',
        '<mutation.c>',
        '<mutation.h>',
        '<mutation.ps1>',
        '<mutation.psm1>',
        '<mutation.py>',
        '<mutation.CMakeLists.txt>')) {
    if (-not $singleOwnerGate.Contains($coverage)) {
        throw "Retired-token text scanner coverage missing: $coverage"
    }
}
Write-Output (
    'EEBADGE_WALLPAPER_VALUE_CONTRACT_OK abi=exact pointer_free=1 ' +
    'adversarial=6 spsc=atomic epochs=catalog/radio structure=typed-3-slot ' +
    'navigation=abi-v8/v12 digest=fnv1a-le25 builtins=4 capacity=dynamic ' +
    'borrowed=1 timer-fenced=20ms values=locked')
