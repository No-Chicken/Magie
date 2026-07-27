Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$bspRoot = Join-Path $projectRoot 'components/bsp_eebadge'
$implementation = Get-Content -Raw -LiteralPath (
    Join-Path $bspRoot 'bsp_eebadge.c')
$implementationCompact = $implementation -replace '\s+', ' '
$board = Get-Content -Raw -LiteralPath (
    Join-Path $bspRoot 'boards/eebadge_s3/board.h')
$defaults = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'sdkconfig.defaults')

foreach ($token in @(
    '#define BOARD_LCD_BUFFER_HEIGHT       BOARD_LCD_V_RES',
    '#define BOARD_LCD_BUFFER_COUNT        (2)',
    '#define BOARD_LCD_SPI_TRANSFER_ROWS   (50)',
    '#define BOARD_LCD_TRANS_QUEUE_DEPTH   (1)',
    '#define BOARD_LVGL_TASK_STACK_BYTES   (16384)'
)) {
    if (-not $board.Contains($token)) {
        throw "Board display performance profile is missing: $token"
    }
}

foreach ($token in @(
    'adapter_cfg.task_stack_size = BOARD_LVGL_TASK_STACK_BYTES',
    'adapter_cfg.stack_in_psram = false',
    '.buffer_height = BOARD_LCD_BUFFER_HEIGHT',
    '.use_psram = true',
    '.require_double_buffer = true',
    'ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE',
    'LV_EVENT_REFR_START',
    'LV_EVENT_REFR_READY',
    'esp_timer_get_time()',
    '#define BSP_RENDER_LOG_INTERVAL 120U',
    '#define BSP_RENDER_SLOW_US 32000U',
    '"EEBADGE_RENDER_FIRST duration_us=%"',
    '"EEBADGE_RENDER count=%u total_us=%"',
    'buffer_height=%u buffers=%u refresh_ms=%u spi_rows=%u queue_depth=%u psram_free=%u'
)) {
    if (-not $implementation.Contains($token)) {
        throw "Display implementation is missing measured performance behavior: $token"
    }
}
if (-not $implementationCompact.Contains(
        'BOARD_LCD_H_RES * BOARD_LCD_SPI_TRANSFER_ROWS * BOARD_LCD_BITS_PER_PIXEL / 8')) {
    throw 'Display implementation does not bound SPI transfers to 50 rows'
}

foreach ($forbidden in @(
    'BOARD_LCD_H_RES * BOARD_LCD_V_RES * BOARD_LCD_BITS_PER_PIXEL / 8',
    '.buffer_height = 50',
    '.require_double_buffer = false'
)) {
    if ($implementation.Contains($forbidden)) {
        throw "Display implementation retains an unsafe or slow fallback: $forbidden"
    }
}

foreach ($token in @(
    'CONFIG_LV_DEF_REFR_PERIOD=15',
    'CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT=2',
    'CONFIG_LV_USE_CLIB_STRING=y',
    'CONFIG_LV_USE_CLIB_SPRINTF=y',
    'CONFIG_LV_OBJ_STYLE_CACHE=y',
    'CONFIG_LV_USE_DEMO_WIDGETS=n',
    'CONFIG_LV_USE_DEMO_MUSIC=n'
)) {
    if (-not $defaults.Contains($token)) {
        throw "sdkconfig.defaults is missing measured display profile setting: $token"
    }
}
if ($defaults.Contains('CONFIG_ESP_WIFI_ENABLED')) {
    throw 'sdkconfig.defaults must not override the hidden ESP_WIFI_ENABLED SoC capability'
}
foreach ($token in @(
    'CONFIG_BT_ENABLED=y',
    'CONFIG_BT_BLUEDROID_ENABLED=n',
    'CONFIG_BT_NIMBLE_ENABLED=y',
    'CONFIG_BT_NIMBLE_ROLE_CENTRAL=n',
    'CONFIG_BT_NIMBLE_ROLE_PERIPHERAL=y',
    'CONFIG_BT_NIMBLE_ROLE_BROADCASTER=n',
    'CONFIG_BT_NIMBLE_ROLE_OBSERVER=n',
    'CONFIG_BT_NIMBLE_GATT_CLIENT=n',
    'CONFIG_BT_NIMBLE_GATT_SERVER=y',
    'CONFIG_BT_NIMBLE_SECURITY_ENABLE=y',
    'CONFIG_BT_NIMBLE_SM_LEGACY=n',
    'CONFIG_BT_NIMBLE_SM_SC=y',
    'CONFIG_BT_NIMBLE_SM_LVL=3',
    'CONFIG_BT_NIMBLE_SM_SC_ONLY=1',
    'CONFIG_BT_NIMBLE_NVS_PERSIST=y',
    'CONFIG_BT_NIMBLE_MAX_BONDS=1',
    'CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1'
)) {
    if (-not $defaults.Contains($token)) {
        throw "sdkconfig.defaults is missing secure Wallpaper NimBLE setting: $token"
    }
}

$generatedPath = Join-Path $projectRoot 'sdkconfig'
if (Test-Path -LiteralPath $generatedPath -PathType Leaf) {
    $generated = Get-Content -Raw -LiteralPath $generatedPath
    foreach ($token in @(
        'CONFIG_BT_ENABLED=y',
        'CONFIG_BT_NIMBLE_ENABLED=y',
        'CONFIG_BT_NIMBLE_ROLE_PERIPHERAL=y',
        'CONFIG_BT_NIMBLE_SECURITY_ENABLE=y',
        'CONFIG_BT_NIMBLE_SM_SC_ONLY=1'
    )) {
        if (-not $generated.Contains($token)) {
            throw "Generated firmware configuration lost secure NimBLE setting: $token"
        }
    }
    if (-not $generated.Contains(
            '# CONFIG_BT_BLUEDROID_ENABLED is not set')) {
        throw 'Generated firmware configuration enabled Bluedroid'
    }
}

$productRoots = @(
    (Join-Path $projectRoot 'components/app'),
    (Join-Path $projectRoot 'components/ui'),
    (Join-Path $projectRoot 'main')
)
$productFiles = foreach ($root in $productRoots) {
    Get-ChildItem -LiteralPath $root -Recurse -File |
        Where-Object {
            $_.Name -eq 'CMakeLists.txt' -or
            $_.Extension -in @('.c', '.cc', '.cpp', '.h', '.hpp')
        }
}
$forbiddenRadioPatterns = @(
    '(?i)\besp_wifi\b',
    '(?i)\besp_wifi_',
    '(?i)\besp_bt\b',
    '(?i)\besp_bt_',
    '(?i)\besp_bluedroid_'
)
foreach ($file in $productFiles) {
    $content = Get-Content -Raw -LiteralPath $file.FullName
    foreach ($pattern in $forbiddenRadioPatterns) {
        if ($content -match $pattern) {
            throw "Product layer links or initializes a radio: $($file.FullName) ($pattern)"
        }
    }
    if ($file.Name -cne 'CMakeLists.txt' -and
        $content -match (
            '(?im)^\s*#include\s+"(?:host/ble_|nimble/|' +
            'services/(?:gap|gatt)/|os/os_mbuf)|' +
            '\bnimble_port_|\bble_(?:gap|gatt|hs|att|sm|svc)_') -and
        -not $file.FullName.StartsWith(
            (Join-Path $projectRoot 'components/app/providers/ble/wallpaper'),
            [StringComparison]::OrdinalIgnoreCase)) {
        throw "NimBLE escaped the Wallpaper BLE provider boundary: $($file.FullName)"
    }
}

Write-Output 'EEBADGE_DISPLAY_PERFORMANCE_OK buffer_height=466 buffers=2 spi_rows=50 queue_depth=1 nimble=secure-peripheral'
