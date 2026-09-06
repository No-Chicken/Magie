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
$roleKeys = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'fonts/font_roles.json') -Raw -Encoding UTF8 | ConvertFrom-Json

function Invoke-FontConverter([string[]]$ConverterArgs) {
    if ($Converter) { & node $Converter @ConverterArgs }
    else { & npx.cmd --yes lv_font_conv@1.5.3 @ConverterArgs }
    if ($LASTEXITCODE -ne 0) { throw "Font conversion failed: $LASTEXITCODE" }
}

# Keep main's script/role fonts and ordinary LVGL bitmap format. Framework text
# remains available at every size; App text is added only to roles that use it,
# avoiding four copies of unused large glyphs in the 2 MiB application slot.
foreach ($size in @(18, 24, 36, 48)) {
    $keys = $roleKeys.PSObject.Properties["$size"].Value
    $selected = @($rows | Where-Object { $IncludeSubappText -or $_.key -notlike 'APPS_*' -or $_.key -in $keys })
    $symbols = -join (($selected | ForEach-Object {
        foreach ($property in $_.PSObject.Properties) {
            if ($property.Name -ne 'key') {
                $property.Value.ToCharArray() | Where-Object { [int]$_ -gt 127 }
            }
        }
    }) | Sort-Object -Unique)
    $symbols += [char]0x00B0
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
