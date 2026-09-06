# Historical audit: original path tests/bsp/display-performance.test.ps1; retired 2026-09-06.
throw 'RETIRED_LAUNCHER_AUDIT: this historical audit requires deleted Launcher UI. Use tests/run-tests.ps1 -Suite all for the current product.'

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path (
    Split-Path -Parent $PSScriptRoot) (
    'architecture/architecture-gate.psm1')) -Force

function Get-DisplayCSanitizedViews {
    param(
        [Parameter(Mandatory = $true)]
        [AllowEmptyString()][string]$Text
    )
    $code = [Text.StringBuilder]::new()
    $directives = [Text.StringBuilder]::new()
    $state = 'code'
    $index = 0
    while ($index -lt $Text.Length) {
        $character = $Text[$index]
        $next = if ($index + 1 -lt $Text.Length) {
            $Text[$index + 1]
        } else {
            [char]0
        }
        if ($state -ceq 'code') {
            if ($character -ceq '/' -and $next -ceq '/') {
                [void]$code.Append('  ')
                [void]$directives.Append('  ')
                $index += 2
                $state = 'line'
                continue
            }
            if ($character -ceq '/' -and $next -ceq '*') {
                [void]$code.Append('  ')
                [void]$directives.Append('  ')
                $index += 2
                $state = 'block'
                continue
            }
            if ($character -ceq '"') {
                [void]$code.Append(' ')
                [void]$directives.Append($character)
                $index++
                $state = 'string'
                continue
            }
            if ($character -ceq "'") {
                [void]$code.Append(' ')
                [void]$directives.Append($character)
                $index++
                $state = 'char'
                continue
            }
            [void]$code.Append($character)
            [void]$directives.Append($character)
            $index++
            continue
        }
        if ($character -ceq "`r" -or $character -ceq "`n") {
            [void]$code.Append($character)
            [void]$directives.Append($character)
            $index++
            if ($state -ceq 'line') {
                $state = 'code'
            }
            continue
        }
        if ($state -ceq 'block' -and
            $character -ceq '*' -and $next -ceq '/') {
            [void]$code.Append('  ')
            [void]$directives.Append('  ')
            $index += 2
            $state = 'code'
            continue
        }
        if ($state -cin @('string', 'char')) {
            [void]$code.Append(' ')
            [void]$directives.Append($character)
            $index++
            if ($character -ceq '\' -and $index -lt $Text.Length) {
                [void]$code.Append(' ')
                [void]$directives.Append($Text[$index])
                $index++
                continue
            }
            if (($state -ceq 'string' -and $character -ceq '"') -or
                ($state -ceq 'char' -and $character -ceq "'")) {
                $state = 'code'
            }
            continue
        }
        [void]$code.Append(' ')
        [void]$directives.Append(' ')
        $index++
    }
    [pscustomobject]@{
        Code = $code.ToString()
        Directives = $directives.ToString()
    }
}

function Get-DisplayActiveCSource {
    param([Parameter(Mandatory = $true)][string]$Text)
    $sanitized = Get-DisplayCSanitizedViews -Text $Text
    $frames = [Collections.Generic.List[object]]::new()
    $active = $true
    $output = [Text.StringBuilder]::new()
    $invalid = $false
    foreach ($line in @($sanitized.Directives -split '\r?\n')) {
        if ($line -match '^\s*#\s*if\s+(?<value>[01])\s*$') {
            $condition = $Matches['value'] -ceq '1'
            $frames.Add([pscustomobject]@{
                Parent = $active
                Taken = $condition
                Unknown = $false
            })
            $active = $active -and $condition
            continue
        }
        if ($line -match '^\s*#\s*(?:if|ifdef|ifndef)\b') {
            $frames.Add([pscustomobject]@{
                Parent = $active
                Taken = $false
                Unknown = $true
            })
            continue
        }
        if ($line -match
            '^\s*#\s*elif\s+(?<value>[01])\s*$' -and
            $frames.Count -gt 0) {
            $frame = $frames[$frames.Count - 1]
            if ($frame.Unknown) {
                $active = $frame.Parent
            } elseif ($frame.Taken) {
                $active = $false
            } else {
                $condition = $Matches['value'] -ceq '1'
                $active = $frame.Parent -and $condition
                if ($condition) { $frame.Taken = $true }
            }
            continue
        }
        if ($line -match '^\s*#\s*elif\b' -and $frames.Count -gt 0) {
            $frame = $frames[$frames.Count - 1]
            if (-not $frame.Taken) {
                $frame.Unknown = $true
                $active = $frame.Parent
            } else {
                $active = $false
            }
            continue
        }
        if ($line -match '^\s*#\s*else\b' -and $frames.Count -gt 0) {
            $frame = $frames[$frames.Count - 1]
            if ($frame.Unknown) {
                $active = $frame.Parent
            } else {
                $active = $frame.Parent -and -not $frame.Taken
                $frame.Taken = $true
            }
            continue
        }
        if ($line -match '^\s*#\s*endif\b' -and $frames.Count -gt 0) {
            $active = $frames[$frames.Count - 1].Parent
            $frames.RemoveAt($frames.Count - 1)
            continue
        }
        if ($active -and $line -match '^\s*#\s*include\b' -and
            $line -notmatch
                '^\s*#\s*include\s*(?:<[^>]+>|"[^"]+")\s*$') {
            $invalid = $true
        }
        if ($active) {
            [void]$output.AppendLine($line)
        }
    }
    if ($frames.Count -ne 0) { $invalid = $true }
    [pscustomobject]@{
        Text = $output.ToString()
        Invalid = $invalid
    }
}

function Get-DisplayProjectClosure {
    param(
        [Parameter(Mandatory = $true)][string]$EntryPath,
        [Parameter(Mandatory = $true)][string]$ProjectRoot
    )
    $roots = @(
        (Join-Path $ProjectRoot 'components'),
        (Join-Path $ProjectRoot 'main')
    ) | Where-Object {
        Test-Path -LiteralPath $_ -PathType Container
    } | ForEach-Object {
        [IO.Path]::GetFullPath($_).TrimEnd('\')
    }
    function Test-DisplayCanonicalPath {
        param([Parameter(Mandatory = $true)][string]$Path)
        $full = [IO.Path]::GetFullPath($Path)
        if (@($roots | Where-Object {
            $full.StartsWith(
                $_ + '\', [StringComparison]::OrdinalIgnoreCase)
        }).Count -eq 0) {
            return $false
        }
        $volume = [IO.Path]::GetPathRoot($full)
        $current = $volume
        foreach ($segment in @($full.Substring($volume.Length) -split '\\')) {
            if ($segment.Length -eq 0) { continue }
            $current = Join-Path $current $segment
            if (-not (Test-Path -LiteralPath $current)) { return $false }
            if (((Get-Item -LiteralPath $current -Force).Attributes -band
                    [IO.FileAttributes]::ReparsePoint) -ne 0) {
                return $false
            }
        }
        $true
    }
    $headers = @()
    foreach ($root in $roots) {
        $headers += @(
            Get-ChildItem -LiteralPath $root -Recurse -File |
                Where-Object { $_.Extension -in @('.h', '.hpp') })
    }
    $pending = [Collections.Generic.Queue[string]]::new()
    $pending.Enqueue([IO.Path]::GetFullPath($EntryPath))
    $visited = [Collections.Generic.HashSet[string]]::new(
        [StringComparer]::OrdinalIgnoreCase)
    $texts = [Collections.Generic.List[string]]::new()
    $invalid = $false
    while ($pending.Count -gt 0) {
        $path = $pending.Dequeue()
        if (-not $visited.Add($path)) { continue }
        if (-not (Test-DisplayCanonicalPath -Path $path) -or
            -not (Test-Path -LiteralPath $path -PathType Leaf)) {
            $invalid = $true
            continue
        }
        $activeSource = Get-DisplayActiveCSource -Text (
            [IO.File]::ReadAllText($path, [Text.Encoding]::UTF8))
        $texts.Add($activeSource.Text)
        if ($activeSource.Invalid) { $invalid = $true }
        foreach ($match in @(
            [regex]::Matches(
                $activeSource.Text,
                '(?im)^\s*#\s*include\s*"(?<path>[^"]+)"\s*$')
        )) {
            $include = $match.Groups['path'].Value
            if ([IO.Path]::IsPathRooted($include) -or
                @($include -split '[\\/]+') -contains '..') {
                $invalid = $true
                continue
            }
            $relative = $include.Replace('/', '\')
            $candidates =
                [Collections.Generic.HashSet[string]]::new(
                    [StringComparer]::OrdinalIgnoreCase)
            $direct = [IO.Path]::GetFullPath(
                (Join-Path (Split-Path -Parent $path) $relative))
            if ((Test-Path -LiteralPath $direct -PathType Leaf) -and
                (Test-DisplayCanonicalPath -Path $direct)) {
                [void]$candidates.Add($direct)
            } else {
                $suffix = '\' + $relative.TrimStart('\')
                foreach ($header in $headers) {
                    $headerPath = [IO.Path]::GetFullPath($header.FullName)
                    if ($headerPath.EndsWith(
                            $suffix,
                            [StringComparison]::OrdinalIgnoreCase) -and
                        (Test-DisplayCanonicalPath -Path $headerPath)) {
                        [void]$candidates.Add($headerPath)
                    }
                }
            }
            if ($candidates.Count -eq 1) {
                $pending.Enqueue(@($candidates)[0])
            } elseif ($candidates.Count -gt 1) {
                $invalid = $true
            }
        }
    }
    [pscustomobject]@{
        Text = $texts -join "`n"
        Invalid = $invalid
    }
}

function Test-WallpaperNimbleBoundary {
    param([Parameter(Mandatory = $true)][string]$ProjectRoot)

    $violations = [Collections.Generic.List[object]]::new()
    $allowedRoot = [IO.Path]::GetFullPath(
        (Join-Path $ProjectRoot (
            'components/app/providers/ble/wallpaper')))
    $allowedPrefix = $allowedRoot.TrimEnd(
        [IO.Path]::DirectorySeparatorChar,
        [IO.Path]::AltDirectorySeparatorChar
    ) + [IO.Path]::DirectorySeparatorChar
    $rawNimbleIncludePattern =
        '(?im)^\s*#\s*include\s*[<"](?:host/ble_|nimble/|' +
        'services/(?:gap|gatt)/|os/os_mbuf|esp_nimble_hci\.h)'
    $rawNimbleApiPattern =
        '(?i)\besp_nimble_(?:hci_)?|\bnimble_port_|' +
        '\bble_(?:gap|gatt|hs|att|sm|svc)_'
    foreach ($root in @(
        (Join-Path $ProjectRoot 'components'),
        (Join-Path $ProjectRoot 'main')
    )) {
        if (-not (Test-Path -LiteralPath $root -PathType Container)) {
            continue
        }
        foreach ($file in @(
            Get-ChildItem -LiteralPath $root -Recurse -File |
                Where-Object {
                    $_.Extension -in @('.c', '.cc', '.cpp', '.h', '.hpp')
                }
        )) {
            $fullPath = [IO.Path]::GetFullPath($file.FullName)
            $insideProvider = $fullPath.StartsWith(
                    $allowedPrefix,
                    [StringComparison]::OrdinalIgnoreCase)
            $closure = Get-DisplayProjectClosure `
                -EntryPath $file.FullName -ProjectRoot $ProjectRoot
            $sanitized = Get-DisplayCSanitizedViews -Text $closure.Text
            if (-not $insideProvider -and
                ($closure.Invalid -or
                    $sanitized.Directives -match $rawNimbleIncludePattern -or
                    $sanitized.Code -match $rawNimbleApiPattern)) {
                $violations.Add([pscustomobject]@{
                    Code = 'NIMBLE_SOURCE_OUTSIDE_PROVIDER'
                    Path = $file.FullName
                })
            }
        }
    }

    $componentCMakePaths = [Collections.Generic.List[string]]::new()
    $componentsRoot = Join-Path $ProjectRoot 'components'
    if (Test-Path -LiteralPath $componentsRoot -PathType Container) {
        foreach ($component in @(
            Get-ChildItem -LiteralPath $componentsRoot -Directory
        )) {
            $path = Join-Path $component.FullName 'CMakeLists.txt'
            if (Test-Path -LiteralPath $path -PathType Leaf) {
                $componentCMakePaths.Add($path)
            }
        }
    }
    $mainCMake = Join-Path $ProjectRoot 'main/CMakeLists.txt'
    if (Test-Path -LiteralPath $mainCMake -PathType Leaf) {
        $componentCMakePaths.Add($mainCMake)
    }
    $appCMakePath = [IO.Path]::GetFullPath(
        (Join-Path $ProjectRoot 'components/app/CMakeLists.txt'))
    foreach ($cmakePath in $componentCMakePaths) {
        $fullPath = [IO.Path]::GetFullPath($cmakePath)
        $registration =
            Get-EEBadgeComponentRegistration -CMakePath $cmakePath `
                -ProjectRoot $ProjectRoot
        if ($registration.Invalid) {
            $reviewedTouchConditional =
                Test-EEBadgeReviewedConditionalRegistration `
                    -ProjectRoot $ProjectRoot -CMakePath $cmakePath
            if (-not $reviewedTouchConditional) {
                $violations.Add([pscustomobject]@{
                    Code = if ($fullPath -ceq $appCMakePath) {
                        'NIMBLE_OWNER_UNWIRED'
                    } else {
                        'NIMBLE_CMAKE_DEPENDENCY'
                    }
                    Path = $cmakePath
                })
            }
            continue
        }
        if ($fullPath -ceq $appCMakePath) {
            if ($registration.Sources -cnotcontains
                    'providers/ble/wallpaper/wallpaper_ble_transport.c' -or
                $registration.Requires -cnotcontains 'bt') {
                $violations.Add([pscustomobject]@{
                    Code = 'NIMBLE_OWNER_UNWIRED'
                    Path = $cmakePath
                })
            }
        } elseif (@($registration.Requires | Where-Object {
            $_ -match '(?i)^(?:bt|nimble)$'
        }).Count -gt 0) {
            $violations.Add([pscustomobject]@{
                Code = 'NIMBLE_CMAKE_DEPENDENCY'
                Path = $cmakePath
            })
        }
    }

    $violations
}

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$bspRoot = Join-Path $projectRoot 'components/bsp_eebadge'
$bspCmake = Get-Content -Raw -LiteralPath (
    Join-Path $bspRoot 'CMakeLists.txt')
$lvglMemoryPath = Join-Path $bspRoot 'bsp_lvgl_memory.c'
$lvglMemory = if (Test-Path -LiteralPath $lvglMemoryPath) {
    Get-Content -Raw -LiteralPath $lvglMemoryPath
} else {
    ''
}
$implementation = Get-Content -Raw -LiteralPath (
    Join-Path $bspRoot 'bsp_display.c')
$implementationCompact = $implementation -replace '\s+', ' '
$wallpaperView = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_view.c'))
$wallpaperController = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_controller.c'))
$wallpaperSurface = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_surface.c'))
$wallpaperRuntime = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_runtime.c'))
$wallpaperRuntimeHeader = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot (
        'components/ui/apps/wallpaper/wallpaper_runtime.h'))
$board = Get-Content -Raw -LiteralPath (
    Join-Path $bspRoot 'boards/eebadge_s3/board.h')
$v1Board = Get-Content -Raw -LiteralPath (
    Join-Path $bspRoot 'boards/eebadge_v1/board.h')
$bspKconfig = Get-Content -Raw -LiteralPath (
    Join-Path $bspRoot 'Kconfig')
$defaults = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'sdkconfig.defaults')
$targetDefaults = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'sdkconfig.defaults.esp32s3')
$architecture = Get-Content -Raw -LiteralPath (
    Join-Path (Split-Path -Parent $projectRoot) (
        'docs/architecture/firmware-architecture.md'))

foreach ($token in @(
    '#define BOARD_LCD_BUFFER_HEIGHT       BOARD_LCD_V_RES',
    '#define BOARD_LCD_BUFFER_COUNT        (2)',
    '#define BOARD_LCD_SPI_TRANSFER_ROWS   (8)',
    '#define BOARD_LCD_TRANS_QUEUE_DEPTH   (2)',
    '#define BOARD_LVGL_TASK_STACK_BYTES   (16384)'
)) {
    foreach ($profile in @{
        eebadge_v1 = $v1Board
        eebadge_s3 = $board
    }.GetEnumerator()) {
        if (-not $profile.Value.Contains($token)) {
            throw "$($profile.Key) display performance profile is missing: $token"
        }
    }
}
foreach ($profile in @(
    @{
        Name = 'eebadge_v1'
        Text = $v1Board
        Frequency = '80 * 1000 * 1000'
    },
    @{
        Name = 'eebadge_s3'
        Text = $board
        Frequency = '40 * 1000 * 1000'
    }
)) {
    $frequencyPattern =
        '#define\s+BOARD_LCD_QSPI_FREQ_HZ\s+\(\s*' +
        [regex]::Escape($profile.Frequency) + '\s*\)'
    if ($profile.Text -notmatch $frequencyPattern) {
        throw (
            "$($profile.Name) display profile is missing its validated " +
            "QSPI frequency: $($profile.Frequency)")
    }
}
if (-not $board.Contains('#define BOARD_LCD_TE               (GPIO_NUM_13)')) {
    throw 'eebadge_s3 display profile lost its measured TE pin'
}

foreach ($orientation in @(
    @{ Text = $v1Board; Token = '#define BOARD_LCD_TOUCH_MIRROR_X   (0)'; Name = 'eebadge_v1' },
    @{ Text = $board; Token = '#define BOARD_LCD_TOUCH_MIRROR_X   (1)'; Name = 'eebadge_s3' }
)) {
    if (-not $orientation.Text.Contains($orientation.Token)) {
        throw "$($orientation.Name) touch orientation is missing: $($orientation.Token)"
    }
}

foreach ($token in @(
    'adapter_cfg.task_stack_size = BOARD_LVGL_TASK_STACK_BYTES',
    'adapter_cfg.stack_in_psram = false',
    '.buffer_height = BOARD_LCD_BUFFER_HEIGHT',
    '.use_psram = true',
    '.require_double_buffer = true',
    'ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE',
    'LV_EVENT_REFR_START',
    'LV_EVENT_REFR_READY',
    'esp_timer_get_time()',
    '#define BSP_RENDER_LOG_INTERVAL 120U',
    '#define BSP_RENDER_SLOW_US 32000U',
    '"EEBADGE_RENDER_FIRST duration_us=%"',
    '"EEBADGE_RENDER count=%u total_us=%"',
    'buffer_height=%u buffers=%u refresh_ms=%u spi_rows=%u queue_depth=%u psram_free=%u'
)) {
    if (-not $implementation.Contains($token)) {
        throw "Display implementation is missing measured performance behavior: $token"
    }
}
if (-not $implementationCompact.Contains(
        'BOARD_LCD_H_RES * BOARD_LCD_SPI_TRANSFER_ROWS * BOARD_LCD_BITS_PER_PIXEL / 8')) {
    throw 'Display implementation does not size the SPI transaction from the board profile'
}
if ($implementation -notmatch
        'io_config\.pclk_hz\s*=\s*BOARD_LCD_QSPI_FREQ_HZ\s*;') {
    throw 'Display implementation does not select QSPI frequency from the board profile'
}
if ($implementation -notmatch
        'BOARD_LCD_QSPI_FREQ_HZ\s*/\s*1000000') {
    throw 'Display implementation does not log the selected QSPI MHz'
}
if ($implementation -match '\bpsram_dma_direct\b') {
    throw 'Production display must not enable unsupported direct PSRAM DMA'
}

if ($bspKconfig -notmatch (
        '(?ms)^\s*config EEBADGE_TE_DIAGNOSTICS\s+' +
        'bool "Measure panel TE pulse frequency"\s+' +
        'depends on EEBADGE_HAS_DISPLAY\s+' +
        'default n\s+')) {
    throw (
        'BSP must provide an explicit default-off TE pulse diagnostic option')
}
foreach ($token in @(
    '#if CONFIG_EEBADGE_TE_DIAGNOSTICS',
    'GPIO_INTR_POSEDGE',
    'esp_timer_start_periodic(s_te_diagnostics_timer, 1000000)'
)) {
    if (-not $implementation.Contains($token)) {
        throw "Display implementation is missing TE diagnostic behavior: $token"
    }
}
if ($implementation -notmatch (
        'gpio_isr_handler_add\s*\(\s*BOARD_LCD_TE\s*,\s*' +
        'te_diagnostics_isr\s*,\s*NULL\s*\)')) {
    throw 'TE diagnostics do not bind the board TE pin to the edge counter'
}
if ($implementation -notmatch (
        '"EEBADGE_TE edges=%"\s+PRIu32\s+" window_us=%"\s+PRIu64\s+' +
        '" hz_milli=%"\s+PRIu64')) {
    throw 'TE diagnostics do not report edge count, window, and frequency'
}
if ($implementation.Contains(
        'ESP_LV_ADAPTER_TEAR_AVOID_MODE_TE_SYNC')) {
    throw (
        'TE pulse diagnostics must not silently switch the production display ' +
        'to full-frame single-buffer TE synchronization')
}

if ($bspKconfig -notmatch (
        '(?ms)^\s*config EEBADGE_DISPLAY_DIAGNOSTICS\s+' +
        'bool "Measure LVGL render and flush latency"\s+' +
        'depends on EEBADGE_HAS_DISPLAY\s+' +
        'default n\s+')) {
    throw (
        'BSP must provide an explicit default-off display pipeline ' +
        'diagnostic option')
}
foreach ($token in @(
    '#if CONFIG_EEBADGE_DISPLAY_DIAGNOSTICS',
    'LV_EVENT_RENDER_START',
    'LV_EVENT_RENDER_READY',
    'LV_EVENT_FLUSH_START',
    'LV_EVENT_FLUSH_FINISH',
    'LV_EVENT_FLUSH_WAIT_START',
    'LV_EVENT_FLUSH_WAIT_FINISH',
    '"EEBADGE_FRAME total_us=%"',
    '" mask_us=%"',
    '" driver_us=%"',
    '"EEBADGE_FLUSH_STALL seq=%"',
    'display_draw_bitmap',
    'esp_lv_adapter_set_draw_bitmap_callbacks',
    'esp_timer_start_periodic(s_display_diagnostics_timer, 250000)'
)) {
    if (-not $implementation.Contains($token)) {
        throw (
            'Display implementation is missing pipeline diagnostic ' +
            "behavior: $token")
    }
}

foreach ($token in @(
    '#include "bsp_display_mask.h"',
    'bsp_display_mask_outside_disc_rgb565(',
    'display_draw_bitmap',
    'esp_lv_adapter_set_draw_bitmap_callbacks'
)) {
    if (-not $implementation.Contains($token)) {
        throw (
            'Display implementation is missing the fixed physical-disc ' +
            "flush mask behavior: $token")
    }
}
if (-not $wallpaperController.Contains(
        'lv_obj_set_style_clip_corner(s_face, false, 0);')) {
    throw (
        'Wallpaper controller must avoid LVGL ARGB8888 runtime circle ' +
        'layers; the display flush mask owns the physical-disc boundary')
}
if ($wallpaperController.Contains(
        'lv_obj_set_style_clip_corner(s_face, true, 0);')) {
    throw (
        'Wallpaper controller still enables the expensive outer runtime ' +
        'circle clip')
}
if (-not $wallpaperController.Contains(
        'lv_obj_set_style_radius(s_face, 0, 0);')) {
    throw (
        'Wallpaper controller must leave the full-screen face rectangular; ' +
        'the display flush mask owns the physical-disc boundary')
}
if ($wallpaperController.Contains(
        'lv_obj_set_style_radius(s_face, LV_RADIUS_CIRCLE, 0);')) {
    throw (
        'Wallpaper controller still applies an expensive software radius ' +
        'mask to every full-screen face fill')
}

if (-not $wallpaperSurface.Contains(
        'lv_image_set_inner_align(image, LV_IMAGE_ALIGN_CENTER);')) {
    throw (
        'Wallpaper carousel must render cached RGB565 source pixels 1:1 ' +
        'instead of resampling both full-screen images during every drag frame')
}
if ($wallpaperSurface.Contains(
        'lv_image_set_inner_align(image, LV_IMAGE_ALIGN_COVER);')) {
    throw (
        'Wallpaper carousel still enables per-frame full-screen COVER scaling')
}
if (-not $wallpaperView.Contains(
        'lv_obj_set_style_clip_corner(s_input_target, false, 0);')) {
    throw (
        'Wallpaper carousel must use the physical AMOLED circle as its ' +
        'final mask instead of rasterizing a software rounded clip every frame')
}
if ($wallpaperView.Contains(
        'lv_obj_set_style_clip_corner(s_input_target, true, 0);')) {
    throw (
        'Wallpaper carousel still enables expensive per-frame software ' +
        'rounded-corner clipping')
}
if (-not $wallpaperView.Contains(
        'lv_obj_set_style_radius(s_input_target, 0, 0);')) {
    throw (
        'Wallpaper carousel must leave the full-screen input surface ' +
        'rectangular; the display flush mask owns the physical-disc boundary')
}
if ($wallpaperView.Contains(
        'lv_obj_set_style_radius(s_input_target, LV_RADIUS_CIRCLE, 0);')) {
    throw (
        'Wallpaper carousel still applies an expensive software radius mask ' +
        'to every full-screen drag frame')
}
foreach ($token in @(
    '#define WALLPAPER_RUNTIME_CACHE_SLOTS 3U',
    'wallpaper_runtime_frame_token_t preview_frame_tokens[3U]',
    'bsp_wallpaper_image_load_rgb565(',
    'bsp_wallpaper_image_release(',
    'wallpaper_runtime_preview_stop(runtime);'
)) {
    if (-not ($wallpaperRuntimeHeader + $wallpaperRuntime).Contains($token)) {
        throw "Wallpaper runtime bounded performance contract missing: $token"
    }
}
if ($wallpaperSurface -match
        'LV_IMAGE_ALIGN_COVER|LV_RADIUS_CIRCLE|' +
        'lv_obj_set_style_clip_corner\s*\([^,]+,\s*true') {
    throw 'Wallpaper native surface reintroduced full-screen scaling or software circle clipping'
}
if ($wallpaperController -notmatch
        '(?s)wallpaper_controller_set_settings_obscured\s*\([^)]*\)\s*\{\s*if\s*\(\s*!wallpaper_controller_visit_active\s*\(\s*\)\s*\)\s*\{\s*return\s*;' -or
    $wallpaperController -notmatch
        'wallpaper_runtime_set_obscured\s*\(') {
    throw 'Active Wallpaper visit does not pause native rendering for global overlays'
}

foreach ($forbidden in @(
    'BOARD_LCD_H_RES * BOARD_LCD_V_RES * BOARD_LCD_BITS_PER_PIXEL / 8',
    '.buffer_height = 50',
    '.require_double_buffer = false'
)) {
    if ($implementation.Contains($forbidden)) {
        throw "Display implementation retains an unsafe or slow fallback: $forbidden"
    }
}

foreach ($token in @(
    'CONFIG_LV_USE_CUSTOM_MALLOC=y',
    'CONFIG_LV_DEF_REFR_PERIOD=15',
    'CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT=2',
    'CONFIG_LV_USE_CLIB_STRING=y',
    'CONFIG_LV_USE_CLIB_SPRINTF=y',
    'CONFIG_LV_OBJ_STYLE_CACHE=y',
    'CONFIG_LV_USE_DEMO_WIDGETS=n',
    'CONFIG_LV_USE_DEMO_MUSIC=n'
)) {
    if (-not $defaults.Contains($token)) {
        throw "sdkconfig.defaults is missing measured display profile setting: $token"
    }
}
if ($defaults.Contains('CONFIG_LV_USE_CLIB_MALLOC=y')) {
    throw 'LVGL must not compete with DMA and task stacks for internal RAM'
}
if ($defaults.Contains('CONFIG_LV_ATTRIBUTE_FAST_MEM_USE_IRAM=y')) {
    throw (
        'LVGL 9.5 fast-memory placement pushes xt_debugexception beyond ' +
        'the ESP32-S3 exception vector jump range')
}
foreach ($token in @(
    'lv_malloc_core',
    'lv_realloc_core',
    'heap_caps_malloc_prefer',
    'MALLOC_CAP_SPIRAM',
    'MALLOC_CAP_INTERNAL'
)) {
    if (-not $lvglMemory.Contains($token)) {
        throw "LVGL PSRAM-first allocator is missing: $token"
    }
}
if (-not $bspCmake.Contains('"bsp_lvgl_memory.c"')) {
    throw 'BSP does not compile the LVGL PSRAM-first allocator'
}
if (-not $bspCmake.Contains('WHOLE_ARCHIVE')) {
    throw 'BSP must force-link the LVGL custom allocator entry points'
}
if ($targetDefaults -notmatch (
        '(?m)^CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=65536\s*$')) {
        throw (
            'ESP32-S3 display profile must reserve 64 KiB of internal ' +
            'DMA memory for two queued 7,456-byte QSPI transfers after BLE starts')
}
if (-not $architecture.Contains(
        'The ESP32-S3 target reserves 64 KiB of internal DMA memory, uses a PSRAM-first LVGL allocator, and pipelines two 7,456-byte QSPI transfers after BLE and the Wallpaper I/O worker start')) {
    throw 'Firmware architecture does not preserve the post-BLE display DMA reserve'
}
if ($defaults.Contains('CONFIG_ESP_WIFI_ENABLED')) {
    throw 'sdkconfig.defaults must not override the hidden ESP_WIFI_ENABLED SoC capability'
}
foreach ($token in @(
    'CONFIG_BT_ENABLED=y',
    'CONFIG_BT_BLUEDROID_ENABLED=n',
    'CONFIG_BT_NIMBLE_ENABLED=y',
    'CONFIG_BT_NIMBLE_ROLE_CENTRAL=n',
    'CONFIG_BT_NIMBLE_ROLE_PERIPHERAL=y',
    'CONFIG_BT_NIMBLE_ROLE_BROADCASTER=n',
    'CONFIG_BT_NIMBLE_ROLE_OBSERVER=n',
    'CONFIG_BT_NIMBLE_GATT_CLIENT=n',
    'CONFIG_BT_NIMBLE_GATT_SERVER=y',
    'CONFIG_BT_NIMBLE_SECURITY_ENABLE=y',
    'CONFIG_BT_NIMBLE_SM_LEGACY=n',
    'CONFIG_BT_NIMBLE_SM_SC=y',
    'CONFIG_BT_NIMBLE_SM_LVL=3',
    'CONFIG_BT_NIMBLE_SM_SC_ONLY=1',
    'CONFIG_BT_NIMBLE_NVS_PERSIST=y',
    'CONFIG_BT_NIMBLE_MAX_BONDS=2',
    'CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1'
)) {
    if (-not $defaults.Contains($token)) {
        throw "sdkconfig.defaults is missing secure Wallpaper NimBLE setting: $token"
    }
}

$generatedProfiles = @(
    @{
        Path = Join-Path $projectRoot 'sdkconfig.v1'
        Board = 'CONFIG_EEBADGE_BOARD_EEBADGE_V1=y'
        Flash = 'CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y'
        Partition = 'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions/partitions_16mb.csv"'
    },
    @{
        Path = Join-Path $projectRoot 'sdkconfig.s3'
        Board = 'CONFIG_EEBADGE_BOARD_EEBADGE_S3=y'
        Flash = 'CONFIG_ESPTOOLPY_FLASHSIZE_32MB=y'
        Partition = 'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions/partitions_32mb_v2.csv"'
    }
)
foreach ($profile in $generatedProfiles) {
    if (-not (Test-Path -LiteralPath $profile.Path -PathType Leaf)) {
        continue
    }
    $generated = Get-Content -Raw -LiteralPath $profile.Path
    foreach ($token in @(
        'CONFIG_BT_ENABLED=y',
        'CONFIG_BT_NIMBLE_ENABLED=y',
        'CONFIG_BT_NIMBLE_ROLE_PERIPHERAL=y',
        'CONFIG_BT_NIMBLE_SECURITY_ENABLE=y',
        'CONFIG_BT_NIMBLE_SM_SC_ONLY=1',
        $profile.Board,
        $profile.Flash,
        $profile.Partition
    )) {
        if (-not $generated.Contains($token)) {
            throw "Generated profile configuration $($profile.Path) is missing: $token"
        }
    }
    if (-not $generated.Contains(
            '# CONFIG_BT_BLUEDROID_ENABLED is not set')) {
        throw 'Generated firmware configuration enabled Bluedroid'
    }
}

$productRoots = @(
    (Join-Path $projectRoot 'components/app'),
    (Join-Path $projectRoot 'components/ui'),
    (Join-Path $projectRoot 'main')
)
$productFiles = foreach ($root in $productRoots) {
    Get-ChildItem -LiteralPath $root -Recurse -File |
        Where-Object {
            $_.Name -eq 'CMakeLists.txt' -or
            $_.Extension -in @('.c', '.cc', '.cpp', '.h', '.hpp')
        }
}
$forbiddenRadioPatterns = @(
    '(?i)\besp_wifi\b',
    '(?i)\besp_wifi_',
    '(?i)\besp_bt\b',
    '(?i)\besp_bt_',
    '(?i)\besp_bluedroid_'
)
foreach ($file in $productFiles) {
    $content = Get-Content -Raw -LiteralPath $file.FullName
    foreach ($pattern in $forbiddenRadioPatterns) {
        if ($content -match $pattern) {
            throw "Product layer links or initializes a radio: $($file.FullName) ($pattern)"
        }
    }
}

$nimbleProductionViolations = @(
    Test-WallpaperNimbleBoundary -ProjectRoot $projectRoot)
if ($nimbleProductionViolations.Count -ne 0) {
    throw "NimBLE boundary violations: $(
        $nimbleProductionViolations.Code -join ', ')"
}

$nimbleFixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-nimble-boundary-' + [Guid]::NewGuid().ToString('N'))
try {
    foreach ($path in @(
        'components/app/providers/ble/wallpaper',
        'components/app/providers/ble',
        'components/ui',
        'components/safe_component',
        'components/esp_lcd_touch_cst9217',
        'main'
    )) {
        New-Item -ItemType Directory -Path (
            Join-Path $nimbleFixture $path) -Force | Out-Null
    }
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/app/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "providers/ble/wallpaper/wallpaper_ble_transport.c"
    PRIV_REQUIRES bt)
'@
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture (
            'components/app/providers/ble/wallpaper/wallpaper_ble_transport.c')) `
        -Encoding utf8 -Value '#include <nimble/nimble_port.h>'
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture (
            'components/app/providers/ble/wallpaper_global.c')) `
        -Encoding utf8 -Value '#include <host/ble_gap.h>'
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value 'idf_component_register(SRCS "bad.c" REQUIRES bt)'
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/ui/bad.c') `
        -Encoding utf8 -Value '#include <host/ble_gatt.h>'
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/ui/sanitized_safe.c') `
        -Encoding utf8 -Value @'
/* #include <host/ble_gap.h> */
const char *fake_nimble_api = "ble_gap_adv_start()";
const int fake_nimble_char = 'ble_sm';
'@
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/ui/raw_nimble_api.c') `
        -Encoding utf8 -Value @'
void start_raw_nimble(void) {
    ble_gap_adv_start(0, 0, 0, 0, 0, 0);
}
'@
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/ui/raw_esp_nimble_api.c') `
        -Encoding utf8 -Value @'
void start_raw_esp_nimble(void) {
    esp_nimble_hci_init();
}
'@
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/ui/raw_esp_nimble_include.c') `
        -Encoding utf8 -Value '#include <esp_nimble_hci.h>'
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/ui/macro_nimble_include.c') `
        -Encoding utf8 -Value @'
#define RADIO_HEADER <esp_nimble_hci.h>
#include RADIO_HEADER
void macro_include(void) {}
'@
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/ui/inactive_nimble.c') `
        -Encoding utf8 -Value @'
#if 0
void inactive_radio(void) { esp_nimble_hci_init(); }
#endif
'@
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/ui/active_elif_nimble.c') `
        -Encoding utf8 -Value @'
#if 0
void inactive_radio(void) { esp_nimble_hci_init(); }
#elif 1
void active_radio(void) { esp_nimble_hci_init(); }
#endif
'@
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/ui/radio_alias.h') `
        -Encoding utf8 -Value '#define RADIO_START ble_gap_adv_start'
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/ui/radio_alias_user.c') `
        -Encoding utf8 -Value @'
#include "radio_alias.h"
void alias_radio(void) { RADIO_START(0, 0, 0, 0, 0, 0); }
'@
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/ui/safe_alias.h') `
        -Encoding utf8 -Value '#define SAFE_START safe_start'
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/ui/safe_alias_user.c') `
        -Encoding utf8 -Value @'
#include "safe_alias.h"
void safe_alias(void) { SAFE_START(); }
'@
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture (
            'components/safe_component/CMakeLists.txt')) `
        -Encoding utf8 -Value @'
set(DOCUMENTATION_WORD bt)
idf_component_register(SRCS "safe.c" REQUIRES lvgl)
'@
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'components/safe_component/safe.c') `
        -Encoding utf8 -Value 'void safe(void) {}'
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture (
            'components/esp_lcd_touch_cst9217/CMakeLists.txt')) `
        -Encoding utf8 -Value @'
if(CONFIG_MUTATED_TOUCH)
    set(PRIV_REQ bt)
else()
    set(PRIV_REQ driver)
endif()
idf_component_register(
    SRCS "touch.c" PRIV_REQUIRES ${PRIV_REQ})
'@
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'main/CMakeLists.txt') `
        -Encoding utf8 -Value 'idf_component_register(SRCS "main.c" REQUIRES nimble)'
    Set-Content -LiteralPath (
        Join-Path $nimbleFixture 'main/main.c') `
        -Encoding utf8 -Value '#include "nimble/nimble_port.h"'

    $nimbleViolations = @(
        Test-WallpaperNimbleBoundary -ProjectRoot $nimbleFixture)
    $sourceEscapes = @(
        $nimbleViolations |
            Where-Object {
                $_.Code -ceq 'NIMBLE_SOURCE_OUTSIDE_PROVIDER'
            })
    $cmakeEscapes = @(
        $nimbleViolations |
            Where-Object {
                $_.Code -ceq 'NIMBLE_CMAKE_DEPENDENCY'
            })
    $sourceEscapeNames = @(
        $sourceEscapes |
            ForEach-Object { [IO.Path]::GetFileName($_.Path) } |
            Sort-Object -Unique)
    if ($sourceEscapes.Count -ne 10 -or
        $sourceEscapeNames -cnotcontains 'raw_nimble_api.c' -or
        $sourceEscapeNames -cnotcontains 'raw_esp_nimble_api.c' -or
        $sourceEscapeNames -cnotcontains 'raw_esp_nimble_include.c' -or
        $sourceEscapeNames -cnotcontains 'macro_nimble_include.c' -or
        $sourceEscapeNames -cnotcontains 'active_elif_nimble.c' -or
        $sourceEscapeNames -cnotcontains 'radio_alias.h' -or
        $sourceEscapeNames -cnotcontains 'radio_alias_user.c' -or
        $sourceEscapeNames -ccontains 'inactive_nimble.c' -or
        $sourceEscapeNames -ccontains 'safe_alias_user.c' -or
        $sourceEscapeNames -ccontains 'sanitized_safe.c') {
        throw (
            'NimBLE boundary fixture missed source escapes or matched ' +
            'comment/string/character literals: count=' +
            $sourceEscapes.Count + ' names=' +
            ($sourceEscapeNames -join ','))
    }
    $cmakeEscapeNames = @(
        $cmakeEscapes |
            ForEach-Object {
                Split-Path -Leaf (Split-Path -Parent $_.Path)
            } |
            Sort-Object -Unique)
    if ($cmakeEscapes.Count -ne 3 -or
        $cmakeEscapeNames -cnotcontains 'esp_lcd_touch_cst9217') {
        throw (
            'NimBLE boundary fixture missed UI/main dependency or ' +
            'mutated reviewed conditional')
    }
} finally {
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    $fixtureFull = [IO.Path]::GetFullPath($nimbleFixture)
    if ($fixtureFull.StartsWith(
            $tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
        (Test-Path -LiteralPath $fixtureFull)) {
        Remove-Item -LiteralPath $fixtureFull -Recurse -Force
    }
}

$animationRoot = Join-Path $projectRoot 'components/wallpaper_animation'
$animationWorkerPath = Join-Path $animationRoot (
    'wallpaper_animation_player.c')
$animationCorePath = Join-Path $animationRoot (
    'wallpaper_animation_player_core.c')
$animationCoreHeaderPath = Join-Path $animationRoot (
    'wallpaper_animation_player_core.h')
$animationApiPath = Join-Path $animationRoot (
    'include/eebadge/wallpaper_animation_player.h')
$animationCMakePath = Join-Path $animationRoot 'CMakeLists.txt'
foreach ($path in @(
        $animationWorkerPath, $animationCorePath, $animationCoreHeaderPath,
        $animationApiPath, $animationCMakePath)) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Raw animation player boundary is missing: $path"
    }
}
$animationWorker = Get-Content -Raw -LiteralPath $animationWorkerPath
$animationCore = Get-Content -Raw -LiteralPath $animationCorePath
$animationCoreHeader = Get-Content -Raw -LiteralPath (
    $animationCoreHeaderPath)
$animationApi = Get-Content -Raw -LiteralPath $animationApiPath
$animationCMake = Get-Content -Raw -LiteralPath $animationCMakePath
if (($animationWorker + $animationApi) -match
        '(?i)(lvgl|\blv_|esp_lcd|esp_lvgl|bsp_private|bsp_display|\bbsp_|\bapp_|\bui_|GPIO_NUM_|CONFIG_EEBADGE_[A-Z0-9_]*GPIO)') {
    throw 'The raw animation player crossed the LVGL/BSP/app/UI/board boundary'
}
foreach ($token in @(
    'StaticSemaphore_t lock_storage',
    'xSemaphoreCreateMutexStatic',
    'xSemaphoreTake(player->lock, portMAX_DELAY)',
    'xSemaphoreGive(player->lock)'
)) {
    if (-not $animationWorker.Contains($token)) {
        throw "Animated wallpaper ESP synchronization is missing: $token"
    }
}
if ($animationCore -match '(?i)(eebadge/storage|spiffs|freertos|\blv_[a-z])') {
    throw 'The animation slot/timeline core must be platform-free'
}
foreach ($token in @(
    'WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT 3U',
    'WALLPAPER_ANIMATION_FRAME_BYTES',
    'heap_caps_aligned_alloc(',
    'wallpaper_animation_read_frame(',
    'eebadge_directory_blob_reader_open(',
    'eebadge_directory_blob_reader_read(',
    'eebadge_directory_blob_reader_close(',
    'last_dropped_ready_frames',
    'core->deadline_us = now_us + elapsed'
)) {
    if (-not ($animationWorker + $animationCore + $animationCoreHeader).Contains($token)) {
        throw "Bounded animation player is missing: $token"
    }
}
if (($animationWorker + $animationCMake) -match
        '(?i)(BSP_WALLPAPER_RECORD_BUFFER_COUNT|record_buffer|package_cache|packbits|dense_prefetched|decode_prefetched|tile_scratch)') {
    throw 'Compressed animation buffering or decode residue remains'
}
if ($animationCMake -notmatch
        '(?s)wallpaper_animation_player\.c.*wallpaper_animation_player_core\.c' -or
    $animationCMake -match '(?im)(?<!PRIV_)\bREQUIRES\b') {
    throw 'Raw animation player sources/private dependencies are not bounded'
}
if (@(Get-ChildItem -LiteralPath $bspRoot -Recurse -File | Where-Object {
            $_.Name -match '(?i)wallpaper_animation'
        }).Count -ne 0 -or
    (Get-Content -Raw -LiteralPath (Join-Path $bspRoot 'CMakeLists.txt')) -match
        '(?i)\bwallpaper_animation\b') {
    throw 'BSP must not contain or depend on the animation player'
}
Write-Output 'EEBADGE_DISPLAY_PERFORMANCE_OK buffer_height=466 buffers=2 spi_rows=8 queue_depth=2 nimble=secure-peripheral animation=raw-3slots wallpaper=3surfaces'
