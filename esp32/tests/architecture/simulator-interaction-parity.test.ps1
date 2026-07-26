Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$uiRoot = Join-Path $projectRoot 'components/ui'
$eventsRoot = Join-Path $projectRoot 'components/app_events/include/eebadge/events'

$wallpaperView = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_view.c')
$wallpaperHeader = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_view.h')
$pomodoroView = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/pomodoro/pomodoro_view.c')
$pomodoroHeader = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/pomodoro/pomodoro_view.h')
$codexView = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/codex_usage/codex_usage_view.c')
$codexHeader = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/codex_usage/codex_usage_view.h')
$controllers = @{}
foreach ($name in @('wallpaper', 'pomodoro', 'codex_usage')) {
    $controllers[$name] = Get-Content -Raw -LiteralPath (
        Join-Path $uiRoot "apps/$name/${name}_controller.c")
}
$pageManager = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'common/lv_lib_pm.c')
$commands = Get-Content -Raw -LiteralPath (
    Join-Path $eventsRoot 'ui_command.h')
$states = Get-Content -Raw -LiteralPath (
    Join-Path $eventsRoot 'ui_state.h')

function Test-PomodoroColor {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$Name,
        [Parameter(Mandatory = $true)][string]$Hex
    )

    $literalUse =
        $Text -match "lv_color_hex\s*\(\s*$Hex\s*\)"
    $namedDefinition =
        $Text -match "\b$Name\s*=\s*$Hex\b"
    $namedUse =
        $Text -match "lv_color_hex\s*\(\s*$Name\s*\)"
    return $literalUse -or ($namedDefinition -and $namedUse)
}

if (-not (Test-PomodoroColor -Name 'COLOR_CARD' -Hex '0x17243A' -Text (
    'lv_obj_set_style_bg_color(tile, lv_color_hex(0x17243A), 0);'))) {
    throw 'Pomodoro card-color checker rejected its literal fixture'
}
if (-not (Test-PomodoroColor -Name 'COLOR_CARD' -Hex '0x17243A' -Text (
    'enum { COLOR_CARD = 0x17243A }; lv_color_hex(COLOR_CARD);'))) {
    throw 'Pomodoro card-color checker rejected its named-token fixture'
}
foreach ($adversarialFixture in @(
    'enum { COLOR_CARD = 0x17243B }; lv_color_hex(COLOR_CARD);',
    'enum { COLOR_CARD = 0x17243A }; lv_color_hex(COLOR_TRACK);',
    'lv_color_hex(COLOR_CARD);'
)) {
    if (Test-PomodoroColor -Name 'COLOR_CARD' -Hex '0x17243A' `
        -Text $adversarialFixture) {
        throw 'Pomodoro card-color checker accepted an adversarial fixture'
    }
}

foreach ($token in @(
    'lv_obj_set_size(back_tile, 92, 72)',
    'lv_obj_align(back_tile, LV_ALIGN_CENTER, -10, -10)',
    'lv_obj_set_size(front_tile, 92, 72)',
    'lv_obj_align(front_tile, LV_ALIGN_CENTER, 10, 10)',
    'lv_obj_set_style_radius(tile, 14, 0)',
    'lv_obj_set_style_border_width(tile, 4, 0)',
    'lv_obj_set_style_border_color(tile, lv_color_white(), 0)',
    'lv_obj_set_style_border_opa(tile, opacity, 0)',
    'lv_color_hex(0x8CB9FF)',
    'LV_OPA_60',
    'lv_color_hex(0x355DA8)',
    'LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE'
)) {
    if (-not $wallpaperView.Contains($token)) {
        throw "Wallpaper launcher icon differs from Simulator: $token"
    }
}
if ($wallpaperView -match 'lv_image_set_src\s*\(\s*image\s*,\s*s_images\[0\]') {
    throw 'Wallpaper launcher icon must not use the first wallpaper thumbnail'
}

foreach ($token in @(
    'lv_obj_set_size(tile, 112, 112)',
    'lv_obj_set_style_radius(tile, 34, 0)',
    'lv_obj_set_style_border_width(tile, 2, 0)',
    'lv_obj_set_size(ring, 58, 58)',
    'lv_arc_set_range(ring, 0, 100)',
    'lv_arc_set_rotation(ring, 270)',
    'lv_arc_set_value(ring, 76)',
    'lv_obj_set_size(leaf, 16, 8)',
    'lv_obj_align(leaf, LV_ALIGN_CENTER, 9, -34)',
    'lv_obj_set_style_radius(leaf, 8, 0)',
    'lv_color_hex(0x66E3A4)'
)) {
    if (-not $pomodoroView.Contains($token)) {
        throw "Pomodoro launcher icon differs from Simulator: $token"
    }
}
foreach ($color in @(
    @{ Name = 'COLOR_CARD'; Hex = '0x17243A'; Label = 'card' },
    @{ Name = 'COLOR_TRACK'; Hex = '0x24354F'; Label = 'track' },
    @{ Name = 'COLOR_FOCUS'; Hex = '0xFF6B4A'; Label = 'focus accent' }
)) {
    if (-not (Test-PomodoroColor -Text $pomodoroView `
        -Name $color.Name -Hex $color.Hex)) {
        throw "Pomodoro launcher icon differs from Simulator: $($color.Label) color"
    }
}
if ($pomodoroView -notmatch
    'lv_obj_set_style_arc_width\s*\(\s*ring\s*,\s*7\s*,\s*LV_PART_MAIN\s*\|\s*LV_PART_INDICATOR\s*\)') {
    throw 'Pomodoro launcher ring must use the Simulator 7px width'
}

foreach ($token in @(
    'lv_obj_set_size(tile, 112, 112)',
    'lv_obj_set_style_radius(tile, 34, 0)',
    'lv_obj_set_size(center, 42, 42)',
    'lv_obj_set_style_radius(center, LV_RADIUS_CIRCLE, 0)',
    'lv_obj_set_style_border_width(center, 0, 0)',
    'lv_color_hex(0x202A44)',
    'lv_color_hex(0x74A7FF)'
)) {
    if (-not $codexView.Contains($token)) {
        throw "Codex Usage launcher icon differs from Simulator: $token"
    }
}
if ($codexView.Contains('lv_label_set_text(label, "< >")')) {
    throw 'Codex Usage launcher icon must not use a text placeholder'
}

foreach ($entry in @(
    @{ Name = 'Wallpaper'; Text = $wallpaperHeader },
    @{ Name = 'Pomodoro'; Text = $pomodoroHeader },
    @{ Name = 'Codex Usage'; Text = $codexHeader }
)) {
    foreach ($callback in @('hold_begin', 'hold_release', 'hold_cancel')) {
        if ($entry.Text -notmatch
            "void\s*\(\s*\*\s*$callback\s*\)\s*\(\s*void\s*\*\s*context\s*\)") {
            throw "$($entry.Name) callback table is missing $callback"
        }
    }
}

foreach ($entry in @(
    @{ Name = 'Wallpaper'; Text = $wallpaperView },
    @{ Name = 'Pomodoro'; Text = $pomodoroView },
    @{ Name = 'Codex Usage'; Text = $codexView }
)) {
    foreach ($eventName in @(
        'LV_EVENT_PRESSED',
        'LV_EVENT_RELEASED',
        'LV_EVENT_PRESS_LOST',
        'LV_EVENT_INDEV_RESET',
        'LV_EVENT_CANCEL'
    )) {
        if (-not $entry.Text.Contains($eventName)) {
            throw "$($entry.Name) hold lifecycle is missing $eventName"
        }
    }
    if ($entry.Text -notmatch 'lv_obj_set_size\s*\(\s*\w+\s*,\s*420\s*,\s*420\s*\)') {
        throw "$($entry.Name) is missing the Simulator 420px hold progress arc"
    }
    if ($entry.Text.Contains('LV_EVENT_LONG_PRESSED')) {
        throw "$($entry.Name) still uses the non-animated long-pressed shortcut"
    }
    foreach ($token in @(
        'lv_arc_set_range',
        'lv_arc_set_rotation',
        'LV_PART_INDICATOR',
        'lv_color_white()',
        'LV_OBJ_FLAG_HIDDEN',
        'lv_obj_move_foreground'
    )) {
        if (-not $entry.Text.Contains($token)) {
            throw "$($entry.Name) hold overlay is missing $token"
        }
    }
    if ($entry.Text -notmatch
        'if\s*\(\s*percent\s*>\s*100U\s*\)\s*(?:\{[^}]*\}|percent\s*=\s*100U\s*;)') {
        throw "$($entry.Name) hold progress does not clamp to 100"
    }
}

foreach ($command in @(
    'APP_UI_CMD_HOLD_BEGIN',
    'APP_UI_CMD_HOLD_RELEASE',
    'APP_UI_CMD_HOLD_CANCEL'
)) {
    if (-not $commands.Contains($command)) {
        throw "Typed hold command missing: $command"
    }
}
foreach ($field in @('hold_active', 'hold_percent', 'exit_requested')) {
    if (-not $states.Contains($field)) {
        throw "Published hold state missing: $field"
    }
}

if ($pageManager -notmatch '\bpm_goto_direct\s*\(') {
    throw 'Page manager lacks an explicit no-transition return API'
}
foreach ($name in @('wallpaper', 'pomodoro', 'codex_usage')) {
    $controller = $controllers[$name]
    if ($controller -notmatch '\bpm_goto_direct\s*\(\s*"launcher"\s*\)') {
        throw 'App controller does not return directly to Launcher'
    }
    if ($controller -match '\bpm_goto\s*\(\s*"launcher"\s*\)') {
        throw 'App controller still returns to Launcher with a slide transition'
    }
    if ($controller -match '\blv_tick_(?:get|elaps)\s*\(') {
        throw "$name controller calculates hold elapsed time"
    }
    foreach ($command in @(
        'APP_UI_CMD_HOLD_BEGIN',
        'APP_UI_CMD_HOLD_RELEASE',
        'APP_UI_CMD_HOLD_CANCEL'
    )) {
        if (-not $controller.Contains($command)) {
            throw "$name controller does not publish $command"
        }
    }
    foreach ($lifecycle in @('leave', 'destroy')) {
        $pattern =
            "void\s+${name}_controller_${lifecycle}\s*\(\s*void\s*\)\s*\{[^}]*APP_UI_CMD_HOLD_CANCEL"
        if ($controller -notmatch $pattern) {
            throw "$name controller $lifecycle path does not cancel pending hold"
        }
    }
    if ($name -eq 'pomodoro') {
        if ($controller -notmatch
            'pomodoro_view_destroy\s*\(\s*&s_view\s*\)') {
            throw 'pomodoro controller does not destroy its fixed View owner'
        }
        if ($controller -match
            'pomodoro_view_stop\s*\(') {
            throw 'pomodoro controller still uses the legacy View bridge'
        }
    } elseif ($controller -notmatch
        "${name}_view_stop\s*\(\s*\)") {
        throw "$name controller does not clear View lifecycle state"
    }
}

foreach ($entry in @(
    @{
        Name = 'wallpaper'
        Controller = $controllers['wallpaper']
        Setter = 'wallpaper_view_set_hold_progress'
    },
    @{
        Name = 'pomodoro'
        Controller = $controllers['pomodoro']
        Setter = 'pomodoro_view_set_hold_progress'
    },
    @{
        Name = 'codex_usage'
        Controller = $controllers['codex_usage']
        Setter = 'codex_usage_view_set_hold_progress'
    }
)) {
    if ($entry.Name -eq 'pomodoro') {
        if ($entry.Controller -notmatch
            'pomodoro_view_update\s*\(\s*&s_view\s*,\s*&s_state\s*\)') {
            throw 'pomodoro controller does not update its fixed View owner'
        }
        if ($entry.Controller -match
            'pomodoro_view_set_hold_progress\s*\(') {
            throw 'pomodoro controller duplicates fixed View hold rendering'
        }
        continue
    }
    $pattern =
        "$($entry.Setter)\s*\(\s*s_state\.hold_active\s*!=\s*0U\s*,\s*s_state\.hold_percent\s*\)"
    if ($entry.Controller -notmatch $pattern) {
        throw "$($entry.Name) controller does not render published hold progress"
    }
}

Write-Output 'EEBADGE_SIMULATOR_PARITY_OK icons=3 hold_arc=420 direct_exit=1'
