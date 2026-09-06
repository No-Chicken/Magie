param(
    [Parameter(Mandatory = $true)][string]$Font,
    [string]$Converter = '',
    [string]$ReferenceDirectory = ''
)
$ErrorActionPreference = 'Stop'
$expected = '2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b'
if ((Get-FileHash -LiteralPath $Font -Algorithm SHA256).Hash.ToLowerInvariant() -ne $expected) {
    throw 'Expected the original pinned NotoSansCJKsc-Regular.otf'
}
$project = Split-Path -Parent $PSScriptRoot
$fontDir = Join-Path $project 'components/ui/subapps/fonts'
New-Item -ItemType Directory -Path $fontDir -Force | Out-Null
if ($ReferenceDirectory) { New-Item -ItemType Directory -Path $ReferenceDirectory -Force | Out-Null }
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
    # Keep each role's translations instead of duplicating every App string at
    # every size. Dynamic provider fields currently contain ASCII text.
    $roleKeys = @{
        16 = @('APPS_DEMO','APPS_REFRESH_DEMO','APPS_LOADING','APPS_LONG_BREAK',
            'APPS_BREAK','APPS_POMODORO_FOCUSING','APPS_POMODORO_READY',
            'APPS_POMODORO_SESSION','APPS_POMODORO_SWIPE_DIGITS','APPS_MIN_SECOND')
        18 = @('APPS_CURRENT_WINDOW','APPS_WEEKLY','APPS_LOADING','APPS_TODAY_TOKENS',
            'APPS_READY','APPS_PARTIAL','APPS_LOGIN_REQUIRED','APPS_UNAVAILABLE')
        20 = @('APPS_POMODORO_TASK','APPS_PAUSE','APPS_START',
            'APPS_POMODORO_CONFIRM','TRANSFER_CANCEL')
    }
    if ($roleKeys.ContainsKey($size)) {
        $chars = -join (($rows | Where-Object { $_.key -in $roleKeys[$size] } | ForEach-Object {
            ($_.en + $_.zh + $_.ja).ToCharArray()
        }) | Sort-Object -Unique)
        $chars += [char]0x00B0 + [string][char]0x00B7
    }
    if ($size -eq 28) {
        # Only titles use this private size. Provider weather names are ASCII;
        # other App body/hint translations are rendered at 16/18/20 px.
        $titleKeys = @('MENU_POMODORO','MENU_WEATHER','APPS_CODEX_TITLE',
            'APPS_POMODORO_SET_DURATION','APPS_LOADING','APPS_UNAVAILABLE')
        $chars = -join (($rows | Where-Object { $_.key -in $titleKeys } | ForEach-Object {
            ($_.en + $_.zh + $_.ja).ToCharArray()
        }) | Sort-Object -Unique)
    }
    if ($size -eq 38) {
        $chars = -join (($rows | Where-Object key -eq 'APPS_NO_DATA' | ForEach-Object {
            $_.en + $_.zh + $_.ja
        }).ToCharArray() | Sort-Object -Unique)
    }
    if ($size -eq 58) { $range = '0x30-0x39'; $chars = ' :%.-+C' + [char]0x00B0 }
    $output = Join-Path $fontDir "ui_app_font_$size.c"
    $argsForConverter = @('--font',$Font,'--size',"$size",'--bpp','4','--format','lvgl',
        '-r',$range,'--symbols',$chars,'--lv-include','lvgl.h','--no-compress',
        '--lv-font-name',"ui_app_font_$size",'-o',$output)
    if ($Converter) { & node $Converter @argsForConverter }
    else { & npx.cmd --yes lv_font_conv@1.5.3 @argsForConverter }
    if ($LASTEXITCODE -ne 0) { throw "App font conversion failed at $size" }
    $text = [IO.File]::ReadAllText($output) -replace '(?m)^ \* Opts:.*$',
        " * Opts: pinned NotoSansCJKsc-Regular.otf; App CSV subset; size=$size; bpp=4; plain render"
    # Keep the original App font baseline even though the subset is smaller.
    $metrics = @{16=@(20,5);18=@(21,5);20=@(24,6);28=@(34,8);38=@(44,11);58=@(67,16)}
    $text = $text -replace '(\.line_height = )\d+',("`${1}" + $metrics[$size][0])
    $text = $text -replace '(\.base_line = )\d+',("`${1}" + $metrics[$size][1])
    [IO.File]::WriteAllText($output,($text.TrimEnd()+"`n"),$utf8)
    if ($ReferenceDirectory) { Copy-Item -LiteralPath $output -Destination (Join-Path $ReferenceDirectory "ui_app_font_$size.c") }
}
& python (Join-Path $PSScriptRoot 'pack_app_fonts.py') $fontDir
if ($LASTEXITCODE -ne 0) { throw 'App font resource packing failed' }
Write-Output 'APP_VISUAL_FONTS_OK sizes=16,18,20,28,38,58 source=pinned-NotoSansCJKsc'
