param([Parameter(Mandatory)][string]$SimulatorRoot)
$ErrorActionPreference = 'Stop'
$simRoot = (Resolve-Path -LiteralPath $SimulatorRoot).Path
$project = Join-Path $simRoot 'LvglWindowsSimulator\LvglWindowsSimulator.vcxproj'
$propsPath = Join-Path $PSScriptRoot 'Magie.props'
$text = [IO.File]::ReadAllText($project)
$import = '  <Import Project="' + [System.Security.SecurityElement]::Escape($propsPath) + '" Label="Magie" />'
$text = [regex]::Replace($text, '  <Import[^>]+Label="Magie"[^>]*/>\r?\n?', '')
$marker = '  <ItemGroup>'
$position = $text.IndexOf($marker)
if($position -lt 0) { throw 'Simulator project has no source item group.' }
$text = $text.Insert($position, $import + "`r`n")
[IO.File]::WriteAllText($project, $text, [Text.UTF8Encoding]::new($false))
$conf = Join-Path $simRoot 'LvglWindowsSimulator\lv_conf.h'
$text = [IO.File]::ReadAllText($conf)
foreach ($setting in @('LV_FONT_MONTSERRAT_18','LV_FONT_MONTSERRAT_28','LV_FONT_MONTSERRAT_36','LV_FONT_MONTSERRAT_48','LV_USE_SNAPSHOT')) {
    $text = [regex]::Replace($text, "(?m)^(\s*#define $setting\s+)\d+", '${1}1')
}
[IO.File]::WriteAllText($conf, $text, [Text.UTF8Encoding]::new($false))
$template = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'build-magie.ps1'))
$template = $template.Replace('__MAGIE_TOOLS__', $PSScriptRoot.Replace("'", "''"))
[IO.File]::WriteAllText((Join-Path $simRoot 'build-magie.ps1'), $template, [Text.UTF8Encoding]::new($false))
Write-Host "Magie source link installed: $propsPath"
