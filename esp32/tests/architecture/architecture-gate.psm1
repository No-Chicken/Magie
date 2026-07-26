Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function New-EEBadgeViolation {
    param(
        [Parameter(Mandatory = $true)][string]$Code,
        [Parameter(Mandatory = $true)][string]$Path,
        [string]$Message = ''
    )

    [pscustomobject]@{
        Code = $Code
        Path = $Path
        Message = $Message
    }
}

function Get-EEBadgeSourceFiles {
    param([Parameter(Mandatory = $true)][string]$Root)

    if (-not (Test-Path -LiteralPath $Root -PathType Container)) {
        return @()
    }

    @(
        Get-ChildItem -LiteralPath $Root -Recurse -File |
            Where-Object { $_.Extension -in @('.c', '.h', '.cpp', '.hpp') }
    )
}

function Get-EEBadgeComponentRegistration {
    param([Parameter(Mandatory = $true)][string]$CMakePath)

    if (-not (Test-Path -LiteralPath $CMakePath -PathType Leaf)) {
        return $null
    }

    $text = [IO.File]::ReadAllText(
        (Resolve-Path -LiteralPath $CMakePath), [Text.Encoding]::UTF8)
    $text = [regex]::Replace($text, '(?m)#.*$', '')
    $match = [regex]::Match(
        $text, '(?is)\bidf_component_register\s*\((?<body>.*?)\)')
    if (-not $match.Success) {
        return $null
    }

    $sectionNames = @(
        'SRCS',
        'SRC_DIRS',
        'EXCLUDE_SRCS',
        'INCLUDE_DIRS',
        'PRIV_INCLUDE_DIRS',
        'REQUIRES',
        'PRIV_REQUIRES',
        'LDFRAGMENTS',
        'EMBED_FILES',
        'EMBED_TXTFILES',
        'WHOLE_ARCHIVE'
    )
    $sections = @{}
    foreach ($name in $sectionNames) {
        $sections[$name] = [Collections.Generic.List[string]]::new()
    }

    $tokens = [regex]::Matches(
        $match.Groups['body'].Value, '"(?:[^"\\]|\\.)*"|[^\s]+')
    $current = $null
    foreach ($tokenMatch in $tokens) {
        $token = $tokenMatch.Value.Trim().Trim('"')
        if ($sectionNames -ccontains $token) {
            $current = $token
            continue
        }
        if ($null -ne $current -and $token.Length -gt 0) {
            $sections[$current].Add($token)
        }
    }

    [pscustomobject]@{
        Sources = @($sections['SRCS'])
        Requires = @($sections['REQUIRES']) + @($sections['PRIV_REQUIRES'])
    }
}

function Get-EEBadgeIncludeTargets {
    param([Parameter(Mandatory = $true)][IO.FileInfo]$File)

    $text = [IO.File]::ReadAllText($File.FullName, [Text.Encoding]::UTF8)
    @(
        foreach ($match in [regex]::Matches(
                $text, '(?m)^\s*#\s*include\s*[<"](?<target>[^>"]+)[>"]')) {
            $match.Groups['target'].Value
        }
    )
}

function Test-EEBadgeBranchName {
    [CmdletBinding()]
    param([Parameter(Mandatory = $true)][string]$BranchName)

    if ($BranchName -match '(?i)(^|[/._-])(codex|agents?)([/._-]|$)') {
        New-EEBadgeViolation -Code 'BRANCH_AUTOMATION_IDENTITY' `
            -Path $BranchName `
            -Message 'Development branch names must describe work, not automation identity.'
    }
}

function Test-EEBadgeProjectStructure {
    [CmdletBinding()]
    param([Parameter(Mandatory = $true)][string]$ProjectRoot)

    $root = [IO.Path]::GetFullPath($ProjectRoot)
    foreach ($required in @(
        'main',
        'components/app',
        'components/ui',
        'components/app_events',
        'components/bsp_eebadge',
        'components/esp_lcd_touch_cst9217'
    )) {
        $path = Join-Path $root $required
        if (-not (Test-Path -LiteralPath $path -PathType Container)) {
            New-EEBadgeViolation -Code 'MISSING_ARCHITECTURE_PATH' `
                -Path $path -Message "Missing required path: $required"
        }
    }

    foreach ($legacy in @('Core', 'BSP', 'Middlewares', 'User', 'power_pico')) {
        $path = Join-Path $root $legacy
        if (Test-Path -LiteralPath $path -PathType Container) {
            New-EEBadgeViolation -Code 'LEGACY_TOP_LEVEL_STRUCTURE' `
                -Path $path -Message "Legacy top-level directory is forbidden: $legacy"
        }
    }
}

function Test-EEBadgeLvglOwnership {
    [CmdletBinding()]
    param([Parameter(Mandatory = $true)][string]$ProjectRoot)

    foreach ($relativeRoot in @('main', 'components')) {
        $root = Join-Path $ProjectRoot $relativeRoot
        foreach ($file in @(Get-EEBadgeSourceFiles -Root $root)) {
            $text = [IO.File]::ReadAllText(
                $file.FullName, [Text.Encoding]::UTF8)
            if ($text -match '\blv_timer_handler\s*\(') {
                New-EEBadgeViolation -Code 'DEVICE_CALLS_LV_TIMER_HANDLER' `
                    -Path $file.FullName `
                    -Message 'The esp_lvgl_adapter task exclusively owns lv_timer_handler().'
            }
        }
    }
}

function Test-EEBadgeGenericStorageVocabulary {
    [CmdletBinding()]
    param([Parameter(Mandatory = $true)][string]$ProjectRoot)

    $storageRoot = Join-Path $ProjectRoot 'components/eebadge_storage'
    if (-not (Test-Path -LiteralPath $storageRoot -PathType Container)) {
        return
    }

    $forbiddenTerms = @(
        'wallpaper',
        'ble',
        'ui',
        'bsp',
        'business',
        'app',
        'application'
    )
    foreach ($file in @(Get-ChildItem -LiteralPath $storageRoot -Recurse -File)) {
        $text = [IO.File]::ReadAllText(
            $file.FullName, [Text.Encoding]::UTF8)
        foreach ($term in $forbiddenTerms) {
            if ($text -match "(?i)\b$([regex]::Escape($term))\b") {
                New-EEBadgeViolation `
                    -Code 'GENERIC_STORAGE_POLICY_TERM' `
                    -Path $file.FullName `
                    -Message $term
            }
        }
    }
}

function Test-EEBadgeComponentCMake {
    param(
        [Parameter(Mandatory = $true)][string]$ProjectRoot,
        [Parameter(Mandatory = $true)][string]$Component,
        [Parameter(Mandatory = $true)][hashtable]$ForbiddenDependencies
    )

    $componentRoot = if ($Component -eq 'main') {
        Join-Path $ProjectRoot 'main'
    } else {
        Join-Path $ProjectRoot "components/$Component"
    }
    $registration = Get-EEBadgeComponentRegistration -CMakePath (
        Join-Path $componentRoot 'CMakeLists.txt')
    if ($null -eq $registration) {
        return
    }

    foreach ($dependency in $registration.Requires) {
        foreach ($pattern in $ForbiddenDependencies.Keys) {
            if ($dependency -match $pattern) {
                New-EEBadgeViolation `
                    -Code $ForbiddenDependencies[$pattern] `
                    -Path (Join-Path $componentRoot 'CMakeLists.txt') `
                    -Message "$Component may not depend on $dependency"
                break
            }
        }
    }

    if ($Component -eq 'main') {
        foreach ($source in $registration.Sources) {
            if ($source -cne 'main.c') {
                New-EEBadgeViolation -Code 'MAIN_COMPILES_BUSINESS_SOURCE' `
                    -Path (Join-Path $componentRoot 'CMakeLists.txt') `
                    -Message "main may compile only main.c, found $source"
            }
        }
    }
}

function Test-EEBadgeComponentIncludes {
    param(
        [Parameter(Mandatory = $true)][string]$ProjectRoot,
        [Parameter(Mandatory = $true)][string]$Component
    )

    $componentRoot = Join-Path $ProjectRoot "components/$Component"
    foreach ($file in @(Get-EEBadgeSourceFiles -Root $componentRoot)) {
        foreach ($include in @(Get-EEBadgeIncludeTargets -File $file)) {
            switch ($Component) {
                'app' {
                    if ($include -match '(?i)(^|/)lvgl(?:\.h|/)') {
                        New-EEBadgeViolation -Code 'APP_INCLUDES_LVGL' `
                            -Path $file.FullName -Message $include
                    } elseif ($include -match '(?i)(bsp_eebadge|boards?/|board\.h)') {
                        New-EEBadgeViolation -Code 'APP_INCLUDES_BSP' `
                            -Path $file.FullName -Message $include
                    } elseif ($include -match '(?i)(^|/|\.\.)ui(?:\.h|/)') {
                        New-EEBadgeViolation -Code 'APP_INCLUDES_UI' `
                            -Path $file.FullName -Message $include
                    }
                }
                'ui' {
                    if ($include -match '(?i)(components?[/\\]app[/\\]|\.\.[/\\]app[/\\]|domain[/\\]|providers?[/\\])') {
                        New-EEBadgeViolation -Code 'UI_INCLUDES_APP_PRIVATE' `
                            -Path $file.FullName -Message $include
                    }
                }
                'app_events' {
                    if ($include -match '(?i)(bsp_eebadge|boards?/|board\.h)') {
                        New-EEBadgeViolation -Code 'EVENTS_INCLUDES_BSP' `
                            -Path $file.FullName -Message $include
                    } elseif ($include -match '(?i)(^|/)lvgl(?:\.h|/)') {
                        New-EEBadgeViolation -Code 'EVENTS_INCLUDES_LVGL' `
                            -Path $file.FullName -Message $include
                    } elseif ($include -match '(?i)(^|/)ui(?:\.h|/)') {
                        New-EEBadgeViolation -Code 'EVENTS_INCLUDES_UI' `
                            -Path $file.FullName -Message $include
                    }
                }
                'bsp_eebadge' {
                    if ($include -match '(?i)(^|/)ui(?:\.h|/)') {
                        New-EEBadgeViolation -Code 'BSP_INCLUDES_UI' `
                            -Path $file.FullName -Message $include
                    } elseif ($include -match '(?i)(^|/)app(?:\.h|/)') {
                        New-EEBadgeViolation -Code 'BSP_INCLUDES_APP' `
                            -Path $file.FullName -Message $include
                    }
                }
            }
        }
    }
}

function Test-EEBadgeArchitecture {
    [CmdletBinding()]
    param([Parameter(Mandatory = $true)][string]$ProjectRoot)

    $violations = [Collections.Generic.List[object]]::new()

    foreach ($violation in @(Test-EEBadgeProjectStructure -ProjectRoot $ProjectRoot)) {
        $violations.Add($violation)
    }

    $cmakeRules = @(
        @{
            Component = 'app'
            Forbidden = @{
                '^(ui)$' = 'APP_DEPENDS_ON_UI'
                '^(lvgl)$' = 'APP_DEPENDS_ON_LVGL'
                '^(bsp_eebadge)$' = 'APP_DEPENDS_ON_BSP'
            }
        },
        @{
            Component = 'ui'
            Forbidden = @{
                '^(app)$' = 'UI_DEPENDS_ON_APP'
            }
        },
        @{
            Component = 'app_events'
            Forbidden = @{
                '^(ui)$' = 'EVENTS_DEPENDS_ON_UI'
                '^(app)$' = 'EVENTS_DEPENDS_ON_APP'
                '^(bsp_eebadge)$' = 'EVENTS_DEPENDS_ON_BSP'
                '^(lvgl)$' = 'EVENTS_DEPENDS_ON_LVGL'
                '^(esp_timer)$' = 'EVENTS_DEPENDS_ON_NONLEAF_SERVICE'
            }
        },
        @{
            Component = 'bsp_eebadge'
            Forbidden = @{
                '^(ui)$' = 'BSP_DEPENDS_ON_UI'
                '^(app)$' = 'BSP_DEPENDS_ON_APP'
                '^(app_events)$' = 'BSP_DEPENDS_ON_EVENTS'
            }
        },
        @{
            Component = 'main'
            Forbidden = @{
                '^(?!ui$|app$|bsp_eebadge$|app_events$).+' = 'MAIN_DEPENDS_ON_FORBIDDEN_COMPONENT'
            }
        }
    )

    foreach ($rule in $cmakeRules) {
        foreach ($violation in @(
                Test-EEBadgeComponentCMake -ProjectRoot $ProjectRoot `
                    -Component $rule.Component `
                    -ForbiddenDependencies $rule.Forbidden)) {
            $violations.Add($violation)
        }
    }

    foreach ($component in @('app', 'ui', 'app_events', 'bsp_eebadge')) {
        foreach ($violation in @(
                Test-EEBadgeComponentIncludes -ProjectRoot $ProjectRoot `
                    -Component $component)) {
            $violations.Add($violation)
        }
    }

    foreach ($violation in @(
            Test-EEBadgeLvglOwnership -ProjectRoot $ProjectRoot)) {
        $violations.Add($violation)
    }

    foreach ($violation in @(
            Test-EEBadgeGenericStorageVocabulary -ProjectRoot $ProjectRoot)) {
        $violations.Add($violation)
    }

    $violations
}

Export-ModuleMember -Function @(
    'Test-EEBadgeArchitecture',
    'Test-EEBadgeBranchName',
    'Test-EEBadgeLvglOwnership',
    'Test-EEBadgeProjectStructure'
)
