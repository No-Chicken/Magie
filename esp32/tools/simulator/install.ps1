param([string]$SimulatorRoot = 'C:\projects\program\lv_sim_win')
$ErrorActionPreference = 'Stop'
$simRoot = (Resolve-Path -LiteralPath $SimulatorRoot).Path
$project = Join-Path $simRoot 'LvglWindowsSimulator\LvglWindowsSimulator.vcxproj'
$propsPath = Join-Path $PSScriptRoot 'EEBadge.props'
$text = [IO.File]::ReadAllText($project)
$import = '  <Import Project="' + [System.Security.SecurityElement]::Escape($propsPath) + '" Label="EEBadge" />'
$text = [regex]::Replace($text, '  <Import[^>]+Label="EEBadge"[^>]*/>\r?\n?', '')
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
$template = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'build-eebadge.ps1'))
$template = $template.Replace('__EEBADGE_TOOLS__', $PSScriptRoot.Replace("'", "''"))
[IO.File]::WriteAllText((Join-Path $simRoot 'build-eebadge.ps1'), $template, [Text.UTF8Encoding]::new($false))
$guide = Join-Path $simRoot 'AGENTS.md'
if(-not (Test-Path -LiteralPath $guide)) {
    $instructions = @"
# EEBadge Windows UI simulator

Read the shared source guide: $PSScriptRoot\README.md
Read firmware constraints: $PSScriptRoot\..\..\AGENTS.md

UI source is linked directly from EEBadge/esp32/components/ui through EEBadge.props. Do not make UI copies here. Edit shared UI, then use .\build-eebadge.ps1 -Capture for headless 466x466 screenshots in Output\Screenshots\zh (BMP + PNG). Use -Language en or ja to check translations. The existing build.ps1 is user-owned; preserve it.

All hardware services are stubs. No flashing, OTA or BLE occurs. Do not claim desktop success is board validation. The source guide describes input keys, synchronization and stub boundaries. Default to headless capture during automated work; launch a visible window only when requested.
"@
    [IO.File]::WriteAllText($guide, $instructions, [Text.UTF8Encoding]::new($false))
}
Write-Host "EEBadge source link installed: $propsPath"
