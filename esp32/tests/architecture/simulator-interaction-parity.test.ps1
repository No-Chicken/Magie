Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$uiRoot = Join-Path $projectRoot 'components/ui'
$eventsRoot = Join-Path $projectRoot (
    'components/app_events/include/eebadge/events')
$wallpaperDomainRoot = Join-Path $projectRoot (
    'components/app/domain/wallpaper')
$hostTestsRoot = Join-Path $projectRoot 'tests/host'

$wallpaperView = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_view.c')
$wallpaperHeader = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_view.h')
$wallpaperSurface = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_surface.c')
$wallpaperApp = Get-Content -Raw -LiteralPath (
    Join-Path $uiRoot 'apps/wallpaper/wallpaper_app.c')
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
$wallpaperStateHeader = Get-Content -Raw -LiteralPath (
    Join-Path $wallpaperDomainRoot 'wallpaper_state.h')
$hostCMake = Get-Content -Raw -LiteralPath (
    Join-Path $hostTestsRoot 'CMakeLists.txt')

$simulatorReference = 'b8af97edfc635d0dac6239e19146f1edeb79cf7d'
$sourceLock = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'porting/source-lock.json') |
    ConvertFrom-Json
$simulatorSource = $sourceLock.sources.simulator
if ($simulatorSource.allowedPrefix -ne 'simulator/' -or
    [string]::IsNullOrWhiteSpace(
        $simulatorSource.rootEnvironmentVariable)) {
    throw 'Simulator source-lock metadata is invalid'
}

$simulatorCandidates = [System.Collections.Generic.List[string]]::new()
$configuredSource = [Environment]::GetEnvironmentVariable(
    $simulatorSource.rootEnvironmentVariable)
if (-not [string]::IsNullOrWhiteSpace($configuredSource)) {
    $simulatorCandidates.Add($configuredSource)
}
foreach ($candidate in $simulatorSource.localCandidates) {
    if (-not [string]::IsNullOrWhiteSpace($candidate)) {
        $simulatorCandidates.Add($candidate)
    }
}

$simulatorRoot = $null
foreach ($candidate in $simulatorCandidates) {
    if (-not (Test-Path -LiteralPath $candidate -PathType Container)) {
        continue
    }
    & git -C $candidate cat-file -e (
        "${simulatorReference}^{commit}") 2>$null
    if ($LASTEXITCODE -eq 0) {
        $simulatorRoot = $candidate
        break
    }
}
if ($null -eq $simulatorRoot) {
    throw "Simulator reference $simulatorReference is unavailable"
}

function Read-LockedSimulatorFile {
    param([Parameter(Mandatory = $true)][string]$Path)

    $content = (& git -C $simulatorRoot show (
        "${simulatorReference}:$Path")) -join "`n"
    if ($LASTEXITCODE -ne 0) {
        throw "Unable to read locked Simulator file: $Path"
    }
    return $content
}

$simulatorStateHeader = Read-LockedSimulatorFile -Path (
    'simulator/apps/wallpaper/src/wallpaper_state.h')
$simulatorWallpaperCMake = Read-LockedSimulatorFile -Path (
    'simulator/apps/wallpaper/CMakeLists.txt')

function Get-CLiveSource {
    param([Parameter(Mandatory = $true)][string]$Text)

    $splicedText = $Text -replace '\\\r?\n', ''
    $code = 0
    $lineComment = 1
    $blockComment = 2
    $stringLiteral = 3
    $characterLiteral = 4
    $state = $code
    $builder = [System.Text.StringBuilder]::new($splicedText.Length)

    for ($index = 0; $index -lt $splicedText.Length; ++$index) {
        $current = [int][char]$splicedText[$index]
        $next = if ($index + 1 -lt $splicedText.Length) {
            [int][char]$splicedText[$index + 1]
        } else {
            -1
        }
        $isNewline = $current -eq 10 -or $current -eq 13

        if ($state -eq $code) {
            if ($current -eq 47 -and $next -eq 47) {
                [void]$builder.Append('  ')
                ++$index
                $state = $lineComment
            } elseif ($current -eq 47 -and $next -eq 42) {
                [void]$builder.Append('  ')
                ++$index
                $state = $blockComment
            } elseif ($current -eq 34) {
                [void]$builder.Append(' ')
                $state = $stringLiteral
            } elseif ($current -eq 39) {
                [void]$builder.Append(' ')
                $state = $characterLiteral
            } else {
                [void]$builder.Append([char]$current)
            }
            continue
        }

        if ($state -eq $lineComment) {
            if ($isNewline) {
                [void]$builder.Append([char]$current)
                $state = $code
            } else {
                [void]$builder.Append(' ')
            }
            continue
        }

        if ($state -eq $blockComment) {
            if ($current -eq 42 -and $next -eq 47) {
                [void]$builder.Append('  ')
                ++$index
                $state = $code
            } elseif ($isNewline) {
                [void]$builder.Append([char]$current)
            } else {
                [void]$builder.Append(' ')
            }
            continue
        }

        if ($current -eq 92 -and $next -ne -1) {
            [void]$builder.Append(' ')
            if ($next -eq 10 -or $next -eq 13) {
                [void]$builder.Append([char]$next)
            } else {
                [void]$builder.Append(' ')
            }
            ++$index
            continue
        }
        if (($state -eq $stringLiteral -and $current -eq 34) -or
            ($state -eq $characterLiteral -and $current -eq 39)) {
            [void]$builder.Append(' ')
            $state = $code
        } elseif ($isNewline) {
            [void]$builder.Append([char]$current)
        } else {
            [void]$builder.Append(' ')
        }
    }

    return $builder.ToString()
}

function Test-PomodoroColor {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$Name,
        [Parameter(Mandatory = $true)][string]$Hex
    )

    $liveText = Get-CLiveSource -Text $Text
    $literalUse =
        $liveText -match "(?<![A-Za-z0-9_])lv_color_hex\s*\(\s*$Hex\s*\)"
    $namedDefinition =
        $liveText -match "\b$Name\s*=\s*$Hex\b"
    $namedUse =
        $liveText -match "(?<![A-Za-z0-9_])lv_color_hex\s*\(\s*$Name\s*\)"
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
if (-not (Test-PomodoroColor -Name 'COLOR_CARD' -Hex '0x17243A' -Text (
    "enum {`n COLOR_CARD`t=`t0x17243a`n};`n lv_color_hex (`tCOLOR_CARD );"))) {
    throw 'Pomodoro card-color checker rejected case/whitespace fixture'
}
if (-not (Test-PomodoroColor -Name 'COLOR_CARD' -Hex '0x17243A' -Text (
    'const char *url = "https://badge.test/a//b/*c"; ' +
    "const char slash = '/'; enum { COLOR_CARD = 0x17243A }; " +
    'lv_color_hex(COLOR_CARD);'))) {
    throw 'Pomodoro card-color checker mishandled comment markers in literals'
}
foreach ($adversarialFixture in @(
    'enum { COLOR_CARD = 0x17243B }; lv_color_hex(COLOR_CARD);',
    'enum { COLOR_CARD = 0x17243A }; lv_color_hex(COLOR_TRACK);',
    'lv_color_hex(COLOR_CARD);',
    'enum { COLOR_CARD_PREFIX = 0x17243A }; lv_color_hex(COLOR_CARD_PREFIX);',
    '// lv_color_hex(0x17243A);',
    '/* lv_color_hex(0x17243A); */',
    "enum { COLOR_CARD = 0x17243A };`n// lv_color_hex(COLOR_CARD);",
    '/* enum { COLOR_CARD = 0x17243A }; */ lv_color_hex(COLOR_CARD);',
    '/* enum { COLOR_CARD = 0x17243A }; lv_color_hex(COLOR_CARD); */',
    'const char *fake = "lv_color_hex(0x17243A)";',
    'const char *fake = "enum { COLOR_CARD = 0x17243A }; lv_color_hex(COLOR_CARD);"',
    ("// hidden " + [char]92 + "`nlv_color_hex(0x17243A);"),
    ("// hidden " + [char]92 + "`r`nlv_color_hex(0x17243A);"),
    'my_lv_color_hex(0x17243A);',
    'enum { COLOR_CARD = 0x17243A }; my_lv_color_hex(COLOR_CARD);'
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
if ($wallpaperView -match
    'lv_image_set_src\s*\(\s*image\s*,\s*s_images\[0\]') {
    throw 'Wallpaper launcher icon must not use the first wallpaper thumbnail'
}
if ($wallpaperApp -notmatch '\.name\s*=\s*"wallpaper"' -or
    $wallpaperApp.Contains(('wallpaper_' + 'manage')) -or
    [regex]::Matches($wallpaperSurface, 'lv_image_create\s*\(').Count -ne 3 -or
    $wallpaperSurface -notmatch 'lv_image_set_src\s*\(' -or
    $wallpaperSurface -notmatch 'lv_obj_invalidate\s*\(' -or
    $wallpaperView -notmatch 'wallpaper_surface_build\s*\(' -or
    $wallpaperView -notmatch 'wallpaper_surface_render\s*\(' -or
    $wallpaperView -notmatch 'wallpaper_surface_set_frame\s*\(') {
    throw 'Single Wallpaper does not own the native LVGL surface'
}
if ($wallpaperView -match
        'bsp_display_set_rgb565_pre_submit_callback|compose_rgb565_before_submit|wallpaper_rgb565_blit') {
    throw 'Wallpaper management retains the firmware-only compositor path'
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
    if ($entry.Text -notmatch
        'lv_obj_set_size\s*\(\s*\w+\s*,\s*420\s*,\s*420\s*\)') {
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

foreach ($deleteState in @('CLOSED', 'REVEALED', 'ARMED', 'PENDING')) {
    if ($simulatorStateHeader -notmatch
        "\bWALLPAPER_DELETE_${deleteState}\b") {
        throw "Simulator Wallpaper delete state missing: $deleteState"
    }
    if ($states -notmatch
        "\bAPP_UI_WALLPAPER_DELETE_${deleteState}\b") {
        throw "Firmware Wallpaper delete state missing: $deleteState"
    }
}

foreach ($stateHeader in @(
    $simulatorStateHeader,
    $wallpaperStateHeader
)) {
    if ($stateHeader -notmatch (
            '(?m)^#define\s+WALLPAPER_HOLD_DURATION_MS\s+2000U\r?$')) {
        throw 'Wallpaper hold duration ABI differs from 2000 ms'
    }
    foreach ($operation in @('wallpaper_state_is_empty')) {
        if ($stateHeader -notmatch "\b${operation}\s*\(") {
            throw "Wallpaper public state operation missing: $operation"
        }
    }
}

if ($wallpaperStateHeader -notmatch '\bWALLPAPER_PAGE_HOME\b' -or
    $wallpaperStateHeader -notmatch '\bWALLPAPER_PAGE_CAROUSEL\b' -or
    $wallpaperStateHeader -match
        '\bWALLPAPER_PAGE_(?:GALLERY|FULLSCREEN)\b') {
    throw 'Firmware Wallpaper page ABI is not HOME/CAROUSEL'
}
if ($states -notmatch '(?m)^#define APP_UI_MSG_VERSION 12U\r?$' -or
    $commands -notmatch '(?m)^#define APP_UI_COMMAND_VERSION 8U\r?$') {
    throw 'Firmware UI message/command ABI is not version 12/8'
}
foreach ($fieldContract in @(
    'uint32_t\s+byte_length\s*;',
    'app_ui_wallpaper_carousel_state_t\s+carousel\s*;',
    'uint32_t\s+catalog_revision\s*;',
    'uint32_t\s+selected_item_id\s*;',
    'uint16_t\s+selected_visible_index\s*;',
    'uint16_t\s+total_count\s*;',
    'app_ui_wallpaper_slot_t\s+previous\s*;',
    'app_ui_wallpaper_slot_t\s+current\s*;',
    'app_ui_wallpaper_slot_t\s+next\s*;',
    'uint16_t\s+rebind_error_code\s*;',
    'uint8_t\s+rebind_state\s*;',
    'uint8_t\s+rebind_seconds_remaining\s*;'
)) {
    if ($states -notmatch $fieldContract) {
        throw "Published Wallpaper ABI field missing: $fieldContract"
    }
}
foreach ($commandContract in @(
    'APP_UI_CMD_WALLPAPER_CATALOG_REQUEST',
    'APP_UI_CMD_WALLPAPER_RADIO_START',
    'APP_UI_CMD_WALLPAPER_RADIO_STOP'
)) {
    if ($commands -notmatch "\b$commandContract\b") {
        throw "Published Wallpaper command missing: $commandContract"
    }
}
foreach ($rebindState in @(
    @('IDLE', '0'),
    @('ARMED', '1'),
    @('PAIRING', '2'),
    @('SUCCEEDED', '3'),
    @('TERMINAL', '4')
)) {
    if ($states -notmatch (
            'APP_UI_WALLPAPER_REBIND_' + $rebindState[0] +
            '\s*=\s*' + $rebindState[1] + '\s*(?:,|$)')) {
        throw "Published Wallpaper rebind state missing: $($rebindState[0])"
    }
}

if ($pageManager -notmatch '\blv_lib_pm_pop_ex\s*\(' -or
    $pageManager -notmatch '\blv_lib_pm_goto_root_ex\s*\(') {
    throw 'Page manager lacks directional stack/root APIs'
}
foreach ($name in @('wallpaper', 'pomodoro', 'codex_usage')) {
    $controller = $controllers[$name]
    if ($controller -notmatch
        '\blv_lib_pm_pop_ex\s*\(\s*LV_LIB_PM_TRANSITION_RIGHT' -or
        $controller -notmatch
        '\blv_lib_pm_goto_root_ex\s*\(\s*"launcher"') {
        throw 'App controller does not pop right with Launcher fallback'
    }
    if ($controller -match
        '\blv_lib_pm_goto\s*\(\s*"launcher"\s*\)') {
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
    $leavePattern = if ($name -eq 'wallpaper') {
        'void\s+wallpaper_controller_leave\s*\(\s*void\s*\)\s*\{[^}]*' +
            'teardown_owned_visit\s*\(\s*visit_token\s*,\s*true\s*\)'
    } else {
        "void\s+${name}_controller_leave\s*\(\s*void\s*\)\s*\{[^}]*APP_UI_CMD_HOLD_CANCEL"
    }
    $destroyPattern =
        "void\s+${name}_controller_destroy\s*\(\s*void\s*\)\s*\{(?<Body>[^}]*)\}"
    $destroy = [regex]::Match($controller, $destroyPattern)
    $wallpaperTerminalBoundary = ($name -ne 'wallpaper') -or (
        $controller -match
            '(?s)teardown_owned_visit\s*\([^)]*terminal_commands[^)]*\).*?terminal_commands.*?APP_UI_CMD_HOLD_CANCEL' -and
        $controller -match
            '(?s)wallpaper_controller_destroy\s*\([^)]*\).*?teardown_owned_visit\s*\(\s*s_owned_visit_token\s*,\s*false\s*\)')
    if ($controller -notmatch $leavePattern -or
        -not $wallpaperTerminalBoundary -or
        -not $destroy.Success -or
        $destroy.Groups['Body'].Value -match 'APP_UI_CMD_') {
        throw "$name controller must cancel on leave and keep destroy resource-only"
    }
    if ($name -eq 'pomodoro') {
        if ($controller -notmatch
            'pomodoro_view_destroy\s*\(\s*&s_view\s*\)') {
            throw 'pomodoro controller does not destroy its fixed View owner'
        }
        if ($controller -match 'pomodoro_view_stop\s*\(') {
            throw 'pomodoro controller still uses the legacy View bridge'
        }
    } elseif ($controller -notmatch "${name}_view_stop\s*\(\s*\)") {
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

foreach ($entry in @(
    @{
        Name = 'Simulator wallpaper_state_test'
        Text = $simulatorWallpaperCMake
        Pattern = '(?s)add_test\s*\(\s*NAME\s+wallpaper_state_test\b'
    },
    @{
        Name = 'Simulator wallpaper_ui'
        Text = $simulatorWallpaperCMake
        Pattern = '(?s)add_test\s*\(\s*NAME\s+wallpaper_ui\b'
    },
    @{
        Name = 'Firmware domain_models_test'
        Text = $hostCMake
        Pattern = '(?s)add_executable\s*\(\s*domain_models_test\b'
    },
    @{
        Name = 'Firmware app_interaction_bindings_test'
        Text = $hostCMake
        Pattern = (
            '(?s)add_executable\s*\(\s*' +
            'app_interaction_bindings_test\b')
    },
    @{
        Name = 'Firmware wallpaper_catalog_task_test'
        Text = $hostCMake
        Pattern = '(?s)add_executable\s*\(\s*wallpaper_catalog_task_test\b'
    },
    @{
        Name = 'Firmware wallpaper_rebind_modal_test'
        Text = $hostCMake
        Pattern = '(?s)add_executable\s*\(\s*wallpaper_rebind_modal_test\b'
    }
)) {
    if ($entry.Text -notmatch $entry.Pattern) {
        throw "$($entry.Name) executable entry is missing"
    }
}

foreach ($simulatorTest in @(
    'simulator/apps/wallpaper/tests/wallpaper_state_test.c',
    'simulator/apps/wallpaper/tests/wallpaper_ui_test.c'
)) {
    & git -C $simulatorRoot cat-file -e (
        "${simulatorReference}:$simulatorTest") 2>$null
    if ($LASTEXITCODE -ne 0) {
        throw "Locked Simulator semantic test source is missing: $simulatorTest"
    }
}
foreach ($firmwareTest in @(
    'domain_models_test.c',
    'app_interaction_bindings_test.c',
    'wallpaper_catalog_task_test.c',
    'wallpaper_runtime_test.c',
    'wallpaper_surface_test.c',
    'wallpaper_rebind_modal_test.c'
)) {
    if (-not (Test-Path -LiteralPath (
            Join-Path $hostTestsRoot $firmwareTest) -PathType Leaf)) {
        throw "Firmware semantic test source is missing: $firmwareTest"
    }
}

$state=Get-Content -Raw "$projectRoot/components/app_events/include/eebadge/events/ui_state.h"
$runtimeHeader=Get-Content -Raw "$projectRoot/components/ui/apps/wallpaper/wallpaper_runtime.h"
$viewHeader=Get-Content -Raw "$projectRoot/components/ui/apps/wallpaper/wallpaper_view.h"
$required=@('app_ui_wallpaper_committed_selection_t','app_ui_wallpaper_navigation_state_t',
'wallpaper_runtime_resolve_neighbor','wallpaper_runtime_resolve_item',
'navigation_preview','navigation_release','navigation_presentation_terminal',
'wallpaper_view_present_queued')
$joined=$state+"`n"+$runtimeHeader+"`n"+$viewHeader
foreach($token in $required){if(-not $joined.Contains($token)){throw "missing final parity token $token"}}
foreach($token in @('transition_target_item_id','transition_target_visible_index',
'transition_direction','transition_active','wallpaper_view_semantic_ack_t')){
 if($joined.Contains($token)){throw "retired parity token $token"}
}

Write-Output (
    'EEBADGE_SIMULATOR_PARITY_OK source=locked abi=wallpaper-v12-command-v8 ' +
    'semantic_entries=simulator+firmware icons=3 hold_arc=420 ' +
    'direct_exit=1')
