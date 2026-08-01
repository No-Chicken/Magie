Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$boardPath = Join-Path $projectRoot 'components/bsp_eebadge/boards/eebadge_s3/board.h'
$board = Get-Content -Raw -LiteralPath $boardPath

$expectedPins = [ordered]@{
    BOARD_LCD_RST       = 'GPIO_NUM_1'
    BOARD_LCD_TOUCH_RST = 'GPIO_NUM_2'
    BOARD_LCD_TOUCH_INT = 'GPIO_NUM_11'
}

foreach ($entry in $expectedPins.GetEnumerator()) {
    $pattern = '(?m)^\s*#define\s+' + [regex]::Escape($entry.Key) +
        '\s+\(' + [regex]::Escape($entry.Value) + '\)\s*(?:/\*.*\*/\s*)?$'
    if (-not [regex]::IsMatch($board, $pattern)) {
        throw "ESP32-S3-Touch-AMOLED-1.75C pin contract mismatch: $($entry.Key) must be $($entry.Value)"
    }
}

Write-Output 'EEBADGE_175C_RESET_PINS_OK lcd_rst=GPIO1 touch_rst=GPIO2 touch_int=GPIO11'
