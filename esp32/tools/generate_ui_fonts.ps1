param(
    [string]$Converter = "",
    [string]$TextFont = "C:/Windows/Fonts/Deng.ttf",
    [string]$IconFont = ""
)
$ErrorActionPreference = "Stop"
$projectDir = Split-Path -Parent $PSScriptRoot
$fontDir = Join-Path $projectDir "components/ui/fonts"
$csvPath = Join-Path $projectDir "components/ui/i18n/strings.csv"
$rows = Import-Csv -LiteralPath $csvPath -Encoding UTF8
$symbols = -join (($rows | ForEach-Object {
    foreach ($property in $_.PSObject.Properties) {
        if ($property.Name -ne "key") {
            $property.Value.ToCharArray() | Where-Object { [int]$_ -gt 127 }
        }
    }
}) | Sort-Object -Unique)

function Invoke-FontConverter([string[]]$ConverterArgs) {
    if ($Converter) { & node $Converter @ConverterArgs }
    else { & npx.cmd --yes lv_font_conv@1.5.3 @ConverterArgs }
    if ($LASTEXITCODE -ne 0) { throw "Font conversion failed: $LASTEXITCODE" }
}

# Generate all four 4bpp sizes together, preserving the verified uncompressed format.
foreach ($size in @(18, 24, 36, 48)) {
    Invoke-FontConverter @(
        "--font", $TextFont, "--size", "$size", "--bpp", "4", "--format", "lvgl", "--no-compress",
        "-r", "0x20-0x7F", "--symbols", $symbols,
        "--lv-include", "lvgl.h", "--lv-font-name", "font_cjk_$size",
        "-o", (Join-Path $fontDir "font_cjk_$size.c")
    )
}
if ($IconFont) {
    Invoke-FontConverter @(
        "--font", $IconFont, "--size", "96", "--bpp", "4", "--format", "lvgl",
        "-r", "0xe603,0xe60d-0xe615", "--no-compress", "--no-prefilter",
        "--lv-include", "lvgl.h", "--lv-font-name", "ui_font_iconfont96",
        "-o", (Join-Path $fontDir "ui_font_iconfont96.c")
    )
}
Write-Output "Generated CJK 18/24/36/48 from strings.csv."
