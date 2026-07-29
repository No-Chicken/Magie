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
$wallpaperControllerHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_controller.h'))
$wallpaperViewHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_view.h'))
$interactionTest = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'tests/host/app_interaction_bindings_test.c')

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
        if ($wallpaper.Groups['body'].Value -notmatch
            'app_ui_wallpaper_item_t\s+items\s*\[\s*APP_UI_WALLPAPER_PAGE_ITEMS\s*\]\s*;') {
            $violations.Add('STATE_ITEMS_SHAPE')
        }
    }

    if ($State -match '\bselected_index\b|\bslot\b' -or
        $Command -match '\bselected_index\b|\bslot\b|wallpaper_select\s*\.\s*index') {
        $violations.Add('INDEX_OR_SLOT_API')
    }
    return @($violations)
}

$state = Get-Content -Raw -LiteralPath $statePath
$command = Get-Content -Raw -LiteralPath $commandPath
$baseline = @(Get-WallpaperContractViolations -State $state -Command $command)
if ($baseline.Count -ne 0) {
    throw "Wallpaper value contract violations: $($baseline -join ', ')"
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

$task = ($taskPaths | ForEach-Object {
    Get-Content -Raw -LiteralPath $_
}) -join "`n"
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
    'wallpaper_image_slot_t\s+current\s*;',
    'wallpaper_image_slot_t\s+neighbor\s*;',
    'int8_t\s+neighbor_direction\s*;'
)) {
    if ($wallpaperControllerHeader -notmatch $shape) {
        throw "Wallpaper carousel buffer shape missing: $shape"
    }
}
if ($wallpaperControllerHeader -match
        'wallpaper_image_slot_t\s+\w+\s*\[') {
    throw 'Wallpaper carousel must not retain an image-slot array'
}
foreach ($behavior in @(
    'WALLPAPER_VIEW_DIRECTION_LOCK_PX 12',
    'WALLPAPER_VIEW_SETTLE_MS 220U'
)) {
    if (-not $wallpaperViewHeader.Contains($behavior)) {
        throw "Wallpaper gesture value missing: $behavior"
    }
}
foreach ($evidence in @(
    's_wallpaper_peak_live_images <= 2U',
    's_wallpaper_live_images == 0U',
    's_wallpaper_load_count == s_wallpaper_release_count',
    'wallpaper_view_drag_update',
    'wallpaper_view_drag_settle'
)) {
    if (-not $interactionTest.Contains($evidence)) {
        throw "Wallpaper executable lifetime evidence missing: $evidence"
    }
}

Write-Output (
    'EEBADGE_WALLPAPER_VALUE_CONTRACT_OK abi=exact pointer_free=1 ' +
    'adversarial=3 spsc=atomic epoch=uint64 carousel=two-buffer ' +
    'gesture=12px/220ms')
