param(
    [string]$Converter = "",
    [string]$TextFont = "$PSScriptRoot/../../build/ui-fonts/NotoSansSC-Medium.ttf",
    [string]$KoreanFont = "",
    [string]$IconFont = ""
)
$ErrorActionPreference = "Stop"
$projectDir = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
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
$hangul = -join ($symbols.ToCharArray() | Where-Object { [int]$_ -ge 0xAC00 -and [int]$_ -le 0xD7AF })
$symbols = -join ($symbols.ToCharArray() | Where-Object { [int]$_ -lt 0xAC00 -or [int]$_ -gt 0xD7AF })
if ($hangul -and -not (Test-Path -LiteralPath $KoreanFont -PathType Leaf)) { throw 'Pass -KoreanFont with Noto Sans CJK KR Medium.' }
if (-not (Test-Path -LiteralPath $TextFont -PathType Leaf)) { throw 'Run prepare_noto_font.py first, or pass a static weight-500 -TextFont.' }

function Invoke-FontConverter([string[]]$ConverterArgs) {
    if ($Converter) { & node $Converter @ConverterArgs }
    else { & npx.cmd --yes lv_font_conv@1.5.3 @ConverterArgs }
    if ($LASTEXITCODE -ne 0) { throw "Font conversion failed: $LASTEXITCODE" }
    $outputIndex = [Array]::IndexOf($ConverterArgs, '-o')
    if ($outputIndex -ge 0) {
        $outputPath = $ConverterArgs[$outputIndex + 1]
        # lv_font_conv 把完整命令行写进文件头，只保留文件名，不把本机路径带进仓库。
        $fontSource = [IO.File]::ReadAllText($outputPath).TrimEnd() + "`n"
        $fontSource = [regex]::Replace($fontSource, '(--font|-o) \S*[\\/]', '$1 ')
        if ($ConverterArgs -contains "ui_fonts.h") {
            # 转换器在简单 include 模式下固定写 lvgl.h。两种模式都需要回调声明。
            $fontSource = $fontSource.Replace('#include "lvgl.h"', '#include "ui_fonts.h"')
            $fontSource = $fontSource.Replace('.get_glyph_bitmap = lv_font_get_bitmap_fmt_txt',
                                               '.get_glyph_bitmap = ui_font_get_compressed_bitmap')
        }
        [IO.File]::WriteAllText($outputPath, $fontSource, [Text.UTF8Encoding]::new($false))
    }
}

# Generate all five 4bpp sizes together. SC supplies ASCII/Han/Kana; KR supplies Hangul.
foreach ($size in @(18, 24, 28, 36, 48)) {
    $fontArgs = @("--font", $TextFont, "-r", "0x20-0x7E", "--symbols", $symbols)
    if ($hangul) { $fontArgs += @("--font", $KoreanFont, "--symbols", $hangul) }
    Invoke-FontConverter ($fontArgs + @(
        "--size", "$size", "--bpp", "4", "--format", "lvgl",
        "--lv-include", "ui_fonts.h", "--lv-font-name", "font_cjk_$size",
        "-o", (Join-Path $fontDir "font_cjk_$size.c")
    ))
}
if ($IconFont) {
    foreach ($size in @(28, 48, 60)) {
        Invoke-FontConverter @(
            "--font", $IconFont, "--size", "$size", "--bpp", "4", "--format", "lvgl",
            "-r", "0xe618-0xe61d,0xe621-0xe622", "--no-compress", "--no-prefilter",
            "--lv-include", "lvgl.h", "--lv-font-name", "ui_font_settings$size",
            "-o", (Join-Path $fontDir "ui_font_settings$size.c")
        )
    }
    Invoke-FontConverter @(
        "--font", $IconFont, "--size", "60", "--bpp", "4", "--format", "lvgl",
        "-r", "0xe605,0xe618-0xe61d,0xe61f,0xe621", "--no-compress", "--no-prefilter",
        "--lv-include", "lvgl.h", "--lv-font-name", "ui_font_iconfont60",
        "-o", (Join-Path $fontDir "ui_font_iconfont60.c")
    )
    Invoke-FontConverter @(
        "--font", $IconFont, "--size", "96", "--bpp", "4", "--format", "lvgl",
        "-r", "0xe603,0xe60d-0xe615,0xe61e,0xe625", "--no-compress", "--no-prefilter",
        "--lv-include", "lvgl.h", "--lv-font-name", "ui_font_iconfont96",
        "-o", (Join-Path $fontDir "ui_font_iconfont96.c")
    )
}
Write-Output "Generated Noto 18/24/28/36/48 from strings.csv."
