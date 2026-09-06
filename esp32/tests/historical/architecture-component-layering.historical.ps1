# Historical audit: original path tests/architecture/component-layering.test.ps1; retired 2026-09-06.
throw 'RETIRED_LAUNCHER_AUDIT: this historical audit requires deleted Launcher UI. Use tests/run-tests.ps1 -Suite all for the current product.'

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
        $logicalText = [regex]::Replace($Text, '\\\r?\n', '')
        $output = [Text.StringBuilder]::new()
        $state = 'code'
        for ($index = 0; $index -lt $logicalText.Length; $index++) {
            $character = $logicalText[$index]
            $next = if ($index + 1 -lt $logicalText.Length) {
                $logicalText[$index + 1]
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
                    $index + 1 -lt $logicalText.Length) {
                    $index++
                    [void]$output.Append($logicalText[$index])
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
        $invalid = $false
        $activeText = [Text.StringBuilder]::new()
        $activeDirectives = [Text.StringBuilder]::new()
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
            if ($line -match
                '^\s*#\s*(?:elif|else|endif)\b') {
                $invalid = $true
                continue
            }
            if ($active -and $line -match '^\s*#\s*include\b') {
                [void]$activeText.AppendLine($line)
                [void]$activeDirectives.AppendLine($line)
                if ($line -match
                    '^\s*#\s*include\s*(?<open>["<])' +
                    '(?<path>[^">]+)[">]\s*$') {
                    $includes.Add([pscustomobject]@{
                        Path = $Matches['path']
                        Quoted = $Matches['open'] -ceq '"'
                    })
                } else {
                    $invalid = $true
                }
                continue
            }
            if ($active) {
                [void]$activeText.AppendLine($line)
                if ($line -match '^\s*#') {
                    [void]$activeDirectives.AppendLine($line)
                }
            }
        }
        if ($frames.Count -ne 0) {
            $invalid = $true
        }
        [pscustomobject]@{
            Includes = @($includes)
            Invalid = $invalid
            ActiveText = $activeText.ToString()
            ActiveDirectives = $activeDirectives.ToString()
        }
    }
    function Get-EdgeQuotedProjectHeaders {
        param(
            [Parameter(Mandatory = $true)][string]$EntryPath,
            [Parameter(Mandatory = $true)][string]$Root,
            [Parameter(Mandatory = $true)]
            [AllowEmptyCollection()][string[]]$IncludeRoots,
            [Parameter(Mandatory = $true)][bool]$RegistrationInvalid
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
        $includedDirectives = [Collections.Generic.List[string]]::new()
        $invalid = $RegistrationInvalid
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
            $activeIncludes = Get-EdgeActiveCIncludes -Text $text
            if ($path -cne $entryFull) {
                $includedTexts.Add($activeIncludes.ActiveText)
                $includedDirectives.Add($activeIncludes.ActiveDirectives)
            }
            if ($activeIncludes.Invalid) {
                $invalid = $true
            }
            foreach ($includeRecord in @($activeIncludes.Includes)) {
                $include = $includeRecord.Path
                $quoted = $includeRecord.Quoted
                if (-not $quoted) {
                    if ($include -cnotin @(
                        'assert.h', 'complex.h', 'ctype.h', 'errno.h',
                        'fenv.h', 'float.h', 'inttypes.h', 'iso646.h',
                        'limits.h', 'locale.h', 'math.h', 'setjmp.h',
                        'signal.h', 'stdalign.h', 'stdarg.h', 'stdatomic.h',
                        'stdbool.h', 'stddef.h', 'stdint.h', 'stdio.h',
                        'stdlib.h', 'stdnoreturn.h', 'string.h', 'tgmath.h',
                        'threads.h', 'time.h', 'uchar.h', 'wchar.h',
                        'wctype.h'
                    )) {
                        $invalid = $true
                    } else {
                        $standardSuffix =
                            '\' + $include.Replace('/', '\').TrimStart('\')
                        foreach ($header in $headers) {
                            $headerPath =
                                [IO.Path]::GetFullPath($header.FullName)
                            if ($headerPath.EndsWith(
                                    $standardSuffix,
                                    [StringComparison]::OrdinalIgnoreCase)) {
                                $invalid = $true
                                break
                            }
                        }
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
                $approvedValueTypeInclude = $false
                $direct = [IO.Path]::GetFullPath(
                    (Join-Path (Split-Path -Parent $path) $relativeInclude))
                if ((Test-Path -LiteralPath $direct -PathType Leaf) -and
                    (Test-EdgeCanonicalHeader -Path $direct)) {
                    [void]$candidates.Add($direct)
                } else {
                    if ($include -ceq 'eebadge/storage.h') {
                        $valueTypeHeader = [IO.Path]::GetFullPath(
                            (Join-Path $ProjectRoot (
                                'components/eebadge_storage/include/' +
                                'eebadge/storage.h')))
                        $valueTypeHeaderText = if (
                            (Test-Path -LiteralPath $valueTypeHeader -PathType Leaf) -and
                            (Test-EdgeCanonicalHeader -Path $valueTypeHeader)) {
                            Read-EdgeFile -Path $valueTypeHeader
                        } else {
                            ''
                        }
                        if ([IO.Path]::GetFileName($entryFull) -ceq
                            'wallpaper_ble_transport.c') {
                            $valueTypeReferences = @(
                                [regex]::Matches(
                                    (Remove-CCommentsAndLiterals -Text (
                                        $activeIncludes.ActiveText)),
                                    '\beebadge_[A-Za-z0-9_]+\b') |
                                    ForEach-Object { $_.Value } |
                                    Sort-Object -Unique)
                            $approvedValueTypeInclude =
                                $valueTypeHeaderText -match (
                                    '(?s)typedef\s+struct\s*\{.*?\}\s*' +
                                    'eebadge_kv_store_t\s*;') -and
                                $valueTypeReferences.Count -gt 0 -and
                                @($valueTypeReferences | Where-Object {
                                    $_ -cne 'eebadge_kv_store_t'
                                }).Count -eq 0
                        } elseif ($valueTypeHeaderText.Length -ne 0) {
                            [void]$candidates.Add($valueTypeHeader)
                        }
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
                }
                if ($candidates.Count -eq 1) {
                    $pending.Enqueue(@($candidates)[0])
                } elseif ($approvedValueTypeInclude) {
                    continue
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
            Directives = $includedDirectives -join "`n"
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
    function Get-EdgeExecutableBodies {
        param([Parameter(Mandatory = $true)][string]$Text)
        $code = Remove-CCommentsAndLiterals -Text $Text
        $output = [Text.StringBuilder]::new()
        $captureStack = [Collections.Generic.List[bool]]::new()
        for ($index = 0; $index -lt $code.Length; $index++) {
            $character = $code[$index]
            if ($character -ceq '{') {
                $capture = if ($captureStack.Count -gt 0) {
                    $captureStack[$captureStack.Count - 1]
                } else {
                    $cursor = $index - 1
                    while ($cursor -ge 0 -and
                        [char]::IsWhiteSpace($code[$cursor])) {
                        $cursor--
                    }
                    $cursor -ge 0 -and $code[$cursor] -ceq ')'
                }
                $captureStack.Add($capture)
                if ($capture) {
                    [void]$output.Append($character)
                }
                continue
            }
            if ($character -ceq '}') {
                if ($captureStack.Count -gt 0) {
                    $capture = $captureStack[$captureStack.Count - 1]
                    if ($capture) {
                        [void]$output.Append($character)
                    }
                    $captureStack.RemoveAt($captureStack.Count - 1)
                }
                continue
            }
            if ($captureStack.Count -gt 0 -and
                $captureStack[$captureStack.Count - 1]) {
                [void]$output.Append($character)
            }
        }
        $output.ToString()
    }

    $appRoot = Join-Path $ProjectRoot 'components/app'
    $uiRoot = Join-Path $ProjectRoot 'components/ui'
    $transportPath = Join-Path $appRoot (
        'providers/ble/wallpaper/wallpaper_ble_transport.c')
    $workerPath = Join-Path $appRoot (
        'services/wallpaper/wallpaper_io_worker.c')
    $taskPath = Join-Path $appRoot 'tasks/task_wallpaper.c'
    $runtimePath = Join-Path $appRoot 'tasks/task_runtime.c'
    $eventsPath = Join-Path $ProjectRoot 'components/app_bridge/app_bridge.c'
    $controllerPath = Join-Path $uiRoot (
        'apps/wallpaper/wallpaper_controller.c')
    $wallpaperRuntimePath = Join-Path $uiRoot (
        'apps/wallpaper/wallpaper_runtime.c')
    $bspPath = Join-Path $ProjectRoot (
        'components/bsp_eebadge/bsp_wallpaper_image.c')
    $appRegistration = Get-EEBadgeComponentRegistration -CMakePath (
        Join-Path $appRoot 'CMakeLists.txt') -ProjectRoot $ProjectRoot
    $appIncludeRoots = [Collections.Generic.List[string]]::new()
    $appRegistrationInvalid = $appRegistration.Invalid
    $projectFull = [IO.Path]::GetFullPath($ProjectRoot).TrimEnd('\')
    if (-not $appRegistrationInvalid) {
        foreach ($includeDir in @(
            $appRegistration.IncludeDirs +
                $appRegistration.PrivIncludeDirs
        )) {
            $includeRoot = [IO.Path]::GetFullPath(
                (Join-Path $appRoot $includeDir))
            if (-not ($includeRoot -ceq $projectFull -or
                $includeRoot.StartsWith(
                    $projectFull + '\',
                    [StringComparison]::OrdinalIgnoreCase))) {
                $appRegistrationInvalid = $true
                continue
            }
            $appIncludeRoots.Add($includeRoot)
        }
    }
    foreach ($file in @(
        Get-ChildItem -LiteralPath $appRoot -Recurse -File |
            Where-Object {
                $_.Extension -in @('.c', '.cc', '.cpp', '.h', '.hpp')
            }
    )) {
        $activeAppSource = Get-EdgeActiveCIncludes -Text (
            Read-EdgeFile -Path $file.FullName)
        $appExecutableText = Remove-CCommentsAndLiterals -Text (
            $activeAppSource.ActiveText)
        if ($activeAppSource.ActiveDirectives -match
                '(?im)^\s*#\s*include\s*[<"]esp_partition\.h[>"]' -or
            $appExecutableText -match
                '(?i)\besp_partition_[A-Za-z0-9_]+\s*\(') {
            Add-EdgeViolation -Code 'APP_PARTITION_BYPASS' `
                -Path $file.FullName
            break
        }
    }

    $uiCMakePath = Join-Path $uiRoot 'CMakeLists.txt'
    $uiCMakeDependencies =
        Get-EEBadgeComponentRegistration -CMakePath $uiCMakePath `
            -ProjectRoot $ProjectRoot
    if ($uiCMakeDependencies.Invalid) {
        Add-EdgeViolation -Code 'UI_CMAKE_STORAGE' -Path $uiCMakePath
    }
    foreach ($dependency in @($uiCMakeDependencies.Requires)) {
        if ($dependency -match
            '(?i)^(?:app|eebadge_storage|bt|nimble|nvs_flash|spiffs)$') {
            Add-EdgeViolation -Code 'UI_CMAKE_STORAGE' -Path $uiCMakePath
            break
        }
    }
    foreach ($dependencyViolation in @(
            Test-EEBadgeDependencyPolicy -ProjectRoot $ProjectRoot)) {
        if ($dependencyViolation.Code -cin @(
            'UI_ILLEGAL_DEPENDENCY',
            'APP_ILLEGAL_DEPENDENCY',
            'PROJECT_DEPENDENCY_GRAPH_INVALID'
        )) {
            Add-EdgeViolation -Code $dependencyViolation.Code `
                -Path $dependencyViolation.Path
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
    $callbackHeaderClosure = Get-EdgeQuotedProjectHeaders `
        -EntryPath $transportPath -Root $ProjectRoot `
        -IncludeRoots @($appIncludeRoots) `
        -RegistrationInvalid $appRegistrationInvalid
    $callbackActiveSource = Get-EdgeActiveCIncludes -Text $transport
    $callbackExecutableText = Get-EdgeExecutableBodies -Text (
        $callbackActiveSource.ActiveText + "`n" +
        $callbackHeaderClosure.Text)
    $callbackSanitizedText = Remove-CCommentsAndLiterals -Text (
        $callbackActiveSource.ActiveText + "`n" +
        $callbackHeaderClosure.Text)
    $callbackDirectiveText =
        $callbackActiveSource.ActiveDirectives + "`n" +
        $callbackHeaderClosure.Directives
    $callbackForbiddenIdentifierPattern =
        '(?i)\blv_[A-Za-z0-9_]+\b|' +
        '\beebadge_(?:blob|kv|nvs|spiffs)_[A-Za-z0-9_]+\b|' +
        '\bwallpaper_repository_[A-Za-z0-9_]+\b|' +
        '\bnvs_(?:get|set|erase|commit|open)[A-Za-z0-9_]*\b|' +
        '\besp_vfs_spiffs_[A-Za-z0-9_]+\b'
    $callbackForbiddenNonCallReferencePattern =
        '(?:' + $callbackForbiddenIdentifierPattern +
        ')(?<!_t)(?!\s*\()'
    if ($callbackHeaderClosure.Invalid -or
        $callbackActiveSource.Invalid -or
        $callbackExecutableText -match
            $callbackForbiddenIdentifierPattern -or
        $callbackSanitizedText -match
            $callbackForbiddenNonCallReferencePattern -or
        $callbackDirectiveText -match
            $callbackForbiddenIdentifierPattern -or
        $callbackDirectiveText -match '##') {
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
    if ($workerWithoutApprovedFrames.Contains(
            'WALLPAPER_BLE_EVENT_REBIND_FRAME')) {
        $approvedRebindDecode =
            '(?s)\bwallpaper_rebind_decode_request\s*\(\s*' +
            'event\s*->\s*frame\s*,\s*event\s*->\s*frame_length\s*,\s*' +
            '&rebind_event\.request\s*\)'
        if ([regex]::Matches(
                $workerWithoutApprovedFrames,
                $approvedRebindDecode).Count -ne 1) {
            $approvedFrameCallsValid = $false
        }
        $workerWithoutApprovedFrames = [regex]::Replace(
            $workerWithoutApprovedFrames, $approvedRebindDecode, '')
        $approvedMalformedNonceEcho =
            '(?s)if\s*\(\s*event\s*->\s*frame_length\s*==\s*' +
            'WALLPAPER_REBIND_REQUEST_BYTES\s*\)\s*\{\s*' +
            'memcpy\s*\(\s*rebind_event\.malformed_nonce\s*,\s*' +
            '&event\s*->\s*frame\s*\[\s*8\s*\]\s*,\s*' +
            'sizeof\s*\(\s*rebind_event\.malformed_nonce\s*\)\s*\)' +
            '\s*;\s*\}'
        if ([regex]::Matches(
                $workerWithoutApprovedFrames,
                $approvedMalformedNonceEcho).Count -ne 1) {
            $approvedFrameCallsValid = $false
        }
        $workerWithoutApprovedFrames = [regex]::Replace(
            $workerWithoutApprovedFrames, $approvedMalformedNonceEcho, '')
    }
    $workerHeaderClosure = Get-EdgeQuotedProjectHeaders `
        -EntryPath $workerPath -Root $ProjectRoot `
        -IncludeRoots @($appIncludeRoots) `
        -RegistrationInvalid $appRegistrationInvalid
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
    $wallpaperRuntime = Read-EdgeFile -Path $wallpaperRuntimePath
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
        $wallpaperRuntime -match
            '(?m)^\s*#\s*include\s*"wallpaper_runtime\.h"' -and
        $wallpaperRuntime -match '\bbsp_wallpaper_image_load_rgb565\s*\(' -and
        $wallpaperRuntime -match '\bbsp_wallpaper_image_release\s*\(' -and
        $controller -notmatch '\bbsp_wallpaper_image_(?:load_rgb565|release)\s*\(' -and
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

function Test-WallpaperAnimationBoundary {
    param([Parameter(Mandatory = $true)][string]$ProjectRoot)

    $violations = [Collections.Generic.List[object]]::new()
    function Add-AnimationViolation {
        param([Parameter(Mandatory = $true)][string]$Code,
              [Parameter(Mandatory = $true)][string]$Path)
        $violations.Add([pscustomobject]@{ Code = $Code; Path = $Path })
    }
    function Get-AnimationCodeView {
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
    $componentRoot = Join-Path $ProjectRoot 'components/wallpaper_animation'
    $cmakePath = Join-Path $componentRoot 'CMakeLists.txt'
    if (-not (Test-Path -LiteralPath $cmakePath -PathType Leaf)) {
        Add-AnimationViolation -Code 'WALLPAPER_ANIMATION_COMPONENT_MISSING' `
            -Path $cmakePath
        return $violations
    }
    $registration = Get-EEBadgeComponentRegistration -CMakePath $cmakePath `
        -ProjectRoot $ProjectRoot
    $allowedPrivateDependencies = @('eebadge_storage', 'heap', 'freertos')
    if ($registration.Invalid -or
        @($registration.Requires | Where-Object {
            $allowedPrivateDependencies -cnotcontains $_
        }).Count -ne 0) {
        Add-AnimationViolation -Code 'WALLPAPER_ANIMATION_ILLEGAL_DEPENDENCY' `
            -Path $cmakePath
    }
    $cmake = [IO.File]::ReadAllText($cmakePath, [Text.Encoding]::UTF8)
    if ($cmake -match '(?im)(?<!PRIV_)\bREQUIRES\b') {
        Add-AnimationViolation -Code 'WALLPAPER_ANIMATION_PUBLIC_DEPENDENCY' `
            -Path $cmakePath
    }
    foreach ($source in @(Get-ChildItem -LiteralPath $componentRoot -Recurse `
            -File | Where-Object { $_.Extension -in @('.c', '.h') })) {
        $text = [IO.File]::ReadAllText($source.FullName, [Text.Encoding]::UTF8)
        $code = Get-AnimationCodeView -Text $text
        if ($text -match '(?im)^\s*#\s*include\s*[<"](?:lvgl|esp_lcd|esp_lvgl|bsp_|app(?:/|\.h)|ui(?:/|\.h)|boards?/|driver/gpio)' -or
            $code -match '(?i)\b(?:lv_|esp_lcd|esp_lvgl|bsp_|app_|ui_|GPIO_NUM_|CONFIG_EEBADGE_[A-Z0-9_]*GPIO|bsp_display|bsp_private)') {
            Add-AnimationViolation `
                -Code 'WALLPAPER_ANIMATION_FORBIDDEN_DEPENDENCY' `
                -Path $source.FullName
        }
        $forbiddenStorageCalls =
            '(?i)\b(?:' +
            'eebadge_blob_(?:open_staging|append|read(?:_sequential)?|' +
                'sync|rename|adopt|remove|space|last_error|' +
                'store_directory_matches)|' +
            'eebadge_directory_(?:context_set_(?:publish_ops|sync_close)|' +
                'blob_stream_(?:open|append|sync|read|close))|' +
            'eebadge_(?:kv|nvs|spiffs)_[A-Za-z0-9_]+)\s*\('
        $forbiddenStorageMembers =
            '(?i)(?:->|\.)\s*(?:open_staging|append|sync|rename|adopt|' +
            'remove|write|set|erase|commit|discard_pending)\s*\('
        $allowedStorageCalls = @(
            'eebadge_directory_context_init',
            'eebadge_directory_blob_store',
            'eebadge_blob_list',
            'eebadge_directory_blob_reader_open',
            'eebadge_directory_blob_reader_read',
            'eebadge_directory_blob_reader_close')
        $storageCalls = @([regex]::Matches(
            $code, '(?i)\b(eebadge_[A-Za-z0-9_]+)\s*\(') |
            ForEach-Object { $_.Groups[1].Value.ToLowerInvariant() })
        if ($code -match $forbiddenStorageCalls -or
            $code -match $forbiddenStorageMembers -or
            @($storageCalls | Where-Object {
                $allowedStorageCalls -cnotcontains $_
            }).Count -ne 0) {
            Add-AnimationViolation `
                -Code 'WALLPAPER_ANIMATION_STORAGE_NOT_READ_ONLY' `
                -Path $source.FullName
        }
    }
    $bspRoot = Join-Path $ProjectRoot 'components/bsp_eebadge'
    $bspCMakePath = Join-Path $bspRoot 'CMakeLists.txt'
    if (Test-Path -LiteralPath $bspCMakePath -PathType Leaf) {
        $bspCMake = [IO.File]::ReadAllText(
            $bspCMakePath, [Text.Encoding]::UTF8)
        if ($bspCMake -match '(?i)\bwallpaper_animation\b') {
            Add-AnimationViolation -Code 'WALLPAPER_ANIMATION_IN_BSP' `
                -Path $bspCMakePath
        }
    }
    if (Test-Path -LiteralPath $bspRoot -PathType Container) {
        foreach ($source in @(Get-ChildItem -LiteralPath $bspRoot -Recurse `
                -File | Where-Object { $_.Extension -in @('.c', '.h') })) {
            $text = [IO.File]::ReadAllText(
                $source.FullName, [Text.Encoding]::UTF8)
            if ($source.Name -match '(?i)wallpaper_animation' -or
                $text -match '(?i)\b(?:bsp_)?wallpaper_animation_(?:player|core)') {
                Add-AnimationViolation -Code 'WALLPAPER_ANIMATION_IN_BSP' `
                    -Path $source.FullName
            }
        }
    }
    $violations
}

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$baseline = @(Test-EEBadgeArchitecture -ProjectRoot $projectRoot)
if ($baseline.Count -ne 0) {
    throw "Baseline architecture violations: $($baseline.Code -join ', ')"
}
$animationBaseline = @(
    Test-WallpaperAnimationBoundary -ProjectRoot $projectRoot)
if ($animationBaseline.Count -ne 0) {
    throw "Wallpaper animation boundary violations: $(
        $animationBaseline.Code -join ', ')"
}

$animationFixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-wallpaper-animation-leaf-' + [Guid]::NewGuid().ToString('N'))
try {
    $fixtureComponent = Join-Path $animationFixture (
        'components/wallpaper_animation')
    [void](New-Item -ItemType Directory -Path $fixtureComponent -Force)
    Set-Content -LiteralPath (Join-Path $fixtureComponent 'CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(SRCS "wallpaper_animation.c" REQUIRES eebadge_storage)
'@
    Set-Content -LiteralPath (Join-Path $fixtureComponent 'wallpaper_animation.c') `
        -Encoding utf8 -Value 'void wallpaper_animation_fixture(void) {}'
    $fixtureCodes = @(
        Test-WallpaperAnimationBoundary -ProjectRoot $animationFixture |
        ForEach-Object { $_.Code })
    if ($fixtureCodes -cnotcontains 'WALLPAPER_ANIMATION_PUBLIC_DEPENDENCY') {
        throw 'Wallpaper animation public storage fixture was not rejected'
    }
} finally {
    if (Test-Path -LiteralPath $animationFixture) {
        Remove-Item -LiteralPath $animationFixture -Recurse -Force
    }
}

$animationStorageFixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-wallpaper-animation-read-only-' +
    [Guid]::NewGuid().ToString('N'))
try {
    $fixtureComponent = Join-Path $animationStorageFixture (
        'components/wallpaper_animation')
    [void](New-Item -ItemType Directory -Path $fixtureComponent -Force)
    Set-Content -LiteralPath (Join-Path $fixtureComponent 'CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "wallpaper_animation_player.c"
    PRIV_REQUIRES eebadge_storage)
'@
    $fixtureSource = Join-Path $fixtureComponent (
        'wallpaper_animation_player.c')
    Set-Content -LiteralPath $fixtureSource -Encoding utf8 -Value @'
#include "eebadge/storage.h"
void mutate(const eebadge_blob_store_t *store)
{
    (void)eebadge_blob_append(store, "staging", 0U, 0, 0U);
}
static const char *safe_literal = "eebadge_blob_remove(store, key)";
/* eebadge_directory_blob_stream_sync(&stream); */
'@
    $mutationCodes = @(
        Test-WallpaperAnimationBoundary `
            -ProjectRoot $animationStorageFixture |
        ForEach-Object { $_.Code })
    if ($mutationCodes -cnotcontains
            'WALLPAPER_ANIMATION_STORAGE_NOT_READ_ONLY') {
        throw 'Wallpaper animation storage mutation fixture was not rejected'
    }
    Set-Content -LiteralPath $fixtureSource -Encoding utf8 -Value @'
/* eebadge_directory_blob_stream_sync(&stream); */
static const char *safe_literal = "eebadge_blob_remove(store, key)";
void read_only(eebadge_directory_blob_reader_t *reader, uint8_t *bytes)
{
    (void)eebadge_directory_blob_reader_read(reader, 0U, bytes, 1U);
}
'@
    $safeCodes = @(
        Test-WallpaperAnimationBoundary `
            -ProjectRoot $animationStorageFixture |
        ForEach-Object { $_.Code })
    if ($safeCodes -ccontains
            'WALLPAPER_ANIMATION_STORAGE_NOT_READ_ONLY') {
        throw 'Wallpaper animation read-only gate matched a comment or string'
    }
} finally {
    if (Test-Path -LiteralPath $animationStorageFixture) {
        Remove-Item -LiteralPath $animationStorageFixture -Recurse -Force
    }
}

$leafDependentFixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-wallpaper-animation-dependents-' + [Guid]::NewGuid().ToString('N'))
try {
    foreach ($component in @(
            'app', 'ui', 'app_bridge', 'bsp_eebadge', 'eebadge_storage',
            'wallpaper_animation')) {
        [void](New-Item -ItemType Directory -Path (
                Join-Path $leafDependentFixture "components/$component") -Force)
    }
    [void](New-Item -ItemType Directory -Path (
            Join-Path $leafDependentFixture 'main') -Force)
    $registrations = @{
        'components/app/CMakeLists.txt' =
            'idf_component_register(SRCS "app.c" REQUIRES wallpaper_animation)'
        'components/ui/CMakeLists.txt' =
            'idf_component_register(SRCS "ui.c")'
        'components/app_bridge/CMakeLists.txt' =
            'idf_component_register(SRCS "events.c")'
        'components/bsp_eebadge/CMakeLists.txt' =
            'idf_component_register(SRCS "bsp.c" REQUIRES wallpaper_animation)'
        'components/eebadge_storage/CMakeLists.txt' =
            'idf_component_register(SRCS "storage.c")'
        'components/wallpaper_animation/CMakeLists.txt' =
            'idf_component_register(SRCS "wallpaper_animation.c")'
        'main/CMakeLists.txt' =
            'idf_component_register(SRCS "main.c" REQUIRES app ui app_bridge bsp_eebadge)'
    }
    foreach ($entry in $registrations.GetEnumerator()) {
        Set-Content -LiteralPath (Join-Path $leafDependentFixture $entry.Key) `
            -Encoding utf8 -Value $entry.Value
    }
    $dependentCodes = @(Test-EEBadgeDependencyPolicy `
        -ProjectRoot $leafDependentFixture | ForEach-Object { $_.Code })
    $boundaryCodes = @(Test-WallpaperAnimationBoundary `
        -ProjectRoot $leafDependentFixture | ForEach-Object { $_.Code })
    if ($dependentCodes -ccontains 'APP_ILLEGAL_DEPENDENCY') {
        throw 'App was not permitted to own wallpaper animation playback'
    }
    if ($boundaryCodes -cnotcontains 'WALLPAPER_ANIMATION_IN_BSP') {
        throw 'BSP wallpaper animation dependency fixture was not rejected'
    }
} finally {
    if (Test-Path -LiteralPath $leafDependentFixture) {
        Remove-Item -LiteralPath $leafDependentFixture -Recurse -Force
    }
}

$registrationFixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-registration-parser-' + [Guid]::NewGuid().ToString('N'))
try {
    [void](New-Item -ItemType Directory -Path $registrationFixture -Force)
    $registrationFailures = [Collections.Generic.List[string]]::new()
    function Test-RegistrationFixture {
        param(
            [Parameter(Mandatory = $true)][string]$Name,
            [Parameter(Mandatory = $true)][string]$CMake,
            [Parameter(Mandatory = $true)][bool]$Invalid,
            [string[]]$Sources = @(),
            [string[]]$Requires = @(),
            [string[]]$IncludeDirs = @(),
            [string[]]$PrivIncludeDirs = @(),
            [string]$RelativePath = ''
        )
        $path = if ($RelativePath.Length -gt 0) {
            Join-Path $registrationFixture $RelativePath
        } else {
            Join-Path $registrationFixture "$Name.cmake"
        }
        [void](New-Item -ItemType Directory -Path (
            Split-Path -Parent $path) -Force)
        Set-Content -LiteralPath $path -Encoding utf8 -Value $CMake
        try {
            $registration = & (Get-Module architecture-gate) {
                param($fixturePath, $fixtureRoot)
                Get-EEBadgeComponentRegistration -CMakePath $fixturePath `
                    -ProjectRoot $fixtureRoot
            } $path $registrationFixture
            if ($null -eq $registration -or
                [bool]$registration.Invalid -ne $Invalid) {
                $registrationFailures.Add(
                    "$Name`:invalid=$($registration.Invalid)")
                return
            }
            if (-not $Invalid) {
                foreach ($property in @(
                    @{ Name = 'Sources'; Expected = $Sources },
                    @{ Name = 'Requires'; Expected = $Requires },
                    @{ Name = 'IncludeDirs'; Expected = $IncludeDirs },
                    @{ Name = 'PrivIncludeDirs'; Expected = $PrivIncludeDirs }
                )) {
                    $actual = @($registration.($property.Name))
                    $difference = @(
                        Compare-Object `
                            -ReferenceObject @($property.Expected) `
                            -DifferenceObject $actual)
                    if ($difference.Count -ne 0) {
                        $registrationFailures.Add(
                            "$Name`:$($property.Name)")
                    }
                }
            }
        } catch {
            $registrationFailures.Add("$Name`:error=$($_.Exception.Message)")
        }
    }
    Test-RegistrationFixture -Name 'case-list-variable' -Invalid $false `
        -Sources @('one.c', 'two.c', 'three.c') `
        -Requires @('lvgl', 'app_bridge', 'esp_timer') `
        -IncludeDirs @('include', 'generated') `
        -PrivIncludeDirs @('private') -CMake @'
set(SOURCE_LIST "one.c;two.c")
set(MORE_SOURCES three.c)
set(ALL_SOURCES ${SOURCE_LIST} ${MORE_SOURCES})
set(DEPENDENCIES "lvgl;app_bridge" esp_timer)
IDF_COMPONENT_REGISTER(
    SRCS ${ALL_SOURCES}
    REQUIRES ${DEPENDENCIES}
    INCLUDE_DIRS "include;generated"
    PRIV_INCLUDE_DIRS private)
'@
    Test-RegistrationFixture -Name 'multiple-registers' -Invalid $false `
        -Sources @('one.c', 'two.c') -Requires @('lvgl', 'app_bridge') `
        -CMake @'
idf_component_register(SRCS one.c REQUIRES lvgl)
IDF_COMPONENT_REGISTER(SRCS two.c PRIV_REQUIRES app_bridge)
'@
    Test-RegistrationFixture -Name 'validated-app-post-commands' `
        -Invalid $false -Sources @('app.c') -Requires @('bt') `
        -RelativePath 'components/app/CMakeLists.txt' -CMake @'
idf_component_register(SRCS app.c PRIV_REQUIRES bt)
idf_component_get_property(wallpaper_bt_component bt COMPONENT_LIB)
set_source_files_properties(
    "$ENV{IDF_PATH}/components/bt/host/nimble/nimble/nimble/host/store/config/src/ble_store_nvs.c"
    TARGET_DIRECTORY ${wallpaper_bt_component}
    PROPERTIES COMPILE_OPTIONS "-Wno-error=array-bounds")
'@
    Test-RegistrationFixture -Name 'case-sensitive-lower' -Invalid $false `
        -Sources @('view.c') -Requires @('eebadge_storage') -CMake @'
set(deps eebadge_storage)
set(DEPS lvgl)
idf_component_register(SRCS view.c REQUIRES ${deps})
'@
    Test-RegistrationFixture -Name 'case-sensitive-upper' -Invalid $false `
        -Sources @('view.c') -Requires @('eebadge_storage') -CMake @'
set(deps lvgl)
set(DEPS eebadge_storage)
idf_component_register(SRCS view.c REQUIRES ${DEPS})
'@
    Test-RegistrationFixture -Name 'bracket-variable-literal' `
        -Invalid $false -Sources @('view.c') -Requires @('${DEPS}') -CMake @'
set(DEPS eebadge_storage)
idf_component_register(SRCS view.c REQUIRES [=[${DEPS}]=])
'@
    Test-RegistrationFixture -Name 'bracket-list' `
        -Invalid $false -Sources @('view.c') `
        -Requires @('lvgl', 'eebadge_storage') -CMake @'
idf_component_register(
    SRCS view.c REQUIRES [=[lvgl;eebadge_storage]=])
'@
    Test-RegistrationFixture -Name 'quoted-bare-variables' `
        -Invalid $false -Sources @('one.c', 'two.c') `
        -Requires @('lvgl', 'app_bridge') -CMake @'
set(SOURCES "one.c;two.c")
set(DEPS "lvgl;app_bridge")
idf_component_register(SRCS "${SOURCES}" REQUIRES ${DEPS})
'@
    Test-RegistrationFixture -Name 'escaped-semicolon' `
        -Invalid $false -Sources @('view.c') `
        -Requires @('lvgl;app_bridge') -CMake @'
idf_component_register(
    SRCS view.c REQUIRES "lvgl\;app_bridge")
'@
    Test-RegistrationFixture -Name 'bracket-escaped-semicolon' `
        -Invalid $false -Sources @('view.c') `
        -Requires @('lvgl;app_bridge') -CMake @'
idf_component_register(
    SRCS view.c REQUIRES [=[lvgl\;app_bridge]=])
'@
    $postCommandFixture = @'
idf_component_register(SRCS app.c PRIV_REQUIRES bt)
idf_component_get_property(wallpaper_bt_component bt COMPONENT_LIB)
set_source_files_properties(
    "$ENV{IDF_PATH}/components/bt/host/nimble/nimble/nimble/host/store/config/src/ble_store_nvs.c"
    TARGET_DIRECTORY ${wallpaper_bt_component}
    PROPERTIES COMPILE_OPTIONS "-Wno-error=array-bounds")
'@
    Test-RegistrationFixture -Name 'ui-post-commands' -Invalid $true `
        -RelativePath 'components/ui/CMakeLists.txt' `
        -CMake $postCommandFixture
    Test-RegistrationFixture -Name 'bsp-post-commands' -Invalid $true `
        -RelativePath 'components/bsp_eebadge/CMakeLists.txt' `
        -CMake $postCommandFixture
    Test-RegistrationFixture -Name 'other-post-commands' -Invalid $true `
        -RelativePath 'components/other/CMakeLists.txt' `
        -CMake $postCommandFixture
    Test-RegistrationFixture -Name 'suffix-disguise-post-commands' `
        -Invalid $true `
        -RelativePath 'components/other/components/app/CMakeLists.txt' `
        -CMake $postCommandFixture
    $uiTracePostFixture = @'
idf_component_register(SRCS ui.c REQUIRES lvgl)
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    EEBADGE_NAVIGATION_TRACE=1)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    idf_build_get_property(python PYTHON)
    add_custom_command(OUTPUT generated.c COMMAND ${python} generate.py)
endif()
'@
    Test-RegistrationFixture -Name 'ui-reviewed-trace-post-command' `
        -Invalid $false -Sources @('ui.c') -Requires @('lvgl') `
        -RelativePath 'components/ui/CMakeLists.txt' `
        -CMake $uiTracePostFixture
    Test-RegistrationFixture -Name 'ui-mutated-trace-post-command' `
        -Invalid $true -RelativePath 'components/ui/CMakeLists.txt' `
        -CMake ($uiTracePostFixture.Replace(
            'EEBADGE_NAVIGATION_TRACE=1',
            'EEBADGE_NAVIGATION_TRACE=0'))
    Test-RegistrationFixture -Name 'ui-unreviewed-post-command' `
        -Invalid $true -RelativePath 'components/ui/CMakeLists.txt' `
        -CMake ($uiTracePostFixture + "`nadd_library(unreviewed STATIC bad.c)")
    foreach ($invalidFixture in @(
        @{ Name = 'conditional'; Text = @'
if(CONFIG_WALLPAPER)
    set(DEPS eebadge_storage)
endif()
idf_component_register(SRCS view.c REQUIRES ${DEPS})
'@ },
        @{ Name = 'script-include'; Text = @'
include(other.cmake)
idf_component_register(SRCS view.c REQUIRES lvgl)
'@ },
        @{ Name = 'execute-process'; Text = @'
execute_process(COMMAND never-run)
idf_component_register(SRCS view.c REQUIRES lvgl)
'@ },
        @{ Name = 'file-command'; Text = @'
file(READ secret.txt VALUE)
idf_component_register(SRCS view.c REQUIRES lvgl)
'@ },
        @{ Name = 'while-command'; Text = @'
while(TRUE)
endwhile()
idf_component_register(SRCS view.c REQUIRES lvgl)
'@ },
        @{ Name = 'unknown-variable'; Text = @'
idf_component_register(SRCS view.c REQUIRES ${UNKNOWN_DEP})
'@ },
        @{ Name = 'variable-cycle'; Text = @'
set(A ${B})
set(B ${A})
idf_component_register(SRCS view.c REQUIRES ${A})
'@ },
        @{ Name = 'environment-variable'; Text = @'
idf_component_register(SRCS view.c REQUIRES $ENV{IDF_PATH})
'@ },
        @{ Name = 'cache-variable'; Text = @'
idf_component_register(SRCS view.c REQUIRES $CACHE{RADIO_DEP})
'@ },
        @{ Name = 'generator-expression'; Text = @'
idf_component_register(SRCS view.c REQUIRES "$<IF:1,lvgl,bt>")
'@ },
        @{ Name = 'trailing-link'; Text = @'
idf_component_register(SRCS view.c PRIV_REQUIRES bt)
idf_component_get_property(wallpaper_bt_component bt COMPONENT_LIB)
set_source_files_properties(
    "$ENV{IDF_PATH}/components/bt/host/nimble/nimble/nimble/host/store/config/src/ble_store_nvs.c"
    TARGET_DIRECTORY ${wallpaper_bt_component}
    PROPERTIES COMPILE_OPTIONS "-Wno-error=array-bounds")
target_link_libraries(${wallpaper_bt_component} PRIVATE eebadge_storage)
'@ },
        @{ Name = 'trailing-file'; Text = @'
idf_component_register(SRCS view.c REQUIRES lvgl)
file(WRITE escaped.txt "side effect")
'@ },
        @{ Name = 'trailing-execute'; Text = @'
idf_component_register(SRCS view.c REQUIRES lvgl)
execute_process(COMMAND escaped)
'@ },
        @{ Name = 'trailing-custom'; Text = @'
idf_component_register(SRCS view.c REQUIRES lvgl)
add_custom_command(OUTPUT escaped COMMAND escaped)
'@ }
    )) {
        Test-RegistrationFixture -Name $invalidFixture.Name `
            -Invalid $true -CMake $invalidFixture.Text
    }
    if ($registrationFailures.Count -ne 0) {
        throw "Registration parser fixture failures: $(
            $registrationFailures -join ', ')"
    }
} finally {
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    $registrationFull = [IO.Path]::GetFullPath($registrationFixture)
    if ($registrationFull.StartsWith(
            $tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
        (Test-Path -LiteralPath $registrationFull)) {
        Remove-Item -LiteralPath $registrationFull -Recurse -Force
    }
}

$architecturePath = Join-Path (
    Split-Path -Parent $projectRoot) 'docs/architecture/firmware-architecture.md'
$architectureText = [IO.File]::ReadAllText(
    $architecturePath, [Text.Encoding]::UTF8)
$requiredWallpaperContracts = [ordered]@{
    storage_leaf = 'eebadge_storage is the generic NVS/SPIFFS persistence leaf'
    spiffs_initialization = 'eebadge_storage alone owns SPIFFS mount, erased-partition detection, and first initialization'
    spiffs_scan_schedule = 'SPIFFS erased-partition scans use a 4 KiB bounded heap buffer and delay one FreeRTOS tick after each 64 KiB while data remains'
    responsibility_split = 'protocol, transfer service, BLE provider, repository, business task, single-visit Wallpaper runtime, global rebind modal, Controller, View, native surface, and BSP image responsibilities remain separate'
    dataflow = 'NimBLE callback -> bounded queue -> Wallpaper I/O worker -> protocol/transfer -> repository -> bounded result queue -> task_wallpaper -> app_bridge -> active Wallpaper app -> single-visit runtime -> native surface'
    image_read = 'Wallpaper runtime -> BSP image API -> eebadge_storage (read-only blob)'
    callback_rule = 'Callbacks never call LVGL or Flash'
    ui_value_rule = 'Wallpaper UI state is pointer-free and value-only'
    worker_startup_owner = 'NVS, SPIFFS, repository, transfer-service, and BLE initialization execute on the 12,288-byte Wallpaper I/O worker stack'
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
$wallpaperRuntimeText = [IO.File]::ReadAllText(
    (Join-Path $wallpaperUiRoot 'wallpaper_runtime.c'),
    [Text.Encoding]::UTF8)
$wallpaperRuntimeHeaderText = [IO.File]::ReadAllText(
    (Join-Path $wallpaperUiRoot 'wallpaper_runtime.h'),
    [Text.Encoding]::UTF8)
if (-not $wallpaperRuntimeHeaderText.Contains('#include "bsp_wallpaper_image.h"') -or
    -not $wallpaperRuntimeText.Contains('bsp_wallpaper_image_load_rgb565(') -or
    -not $wallpaperRuntimeText.Contains('bsp_wallpaper_image_release(') -or
    $controllerText -match
        '\bbsp_wallpaper_image_(?:load_rgb565|release)\s*\(') {
    throw 'Wallpaper Runtime must solely own the public BSP image API'
}
if ($controllerText -match
    '(?im)^\s*#include\s+"(?:wallpaper_(?:protocol|repository|ble)[^"]*|eebadge/storage\.h)"' -or
    $controllerText -match
    '(?i)\b(?:wallpaper_repository|wallpaper_ble)_\w+\s*\(') {
    throw 'Wallpaper Controller bypasses its public BSP/app_bridge boundaries'
}
if ($viewText -match
    '(?im)^\s*#include\s+"(?:wallpaper_(?:protocol|repository|ble)[^"]*|bsp_wallpaper_image[^"]*|eebadge/storage\.h)"' -or
    $viewText -match
    '(?i)\b(?:wallpaper_repository|wallpaper_ble|ble_gap|ble_gatt)_\w+\s*\(') {
    throw 'Wallpaper View bypasses the Controller'
}
$rebindModalText = [IO.File]::ReadAllText(
    (Join-Path $projectRoot (
        'components/ui/pages/ui_wallpaper_rebind_modal.c')),
    [Text.Encoding]::UTF8)
$uiSourceText = [IO.File]::ReadAllText(
    (Join-Path $projectRoot 'components/ui/ui.c'),
    [Text.Encoding]::UTF8)
$settingsBridgeText = [IO.File]::ReadAllText(
    (Join-Path $projectRoot (
        'components/ui/pages/ui_global_settings_bridge.c')),
    [Text.Encoding]::UTF8)
if ($rebindModalText -match
        '(?i)bsp_wallpaper|wallpaper_(?:repository|transfer_service|' +
        'ble_transport|radio)|eebadge_(?:blob|kv|nvs|spiffs)' -or
    $rebindModalText -notmatch 'APP_UI_CMD_WALLPAPER_REBIND_CANCEL' -or
    $rebindModalText -match
        'APP_UI_CMD_HOLD_BEGIN|APP_UI_CMD_HOLD_RELEASE|APP_UI_CMD_HOLD_CANCEL') {
    throw 'Global rebind popup crossed its typed value/cancel-command boundary'
}
if ($uiSourceText -notmatch (
        '(?s)app_registry_route_state\s*\(\s*&(?:msg|message)\s*\).*?' +
        'ui_wallpaper_rebind_modal_state\s*\(\s*&(?:msg|message)\s*\)') -or
    $uiSourceText -match '\bwallpaper_app_state\s*\(' -or
    $controllerText -notmatch '\bwallpaper_controller_visit_active\s*\(' -or
    $settingsBridgeText -match 'wallpaper_root' -or
    $settingsBridgeText -notmatch '\bwallpaper_controller_visit_active\s*\(') {
    throw 'Wallpaper state does not use active app routing plus the global popup'
}

$taskRuntimeText = [IO.File]::ReadAllText(
    (Join-Path $projectRoot 'components/app/tasks/task_runtime.c'),
    [Text.Encoding]::UTF8)
if ($taskRuntimeText -match
    '(?i)wallpaper_(?:protocol|repository|ble)|bsp_wallpaper_image|rgb565|image_pixels') {
    throw 'task_runtime contains raw Wallpaper transport or image details'
}

$sessionCloserText = [IO.File]::ReadAllText(
    (Join-Path $projectRoot (
        'components/ui/apps/wallpaper/' +
        'wallpaper_navigation_session_closer.c')),
    [Text.Encoding]::UTF8)
if ($sessionCloserText -match
        '(?im)^\s*#include\s+[<"](?:task_wallpaper|task_runtime)\.h[>"]' -or
    $sessionCloserText -notmatch
        '\bapp_wallpaper_navigation_enqueue\s*\(') {
    throw 'Wallpaper session closer crossed the public app_bridge boundary'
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

$deferredFixtureFailures = [Collections.Generic.List[string]]::new()
$fixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-architecture-' + [Guid]::NewGuid().ToString('N'))
$externalInventoryFixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-architecture-external-' + [Guid]::NewGuid().ToString('N'))
$inventoryReparseLinks = [Collections.Generic.List[string]]::new()
try {
    $paths = @(
        'components/app',
        'components/ui',
        'components/app_bridge',
        'components/bsp_eebadge',
        'components/eebadge_storage',
        'components/wallpaper_facade',
        'components/board_facade',
        'components/spiffs',
        'components/esp_lcd_touch_cst9217',
        'main'
    )
    foreach ($path in $paths) {
        New-Item -ItemType Directory -Path (Join-Path $fixture $path) -Force |
            Out-Null
    }
    $fixtureTouchCMake = Join-Path $fixture (
        'components/esp_lcd_touch_cst9217/CMakeLists.txt')
    $productionTouchCMake = Join-Path $projectRoot (
        'components/esp_lcd_touch_cst9217/CMakeLists.txt')
    Copy-Item -LiteralPath $productionTouchCMake `
        -Destination $fixtureTouchCMake

    Set-Content -LiteralPath (Join-Path $fixture 'components/app/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "bad.c"
    REQUIRES app_bridge ui)
'@
    Set-Content -LiteralPath (Join-Path $fixture 'components/app/bad.c') `
        -Encoding utf8 -Value '#include "lvgl.h"'

    Set-Content -LiteralPath (Join-Path $fixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "bad.c"
    REQUIRES lvgl bsp_eebadge app_bridge app)
'@
    Set-Content -LiteralPath (Join-Path $fixture 'components/ui/bad.c') `
        -Encoding utf8 -Value '#include "../app/domain/private.h"'

    Set-Content -LiteralPath (
        Join-Path $fixture 'components/app_bridge/CMakeLists.txt') `
        -Encoding utf8 -Value 'idf_component_register(SRCS "bad.c" REQUIRES esp_event ui)'
    Set-Content -LiteralPath (Join-Path $fixture 'components/app_bridge/bad.c') `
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
    REQUIRES bsp_eebadge ui app app_bridge)
'@

    Set-Content -LiteralPath (
        Join-Path $fixture 'components/eebadge_storage/generic.c') `
        -Encoding utf8 -Value @'
/* Wallpaper BLE UI BSP business app application */
static const char *policy = "wallpaper ble ui bsp business app application";
'@
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/eebadge_storage/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "generic.c" REQUIRES spiffs nvs_flash esp_partition heap freertos)')
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/wallpaper_facade/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "facade.c" REQUIRES eebadge_storage)')
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/board_facade/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "facade.c" REQUIRES bsp_eebadge)')

    $violations = @(Test-EEBadgeArchitecture -ProjectRoot $fixture)
    $codes = @($violations.Code | Sort-Object -Unique)
    if ($codes -ccontains 'STORAGE_ILLEGAL_DEPENDENCY') {
        throw 'missing:STORAGE_ESP_PARTITION_OWNERSHIP'
    }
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
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/app/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "app.c"
    REQUIRES app_bridge eebadge_storage board_facade
    PRIV_REQUIRES esp_timer esp_hw_support bt nvs_flash spiffs)
'@
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "ui.c"
    REQUIRES lvgl bsp_eebadge app_bridge wallpaper_facade)
'@
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/app_bridge/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "events.c" REQUIRES esp_event)')
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/bsp_eebadge/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "bsp.c"
    REQUIRES esp_lcd esp_lcd_co5300 esp_lvgl_adapter
        esp_lcd_touch esp_lcd_touch_cst9217 lvgl
    PRIV_REQUIRES esp_driver_gpio esp_driver_i2c esp_driver_spi
        esp_timer heap eebadge_storage)
'@
    Set-Content -LiteralPath (Join-Path $fixture 'main/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "main.c" REQUIRES bsp_eebadge ui app app_bridge)')
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/eebadge_storage/generic.c') `
        -Encoding utf8 -Value 'void generic_storage(void) {}'
    $facadeCodes = @(
        Test-EEBadgeArchitecture -ProjectRoot $fixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($facadeCodes -cnotcontains 'UI_ILLEGAL_DEPENDENCY') {
        $deferredFixtureFailures.Add(
            'missing:UI_WALLPAPER_FACADE_TRANSITIVE_DEPENDENCY')
    }
    if ($facadeCodes -cnotcontains 'APP_ILLEGAL_DEPENDENCY') {
        $deferredFixtureFailures.Add(
            'missing:APP_BOARD_FACADE_TRANSITIVE_DEPENDENCY')
    }
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/wallpaper_facade/CMakeLists.txt') `
        -Encoding utf8 -Value @'
if(CONFIG_WALLPAPER_FACADE)
    idf_component_register(SRCS "facade.c" REQUIRES eebadge_storage)
endif()
'@
    $invalidFacadeCodes = @(
        Test-EEBadgeArchitecture -ProjectRoot $fixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($invalidFacadeCodes -cnotcontains
        'PROJECT_DEPENDENCY_GRAPH_INVALID') {
        $deferredFixtureFailures.Add('missing:FACADE_INVALID_CMAKE')
    }
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/wallpaper_facade/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "facade.c" REQUIRES board_facade)')
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/board_facade/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "facade.c" REQUIRES wallpaper_facade)')
    $cycleFacadeCodes = @(
        Test-EEBadgeArchitecture -ProjectRoot $fixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($cycleFacadeCodes -cnotcontains
        'PROJECT_DEPENDENCY_GRAPH_INVALID') {
        $deferredFixtureFailures.Add('missing:FACADE_DEPENDENCY_CYCLE')
    }
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/wallpaper_facade/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "facade.c" REQUIRES ghost_facade)')
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/board_facade/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "facade.c" REQUIRES bsp_eebadge)')
    $unknownFacadeCodes = @(
        Test-EEBadgeArchitecture -ProjectRoot $fixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($unknownFacadeCodes -cnotcontains
        'PROJECT_DEPENDENCY_GRAPH_INVALID') {
        $deferredFixtureFailures.Add('missing:FACADE_UNKNOWN_LOCAL_NODE')
    }
    $productionBspCMake = Get-Content -Raw -LiteralPath (
        Join-Path $projectRoot 'components/bsp_eebadge/CMakeLists.txt')
    $forbiddenBspCMake = $productionBspCMake.Replace(
        'eebadge_storage', 'eebadge_storage fatfs')
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/bsp_eebadge/CMakeLists.txt') `
        -Encoding utf8 -Value $forbiddenBspCMake
    $forbiddenBspCodes = @(
        Test-EEBadgeArchitecture -ProjectRoot $fixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($forbiddenBspCodes -cnotcontains 'BSP_ILLEGAL_DEPENDENCY') {
        $deferredFixtureFailures.Add(
            'missing:BSP_REVIEWED_CONDITIONAL_ALLOWLIST')
    }
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/bsp_eebadge/CMakeLists.txt') `
        -Encoding utf8 -Value $productionBspCMake
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/wallpaper_facade/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "facade.c" REQUIRES eebadge_storage)')
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/board_facade/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "facade.c" REQUIRES bsp_eebadge)')
    $reviewedTouchCodes = @(
        Test-EEBadgeArchitecture -ProjectRoot $fixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($reviewedTouchCodes -ccontains
        'PROJECT_DEPENDENCY_GRAPH_INVALID') {
        $deferredFixtureFailures.Add(
            'false-positive:REVIEWED_TOUCH_CONDITIONAL')
    }
    Add-Content -LiteralPath $fixtureTouchCMake -Encoding utf8 `
        -Value '# reviewed hash mutation'
    $mutatedTouchCodes = @(
        Test-EEBadgeArchitecture -ProjectRoot $fixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($mutatedTouchCodes -cnotcontains
        'PROJECT_DEPENDENCY_GRAPH_INVALID') {
        $deferredFixtureFailures.Add(
            'missing:MUTATED_TOUCH_CONDITIONAL')
    }
    Remove-Item -LiteralPath $fixtureTouchCMake -Force
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/app/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "app.c"
    REQUIRES app_bridge eebadge_storage
    PRIV_REQUIRES esp_timer esp_hw_support bt nvs_flash spiffs)
'@
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "ui.c" REQUIRES lvgl bsp_eebadge app_bridge)')
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/eebadge_storage/CMakeLists.txt') `
        -Encoding utf8 -Value @'
if(CONFIG_EEBADGE_STORAGE)
    idf_component_register(SRCS "generic.c" REQUIRES spiffs nvs_flash)
endif()
'@
    $invalidStorageCodes = @(
        Test-EEBadgeArchitecture -ProjectRoot $fixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($invalidStorageCodes -cnotcontains
        'PROJECT_DEPENDENCY_GRAPH_INVALID') {
        $deferredFixtureFailures.Add(
            'missing:ALLOWED_LOCAL_STORAGE_INVALID')
    }
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/eebadge_storage/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "generic.c" REQUIRES spiffs nvs_flash)')
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/spiffs/CMakeLists.txt') `
        -Encoding utf8 -Value @'
if(CONFIG_LOCAL_SPIFFS_SHADOW)
    idf_component_register(SRCS "shadow.c")
endif()
'@
    $invalidShadowCodes = @(
        Test-EEBadgeArchitecture -ProjectRoot $fixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($invalidShadowCodes -cnotcontains
        'PROJECT_DEPENDENCY_GRAPH_INVALID') {
        $deferredFixtureFailures.Add(
            'missing:ALLOWED_LOCAL_EXTERNAL_SHADOW_INVALID')
    }
    Set-Content -LiteralPath (
        Join-Path $fixture 'components/spiffs/CMakeLists.txt') `
        -Encoding utf8 -Value (
            'idf_component_register(SRCS "shadow.c" REQUIRES eebadge_storage)')
    $allowedCycleCodes = @(
        Test-EEBadgeArchitecture -ProjectRoot $fixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($allowedCycleCodes -cnotcontains
        'PROJECT_DEPENDENCY_GRAPH_INVALID') {
        $deferredFixtureFailures.Add(
            'missing:ALLOWED_LOCAL_EXTERNAL_SHADOW_CYCLE')
    }
    $ordinalInventoryCommand = Get-Command `
        -Name 'New-EEBadgeOrdinalComponentMap' `
        -ErrorAction SilentlyContinue
    if ($null -eq $ordinalInventoryCommand) {
        $deferredFixtureFailures.Add(
            'missing:ORDINAL_COMPONENT_INVENTORY_HELPER')
    } else {
        $collisionInventory = New-EEBadgeOrdinalComponentMap -Entries @(
            [pscustomobject]@{
                Name = 'foo'
                Path = (Join-Path $fixture 'components/foo/CMakeLists.txt')
            },
            [pscustomobject]@{
                Name = 'Foo'
                Path = (Join-Path $fixture 'components/Foo/CMakeLists.txt')
            }
        )
        if (-not $collisionInventory.Invalid -or
            $collisionInventory.Nodes.Count -ne 0 -or
            -not $collisionInventory.AmbiguousNames.Contains('foo')) {
            $deferredFixtureFailures.Add(
                'missing:CASE_COLLISION_FAIL_CLOSED')
        }
        $ordinalInventory = New-EEBadgeOrdinalComponentMap -Entries @(
            [pscustomobject]@{
                Name = 'foo'
                Path = (Join-Path $fixture 'components/foo/CMakeLists.txt')
            },
            [pscustomobject]@{
                Name = 'bar'
                Path = (Join-Path $fixture 'components/bar/CMakeLists.txt')
            }
        )
        if ($ordinalInventory.Invalid -or
            -not $ordinalInventory.Nodes.ContainsKey('foo') -or
            $ordinalInventory.Nodes.ContainsKey('FOO') -or
            $ordinalInventory.Nodes.Comparer -ne [StringComparer]::Ordinal) {
            $deferredFixtureFailures.Add(
                'false-positive:ORDINAL_COMPONENT_INVENTORY')
        }
    }
    New-Item -ItemType Directory -Path $externalInventoryFixture -Force |
        Out-Null
    $externalCMake = Join-Path $externalInventoryFixture 'CMakeLists.txt'
    Set-Content -LiteralPath $externalCMake -Encoding utf8 -Value (
        'idf_component_register(SRCS "external.c")')
    $spiffsPath = Join-Path $fixture 'components/spiffs'
    $spiffsFull = [IO.Path]::GetFullPath($spiffsPath)
    $fixtureFullForLinks = [IO.Path]::GetFullPath($fixture).TrimEnd('\')
    $externalFullForLinks =
        [IO.Path]::GetFullPath($externalInventoryFixture).TrimEnd('\')
    $tempFullForLinks =
        [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\')
    if (-not $fixtureFullForLinks.StartsWith(
            $tempFullForLinks + '\',
            [StringComparison]::OrdinalIgnoreCase) -or
        -not $externalFullForLinks.StartsWith(
            $tempFullForLinks + '\',
            [StringComparison]::OrdinalIgnoreCase) -or
        $externalFullForLinks.StartsWith(
            $fixtureFullForLinks + '\',
            [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Inventory reparse fixtures are not isolated temporary paths'
    }
    if (-not $spiffsFull.StartsWith(
            $fixtureFullForLinks + '\',
            [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Inventory junction fixture escaped its temporary project'
    }
    Remove-Item -LiteralPath $spiffsPath -Recurse -Force
    New-Item -ItemType Junction -Path $spiffsPath `
        -Target $externalInventoryFixture | Out-Null
    $inventoryReparseLinks.Add($spiffsPath)
    $junctionInventoryCodes = @(
        Test-EEBadgeArchitecture -ProjectRoot $fixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($junctionInventoryCodes -cnotcontains
        'PROJECT_DEPENDENCY_GRAPH_INVALID') {
        $deferredFixtureFailures.Add(
            'missing:EXTERNAL_COMPONENT_JUNCTION')
    }
    (Get-Item -LiteralPath $spiffsPath -Force).Delete()
    [void]$inventoryReparseLinks.Remove($spiffsPath)
    New-Item -ItemType Directory -Path $spiffsPath -Force | Out-Null
    $spiffsCMakeLink = Join-Path $spiffsPath 'CMakeLists.txt'
    try {
        New-Item -ItemType SymbolicLink -Path $spiffsCMakeLink `
            -Target $externalCMake | Out-Null
        $inventoryReparseLinks.Add($spiffsCMakeLink)
        $fileReparseCodes = @(
            Test-EEBadgeArchitecture -ProjectRoot $fixture |
                ForEach-Object { $_.Code } | Sort-Object -Unique)
        if ($fileReparseCodes -cnotcontains
            'PROJECT_DEPENDENCY_GRAPH_INVALID') {
            $deferredFixtureFailures.Add(
                'missing:EXTERNAL_CMAKE_FILE_REPARSE')
        }
    } catch {
        $deferredFixtureFailures.Add(
            'setup:EXTERNAL_CMAKE_FILE_REPARSE=' +
            $_.Exception.Message)
    } finally {
        $cmakeLinkItem = Get-Item -LiteralPath $spiffsCMakeLink `
            -Force -ErrorAction SilentlyContinue
        if ($null -ne $cmakeLinkItem) {
            $cmakeLinkItem.Delete()
        }
        [void]$inventoryReparseLinks.Remove($spiffsCMakeLink)
    }
} finally {
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    $fixtureFull = [IO.Path]::GetFullPath($fixture)
    foreach ($linkPath in @($inventoryReparseLinks)) {
        $linkFull = [IO.Path]::GetFullPath($linkPath)
        if (-not $linkFull.StartsWith(
                $fixtureFull.TrimEnd('\') + '\',
                [StringComparison]::OrdinalIgnoreCase)) {
            throw 'Refusing to clean inventory link outside fixture'
        }
        $linkItem = Get-Item -LiteralPath $linkFull -Force `
            -ErrorAction SilentlyContinue
        if ($null -ne $linkItem) {
            $linkItem.Delete()
        }
    }
    if ($fixtureFull.StartsWith(
            $tempRoot.TrimEnd('\') + '\',
            [StringComparison]::OrdinalIgnoreCase) -and
        (Test-Path -LiteralPath $fixtureFull)) {
        Remove-Item -LiteralPath $fixtureFull -Recurse -Force
    }
    $externalFull = [IO.Path]::GetFullPath($externalInventoryFixture)
    if ($externalFull.StartsWith(
            $tempRoot.TrimEnd('\') + '\',
            [StringComparison]::OrdinalIgnoreCase) -and
        $externalFull -cne $fixtureFull -and
        (Test-Path -LiteralPath $externalFull)) {
        Remove-Item -LiteralPath $externalFull -Recurse -Force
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
        'components/app_bridge',
        'main'
    )) {
        New-Item -ItemType Directory -Path (
            Join-Path $wallpaperFixture $path) -Force | Out-Null
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/app/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "services/wallpaper/wallpaper_io_worker.c"
    INCLUDE_DIRS ".")
'@
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "apps/wallpaper/wallpaper_view.c"
    REQUIRES lvgl app_bridge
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
    esp_partition_read(partition, 0, bytes, length);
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
        'components/app_bridge/app_bridge.c',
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
    foreach ($failure in $deferredFixtureFailures) {
        $edgeFixtureFailures.Add($failure)
    }
    foreach ($requiredCode in @(
        'UI_CMAKE_STORAGE',
        'VIEW_SERVICE_DEPENDENCY',
        'CALLBACK_FLASH_REACHABLE',
        'WORKER_RAW_FRAME_PARSE',
        'APP_PARTITION_BYPASS',
        'RESPONSIBILITY_UNWIRED'
    )) {
        if ($edgeFixtureCodes -cnotcontains $requiredCode) {
            $edgeFixtureFailures.Add("missing:$requiredCode")
        }
    }
    $callbackTransportPath = Join-Path $wallpaperFixture (
        'components/app/providers/ble/wallpaper/' +
        'wallpaper_ble_transport.c')
    $callbackHeaderPath = Join-Path $wallpaperFixture (
        'components/app/providers/ble/wallpaper/callback_escape.h')
    $callbackTransport = @'
#include "callback_escape.h"
#include "host/ble_gatt.h"
int wallpaper_ble_gatt_access_callback(void) {
    return xQueueSend(queue, &event, 0);
}
int wallpaper_ble_gap_event_callback(void) {
    return xQueueSend(queue, &event, 0);
}
void init(void) {
    queue = xQueueCreate(WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH, sizeof(event));
}
'@
    Set-Content -LiteralPath $callbackTransportPath -Encoding utf8 `
        -Value $callbackTransport
    Set-Content -LiteralPath $callbackHeaderPath -Encoding utf8 -Value @'
static inline void callback_header_escape(void) {
    void *writer = eebadge_blob_write;
    ((void (*)(void))writer)();
    lv_obj_t *object = 0;
    lv_obj_add_flag(object, 0);
}
'@
    $callbackHeaderPointerCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($callbackHeaderPointerCodes -cnotcontains
        'CALLBACK_FLASH_REACHABLE') {
        $edgeFixtureFailures.Add('missing:CALLBACK_HEADER_API_POINTER')
    }
    $callbackTopLevelCalls = @'
    safe_write();
    safe_lv();
    return xQueueSend(queue, &event, 0);
'@
    $callbackTopLevelTransport = $callbackTransport.Replace(
        '    return xQueueSend(queue, &event, 0);',
        $callbackTopLevelCalls.TrimEnd())
    Set-Content -LiteralPath $callbackTransportPath -Encoding utf8 `
        -Value $callbackTopLevelTransport
    Set-Content -LiteralPath $callbackHeaderPath -Encoding utf8 -Value @'
static void (*const safe_write)(void) = eebadge_blob_write;
static void (*const safe_lv)(void) = lv_obj_add_flag;
'@
    $callbackTopLevelPointerCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($callbackTopLevelPointerCodes -cnotcontains
        'CALLBACK_FLASH_REACHABLE') {
        $edgeFixtureFailures.Add(
            'missing:CALLBACK_HEADER_TOP_LEVEL_API_POINTER')
    }
    Set-Content -LiteralPath $callbackTransportPath -Encoding utf8 `
        -Value $callbackTransport
    Set-Content -LiteralPath $callbackHeaderPath -Encoding utf8 -Value @'
#define CALLBACK_WRITE eebadge_blob_write
static inline void callback_header_alias(void) {
    void *writer = CALLBACK_WRITE;
    ((void (*)(void))writer)();
}
'@
    $callbackHeaderAliasCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($callbackHeaderAliasCodes -cnotcontains 'CALLBACK_FLASH_REACHABLE') {
        $edgeFixtureFailures.Add('missing:CALLBACK_HEADER_API_ALIAS')
    }
    Set-Content -LiteralPath $callbackHeaderPath -Encoding utf8 -Value @'
#define CALLBACK_JOIN(left, right) left ## right
#define CALLBACK_WRITE CALLBACK_JOIN(eebadge_blob_, write)
'@
    $callbackTokenPasteCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($callbackTokenPasteCodes -cnotcontains 'CALLBACK_FLASH_REACHABLE') {
        $edgeFixtureFailures.Add('missing:CALLBACK_HEADER_TOKEN_PASTE')
    }
    Set-Content -LiteralPath $callbackHeaderPath -Encoding utf8 `
        -Value 'static inline void safe_callback_header(void) {}'
    Set-Content -LiteralPath $callbackTransportPath -Encoding utf8 -Value @'
#define CALLBACK_HEADER "callback_escape.h"
#include CALLBACK_HEADER
int wallpaper_ble_gatt_access_callback(void) {
    return xQueueSend(queue, &event, 0);
}
int wallpaper_ble_gap_event_callback(void) {
    return xQueueSend(queue, &event, 0);
}
void init(void) {
    queue = xQueueCreate(WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH, sizeof(event));
}
'@
    $callbackMacroIncludeCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($callbackMacroIncludeCodes -cnotcontains 'CALLBACK_FLASH_REACHABLE') {
        $edgeFixtureFailures.Add('missing:CALLBACK_MACRO_INCLUDE')
    }
    Set-Content -LiteralPath $callbackTransportPath -Encoding utf8 `
        -Value $callbackTransport.Replace(
            '"callback_escape.h"', '"missing_callback.h"')
    $callbackMissingHeaderCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($callbackMissingHeaderCodes -cnotcontains 'CALLBACK_FLASH_REACHABLE') {
        $edgeFixtureFailures.Add('missing:CALLBACK_MISSING_HEADER')
    }
    Set-Content -LiteralPath $callbackTransportPath -Encoding utf8 `
        -Value $callbackTransport.Replace(
            '"callback_escape.h"', '"../callback_escape.h"')
    $callbackTraversalCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($callbackTraversalCodes -cnotcontains 'CALLBACK_FLASH_REACHABLE') {
        $edgeFixtureFailures.Add('missing:CALLBACK_TRAVERSAL_HEADER')
    }
    foreach ($relativePath in @(
        'components/app/callback_duplicate.h',
        'components/ui/callback_duplicate.h'
    )) {
        Set-Content -LiteralPath (Join-Path $wallpaperFixture $relativePath) `
            -Encoding utf8 -Value (
                'static inline void duplicate_callback_header(void) {}')
    }
    Set-Content -LiteralPath $callbackTransportPath -Encoding utf8 `
        -Value $callbackTransport.Replace(
            '"callback_escape.h"', '"callback_duplicate.h"')
    $callbackAmbiguousCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($callbackAmbiguousCodes -cnotcontains 'CALLBACK_FLASH_REACHABLE') {
        $edgeFixtureFailures.Add('missing:CALLBACK_AMBIGUOUS_HEADER')
    }
    $callbackLinkTarget = Join-Path $wallpaperFixture (
        'components/app/providers/ble/callback_link_target')
    New-Item -ItemType Directory -Path $callbackLinkTarget -Force |
        Out-Null
    Set-Content -LiteralPath (
        Join-Path $callbackLinkTarget 'callback_escape.h') -Encoding utf8 `
        -Value 'static inline void linked_callback_header(void) {}'
    $callbackLinkPath = Join-Path $wallpaperFixture (
        'components/app/providers/ble/wallpaper/callback_link')
    try {
        New-Item -ItemType Junction -Path $callbackLinkPath `
            -Target $callbackLinkTarget | Out-Null
        Set-Content -LiteralPath $callbackTransportPath -Encoding utf8 `
            -Value $callbackTransport.Replace(
                '"callback_escape.h"', '"callback_link/callback_escape.h"')
        $callbackReparseCodes = @(
            Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
                ForEach-Object { $_.Code } | Sort-Object -Unique)
        if ($callbackReparseCodes -cnotcontains 'CALLBACK_FLASH_REACHABLE') {
            $edgeFixtureFailures.Add('missing:CALLBACK_REPARSE_HEADER')
        }
    } catch {
        $edgeFixtureFailures.Add('setup:CALLBACK_REPARSE_HEADER')
    } finally {
        if (Test-Path -LiteralPath $callbackLinkPath) {
            (Get-Item -LiteralPath $callbackLinkPath -Force).Delete()
        }
    }
    Set-Content -LiteralPath $callbackTransportPath -Encoding utf8 `
        -Value $callbackTopLevelTransport
    Set-Content -LiteralPath $callbackHeaderPath -Encoding utf8 -Value @'
#if 0
#define INACTIVE_JOIN(left, right) left ## right
static inline void inactive_callback_escape(void) {
    void *reader = eebadge_blob_read;
    lv_obj_add_flag(0, 0);
}
#endif
/* eebadge_blob_write and lv_obj_del are comments. */
static const char *callback_words =
    "eebadge_blob_read lv_obj_add_flag left ## right";
static void (*const safe_write)(void) = safe_callback_write;
static void (*const safe_lv)(void) = safe_callback_lv;
static inline void safe_callback_header(void) {
    void *reader = safe_callback_read;
    ((void (*)(void))reader)();
}
'@
    $callbackSafeCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($callbackSafeCodes -ccontains 'CALLBACK_FLASH_REACHABLE') {
        $edgeFixtureFailures.Add('false-positive:CALLBACK_SAFE_HEADER')
    }
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "apps/wallpaper/wallpaper_view.c"
    REQUIRES lvgl app_bridge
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
    REQUIRES lvgl app_bridge)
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
    REQUIRES lvgl app_bridge)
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
idf_component_register(
    SRCS "view.c" REQUIRES [=[lvgl;eebadge_storage]=])
'@
    $bracketListDependencyCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($bracketListDependencyCodes -cnotcontains 'UI_CMAKE_STORAGE') {
        $edgeFixtureFailures.Add('missing:CMAKE_BRACKET_LIST_DEPENDENCY')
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
set(WALLPAPER_UI_DEPS lvgl app_bridge)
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
    $shadowIncludeRoot = Join-Path $wallpaperFixture (
        'components/app/configured_shadow')
    [void](New-Item -ItemType Directory -Path $shadowIncludeRoot -Force)
    Set-Content -LiteralPath (
        Join-Path $shadowIncludeRoot 'stdint.h') `
        -Encoding utf8 -Value '#define PROJECT_SHADOW_STDINT 1'
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/app/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "services/wallpaper/wallpaper_io_worker.c"
    INCLUDE_DIRS "configured_shadow")
'@
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
#include <stdint.h>
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
}
'@
    $shadowedStandardCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($shadowedStandardCodes -cnotcontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('missing:WORKER_STANDARD_HEADER_SHADOW')
    }
    $globalShadowRoot = Join-Path $wallpaperFixture (
        'components/app_bridge/include')
    [void](New-Item -ItemType Directory -Path $globalShadowRoot -Force)
    $globalShadowPath = Join-Path $globalShadowRoot 'stdint.h'
    Set-Content -LiteralPath $globalShadowPath `
        -Encoding utf8 -Value '#define GLOBAL_PROJECT_STDINT_SHADOW 1'
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture 'components/app/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "services/wallpaper/wallpaper_io_worker.c"
    INCLUDE_DIRS ".")
'@
    $globalShadowCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($globalShadowCodes -cnotcontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('missing:WORKER_GLOBAL_HEADER_SHADOW')
    }
    Remove-Item -LiteralPath $globalShadowPath -Force
    Remove-Item -LiteralPath (
        Join-Path $shadowIncludeRoot 'stdint.h') -Force
    Set-Content -LiteralPath (
        Join-Path $wallpaperFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
#define WORKER_HEADER wallpaper_frame_accessor.h
#include WORKER_HEADER
void worker(const event_t *event) {
    wallpaper_protocol_decode_control(
        event->frame, event->frame_length, &control);
    wallpaper_protocol_decode_data(
        event->frame, event->frame_length, &data);
}
'@
    $macroIncludeCodes = @(
        Test-WallpaperProductionEdges -ProjectRoot $wallpaperFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($macroIncludeCodes -cnotcontains 'WORKER_RAW_FRAME_PARSE') {
        $edgeFixtureFailures.Add('missing:WORKER_MACRO_INCLUDE')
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
