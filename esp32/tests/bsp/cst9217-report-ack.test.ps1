Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$driverPath = Join-Path $projectRoot 'components/esp_lcd_touch_cst9217/esp_lcd_touch_cst9217.c'
$driver = Get-Content -Raw -LiteralPath $driverPath

$readSignature =
    'static esp_err_t esp_lcd_touch_cst9217_read_data(esp_lcd_touch_handle_t tp)'
$declaration = $driver.IndexOf($readSignature)
$readStart = if ($declaration -lt 0) {
    -1
} else {
    $driver.IndexOf($readSignature, $declaration + $readSignature.Length)
}
if ($readStart -lt 0) {
    throw 'CST9217 read-data implementation is missing'
}
$readEnd = $driver.IndexOf(
    'static bool esp_lcd_touch_cst9217_get_xy',
    $readStart)
if ($readEnd -lt 0) {
    throw 'CST9217 read-data implementation boundary is missing'
}
$readImplementation = $driver.Substring($readStart, $readEnd - $readStart)

$readCall = $readImplementation.IndexOf(
    'cst9217_read_reg(tp, ESP_LCD_TOUCH_CST9217_DATA_REG')
$ackCall = $readImplementation.IndexOf('cst9217_ack_report(tp)')
$validation = $readImplementation.IndexOf(
    'if (data[6] != CST9217_ACK_VALUE)')

if ($readCall -lt 0 -or $ackCall -lt 0 -or $validation -lt 0) {
    throw 'CST9217 report path must read, ACK, then validate each report'
}
if (-not ($readCall -lt $ackCall -and $ackCall -lt $validation)) {
    throw 'CST9217 report ACK must occur immediately after the report read and before validation'
}

$ackImplementation = [regex]::Match(
    $driver,
    '(?s)static esp_err_t cst9217_ack_report\(esp_lcd_touch_handle_t tp\)\s*\{(?<body>.*?)\n\}')
if (-not $ackImplementation.Success) {
    throw 'CST9217 report ACK helper is missing'
}
$ackBody = $ackImplementation.Groups['body'].Value
foreach ($token in @(
    'ESP_LCD_TOUCH_CST9217_DATA_REG >> 8',
    'ESP_LCD_TOUCH_CST9217_DATA_REG & 0xFF',
    'CST9217_ACK_VALUE',
    'esp_lcd_panel_io_tx_param'
)) {
    if (-not $ackBody.Contains($token)) {
        throw "CST9217 report ACK helper is missing protocol token: $token"
    }
}

Write-Output 'EEBADGE_CST9217_REPORT_ACK_OK register=0xD000 value=0xAB order=read-ack-validate'
