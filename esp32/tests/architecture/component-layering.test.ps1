Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path $PSScriptRoot 'architecture-gate.psm1') -Force

function Test-WallpaperProductionEdges {
    param([Parameter(Mandatory = $true)][string]$ProjectRoot)

    $violations = [Collections.Generic.List[object]]::new()
    function Add-EdgeViolation {
        param(
            [Parameter(Mandatory = $true)][string]$Code,
            [Parameter(Mandatory = $true)][string]$Path
        )
        $violations.Add([pscustomobject]@{
            Code = $Code
            Path = $Path
        })
    }
    function Read-EdgeFile {
        param([Parameter(Mandatory = $true)][string]$Path)
        if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
            return ''
        }
        [IO.File]::ReadAllText($Path, [Text.Encoding]::UTF8)
    }
    function Remove-CMakeComments {
        param([Parameter(Mandatory = $true)][string]$Text)
        $output = [Text.StringBuilder]::new()
        $index = 0
        while ($index -lt $Text.Length) {
            if ($Text[$index] -ceq '"') {
                [void]$output.Append($Text[$index])
                $index++
                while ($index -lt $Text.Length) {
                    [void]$output.Append($Text[$index])
                    if ($Text[$index] -ceq '\' -and
                        $index + 1 -lt $Text.Length) {
                        $index++
                        [void]$output.Append($Text[$index])
                    } elseif ($Text[$index] -ceq '"') {
                        $index++
                        break
                    }
                    $index++
                }
                continue
            }
            if ($Text[$index] -ceq '[') {
                $bracket = [regex]::Match(
                    $Text, '\[(?<equals>=*)\[', $index)
                if ($bracket.Success -and $bracket.Index -eq $index) {
                    $close = ']' + $bracket.Groups['equals'].Value + ']'
                    $closeIndex = $Text.IndexOf(
                        $close,
                        $index + $bracket.Length,
                        [StringComparison]::Ordinal)
                    if ($closeIndex -lt 0) {
                        [void]$output.Append($Text.Substring($index))
                        break
                    }
                    $length = $closeIndex + $close.Length - $index
                    [void]$output.Append($Text.Substring($index, $length))
                    $index += $length
                    continue
                }
            }
            if ($Text[$index] -ceq '#') {
                $comment = [regex]::Match(
                    $Text, '#\[(?<equals>=*)\[', $index)
                if ($comment.Success -and $comment.Index -eq $index) {
                    $close = ']' + $comment.Groups['equals'].Value + ']'
                    $closeIndex = $Text.IndexOf(
                        $close,
                        $index + $comment.Length,
                        [StringComparison]::Ordinal)
                    $end = if ($closeIndex -lt 0) {
                        $Text.Length
                    } else {
                        $closeIndex + $close.Length
                    }
                    while ($index -lt $end) {
                        if ($Text[$index] -ceq "`r" -or
                            $Text[$index] -ceq "`n") {
                            [void]$output.Append($Text[$index])
                        } else {
                            [void]$output.Append(' ')
                        }
                        $index++
                    }
                    continue
                }
                while ($index -lt $Text.Length -and
                    $Text[$index] -cne "`r" -and
                    $Text[$index] -cne "`n") {
                    [void]$output.Append(' ')
                    $index++
                }
                continue
            }
            [void]$output.Append($Text[$index])
            $index++
        }
        $output.ToString()
    }
    function Get-CMakeRegisterDependencyValues {
        param([Parameter(Mandatory = $true)][string]$Text)
        $clean = Remove-CMakeComments -Text $Text
        $tokens = [Collections.Generic.List[object]]::new()
        $index = 0
        while ($index -lt $clean.Length) {
            if ([char]::IsWhiteSpace($clean[$index])) {
                $index++
                continue
            }
            if ($clean[$index] -ceq '(' -or $clean[$index] -ceq ')') {
                $tokens.Add([pscustomobject]@{
                    Kind = [string]$clean[$index]
                    Value = [string]$clean[$index]
                })
                $index++
                continue
            }
            if ($clean[$index] -ceq '"') {
                $start = ++$index
                $value = [Text.StringBuilder]::new()
                while ($index -lt $clean.Length) {
                    if ($clean[$index] -ceq '\' -and
                        $index + 1 -lt $clean.Length) {
                        $index++
                        [void]$value.Append($clean[$index])
                    } elseif ($clean[$index] -ceq '"') {
                        $index++
                        break
                    } else {
                        [void]$value.Append($clean[$index])
                    }
                    $index++
                }
                $tokens.Add([pscustomobject]@{
                    Kind = 'value'
                    Value = $value.ToString()
                })
                continue
            }
            if ($clean[$index] -ceq '[') {
                $bracket = [regex]::Match(
                    $clean, '\[(?<equals>=*)\[', $index)
                if ($bracket.Success -and $bracket.Index -eq $index) {
                    $close = ']' + $bracket.Groups['equals'].Value + ']'
                    $valueStart = $index + $bracket.Length
                    $closeIndex = $clean.IndexOf(
                        $close, $valueStart, [StringComparison]::Ordinal)
                    if ($closeIndex -lt 0) {
                        $closeIndex = $clean.Length
                    }
                    $tokens.Add([pscustomobject]@{
                        Kind = 'value'
                        Value = $clean.Substring(
                            $valueStart, $closeIndex - $valueStart)
                    })
                    $index = [Math]::Min(
                        $clean.Length, $closeIndex + $close.Length)
                    continue
                }
            }
            $start = $index
            while ($index -lt $clean.Length -and
                -not [char]::IsWhiteSpace($clean[$index]) -and
                $clean[$index] -cne '(' -and $clean[$index] -cne ')') {
                $index++
            }
            $tokens.Add([pscustomobject]@{
                Kind = 'word'
                Value = $clean.Substring($start, $index - $start)
            })
        }
        $keywords = @(
            'SRCS', 'SRC_DIRS', 'EXCLUDE_SRCS', 'INCLUDE_DIRS',
            'PRIV_INCLUDE_DIRS', 'REQUIRES', 'PRIV_REQUIRES',
            'LDFRAGMENTS', 'EMBED_FILES', 'EMBED_TXTFILES', 'WHOLE_ARCHIVE')
        $dependencies = [Collections.Generic.List[string]]::new()
        for ($tokenIndex = 0; $tokenIndex -lt $tokens.Count; $tokenIndex++) {
            if ($tokens[$tokenIndex].Kind -cne 'word' -or
                $tokens[$tokenIndex].Value -cne 'idf_component_register' -or
                $tokenIndex + 1 -ge $tokens.Count -or
                $tokens[$tokenIndex + 1].Kind -cne '(') {
                continue
            }
            $depth = 1
            $collect = $false
            for ($cursor = $tokenIndex + 2;
                 $cursor -lt $tokens.Count -and $depth -gt 0;
                 $cursor++) {
                $token = $tokens[$cursor]
                if ($token.Kind -ceq '(') {
                    $depth++
                    continue
                }
                if ($token.Kind -ceq ')') {
                    $depth--
                    continue
                }
                if ($depth -ne 1) {
                    continue
                }
                if ($token.Kind -ceq 'word' -and
                    $keywords -ccontains $token.Value) {
                    $collect = $token.Value -cin @(
                        'REQUIRES', 'PRIV_REQUIRES')
                    continue
                }
                if ($collect) {
                    $dependencies.Add([string]$token.Value)
                }
            }
        }
        @($dependencies)
    }
    function Remove-CCommentsAndLiterals {
        param(
            [Parameter(Mandatory = $true)]
            [AllowEmptyString()][string]$Text
        )
        $output = [Text.StringBuilder]::new()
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
                    [void]$output.Append('  ')
                    $index += 2
                    $state = 'line'
                    continue
                }
                if ($character -ceq '/' -and $next -ceq '*') {
                    [void]$output.Append('  ')
                    $index += 2
                    $state = 'block'
                    continue
                }
                if ($character -ceq '"') {
                    [void]$output.Append(' ')
                    $index++
                    $state = 'string'
                    continue
                }
                if ($character -ceq "'") {
                    [void]$output.Append(' ')
                    $index++
                    $state = 'char'
                    continue
                }
                [void]$output.Append($character)
                $index++
                continue
            }
            if ($character -ceq "`r" -or $character -ceq "`n") {
                [void]$output.Append($character)
                $index++
                if ($state -ceq 'line') {
                    $state = 'code'
                }
                continue
            }
            if ($state -ceq 'block' -and
                $character -ceq '*' -and $next -ceq '/') {
                [void]$output.Append('  ')
                $index += 2
                $state = 'code'
                continue
            }
            if ($state -cin @('string', 'char') -and
                $character -ceq '\') {
                [void]$output.Append(' ')
                $index++
                if ($index -lt $Text.Length) {
                    [void]$output.Append(' ')
                    $index++
                }
                continue
            }
            if (($state -ceq 'string' -and $character -ceq '"') -or
                ($state -ceq 'char' -and $character -ceq "'")) {
                [void]$output.Append(' ')
                $index++
                $state = 'code'
                continue
            }
            [void]$output.Append(' ')
            $index++
        }
        $output.ToString()
    }
    function Get-EdgeQuotedProjectHeaders {
        param(
            [Parameter(Mandatory = $true)][string]$EntryPath,
            [Parameter(Mandatory = $true)][string]$Root
        )
        $approvedRoots = @(
            (Join-Path $Root 'components'),
            (Join-Path $Root 'main')
        ) | Where-Object {
            Test-Path -LiteralPath $_ -PathType Container
        } | ForEach-Object {
            [IO.Path]::GetFullPath($_).TrimEnd('\')
        }
        function Test-EdgeCanonicalHeader {
            param([Parameter(Mandatory = $true)][string]$Path)
            $fullPath = [IO.Path]::GetFullPath($Path)
            $inside = $false
            foreach ($approvedRoot in $approvedRoots) {
                if ($fullPath.StartsWith(
                        $approvedRoot + '\',
                        [StringComparison]::OrdinalIgnoreCase)) {
                    $inside = $true
                    break
                }
            }
            if (-not $inside) {
                return $false
            }
            $volumeRoot = [IO.Path]::GetPathRoot($fullPath)
            $current = $volumeRoot
            foreach ($segment in @(
                $fullPath.Substring($volumeRoot.Length) -split '\\')) {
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
        foreach ($approvedRoot in $approvedRoots) {
            $headers += @(
                Get-ChildItem -LiteralPath $approvedRoot -Recurse -File |
                    Where-Object { $_.Extension -in @('.h', '.hpp') })
        }
        $entryFull = [IO.Path]::GetFullPath($EntryPath)
        $pending = [Collections.Generic.Queue[string]]::new()
        $pending.Enqueue($entryFull)
        $visited = [Collections.Generic.HashSet[string]]::new(
            [StringComparer]::OrdinalIgnoreCase)
        $includedTexts = [Collections.Generic.List[string]]::new()
        $invalid = $false
        while ($pending.Count -gt 0) {
            $path = $pending.Dequeue()
            if (-not $visited.Add($path)) {
                continue
            }
            if (-not (Test-EdgeCanonicalHeader -Path $path) -or
                -not (Test-Path -LiteralPath $path -PathType Leaf)) {
                $invalid = $true
                continue
            }
            $text = Read-EdgeFile -Path $path
            if ($path -cne $entryFull) {
                $includedTexts.Add($text)
            }
            foreach ($includeMatch in @(
                [regex]::Matches(
                    $text,
                    '(?m)^\s*#\s*include\s*(?<open>["<])' +
                    '(?<path>[^">]+)[">]')
            )) {
                $include = $includeMatch.Groups['path'].Value
                $quoted = $includeMatch.Groups['open'].Value -ceq '"'
                if ([IO.Path]::IsPathRooted($include) -or
                    @($include -split '[\\/]+') -contains '..') {
                    $invalid = $true
                    continue
                }
                $relativeInclude = $include.Replace('/', '\')
                $suffix = '\' + $relativeInclude.TrimStart('\')
                $candidates =
                    [Collections.Generic.HashSet[string]]::new(
                        [StringComparer]::OrdinalIgnoreCase)
                $direct = [IO.Path]::GetFullPath(
                    (Join-Path (Split-Path -Parent $path) $relativeInclude))
                if ((Test-Path -LiteralPath $direct -PathType Leaf) -and
                    (Test-EdgeCanonicalHeader -Path $direct)) {
                    [void]$candidates.Add($direct)
                } else {
                    foreach ($header in $headers) {
                        $headerPath = [IO.Path]::GetFullPath($header.FullName)
                        if ($headerPath.EndsWith(
                                $suffix,
                                [StringComparison]::OrdinalIgnoreCase) -and
                            (Test-EdgeCanonicalHeader -Path $headerPath)) {
                            [void]$candidates.Add($headerPath)
                        }
                    }
                }
                if ($candidates.Count -eq 1) {
                    $pending.Enqueue(@($candidates)[0])
                } elseif ($candidates.Count -gt 1 -or
                    ($quoted -and $include -notmatch
                        '^(?:esp_[A-Za-z0-9_./-]+|' +
                        'freertos/[A-Za-z0-9_./-]+|' +
                        'nvs_[A-Za-z0-9_./-]+|' +
                        'nvs|sdkconfig|lvgl|' +
                        'driver/[A-Za-z0-9_./-]+|' +
                        'hal/[A-Za-z0-9_./-]+|' +
                        'host/[A-Za-z0-9_./-]+|' +
                        'nimble/[A-Za-z0-9_./-]+|' +
                        'os/[A-Za-z0-9_./-]+|' +
                        'services/[A-Za-z0-9_./-]+)\.h$')) {
                    $invalid = $true
                }
            }
        }
        [pscustomobject]@{
            Text = $includedTexts -join "`n"
            Invalid = $invalid
        }
    }
    function Get-EdgeFunctionBlock {
        param(
            [Parameter(Mandatory = $true)][string]$Text,
            [Parameter(Mandatory = $true)][string]$Name
        )
        $match = [regex]::Match(
            $Text,
            '(?s)(?:^|\r?\n)(?:static\s+)?[A-Za-z_][A-Za-z0-9_\s*]*\b' +
            [regex]::Escape($Name) +
            '\s*\([^;]*?\)\s*\{(?<body>.*?)(?=\r?\n(?:static\s+)?' +
            '[A-Za-z_][A-Za-z0-9_\s*]*\b[A-Za-z_][A-Za-z0-9_]*' +
            '\s*\([^;]*?\)\s*\{|\z)')
        if ($match.Success) {
            return $match.Groups['body'].Value
        }
        ''
    }

    $appRoot = Join-Path $ProjectRoot 'components/app'
    $uiRoot = Join-Path $ProjectRoot 'components/ui'
    $transportPath = Join-Path $appRoot (
        'providers/ble/wallpaper/wallpaper_ble_transport.c')
    $workerPath = Join-Path $appRoot (
        'services/wallpaper/wallpaper_io_worker.c')
    $taskPath = Join-Path $appRoot 'tasks/task_wallpaper.c'
    $runtimePath = Join-Path $appRoot 'tasks/task_runtime.c'
    $eventsPath = Join-Path $ProjectRoot 'components/app_events/app_events.c'
    $controllerPath = Join-Path $uiRoot (
        'apps/wallpaper/wallpaper_controller.c')
    $bspPath = Join-Path $ProjectRoot (
        'components/bsp_eebadge/bsp_wallpaper_image.c')

    $uiCMakePath = Join-Path $uiRoot 'CMakeLists.txt'
    $uiCMake = Read-EdgeFile -Path $uiCMakePath
    foreach ($dependency in @(
        Get-CMakeRegisterDependencyValues -Text $uiCMake
    )) {
        if ($dependency -match
            '(?i)^(?:app|eebadge_storage|bt|nimble|nvs_flash|spiffs)$') {
            Add-EdgeViolation -Code 'UI_CMAKE_STORAGE' -Path $uiCMakePath
            break
        }
    }

    if (Test-Path -LiteralPath $uiRoot -PathType Container) {
        foreach ($file in @(
            Get-ChildItem -LiteralPath $uiRoot -Recurse -File |
                Where-Object {
                    $_.Extension -in @('.c', '.cc', '.cpp', '.h', '.hpp')
                }
        )) {
            $text = Read-EdgeFile -Path $file.FullName
            $forbiddenInclude =
                '(?im)^\s*#\s*include\s*[<"](?:eebadge/storage\.h|' +
                '[^>"]*wallpaper_(?:protocol|transfer_service|' +
                'repository|ble_transport|io_worker|manifest|' +
                'owner_store)\.h)[>"]'
            $forbiddenCall =
                '(?i)\b(?:eebadge_(?:blob|kv|nvs|spiffs)|' +
                'wallpaper_(?:protocol|transfer_service|repository|' +
                'ble_transport|io_worker|manifest|owner_store))_' +
                '\w+\s*\('
            if ($text -match $forbiddenInclude -or
                $text -match $forbiddenCall) {
                $code = if (
                    $file.Name -match '(?i)wallpaper_view') {
                    'VIEW_SERVICE_DEPENDENCY'
                } else {
                    'UI_SERVICE_DEPENDENCY'
                }
                Add-EdgeViolation -Code $code -Path $file.FullName
            }
        }
    }

    $transport = Read-EdgeFile -Path $transportPath
    $gattCallback = Get-EdgeFunctionBlock `
        -Text $transport -Name 'wallpaper_ble_gatt_access_callback'
    $gapCallback = Get-EdgeFunctionBlock `
        -Text $transport -Name 'wallpaper_ble_gap_event_callback'
    $callbackQueueWired =
        $transport -match (
            '(?s)\bxQueueCreate\s*\(\s*' +
            'WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH\s*,') -and
        $gattCallback -match
            '(?s)\bxQueueSend\s*\([^;]*,\s*0\s*\)' -and
        $gapCallback -match
            '(?s)\bxQueueSend\s*\([^;]*,\s*0\s*\)'
    if (-not $callbackQueueWired) {
        Add-EdgeViolation -Code 'CALLBACK_QUEUE_UNWIRED' `
            -Path $transportPath
    }
    if ($transport -match
        '(?i)\blv_\w+\s*\(|\beebadge_(?:blob|kv|nvs|spiffs)_' +
        '\w+\s*\(|\bwallpaper_repository_\w+\s*\(|' +
        '\bnvs_(?:get|set|erase|commit|open)\w*\s*\(|' +
        '\besp_vfs_spiffs_\w+\s*\(') {
        Add-EdgeViolation -Code 'CALLBACK_FLASH_REACHABLE' `
            -Path $transportPath
    }

    $worker = Read-EdgeFile -Path $workerPath
    $workerWithoutApprovedFrames =
        Remove-CCommentsAndLiterals -Text $worker
    $approvedFrameCallsValid = $true
    foreach ($decoder in @('control', 'data')) {
        $approvedCallPattern =
            '(?s)\bwallpaper_protocol_decode_' + $decoder +
            '\s*\(\s*event\s*->\s*frame\s*,\s*' +
            'event\s*->\s*frame_length\s*,\s*' +
            '&[A-Za-z_][A-Za-z0-9_]*\s*\)'
        $matches = [regex]::Matches(
            $workerWithoutApprovedFrames, $approvedCallPattern)
        if ($matches.Count -ne 1) {
            $approvedFrameCallsValid = $false
        }
        $workerWithoutApprovedFrames = [regex]::Replace(
            $workerWithoutApprovedFrames, $approvedCallPattern, '')
    }
    $workerHeaderClosure = Get-EdgeQuotedProjectHeaders `
        -EntryPath $workerPath -Root $ProjectRoot
    $workerHeadersWithoutLiterals =
        Remove-CCommentsAndLiterals -Text $workerHeaderClosure.Text
    if ($workerHeaderClosure.Invalid -or
        -not $approvedFrameCallsValid -or
        $workerWithoutApprovedFrames -match
            '(?i)(?:->|\.)\s*frame\b' -or
        $workerHeadersWithoutLiterals -match
            '(?i)(?:->|\.)\s*frame\b') {
        Add-EdgeViolation -Code 'WORKER_RAW_FRAME_PARSE' `
            -Path $workerPath
    }
    $task = Read-EdgeFile -Path $taskPath
    $runtime = Read-EdgeFile -Path $runtimePath
    $events = Read-EdgeFile -Path $eventsPath
    $controller = Read-EdgeFile -Path $controllerPath
    $bsp = Read-EdgeFile -Path $bspPath
    $bspCMakePath = Join-Path $ProjectRoot (
        'components/bsp_eebadge/CMakeLists.txt')
    $bspCMake = Read-EdgeFile -Path $bspCMakePath
    $responsibilitiesWired =
        $worker -match '\bwallpaper_protocol_(?:decode|encode)_\w+\s*\(' -and
        $worker -match '\bwallpaper_transfer_service_\w+\s*\(' -and
        $worker -match '\bwallpaper_repository_\w+\s*\(' -and
        $worker -match '\bwallpaper_ble_transport_take_event\s*\(' -and
        $worker -match '\btask_wallpaper_enqueue_worker_result\s*\(' -and
        $task -match '\bdrain_worker_results\s*\(' -and
        $task -match '\btask_wallpaper_take_state\s*\(' -and
        $runtime -match '\btask_wallpaper_take_state\s*\(' -and
        $runtime -match '\bapp_ui_post\s*\(' -and
        $events -match '\bapp_ui_post\s*\(' -and
        $controller -match
            '(?m)^\s*#\s*include\s*"bsp_wallpaper_image\.h"' -and
        $controller -match '\bbsp_wallpaper_image_load_rgb565\s*\(' -and
        $controller -match '\bbsp_wallpaper_image_release\s*\(' -and
        $bsp -match
            '(?m)^\s*#\s*include\s*"eebadge/storage\.h"' -and
        $bsp -match '\beebadge_blob_read\s*\(' -and
        $bspCMake -match '(?i)\beebadge_storage\b'
    if (-not $responsibilitiesWired) {
        Add-EdgeViolation -Code 'RESPONSIBILITY_UNWIRED' `
            -Path $ProjectRoot
    }
    if ($bsp -match
        '\beebadge_(?:blob_(?:open_staging|append|sync|rename|remove)|' +
        'kv_\w+|nvs_\w+|spiffs_\w+)\s*\(') {
        Add-EdgeViolation -Code 'BSP_STORAGE_NOT_READ_ONLY' -Path $bspPath
    }

    $violations
}

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$baseline = @(Test-EEBadgeArchitecture -ProjectRoot $projectRoot)
if ($baseline.Count -ne 0) {
    throw "Baseline architecture violations: $($baseline.Code -join ', ')"
}

$architecturePath = Join-Path (
    Split-Path -Parent $projectRoot) 'docs/architecture/firmware-architecture.md'
$architectureText = [IO.File]::ReadAllText(
    $architecturePath, [Text.Encoding]::UTF8)
$requiredWallpaperContracts = [ordered]@{
    storage_leaf = 'eebadge_storage is the generic NVS/SPIFFS persistence leaf'
    responsibility_split = 'protocol, transfer service, BLE provider, repository, business task, Controller, View, and BSP image responsibilities remain separate'
    dataflow = 'NimBLE callback -> bounded queue -> Wallpaper I/O worker -> protocol/transfer -> repository -> bounded result queue -> task_wallpaper -> app_events -> Controller/View'
    image_read = 'Controller -> BSP image API -> eebadge_storage (read-only blob)'
    callback_rule = 'Callbacks never call LVGL or Flash'
    ui_value_rule = 'Wallpaper UI state is pointer-free and value-only'
    advertising_scope = 'Advertising is Wallpaper-scoped and has no global, mobile, or Simulator dependency'
    rejected_edges = 'ui -> app/provider/service/storage; app -> bsp_eebadge; BLE callback -> LVGL or Flash; View -> protocol/NimBLE/repository; task_runtime -> raw BLE frame or image pixels'
}
foreach ($contract in $requiredWallpaperContracts.GetEnumerator()) {
    if (-not $architectureText.Contains($contract.Value)) {
        throw "Missing Wallpaper architecture contract: $($contract.Key)"
    }
}

$wallpaperUiRoot = Join-Path $projectRoot 'components/ui/apps/wallpaper'
$controllerText = [IO.File]::ReadAllText(
    (Join-Path $wallpaperUiRoot 'wallpaper_controller.c'),
    [Text.Encoding]::UTF8)
$viewText = [IO.File]::ReadAllText(
    (Join-Path $wallpaperUiRoot 'wallpaper_view.c'),
    [Text.Encoding]::UTF8)
if (-not $controllerText.Contains('#include "bsp_wallpaper_image.h"') -or
    -not $controllerText.Contains('bsp_wallpaper_image_load_rgb565(')) {
    throw 'Wallpaper Controller must use the public BSP image API'
}
if ($controllerText -match
    '(?im)^\s*#include\s+"(?:wallpaper_(?:protocol|repository|ble)[^"]*|eebadge/storage\.h)"' -or
    $controllerText -match
    '(?i)\b(?:wallpaper_repository|wallpaper_ble)_\w+\s*\(') {
    throw 'Wallpaper Controller bypasses its public BSP/app_events boundaries'
}
if ($viewText -match
    '(?im)^\s*#include\s+"(?:wallpaper_(?:protocol|repository|ble)[^"]*|bsp_wallpaper_image[^"]*|eebadge/storage\.h)"' -or
    $viewText -match
    '(?i)\b(?:wallpaper_repository|wallpaper_ble|ble_gap|ble_gatt)_\w+\s*\(') {
    throw 'Wallpaper View bypasses the Controller'
}

$taskRuntimeText = [IO.File]::ReadAllText(
    (Join-Path $projectRoot 'components/app/tasks/task_runtime.c'),
    [Text.Encoding]::UTF8)
if ($taskRuntimeText -match
    '(?i)wallpaper_(?:protocol|repository|ble)|bsp_wallpaper_image|rgb565|image_pixels') {
    throw 'task_runtime contains raw Wallpaper transport or image details'
}

$transportText = [IO.File]::ReadAllText(
    (Join-Path $projectRoot (
        'components/app/providers/ble/wallpaper/' +
        'wallpaper_ble_transport.c')),
    [Text.Encoding]::UTF8)
foreach ($callbackName in @(
    'wallpaper_ble_gatt_access_callback',
    'wallpaper_ble_gap_event_callback'
)) {
    $callback = [regex]::Match(
        $transportText,
        "(?s)(?:int|static int) $callbackName\(.*?" +
        "(?=\r?\n(?:static |bool |void |esp_err_t ))")
    if (-not $callback.Success) {
        throw "Cannot inspect bounded BLE callback: $callbackName"
    }
    if ($callback.Value -match
        '(?i)\blv_|eebadge_(?:kv|blob)|wallpaper_repository|nvs_|spiffs') {
        throw "$callbackName calls LVGL or Flash"
    }
}

$wallpaperEdgeViolations = @(
    Test-WallpaperProductionEdges -ProjectRoot $projectRoot)
if ($wallpaperEdgeViolations.Count -ne 0) {
    throw "Wallpaper production-edge violations: $(
        $wallpaperEdgeViolations.Code -join ', ')"
}

$fixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-architecture-' + [Guid]::NewGuid().ToString('N'))
try {
    $paths = @(
        'components/app',
        'components/ui',
        'components/app_events',
        'components/bsp_eebadge',
        'components/eebadge_storage',
        'main'
    )
    foreach ($path in $paths) {
        New-Item -ItemType Directory -Path (Join-Path $fixture $path) -Force |
            Out-Null
    }

    Set-Content -LiteralPath (Join-Path $fixture 'components/app/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "bad.c"
    REQUIRES app_events ui)
'@
    Set-Content -LiteralPath (Join-Path $fixture 'components/app/bad.c') `
        -Encoding utf8 -Value '#include "lvgl.h"'

    Set-Content -LiteralPath (Join-Path $fixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "bad.c"
    REQUIRES lvgl bsp_eebadge app_events app)
'@
    Set-Content -LiteralPath (Join-Path $fixture 'components/ui/bad.c') `
        -Encoding utf8 -Value '#include "../app/domain/private.h"'

    Set-Content -LiteralPath (
        Join-Path $fixture 'components/app_events/CMakeLists.txt') `
        -Encoding utf8 -Value 'idf_component_register(SRCS "bad.c" REQUIRES esp_event ui)'
    Set-Content -LiteralPath (Join-Path $fixture 'components/app_events/bad.c') `
        -Encoding utf8 -Value '#include "bsp_eebadge.h"'

    Set-Content -LiteralPath (
        Join-Path $fixture 'components/bsp_eebadge/CMakeLists.txt') `
        -Encoding utf8 -Value 'idf_component_register(SRCS "bad.c" REQUIRES ui)'
    Set-Content -LiteralPath (Join-Path $fixture 'components/bsp_eebadge/bad.c') `
        -Encoding utf8 -Value '#include "ui.h"'

    Set-Content -LiteralPath (Join-Path $fixture 'main/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "main.c" "business.c"
    REQUIRES bsp_eebadge ui app app_events)
'@

    Set-Content -LiteralPath (
        Join-Path $fixture 'components/eebadge_storage/generic.c') `
        -Encoding utf8 -Value @'
/* Wallpaper BLE UI BSP business app application */
static const char *policy = "wallpaper ble ui bsp business app application";
'@

    $violations = @(Test-EEBadgeArchitecture -ProjectRoot $fixture)
    $codes = @($violations.Code | Sort-Object -Unique)
    foreach ($requiredCode in @(
        'APP_DEPENDS_ON_UI',
        'APP_INCLUDES_LVGL',
        'UI_DEPENDS_ON_APP',
        'UI_INCLUDES_APP_PRIVATE',
        'EVENTS_DEPENDS_ON_UI',
        'EVENTS_INCLUDES_BSP',
        'BSP_DEPENDS_ON_UI',
        'BSP_INCLUDES_UI',
        'MAIN_COMPILES_BUSINESS_SOURCE'
    )) {
        if ($codes -cnotcontains $requiredCode) {
            throw "Adversarial fixture did not produce $requiredCode"
        }
    }
    $storageTerms = @(
        $violations |
            Where-Object { $_.Code -ceq 'GENERIC_STORAGE_POLICY_TERM' } |
            Select-Object -ExpandProperty Message -Unique
    )
    foreach ($term in @(
        'wallpaper', 'ble', 'ui', 'bsp', 'business', 'app', 'application'
    )) {
        if ($storageTerms -cnotcontains $term) {
            throw "Generic storage vocabulary gate did not reject $term"
        }
    }
} finally {
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    $fixtureFull = [IO.Path]::GetFullPath($fixture)
    if ($fixtureFull.StartsWith($tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
        (Test-Path -LiteralPath $fixtureFull)) {
        Remove-Item -LiteralPath $fixtureFull -Recurse -Force
    }
}

$wallpaperFixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-wallpaper-edges-' + [Guid]::NewGuid().ToString('N'))
try {
    foreach ($path in @(
        'components/app/providers/ble/wallpaper',
        'components/app/providers/storage/wallpaper',
        'components/app/services/wallpaper',
        'components/app/tasks',
        'components/ui/apps/wallpaper',
        'components/bsp_eebadge',
        'components/eebadge_storage',
        'components/app_events',
        'main'
    )) {
        New-Item -ItemType Directory -Path (
            Join-Path $wallpaperFixture $path) -Force | Out-Null
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "apps/wallpaper/wallpaper_view.c"
    REQUIRES lvgl app_events
    INCLUDE_DIRS "."
    PRIV_REQUIRES eebadge_storage)
'@
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/ui/apps/wallpaper/wallpaper_view.c')) `
        -Encoding utf8 -Value @'
#include "wallpaper_transfer_service.h"
void bad_view(void) { wallpaper_transfer_service_poll(0, 0); }
'@
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/ui/apps/wallpaper/wallpaper_controller.c')) `
        -Encoding utf8 -Value 'void controller_present_but_unwired(void) {}'
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/providers/ble/wallpaper/wallpaper_ble_transport.c')) `
        -Encoding utf8 -Value @'
static void callback_helper(void) { eebadge_blob_read(0, 0, 0, 0, 0, 0); }
int wallpaper_ble_gatt_access_callback(void) {
    callback_helper();
    return xQueueSend(queue, &event, 0);
}
int wallpaper_ble_gap_event_callback(void) {
    return xQueueSend(queue, &event, 0);
}
void init(void) {
    queue = xQueueCreate(WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH, sizeof(event));
}
'@
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
    unsigned first = (*event).frame[0];
    unsigned word = event[0].frame[1];
    (void)first;
    (void)word;
}
'@
    foreach ($relativePath in @(
        'components/app/services/wallpaper/wallpaper_protocol.c',
        'components/app/services/wallpaper/wallpaper_transfer_service.c',
        'components/app/providers/storage/wallpaper/wallpaper_repository.c',
        'components/app/tasks/task_wallpaper.c',
        'components/app/tasks/task_runtime.c',
        'components/app_events/app_events.c',
        'components/bsp_eebadge/bsp_wallpaper_image.c'
    )) {
        Set-Content -LiteralPath (Join-Path $wallpaperFixture $relativePath) `
            -Encoding utf8 -Value 'void present_but_unwired(void) {}'
    }
    $edgeFixtureViolations = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture)
    $edgeFixtureCodes = @(
        $edgeFixtureViolations |
            ForEach-Object { $_.Code } |
            Sort-Object -Unique)
    $edgeFixtureFailures = [Collections.Generic.List[string]]::new()
    foreach ($requiredCode in @(
        'UI_CMAKE_STORAGE',
        'VIEW_SERVICE_DEPENDENCY',
        'CALLBACK_FLASH_REACHABLE',
        'WORKER_RAW_FRAME_PARSE',
        'RESPONSIBILITY_UNWIRED'
    )) {
        if ($edgeFixtureCodes -cnotcontains $requiredCode) {
            $edgeFixtureFailures.Add("missing:$requiredCode")
        }
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "apps/wallpaper/wallpaper_view.c"
    REQUIRES lvgl app_events
    # PRIV_REQUIRES eebadge_storage
    INCLUDE_DIRS ".")
'@
    $commentFixtureCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } |
            Sort-Object -Unique)
    if ($commentFixtureCodes -ccontains 'UI_CMAKE_STORAGE') {
        $edgeFixtureFailures.Add('false-positive:CMAKE_COMMENT_REQUIRES')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "apps/wallpaper/wallpaper_view.c"
    #[=[
    PRIV_REQUIRES eebadge_storage
    ]=]
    REQUIRES lvgl app_events)
'@
    $bracketCommentCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } |
            Sort-Object -Unique)
    if ($bracketCommentCodes -ccontains 'UI_CMAKE_STORAGE') {
        $edgeFixtureFailures.Add('false-positive:CMAKE_BRACKET_COMMENT')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "apps/wallpaper/wallpaper_view.c"
    INCLUDE_DIRS "include#generated" PRIV_REQUIRES eebadge_storage)
'@
    $quotedHashCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } |
            Sort-Object -Unique)
    if ($quotedHashCodes -cnotcontains 'UI_CMAKE_STORAGE') {
        $edgeFixtureFailures.Add('missing:CMAKE_QUOTED_HASH_LATER_REQUIRES')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "apps/wallpaper/wallpaper_view.c"
    INCLUDE_DIRS "REQUIRES eebadge_storage"
    [=[PRIV_REQUIRES app]=]
    REQUIRES lvgl app_events)
'@
    $fakeKeywordCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($fakeKeywordCodes -ccontains 'UI_CMAKE_STORAGE') {
        $edgeFixtureFailures.Add('false-positive:CMAKE_VALUE_KEYWORDS')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(SRCS "view.c" REQUIRES "eebadge_storage")
'@
    $quotedDependencyCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($quotedDependencyCodes -cnotcontains 'UI_CMAKE_STORAGE') {
        $edgeFixtureFailures.Add('missing:CMAKE_QUOTED_DEPENDENCY')
    }

    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
    /* ignored->frame */
    const char *text = "event->frame";
    const char marker = '.';
    (void)text;
    (void)marker;
}
'@
    $literalFrameCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } |
            Sort-Object -Unique)
    if ($literalFrameCodes -ccontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('false-positive:WORKER_FRAME_LITERAL')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_frame_accessor.h')) `
        -Encoding utf8 -Value @'
#define WALLPAPER_RAW_FRAME(event_value) ((event_value)->frame)
'@
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
#include "wallpaper_frame_accessor.h"
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
}
'@
    $headerFrameCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } |
            Sort-Object -Unique)
    if ($headerFrameCodes -cnotcontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('missing:WORKER_HEADER_FRAME_ACCESS')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
    allowed(); // comment ends here
    consume(event[0].frame);
}
'@
    $lineCommentFrameCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($lineCommentFrameCodes -cnotcontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('missing:WORKER_AFTER_LINE_COMMENT')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
#include "missing_wallpaper_accessor.h"
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
}
'@
    $missingHeaderCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($missingHeaderCodes -cnotcontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('missing:WORKER_MISSING_HEADER')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_angle_accessor.h')) `
        -Encoding utf8 -Value '#define ANGLE_FRAME(value) ((value)->frame)'
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
#include <wallpaper_angle_accessor.h>
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
}
'@
    $angleHeaderCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($angleHeaderCodes -cnotcontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('missing:WORKER_ANGLE_HEADER_FRAME')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
#include "../outside_wallpaper_accessor.h"
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
}
'@
    $traversalHeaderCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($traversalHeaderCodes -cnotcontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('missing:WORKER_TRAVERSAL_HEADER')
    }
    $ambiguousComponentRoot = Join-Path $wallpaperFixture (
        'components/fixture_headers')
    $ambiguousMainRoot = Join-Path $wallpaperFixture 'main/fixture_headers'
    [void](New-Item -ItemType Directory -Force `
        -Path $ambiguousComponentRoot, $ambiguousMainRoot)
    Set-Content -LiteralPath (
        Join-Path $ambiguousComponentRoot 'shared_wallpaper_accessor.h') `
        -Encoding utf8 -Value '#define SHARED_ACCESSOR_ONE(value) (value)'
    Set-Content -LiteralPath (
        Join-Path $ambiguousMainRoot 'shared_wallpaper_accessor.h') `
        -Encoding utf8 -Value '#define SHARED_ACCESSOR_TWO(value) ((value)->frame)'
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
#include "shared_wallpaper_accessor.h"
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
}
'@
    $ambiguousHeaderCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($ambiguousHeaderCodes -cnotcontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('missing:WORKER_AMBIGUOUS_HEADER')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/shared_wallpaper_accessor.h')) `
        -Encoding utf8 -Value '#define SHARED_ACCESSOR(value) (value)'
    $localHeaderCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($localHeaderCodes -ccontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('false-positive:WORKER_LOCAL_PRECEDENCE')
    }
    if ($edgeFixtureFailures.Count -ne 0) {
        throw "Wallpaper edge fixture failures: $(
            $edgeFixtureFailures -join ', ')"
    }
} finally {
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    $fixtureFull = [IO.Path]::GetFullPath($wallpaperFixture)
    if ($fixtureFull.StartsWith(
            $tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
        (Test-Path -LiteralPath $fixtureFull)) {
        Remove-Item -LiteralPath $fixtureFull -Recurse -Force
    }
}

Write-Output 'EEBADGE_COMPONENT_LAYERING_OK adversarial=1 storage_policy=generic'
