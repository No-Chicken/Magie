param(
    [Parameter(Mandatory = $true)][string]$Font,
    [string]$Converter = ''
)
$ErrorActionPreference = 'Stop'
$expected = '2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b'
if ((Get-FileHash -LiteralPath $Font -Algorithm SHA256).Hash.ToLowerInvariant() -ne $expected) {
    throw 'Expected the original pinned NotoSansCJKsc-Regular.otf'
}
$project = Split-Path -Parent $PSScriptRoot
$fontDir = Join-Path $project 'components/ui/fonts'
$rows = Import-Csv (Join-Path $project 'components/ui/i18n/strings.csv') -Encoding UTF8
$appRows = @($rows | Where-Object { $_.key -like 'APPS_*' -or $_.key -in @(
    'MENU_WEATHER','MENU_POMODORO','MENU_CODEX_USAGE','SETTINGS','BACK','TRANSFER_CANCEL') })
$symbols = -join (($appRows | ForEach-Object {
    foreach ($prop in $_.PSObject.Properties) {
        if ($prop.Name -ne 'key') { $prop.Value.ToCharArray() | Where-Object { [int]$_ -gt 127 } }
    }
}) | Sort-Object -Unique)
$utf8 = New-Object Text.UTF8Encoding($false)
foreach ($size in @(16,18,20,28,38,58)) {
    $chars = $symbols + [char]0x00B0 + [char]0x00B7
    $range = '0x20-0x7E'
    if ($size -eq 38) {
        $chars = -join (($rows | Where-Object key -eq 'APPS_NO_DATA' | ForEach-Object {
            $_.en + $_.zh + $_.ja
        }).ToCharArray() | Sort-Object -Unique)
    }
    if ($size -eq 58) { $range = '0x30-0x39'; $chars = ' :%.-+C' + [char]0x00B0 }
    $output = Join-Path $fontDir "ui_app_font_$size.c"
    $argsForConverter = @('--font',$Font,'--size',"$size",'--bpp','4','--format','lvgl',
        '-r',$range,'--symbols',$chars,'--lv-include','lvgl.h',
        '--lv-font-name',"ui_app_font_$size",'-o',$output)
    if ($Converter) { & node $Converter @argsForConverter }
    else { & npx.cmd --yes lv_font_conv@1.5.3 @argsForConverter }
    if ($LASTEXITCODE -ne 0) { throw "App font conversion failed at $size" }
    $text = [IO.File]::ReadAllText($output) -replace '(?m)^ \* Opts:.*$',
        " * Opts: pinned NotoSansCJKsc-Regular.otf; App CSV subset; size=$size; bpp=4; compressed"
    # Keep the original App font baseline even though the subset is smaller.
    $metrics = @{16=@(20,5);18=@(21,5);20=@(24,6);28=@(34,8);38=@(44,11);58=@(67,16)}
    $text = $text -replace '(\.line_height = )\d+',("`${1}" + $metrics[$size][0])
    $text = $text -replace '(\.base_line = )\d+',("`${1}" + $metrics[$size][1])
    [IO.File]::WriteAllText($output,($text.TrimEnd()+"`n"),$utf8)
}
Write-Output 'APP_VISUAL_FONTS_OK sizes=16,18,20,28,38,58 source=pinned-NotoSansCJKsc'
