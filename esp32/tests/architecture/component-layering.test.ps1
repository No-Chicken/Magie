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
    function Get-CMakeRegisterDependencyValues {
        param([Parameter(Mandatory = $true)][string]$Path)
        $cmake = Get-Command cmake -CommandType Application `
            -ErrorAction SilentlyContinue
        if ($null -eq $cmake -or
            -not (Test-Path -LiteralPath $Path -PathType Leaf)) {
            return [pscustomobject]@{
                Dependencies = @()
                Invalid = $true
            }
        }
        $captureRoot = Join-Path ([IO.Path]::GetTempPath()) (
            'eebadge-cmake-capture-' + [Guid]::NewGuid().ToString('N'))
        $wrapperPath = Join-Path $captureRoot 'capture.cmake'
        $outputPath = Join-Path $captureRoot 'dependencies.txt'
        $targetPath = [IO.Path]::GetFullPath($Path).Replace('\', '/')
        $cmakeOutputPath =
            [IO.Path]::GetFullPath($outputPath).Replace('\', '/')
        $invalid = $true
        $dependencies = [Collections.Generic.List[string]]::new()
        try {
            [void](New-Item -ItemType Directory -Path $captureRoot -Force)
            $wrapper = @"
cmake_minimum_required(VERSION 3.20)
set(EEBADGE_CAPTURE_FILE "$cmakeOutputPath")
file(WRITE "`$`{EEBADGE_CAPTURE_FILE`}" "CAPTURE_BEGIN\n")
function(idf_component_register)
    set(options WHOLE_ARCHIVE)
    set(one_value_args)
    set(multi_value_args
        SRCS SRC_DIRS EXCLUDE_SRCS INCLUDE_DIRS PRIV_INCLUDE_DIRS
        REQUIRES PRIV_REQUIRES LDFRAGMENTS EMBED_FILES EMBED_TXTFILES)
    cmake_parse_arguments(
        EEBADGE "`$`{options`}" "`$`{one_value_args`}"
        "`$`{multi_value_args`}" `$`{ARGN})
    file(APPEND "`$`{EEBADGE_CAPTURE_FILE`}" "REGISTER_BEGIN\n")
    foreach(dependency IN LISTS
        EEBADGE_REQUIRES EEBADGE_PRIV_REQUIRES)
        file(APPEND "`$`{EEBADGE_CAPTURE_FILE`}"
            "DEP=[==[`$`{dependency`}]==]\n")
    endforeach()
    file(APPEND "`$`{EEBADGE_CAPTURE_FILE`}" "REGISTER_END\n")
endfunction()
include("$targetPath")
file(APPEND "`$`{EEBADGE_CAPTURE_FILE`}" "CAPTURE_END\n")
"@
            [IO.File]::WriteAllText(
                $wrapperPath, $wrapper, [Text.Encoding]::UTF8)
            $messages = @(& $cmake.Source -P $wrapperPath 2>&1)
            $exitCode = $LASTEXITCODE
            if ($exitCode -ne 0 -or
                -not (Test-Path -LiteralPath $outputPath -PathType Leaf)) {
                return [pscustomobject]@{
                    Dependencies = @()
                    Invalid = $true
                }
            }
            $capture = [IO.File]::ReadAllText(
                $outputPath, [Text.Encoding]::UTF8)
            if ($capture -notmatch '(?m)^CAPTURE_BEGIN\r?$' -or
                $capture -notmatch '(?m)^REGISTER_BEGIN\r?$' -or
                $capture -notmatch '(?m)^REGISTER_END\r?$' -or
                $capture -notmatch '(?m)^CAPTURE_END\r?$') {
                return [pscustomobject]@{
                    Dependencies = @()
                    Invalid = $true
                }
            }
            foreach ($match in @(
                [regex]::Matches(
                    $capture, '(?m)^DEP=\[==\[(?<value>.*)\]==\]\r?$')
            )) {
                $dependencies.Add($match.Groups['value'].Value)
            }
            $invalid = $false
        } catch {
            $invalid = $true
        } finally {
            $tempRoot = [IO.Path]::GetFullPath(
                [IO.Path]::GetTempPath())
            $captureFull = [IO.Path]::GetFullPath($captureRoot)
            if ($captureFull.StartsWith(
                    $tempRoot,
                    [StringComparison]::OrdinalIgnoreCase) -and
                (Test-Path -LiteralPath $captureFull)) {
                Remove-Item -LiteralPath $captureFull -Recurse -Force
            }
        }
        [pscustomobject]@{
            Dependencies = @($dependencies)
            Invalid = $invalid
        }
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
    function Get-EdgeActiveCIncludes {
        param([Parameter(Mandatory = $true)][string]$Text)
        $output = [Text.StringBuilder]::new()
        $state = 'code'
        for ($index = 0; $index -lt $Text.Length; $index++) {
            $character = $Text[$index]
            $next = if ($index + 1 -lt $Text.Length) {
                $Text[$index + 1]
            } else {
                [char]0
            }
            if ($state -ceq 'code') {
                if ($character -ceq '/' -and $next -ceq '/') {
                    [void]$output.Append('  ')
                    $index++
                    $state = 'line'
                    continue
                }
                if ($character -ceq '/' -and $next -ceq '*') {
                    [void]$output.Append('  ')
                    $index++
                    $state = 'block'
                    continue
                }
                [void]$output.Append($character)
                if ($character -ceq '"') {
                    $state = 'string'
                } elseif ($character -ceq "'") {
                    $state = 'char'
                }
                continue
            }
            if ($character -ceq "`r" -or $character -ceq "`n") {
                [void]$output.Append($character)
                if ($state -ceq 'line') {
                    $state = 'code'
                }
                continue
            }
            if ($state -ceq 'block' -and
                $character -ceq '*' -and $next -ceq '/') {
                [void]$output.Append('  ')
                $index++
                $state = 'code'
                continue
            }
            if ($state -cin @('string', 'char')) {
                [void]$output.Append($character)
                if ($character -ceq '\' -and
                    $index + 1 -lt $Text.Length) {
                    $index++
                    [void]$output.Append($Text[$index])
                } elseif (($state -ceq 'string' -and
                            $character -ceq '"') -or
                          ($state -ceq 'char' -and
                            $character -ceq "'")) {
                    $state = 'code'
                }
                continue
            }
            [void]$output.Append(' ')
        }
        $frames = [Collections.Generic.List[object]]::new()
        $active = $true
        $includes = [Collections.Generic.List[object]]::new()
        foreach ($line in @($output.ToString() -split '\r?\n')) {
            if ($line -match
                '^\s*#\s*if\s+(?<condition>[01])\s*$') {
                $condition = $Matches['condition'] -ceq '1'
                $frames.Add([pscustomobject]@{
                    ParentActive = $active
                    BranchTaken = $condition
                    Unknown = $false
                })
                $active = $active -and $condition
                continue
            }
            if ($line -match '^\s*#\s*(?:if|ifdef|ifndef)\b') {
                $frames.Add([pscustomobject]@{
                    ParentActive = $active
                    BranchTaken = $false
                    Unknown = $true
                })
                continue
            }
            if ($line -match
                '^\s*#\s*elif\s+(?<condition>[01])\s*$' -and
                $frames.Count -gt 0) {
                $frame = $frames[$frames.Count - 1]
                if ($frame.Unknown) {
                    $active = $frame.ParentActive
                } elseif ($frame.BranchTaken) {
                    $active = $false
                } else {
                    $condition = $Matches['condition'] -ceq '1'
                    $active = $frame.ParentActive -and $condition
                    if ($condition) {
                        $frame.BranchTaken = $true
                    }
                }
                continue
            }
            if ($line -match '^\s*#\s*elif\b' -and
                $frames.Count -gt 0) {
                $frame = $frames[$frames.Count - 1]
                if (-not $frame.BranchTaken) {
                    $frame.Unknown = $true
                    $active = $frame.ParentActive
                } else {
                    $active = $false
                }
                continue
            }
            if ($line -match '^\s*#\s*else\b' -and
                $frames.Count -gt 0) {
                $frame = $frames[$frames.Count - 1]
                if ($frame.Unknown) {
                    $active = $frame.ParentActive
                } else {
                    $active =
                        $frame.ParentActive -and -not $frame.BranchTaken
                    $frame.BranchTaken = $true
                }
                continue
            }
            if ($line -match '^\s*#\s*endif\b' -and
                $frames.Count -gt 0) {
                $active = $frames[$frames.Count - 1].ParentActive
                $frames.RemoveAt($frames.Count - 1)
                continue
            }
            if ($active -and $line -match
                '^\s*#\s*include\s*(?<open>["<])' +
                '(?<path>[^">]+)[">]') {
                $includes.Add([pscustomobject]@{
                    Path = $Matches['path']
                    Quoted = $Matches['open'] -ceq '"'
                })
            }
        }
        @($includes)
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
            foreach ($includeRecord in @(
                Get-EdgeActiveCIncludes -Text $text
            )) {
                $include = $includeRecord.Path
                $quoted = $includeRecord.Quoted
                if (-not $quoted) {
                    if ($include -cnotin @(
                        'inttypes.h', 'stdbool.h', 'stddef.h', 'stdio.h',
                        'stdatomic.h', 'stdint.h', 'string.h'
                    )) {
                        $invalid = $true
                    }
                    continue
                }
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
                    ($include -notmatch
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
    $uiCMakeDependencies =
        Get-CMakeRegisterDependencyValues -Path $uiCMakePath
    if ($uiCMakeDependencies.Invalid) {
        Add-EdgeViolation -Code 'UI_CMAKE_STORAGE' -Path $uiCMakePath
    }
    foreach ($dependency in @($uiCMakeDependencies.Dependencies)) {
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
        Join-Path $wallpaperFixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
IDF_COMPONENT_REGISTER(SRCS "view.c" REQUIRES eebadge_storage)
'@
    $uppercaseRegisterCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($uppercaseRegisterCodes -cnotcontains 'UI_CMAKE_STORAGE') {
        $edgeFixtureFailures.Add('missing:CMAKE_UPPERCASE_REGISTER')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(SRCS "view.c" REQUIRES "lvgl;eebadge_storage")
'@
    $semicolonDependencyCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($semicolonDependencyCodes -cnotcontains 'UI_CMAKE_STORAGE') {
        $edgeFixtureFailures.Add('missing:CMAKE_SEMICOLON_DEPENDENCY')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
set(WALLPAPER_UI_DEPS lvgl eebadge_storage)
idf_component_register(SRCS "view.c" REQUIRES ${WALLPAPER_UI_DEPS})
'@
    $evaluatedVariableCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($evaluatedVariableCodes -cnotcontains 'UI_CMAKE_STORAGE') {
        $edgeFixtureFailures.Add('missing:CMAKE_EVALUATED_VARIABLE')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
set(WALLPAPER_UI_DEPS lvgl app_events)
idf_component_register(SRCS "view.c" REQUIRES ${WALLPAPER_UI_DEPS})
'@
    $safeVariableCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($safeVariableCodes -ccontains 'UI_CMAKE_STORAGE') {
        $edgeFixtureFailures.Add('false-positive:CMAKE_SAFE_VARIABLE')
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
            'components/app/services/wallpaper/wallpaper_angle_accessor.h')) `
        -Encoding utf8 -Value '#define ANGLE_VALUE(value) (value)'
    $safeSiblingAngleCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($safeSiblingAngleCodes -cnotcontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('missing:WORKER_SAFE_SIBLING_ANGLE')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
#include <vendor_unknown_wallpaper.h>
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
}
'@
    $unknownAngleCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($unknownAngleCodes -cnotcontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('missing:WORKER_UNKNOWN_ANGLE')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/nested_angle_accessor.h')) `
        -Encoding utf8 -Value @'
#include <vendor_nested_unknown.h>
#define NESTED_ANGLE_VALUE(value) (value)
'@
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
#include "nested_angle_accessor.h"
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
}
'@
    $nestedUnknownAngleCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($nestedUnknownAngleCodes -cnotcontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('missing:WORKER_NESTED_UNKNOWN_ANGLE')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/nested_angle_accessor.h')) `
        -Encoding utf8 -Value @'
#include <stdbool.h>
#define NESTED_ANGLE_VALUE(value) (value)
'@
    $nestedStandardAngleCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($nestedStandardAngleCodes -ccontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('false-positive:WORKER_NESTED_STDBOOL')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
#include <stdint.h>
/*
#include "missing_commented_wallpaper_accessor.h"
*/
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
}
'@
    $commentedHeaderCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($commentedHeaderCodes -ccontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('false-positive:WORKER_COMMENTED_INCLUDE')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
#include <stddef.h>
#if 0
#include "missing_inactive_wallpaper_accessor.h"
#endif
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
}
'@
    $inactiveHeaderCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($inactiveHeaderCodes -ccontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('false-positive:WORKER_IF_ZERO_INCLUDE')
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
