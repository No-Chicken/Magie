param(
    [string]$Converter = "",
    [string]$TextFont = "C:/Windows/Fonts/Deng.ttf",
    [string]$IconFont = "",
    [switch]$Uncompressed,
    [string]$OutputDirectory = "",
    [switch]$IncludeSubappText
)
$ErrorActionPreference = "Stop"
$projectDir = Split-Path -Parent $PSScriptRoot
$fontDir = Join-Path $projectDir "components/ui/fonts"
if ($OutputDirectory) {
    $fontDir = $OutputDirectory
    New-Item -ItemType Directory -Path $fontDir -Force | Out-Null
}
$csvPath = Join-Path $projectDir "components/ui/i18n/strings.csv"
$rows = Import-Csv -LiteralPath $csvPath -Encoding UTF8
if (-not $IncludeSubappText) { $rows = @($rows | Where-Object { $_.key -notlike 'APPS_*' }) }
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

# Generate all four sizes together from the single CSV character inventory.
foreach ($size in @(18, 24, 36, 48)) {
    $fontArgs = @(
        "--font", $TextFont, "--size", "$size", "--bpp", "4", "--format", "lvgl",
        "-r", "0x20-0x7F", "--symbols", $symbols, '--no-compress',
        "--lv-include", "lvgl.h", "--lv-font-name", "font_cjk_$size",
        "-o", (Join-Path $fontDir "font_cjk_$size.c")
    )
    Invoke-FontConverter $fontArgs
    $output = Join-Path $fontDir "font_cjk_$size.c"
    $utf8 = New-Object Text.UTF8Encoding($false)
    [IO.File]::WriteAllText($output,([IO.File]::ReadAllText($output).TrimEnd()+"`n"),$utf8)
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
