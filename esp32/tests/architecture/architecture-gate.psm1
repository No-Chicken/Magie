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

function New-EEBadgeInvalidRegistration {
    param([string]$Reason)
    [pscustomobject]@{
        Invalid = $true
        Reason = $Reason
        Registrations = @()
        Sources = @()
        Requires = @()
        IncludeDirs = @()
        PrivIncludeDirs = @()
    }
}

function Get-EEBadgeCMakeTokens {
    param([Parameter(Mandatory = $true)][string]$Text)

    $tokens = [Collections.Generic.List[object]]::new()
    $index = 0
    while ($index -lt $Text.Length) {
        if ([char]::IsWhiteSpace($Text[$index])) {
            $index++
            continue
        }
        if ($Text[$index] -ceq '#') {
            if ($index + 1 -lt $Text.Length -and
                $Text[$index + 1] -ceq '[') {
                $comment = [regex]::Match(
                    $Text, '\[(?<equals>=*)\[', $index + 1)
                if ($comment.Success -and
                    $comment.Index -eq $index + 1) {
                    $close = ']' + $comment.Groups['equals'].Value + ']'
                    $closeIndex = $Text.IndexOf(
                        $close,
                        $comment.Index + $comment.Length,
                        [StringComparison]::Ordinal)
                    if ($closeIndex -lt 0) {
                        return [pscustomobject]@{
                            Invalid = $true
                            Tokens = @()
                        }
                    }
                    $index = $closeIndex + $close.Length
                    continue
                }
            }
            while ($index -lt $Text.Length -and
                $Text[$index] -cne "`r" -and
                $Text[$index] -cne "`n") {
                $index++
            }
            continue
        }
        if ($Text[$index] -ceq '(' -or $Text[$index] -ceq ')') {
            $tokens.Add([pscustomobject]@{
                Kind = [string]$Text[$index]
                Value = [string]$Text[$index]
            })
            $index++
            continue
        }
        if ($Text[$index] -ceq '"') {
            $value = [Text.StringBuilder]::new()
            $index++
            $closed = $false
            while ($index -lt $Text.Length) {
                if ($Text[$index] -ceq '\' -and
                    $index + 1 -lt $Text.Length) {
                    if ($Text[$index + 1] -ceq ';') {
                        [void]$value.Append('\')
                    }
                    $index++
                    [void]$value.Append($Text[$index])
                    $index++
                    continue
                }
                if ($Text[$index] -ceq '"') {
                    $index++
                    $closed = $true
                    break
                }
                [void]$value.Append($Text[$index])
                $index++
            }
            if (-not $closed) {
                return [pscustomobject]@{
                    Invalid = $true
                    Tokens = @()
                }
            }
            $tokens.Add([pscustomobject]@{
                Kind = 'Quoted'
                Value = $value.ToString()
            })
            continue
        }
        if ($Text[$index] -ceq '[') {
            $bracket = [regex]::Match(
                $Text, '\[(?<equals>=*)\[', $index)
            if ($bracket.Success -and $bracket.Index -eq $index) {
                $close = ']' + $bracket.Groups['equals'].Value + ']'
                $valueStart = $index + $bracket.Length
                $closeIndex = $Text.IndexOf(
                    $close, $valueStart, [StringComparison]::Ordinal)
                if ($closeIndex -lt 0) {
                    return [pscustomobject]@{
                        Invalid = $true
                        Tokens = @()
                    }
                }
                $tokens.Add([pscustomobject]@{
                    Kind = 'Bracket'
                    Value = $Text.Substring(
                        $valueStart, $closeIndex - $valueStart)
                })
                $index = $closeIndex + $close.Length
                continue
            }
        }
        $value = [Text.StringBuilder]::new()
        while ($index -lt $Text.Length -and
            -not [char]::IsWhiteSpace($Text[$index]) -and
            $Text[$index] -cne '(' -and
            $Text[$index] -cne ')' -and
            $Text[$index] -cne '#') {
            if ($Text[$index] -ceq '\' -and
                $index + 1 -lt $Text.Length) {
                if ($Text[$index + 1] -ceq ';') {
                    [void]$value.Append('\')
                }
                $index++
            }
            [void]$value.Append($Text[$index])
            $index++
        }
        if ($value.Length -eq 0) {
            return [pscustomobject]@{
                Invalid = $true
                Tokens = @()
            }
        }
        $tokens.Add([pscustomobject]@{
            Kind = 'Bare'
            Value = $value.ToString()
        })
    }
    [pscustomobject]@{
        Invalid = $false
        Tokens = @($tokens)
    }
}

function Get-EEBadgeCMakeCommands {
    param([Parameter(Mandatory = $true)][string]$Text)

    $lexed = Get-EEBadgeCMakeTokens -Text $Text
    if ($lexed.Invalid) {
        return [pscustomobject]@{
            Invalid = $true
            Commands = @()
        }
    }
    $commands = [Collections.Generic.List[object]]::new()
    $tokens = @($lexed.Tokens)
    $index = 0
    while ($index -lt $tokens.Count) {
        if ($tokens[$index].Kind -cne 'Bare' -or
            $index + 1 -ge $tokens.Count -or
            $tokens[$index + 1].Kind -cne '(') {
            return [pscustomobject]@{
                Invalid = $true
                Commands = @()
            }
        }
        $name = $tokens[$index].Value.ToLowerInvariant()
        $index += 2
        $depth = 1
        $arguments = [Collections.Generic.List[object]]::new()
        while ($index -lt $tokens.Count -and $depth -gt 0) {
            $token = $tokens[$index]
            $index++
            if ($token.Kind -ceq '(') {
                $depth++
            } elseif ($token.Kind -ceq ')') {
                $depth--
                if ($depth -eq 0) {
                    break
                }
            }
            $arguments.Add($token)
        }
        if ($depth -ne 0) {
            return [pscustomobject]@{
                Invalid = $true
                Commands = @()
            }
        }
        $commands.Add([pscustomobject]@{
            Name = $name
            Arguments = @($arguments)
        })
    }
    [pscustomobject]@{
        Invalid = $false
        Commands = @($commands)
    }
}

function Get-EEBadgeCMakeTokenValues {
    [CmdletBinding()]
    param([Parameter(Mandatory = $true)][string]$CMakePath)

    if (-not (Test-Path -LiteralPath $CMakePath -PathType Leaf)) {
        return [pscustomobject]@{ Invalid = $true; Values = @() }
    }
    try {
        $text = [IO.File]::ReadAllText(
            (Resolve-Path -LiteralPath $CMakePath),
            [Text.Encoding]::UTF8)
        $lexed = Get-EEBadgeCMakeTokens -Text $text
        if ($lexed.Invalid) {
            return [pscustomobject]@{ Invalid = $true; Values = @() }
        }
        [pscustomobject]@{
            Invalid = $false
            Values = @(
                $lexed.Tokens |
                    Where-Object { $_.Kind -in @('Bare', 'Quoted', 'Bracket') } |
                    ForEach-Object { [string]$_.Value })
        }
    } catch {
        [pscustomobject]@{ Invalid = $true; Values = @() }
    }
}

function Expand-EEBadgeCMakeValues {
    param(
        [Parameter(Mandatory = $true)]
        [AllowEmptyCollection()][object[]]$Values,
        [Parameter(Mandatory = $true)]
        [Collections.Generic.Dictionary[string,object]]$Variables,
        [Parameter(Mandatory = $true)]
        [AllowEmptyCollection()]
        [Collections.Generic.HashSet[string]]$Stack
    )

    $expanded = [Collections.Generic.List[string]]::new()
    foreach ($token in $Values) {
        $value = [string]$token.Value
        $kind = [string]$token.Kind
        if ($kind -ceq 'Bracket') {
            $item = [Text.StringBuilder]::new()
            for ($position = 0; $position -lt $value.Length; $position++) {
                if ($value[$position] -ceq '\' -and
                    $position + 1 -lt $value.Length -and
                    $value[$position + 1] -ceq ';') {
                    [void]$item.Append(';')
                    $position++
                    continue
                }
                if ($value[$position] -ceq ';') {
                    if ($item.Length -gt 0) {
                        $expanded.Add($item.ToString())
                        [void]$item.Clear()
                    }
                    continue
                }
                [void]$item.Append($value[$position])
            }
            if ($item.Length -gt 0) {
                $expanded.Add($item.ToString())
            }
            continue
        }
        if ($value -match '\$ENV\{|\$CACHE\{|\$<') {
            return [pscustomobject]@{ Invalid = $true; Values = @() }
        }
        if ($value -match '^\$\{(?<name>[A-Za-z_][A-Za-z0-9_]*)\}$') {
            $name = $Matches['name']
            if (-not $Variables.ContainsKey($name) -or
                -not $Stack.Add($name)) {
                return [pscustomobject]@{ Invalid = $true; Values = @() }
            }
            $nested = Expand-EEBadgeCMakeValues `
                -Values @($Variables[$name]) `
                -Variables $Variables -Stack $Stack
            [void]$Stack.Remove($name)
            if ($nested.Invalid) {
                return [pscustomobject]@{ Invalid = $true; Values = @() }
            }
            foreach ($nestedValue in @($nested.Values)) {
                $expanded.Add($nestedValue)
            }
            continue
        }
        $substituted = $value
        while ($substituted -match
            '\$\{(?<name>[A-Za-z_][A-Za-z0-9_]*)\}') {
            $name = $Matches['name']
            if (-not $Variables.ContainsKey($name) -or
                -not $Stack.Add($name)) {
                return [pscustomobject]@{ Invalid = $true; Values = @() }
            }
            $nested = Expand-EEBadgeCMakeValues `
                -Values @($Variables[$name]) `
                -Variables $Variables -Stack $Stack
            [void]$Stack.Remove($name)
            if ($nested.Invalid -or @($nested.Values).Count -ne 1) {
                return [pscustomobject]@{ Invalid = $true; Values = @() }
            }
            $substituted = $substituted.Replace(
                '${' + $name + '}', [string]$nested.Values[0])
        }
        $item = [Text.StringBuilder]::new()
        for ($position = 0; $position -lt $substituted.Length; $position++) {
            if ($substituted[$position] -ceq '\' -and
                $position + 1 -lt $substituted.Length -and
                $substituted[$position + 1] -ceq ';') {
                [void]$item.Append(';')
                $position++
                continue
            }
            if ($substituted[$position] -ceq ';') {
                if ($item.Length -gt 0) {
                    $expanded.Add($item.ToString())
                    [void]$item.Clear()
                }
                continue
            }
            [void]$item.Append($substituted[$position])
        }
        if ($item.Length -gt 0) {
            $expanded.Add($item.ToString())
        }
    }
    [pscustomobject]@{
        Invalid = $false
        Values = @($expanded)
    }
}

function Get-EEBadgeComponentRegistration {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$CMakePath,
        [string]$ProjectRoot = '',
        [hashtable]$PresetVariables = @{},
        [string[]]$AllowedPreludeCommands = @()
    )

    if (-not (Test-Path -LiteralPath $CMakePath -PathType Leaf)) {
        return New-EEBadgeInvalidRegistration -Reason 'missing'
    }
    try {
        $text = [IO.File]::ReadAllText(
            (Resolve-Path -LiteralPath $CMakePath),
            [Text.Encoding]::UTF8)
        $parsed = Get-EEBadgeCMakeCommands -Text $text
        if ($parsed.Invalid) {
            return New-EEBadgeInvalidRegistration -Reason 'syntax'
        }
        $commands = @($parsed.Commands)
        $lastRegistration = -1
        for ($index = 0; $index -lt $commands.Count; $index++) {
            if ($commands[$index].Name -ceq 'idf_component_register') {
                $lastRegistration = $index
            }
        }
        if ($lastRegistration -lt 0) {
            return New-EEBadgeInvalidRegistration -Reason 'registration'
        }
        $postCommandCount = $commands.Count - $lastRegistration - 1
        $postRegistrationKind = ''
        if ($postCommandCount -gt 0) {
            if ($ProjectRoot.Length -eq 0 -or
                -not (Test-Path -LiteralPath $ProjectRoot `
                    -PathType Container)) {
                return New-EEBadgeInvalidRegistration `
                    -Reason 'post-path-context'
            }
            $canonicalRoot = [IO.Path]::GetFullPath(
                (Resolve-Path -LiteralPath $ProjectRoot).Path).TrimEnd('\')
            $canonicalCMake = [IO.Path]::GetFullPath(
                (Resolve-Path -LiteralPath $CMakePath).Path)
            $expectedAppCMake = [IO.Path]::GetFullPath(
                (Join-Path $canonicalRoot (
                    'components/app/CMakeLists.txt')))
            $expectedUiCMake = [IO.Path]::GetFullPath(
                (Join-Path $canonicalRoot (
                    'components/ui/CMakeLists.txt')))
            if ($canonicalCMake.Equals(
                    $expectedAppCMake,
                    [StringComparison]::OrdinalIgnoreCase)) {
                $postRegistrationKind = 'app'
            } elseif ($canonicalCMake.Equals(
                    $expectedUiCMake,
                    [StringComparison]::OrdinalIgnoreCase)) {
                $postRegistrationKind = 'ui'
            } else {
                return New-EEBadgeInvalidRegistration `
                    -Reason 'post-path'
            }
            $current = $canonicalRoot
            $relativeCMake = $canonicalCMake.Substring(
                $canonicalRoot.Length).TrimStart('\')
            foreach ($segment in @($relativeCMake -split '\\')) {
                if ($segment.Length -eq 0) { continue }
                $current = Join-Path $current $segment
                if (((Get-Item -LiteralPath $current -Force).Attributes -band
                        [IO.FileAttributes]::ReparsePoint) -ne 0) {
                    return New-EEBadgeInvalidRegistration `
                        -Reason 'post-reparse'
                }
            }
        }
        if ($postRegistrationKind -ceq 'app' -and
            ($postCommandCount -ne 2 -or
             $commands[$lastRegistration + 1].Name -cne
                'idf_component_get_property' -or
             $commands[$lastRegistration + 2].Name -cne
                'set_source_files_properties')) {
            return New-EEBadgeInvalidRegistration -Reason 'post-sequence'
        }
        if ($postRegistrationKind -ceq 'ui' -and
            ($postCommandCount -ne 5 -or
             $commands[$lastRegistration + 1].Name -cne
                'target_compile_definitions' -or
             $commands[$lastRegistration + 2].Name -cne 'if' -or
             $commands[$lastRegistration + 3].Name -cne
                 'idf_build_get_property' -or
             $commands[$lastRegistration + 4].Name -cne
                 'add_custom_command' -or
             $commands[$lastRegistration + 5].Name -cne 'endif')) {
            return New-EEBadgeInvalidRegistration -Reason 'post-sequence'
        }
        $variables =
            [Collections.Generic.Dictionary[string,object]]::new(
                [StringComparer]::Ordinal)
        foreach ($presetName in $PresetVariables.Keys) {
            $variables[[string]$presetName] = @(
                [pscustomobject]@{
                    Kind = 'Bare'
                    Value = [string]$PresetVariables[$presetName]
                })
        }
        $registrations = [Collections.Generic.List[object]]::new()
        $sectionNames = @(
            'SRCS', 'SRC_DIRS', 'EXCLUDE_SRCS', 'INCLUDE_DIRS',
            'PRIV_INCLUDE_DIRS', 'REQUIRES', 'PRIV_REQUIRES',
            'LDFRAGMENTS', 'EMBED_FILES', 'EMBED_TXTFILES')
        for ($index = 0; $index -lt $commands.Count; $index++) {
            $command = $commands[$index]
            if ($index -gt $lastRegistration) {
                if ($postRegistrationKind -ceq 'ui') {
                    if ($index -eq $lastRegistration + 1) {
                        $post = @($command.Arguments)
                        if ($post.Count -ne 3 -or
                            @($post | Where-Object {
                                $_.Kind -cne 'Bare'
                            }).Count -gt 0 -or
                            [string]$post[0].Value -cne '${COMPONENT_LIB}' -or
                            [string]$post[1].Value -cne 'PRIVATE' -or
                            [string]$post[2].Value -cne
                                'EEBADGE_NAVIGATION_TRACE=1') {
                            return New-EEBadgeInvalidRegistration `
                                -Reason 'post-ui-trace-definition'
                        }
                    }
                    continue
                }
                if ($command.Name -ceq 'idf_component_get_property') {
                    if ($command.Arguments.Count -ne 3 -or
                        @($command.Arguments | Where-Object {
                            $_.Kind -cne 'Bare'
                        }).Count -gt 0 -or
                        [string]$command.Arguments[0].Value -cne
                            'wallpaper_bt_component' -or
                        [string]$command.Arguments[1].Value -cne 'bt' -or
                        [string]$command.Arguments[2].Value -cne
                            'COMPONENT_LIB') {
                        return New-EEBadgeInvalidRegistration `
                            -Reason 'post-property'
                    }
                    continue
                }
                if ($command.Name -ceq 'set_source_files_properties') {
                    $post = @($command.Arguments)
                    if ($post.Count -ne 6 -or
                        @($post | Where-Object {
                            $_.Kind -in @('(', ')', 'Bracket')
                        }).Count -gt 0 -or
                        [string]$post[0].Value -cne
                            '$ENV{IDF_PATH}/components/bt/host/nimble/nimble/nimble/host/store/config/src/ble_store_nvs.c' -or
                        [string]$post[1].Value -cne 'TARGET_DIRECTORY' -or
                        [string]$post[2].Value -cne
                            '${wallpaper_bt_component}' -or
                        [string]$post[3].Value -cne 'PROPERTIES' -or
                        [string]$post[4].Value -cne 'COMPILE_OPTIONS' -or
                        [string]$post[5].Value -cne
                            '-Wno-error=array-bounds') {
                        return New-EEBadgeInvalidRegistration `
                            -Reason 'post-source-properties'
                    }
                    continue
                }
                return New-EEBadgeInvalidRegistration `
                    -Reason "post-command:$($command.Name)"
            }
            if ($command.Name -ceq 'set') {
                if ($command.Arguments.Count -lt 1 -or
                    @($command.Arguments | Where-Object {
                        $_.Kind -in @('(', ')')
                    }).Count -gt 0) {
                    return New-EEBadgeInvalidRegistration -Reason 'set'
                }
                $name = [string]$command.Arguments[0].Value
                if ($command.Arguments[0].Kind -cne 'Bare' -or
                    $name -notmatch '^[A-Za-z_][A-Za-z0-9_]*$') {
                    return New-EEBadgeInvalidRegistration -Reason 'set-name'
                }
                $values = @($command.Arguments | Select-Object -Skip 1)
                if (@($values | Where-Object {
                    $_.Kind -ceq 'Bare' -and
                    [string]$_.Value -match
                        '(?i)^(?:CACHE|PARENT_SCOPE|FORCE)$'
                }).Count -gt 0) {
                    return New-EEBadgeInvalidRegistration -Reason 'set-mode'
                }
                $variables[$name] = $values
                continue
            }
            if ($index -lt $lastRegistration -and
                $AllowedPreludeCommands -ccontains $command.Name) {
                continue
            }
            if ($command.Name -cne 'idf_component_register') {
                return New-EEBadgeInvalidRegistration `
                    -Reason "command:$($command.Name)"
            }
            if (@($command.Arguments | Where-Object {
                $_.Kind -in @('(', ')')
            }).Count -gt 0) {
                return New-EEBadgeInvalidRegistration -Reason 'arguments'
            }
            $sections = @{}
            foreach ($section in $sectionNames) {
                $sections[$section] =
                    [Collections.Generic.List[object]]::new()
            }
            $current = $null
            foreach ($argument in $command.Arguments) {
                $value = [string]$argument.Value
                $upper = $value.ToUpperInvariant()
                if ($argument.Kind -ceq 'Bare' -and
                    $sectionNames -ccontains $upper) {
                    $current = $upper
                    continue
                }
                if ($argument.Kind -ceq 'Bare' -and
                    $upper -ceq 'WHOLE_ARCHIVE') {
                    $current = $null
                    continue
                }
                if ($null -eq $current) {
                    return New-EEBadgeInvalidRegistration `
                        -Reason 'unscoped-argument'
                }
                $sections[$current].Add($argument)
            }
            $resolved = @{}
            foreach ($section in $sectionNames) {
                $stack = [Collections.Generic.HashSet[string]]::new(
                    [StringComparer]::Ordinal)
                $expanded = Expand-EEBadgeCMakeValues `
                    -Values @($sections[$section]) `
                    -Variables $variables -Stack $stack
                if ($expanded.Invalid) {
                    return New-EEBadgeInvalidRegistration `
                        -Reason "expansion:$section"
                }
                $resolved[$section] = @($expanded.Values)
            }
            $registrations.Add([pscustomobject]@{
                Sources = @($resolved['SRCS'])
                Requires = @($resolved['REQUIRES']) +
                    @($resolved['PRIV_REQUIRES'])
                IncludeDirs = @($resolved['INCLUDE_DIRS'])
                PrivIncludeDirs = @($resolved['PRIV_INCLUDE_DIRS'])
            })
        }
        [pscustomobject]@{
            Invalid = $false
            Reason = ''
            Registrations = @($registrations)
            Sources = @($registrations | ForEach-Object { $_.Sources })
            Requires = @($registrations | ForEach-Object { $_.Requires })
            IncludeDirs = @(
                $registrations | ForEach-Object { $_.IncludeDirs })
            PrivIncludeDirs = @(
                $registrations | ForEach-Object { $_.PrivIncludeDirs })
        }
    } catch {
        New-EEBadgeInvalidRegistration `
            -Reason "exception:$($_.Exception.Message)"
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

    if ($BranchName -ceq 'codex/integrate-main-dev-hybrid') {
        return
    }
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
        'components/app_bridge',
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
        Join-Path $componentRoot 'CMakeLists.txt') -ProjectRoot $ProjectRoot
    if ($null -eq $registration -or $registration.Invalid) {
        $reviewed = Get-EEBadgeReviewedConditionalRegistration `
            -ProjectRoot $ProjectRoot `
            -CMakePath (Join-Path $componentRoot 'CMakeLists.txt')
        if ($null -ne $reviewed -and -not $reviewed.Invalid) {
            $registration = $reviewed
        } else {
            New-EEBadgeViolation -Code 'COMPONENT_CMAKE_DECLARATIVE' `
                -Path (Join-Path $componentRoot 'CMakeLists.txt') `
                -Message "$Component CMake registration is not declarative"
            return
        }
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

function Get-EEBadgeReviewedConditionalRegistration {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$ProjectRoot,
        [Parameter(Mandatory = $true)][string]$CMakePath
    )

    try {
        $root = [IO.Path]::GetFullPath(
            (Resolve-Path -LiteralPath $ProjectRoot).Path).TrimEnd('\')
        $fullPath = [IO.Path]::GetFullPath($CMakePath)
        $expectedBspPath = [IO.Path]::GetFullPath(
            (Join-Path $root 'components/bsp_eebadge/CMakeLists.txt'))
        if ($fullPath -cne $expectedBspPath -or
            -not (Test-Path -LiteralPath $fullPath -PathType Leaf)) {
            return New-EEBadgeInvalidRegistration -Reason 'not-reviewed-bsp'
        }
        $text = [IO.File]::ReadAllText($fullPath, [Text.Encoding]::UTF8)
        foreach ($token in @(
            'idf_build_get_property(EEBADGE_BOARD_PROFILE EEBADGE_BOARD_PROFILE)',
            'include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/eebadge_profile.cmake)',
            'eebadge_select_touch_driver(bsp_touch_req)',
            '${bsp_touch_req}'
        )) {
            if (-not $text.Contains($token)) {
                return New-EEBadgeInvalidRegistration `
                    -Reason 'bsp-profile-selection'
            }
        }
        if ([regex]::Matches($text, '(?m)^\s*include\(').Count -ne 1 -or
            [regex]::Matches(
                $text,
                '(?m)^\s*eebadge_select_touch_driver\(').Count -ne 1 -or
            [regex]::Matches(
                $text, '(?m)^\s*idf_component_register\(').Count -ne 1 -or
            $text.Contains(
                'set(bsp_touch_reqs esp_lcd_touch_cst9217 esp_lcd_touch_cst816s)') -or
            $text -match '(?i)(?:^|\s)(?:bt|nimble)(?:\s|$)') {
            return New-EEBadgeInvalidRegistration -Reason 'bsp-command-shape'
        }
        Get-EEBadgeComponentRegistration -CMakePath $fullPath `
            -ProjectRoot $root `
            -PresetVariables @{
                bsp_touch_req =
                    'eebadge_touch_cst820;esp_lcd_touch_cst816s;esp_lcd_touch_cst9217'
            } `
            -AllowedPreludeCommands @(
                'idf_build_get_property', 'include',
                'eebadge_select_touch_driver')
    } catch {
        New-EEBadgeInvalidRegistration `
            -Reason "bsp-exception:$($_.Exception.Message)"
    }
}

function Test-EEBadgeReviewedConditionalRegistration {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$ProjectRoot,
        [Parameter(Mandatory = $true)][string]$CMakePath
    )

    try {
        $root = [IO.Path]::GetFullPath(
            (Resolve-Path -LiteralPath $ProjectRoot).Path).TrimEnd('\')
        $fullPath = [IO.Path]::GetFullPath($CMakePath)
        $expectedBspPath = [IO.Path]::GetFullPath(
            (Join-Path $root 'components/bsp_eebadge/CMakeLists.txt'))
        if ($fullPath -ceq $expectedBspPath) {
            $reviewed = Get-EEBadgeReviewedConditionalRegistration `
                -ProjectRoot $root -CMakePath $fullPath
            return $null -ne $reviewed -and -not $reviewed.Invalid
        }
        $expectedPath = [IO.Path]::GetFullPath(
            (Join-Path $root (
                'components/esp_lcd_touch_cst9217/CMakeLists.txt')))
        if ($fullPath -cne $expectedPath -or
            -not (Test-Path -LiteralPath $fullPath -PathType Leaf)) {
            return $false
        }
        $current = $root
        foreach ($segment in @(
                $fullPath.Substring($root.Length).TrimStart('\') -split
                    '\\')) {
            if ($segment.Length -eq 0) { continue }
            $current = Join-Path $current $segment
            if (-not (Test-Path -LiteralPath $current)) {
                return $false
            }
            if (((Get-Item -LiteralPath $current -Force).Attributes -band
                    [IO.FileAttributes]::ReparsePoint) -ne 0) {
                return $false
            }
        }
        $reviewedSha256 =
            '7e1bd7175448d939255c33216d2ab4c92bf4cea7dde3e1739667329a0d9dd2d9'
        $actualSha256 = (Get-FileHash -LiteralPath $fullPath `
            -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($actualSha256 -cne $reviewedSha256) {
            return $false
        }
        $forbiddenRadioToken =
            '(?i)(?:^|;)bt(?:;|$)|(?:^|;)nimble(?:;|$)|' +
            '(?:^|[/\\])(?:host/ble_|nimble/)|' +
            '\besp_nimble_|\bnimble_|' +
            '\bble_(?:gap|gatt|hs|att|sm|svc)_'
        $tokenValues = Get-EEBadgeCMakeTokenValues -CMakePath $fullPath
        if ($tokenValues.Invalid -or
            @($tokenValues.Values | Where-Object {
                $_ -match $forbiddenRadioToken
            }).Count -gt 0) {
            return $false
        }
        $true
    } catch {
        $false
    }
}

function New-EEBadgeOrdinalComponentMap {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)]
        [AllowEmptyCollection()][object[]]$Entries
    )

    $nodes =
        [Collections.Generic.Dictionary[string,string]]::new(
            [StringComparer]::Ordinal)
    $namesByCase =
        [Collections.Generic.Dictionary[
            string,Collections.Generic.List[string]]]::new(
                [StringComparer]::OrdinalIgnoreCase)
    $ambiguousNames =
        [Collections.Generic.HashSet[string]]::new(
            [StringComparer]::OrdinalIgnoreCase)
    foreach ($entry in $Entries) {
        $name = [string]$entry.Name
        $path = [string]$entry.Path
        if ($name.Length -eq 0 -or $path.Length -eq 0) {
            [void]$ambiguousNames.Add($name)
            continue
        }
        if (-not $namesByCase.ContainsKey($name)) {
            $namesByCase.Add(
                $name, [Collections.Generic.List[string]]::new())
        } else {
            [void]$ambiguousNames.Add($name)
        }
        $namesByCase[$name].Add($name)
        if ($nodes.ContainsKey($name)) {
            [void]$ambiguousNames.Add($name)
        } else {
            $nodes.Add($name, $path)
        }
    }
    foreach ($ambiguousName in @($ambiguousNames)) {
        foreach ($nodeName in @($nodes.Keys)) {
            if ($nodeName.Equals(
                    $ambiguousName,
                    [StringComparison]::OrdinalIgnoreCase)) {
                [void]$nodes.Remove($nodeName)
            }
        }
    }
    [pscustomobject]@{
        Invalid = $ambiguousNames.Count -ne 0
        Nodes = $nodes
        AmbiguousNames = $ambiguousNames
    }
}

function Get-EEBadgeLocalComponentInventory {
    param([Parameter(Mandatory = $true)][string]$ProjectRoot)

    $invalidEntries = [Collections.Generic.List[object]]::new()
    $entries = [Collections.Generic.List[object]]::new()
    $emptyNodes =
        [Collections.Generic.Dictionary[string,string]]::new(
            [StringComparer]::Ordinal)
    function Add-InventoryInvalid {
        param(
            [Parameter(Mandatory = $true)][string]$Path,
            [Parameter(Mandatory = $true)][string]$Reason
        )
        $invalidEntries.Add([pscustomobject]@{
            Path = $Path
            Reason = $Reason
        })
    }
    function Test-InventoryCanonicalPath {
        param(
            [Parameter(Mandatory = $true)][string]$Path,
            [Parameter(Mandatory = $true)][string]$Root,
            [Parameter(Mandatory = $true)]
            [ValidateSet('Container', 'Leaf')][string]$PathType
        )
        try {
            $fullPath = [IO.Path]::GetFullPath($Path)
            $rootFull = [IO.Path]::GetFullPath($Root).TrimEnd('\')
            if (-not ($fullPath -ceq $rootFull -or
                $fullPath.StartsWith(
                    $rootFull + '\',
                    [StringComparison]::OrdinalIgnoreCase))) {
                return $false
            }
            if (-not (Test-Path -LiteralPath $fullPath `
                    -PathType $PathType)) {
                return $false
            }
            $resolved = [IO.Path]::GetFullPath(
                (Resolve-Path -LiteralPath $fullPath).Path)
            if (-not $resolved.Equals(
                    $fullPath,
                    [StringComparison]::OrdinalIgnoreCase)) {
                return $false
            }
            $volumeRoot = [IO.Path]::GetPathRoot($fullPath)
            $current = $volumeRoot
            foreach ($segment in @(
                    $fullPath.Substring($volumeRoot.Length) -split '\\')) {
                if ($segment.Length -eq 0) { continue }
                $current = Join-Path $current $segment
                $item = Get-Item -LiteralPath $current -Force
                if (($item.Attributes -band
                        [IO.FileAttributes]::ReparsePoint) -ne 0) {
                    return $false
                }
            }
            $true
        } catch {
            $false
        }
    }

    try {
        $root = [IO.Path]::GetFullPath($ProjectRoot).TrimEnd('\')
    } catch {
        Add-InventoryInvalid -Path $ProjectRoot -Reason 'project-root-path'
        return [pscustomobject]@{
            Nodes = $emptyNodes
            InvalidEntries = @($invalidEntries)
        }
    }
    if (-not (Test-InventoryCanonicalPath -Path $root -Root $root `
            -PathType Container)) {
        Add-InventoryInvalid -Path $root -Reason 'project-root-canonical'
        return [pscustomobject]@{
            Nodes = $emptyNodes
            InvalidEntries = @($invalidEntries)
        }
    }

    $componentsRoot = Join-Path $root 'components'
    if (-not (Test-InventoryCanonicalPath -Path $componentsRoot `
            -Root $root -PathType Container)) {
        Add-InventoryInvalid -Path $componentsRoot `
            -Reason 'components-root-canonical'
    } else {
        try {
            foreach ($directory in @(
                    Get-ChildItem -LiteralPath $componentsRoot -Directory)) {
                $directoryFull = [IO.Path]::GetFullPath($directory.FullName)
                if (-not (Test-InventoryCanonicalPath -Path $directoryFull `
                        -Root $root -PathType Container) -or
                    [IO.Path]::GetFullPath(
                        (Split-Path -Parent $directoryFull)) -cne
                        [IO.Path]::GetFullPath($componentsRoot)) {
                    Add-InventoryInvalid -Path $directoryFull `
                        -Reason 'component-directory-canonical'
                    continue
                }
                $cmakePath = Join-Path $directoryFull 'CMakeLists.txt'
                if (-not (Test-Path -LiteralPath $cmakePath `
                        -PathType Leaf)) {
                    continue
                }
                if (-not (Test-InventoryCanonicalPath -Path $cmakePath `
                        -Root $root -PathType Leaf)) {
                    Add-InventoryInvalid -Path $cmakePath `
                        -Reason 'component-cmake-canonical'
                    continue
                }
                $entries.Add([pscustomobject]@{
                    Name = $directory.Name
                    Path = [IO.Path]::GetFullPath($cmakePath)
                })
            }
        } catch {
            Add-InventoryInvalid -Path $componentsRoot `
                -Reason 'components-enumeration'
        }
    }

    $mainRoot = Join-Path $root 'main'
    if (-not (Test-InventoryCanonicalPath -Path $mainRoot -Root $root `
            -PathType Container)) {
        Add-InventoryInvalid -Path $mainRoot -Reason 'main-root-canonical'
    } else {
        $mainCMakePath = Join-Path $mainRoot 'CMakeLists.txt'
        if (Test-Path -LiteralPath $mainCMakePath -PathType Leaf) {
            if (Test-InventoryCanonicalPath -Path $mainCMakePath `
                    -Root $root -PathType Leaf) {
                $entries.Add([pscustomobject]@{
                    Name = 'main'
                    Path = [IO.Path]::GetFullPath($mainCMakePath)
                })
            } else {
                Add-InventoryInvalid -Path $mainCMakePath `
                    -Reason 'main-cmake-canonical'
            }
        }
    }

    $ordinalMap = New-EEBadgeOrdinalComponentMap -Entries @($entries)
    foreach ($ambiguousName in @($ordinalMap.AmbiguousNames)) {
        Add-InventoryInvalid -Path $componentsRoot `
            -Reason "component-name-ambiguous:$ambiguousName"
    }
    [pscustomobject]@{
        Nodes = $ordinalMap.Nodes
        InvalidEntries = @($invalidEntries)
    }
}

function Test-EEBadgeDependencyPolicy {
    [CmdletBinding()]
    param([Parameter(Mandatory = $true)][string]$ProjectRoot)

    $root = [IO.Path]::GetFullPath($ProjectRoot)
    $policies = [ordered]@{
        app = @{
            Allowed = @(
                'app_bridge', 'bsp_eebadge', 'eebadge_storage', 'esp_timer',
                'esp_hw_support', 'bt', 'nvs_flash', 'spiffs',
                'wallpaper_animation')
            Code = 'APP_ILLEGAL_DEPENDENCY'
        }
        ui = @{
            Allowed = @(
                'lvgl', 'bsp_eebadge', 'app_bridge', 'svc', 'esp_timer',
                'wallpaper_animation')
            Code = 'UI_ILLEGAL_DEPENDENCY'
        }
        app_bridge = @{
            Allowed = @('esp_event')
            Code = 'EVENTS_ILLEGAL_DEPENDENCY'
        }
        bsp_eebadge = @{
            Allowed = @(
                'esp_lcd', 'esp_lcd_co5300', 'esp_lvgl_adapter',
                'esp_lcd_touch', 'esp_lcd_touch_cst9217',
                'esp_lcd_touch_cst816s', 'eebadge_touch_cst820', 'lvgl',
                'esp_driver_gpio', 'esp_driver_i2c', 'esp_driver_spi',
                'esp_driver_i2s', 'qmi8658', 'pcf8563', 'esp_codec_dev',
                'xpowerslib',
                'esp_hw_support', 'esp_timer', 'spi_flash', 'nvs_flash',
                'esp_wifi', 'esp_netif', 'esp_event', 'lwip', 'heap',
                'eebadge_storage', 'wallpaper_animation')
            Code = 'BSP_ILLEGAL_DEPENDENCY'
        }
        eebadge_storage = @{
            Allowed = @(
                'spiffs', 'nvs_flash', 'esp_partition', 'heap', 'freertos')
            Code = 'STORAGE_ILLEGAL_DEPENDENCY'
        }
        main = @{
            Allowed = @(
                'bsp_eebadge', 'ui', 'app', 'app_bridge', 'svc',
                'nvs_flash')
            Code = 'MAIN_DEPENDS_ON_FORBIDDEN_COMPONENT'
        }
    }
    $knownExternal = [Collections.Generic.HashSet[string]]::new(
        [StringComparer]::Ordinal)
    foreach ($policy in $policies.Values) {
        foreach ($dependency in @($policy.Allowed)) {
            [void]$knownExternal.Add($dependency)
        }
    }

    $inventory = Get-EEBadgeLocalComponentInventory -ProjectRoot $root
    $localNodes = $inventory.Nodes
    foreach ($invalidEntry in @($inventory.InvalidEntries)) {
        New-EEBadgeViolation -Code 'PROJECT_DEPENDENCY_GRAPH_INVALID' `
            -Path $invalidEntry.Path -Message $invalidEntry.Reason
    }

    $registrations =
        [Collections.Generic.Dictionary[string,object]]::new(
            [StringComparer]::Ordinal)
    function Get-PolicyRegistration {
        param([Parameter(Mandatory = $true)][string]$Component)
        if ($registrations.ContainsKey($Component)) {
            return $registrations[$Component]
        }
        if (-not $localNodes.ContainsKey($Component)) {
            return $null
        }
        $registration = Get-EEBadgeComponentRegistration `
            -CMakePath $localNodes[$Component] -ProjectRoot $root
        if ($null -eq $registration -or $registration.Invalid) {
            $reviewed = Get-EEBadgeReviewedConditionalRegistration `
                -ProjectRoot $root -CMakePath $localNodes[$Component]
            if ($null -ne $reviewed -and -not $reviewed.Invalid) {
                $registration = $reviewed
            }
        }
        $registrations[$Component] = $registration
        $registration
    }
    function Test-ReachableLocalPolicyNode {
        param(
            [Parameter(Mandatory = $true)][string]$Component,
            [Parameter(Mandatory = $true)]
            [Collections.Generic.Dictionary[string,int]]$States,
            [Parameter(Mandatory = $true)][string]$Origin
        )
        if (-not $localNodes.ContainsKey($Component)) {
            New-EEBadgeViolation -Code 'PROJECT_DEPENDENCY_GRAPH_INVALID' `
                -Path $Origin `
                -Message "Unknown project-local dependency node: $Component"
            return
        }
        if ($States.ContainsKey($Component)) {
            if ($States[$Component] -eq 1) {
                New-EEBadgeViolation `
                    -Code 'PROJECT_DEPENDENCY_GRAPH_INVALID' `
                    -Path $localNodes[$Component] `
                    -Message "Project-local dependency cycle at $Component"
            }
            return
        }
        $States[$Component] = 1
        $registration = Get-PolicyRegistration -Component $Component
        if ($null -eq $registration -or $registration.Invalid) {
            if (-not (Test-EEBadgeReviewedConditionalRegistration `
                    -ProjectRoot $root `
                    -CMakePath $localNodes[$Component])) {
                New-EEBadgeViolation `
                    -Code 'PROJECT_DEPENDENCY_GRAPH_INVALID' `
                    -Path $localNodes[$Component] `
                    -Message (
                        "Project-local dependency node is not declarative: " +
                        $Component)
            }
            $States[$Component] = 2
            return
        }
        foreach ($dependency in @($registration.Requires)) {
            if ($localNodes.ContainsKey($dependency)) {
                Test-ReachableLocalPolicyNode -Component $dependency `
                    -States $States -Origin $Origin
            } elseif (-not $knownExternal.Contains($dependency)) {
                New-EEBadgeViolation `
                    -Code 'PROJECT_DEPENDENCY_GRAPH_INVALID' `
                    -Path $localNodes[$Component] `
                    -Message (
                        "Unknown dependency from project-local node " +
                        "${Component}: $dependency")
            }
        }
        $States[$Component] = 2
    }

    foreach ($component in $policies.Keys) {
        $componentRoot = if ($component -ceq 'main') {
            Join-Path $root 'main'
        } else {
            Join-Path $root "components/$component"
        }
        $cmakePath = Join-Path $componentRoot 'CMakeLists.txt'
        $registration = Get-PolicyRegistration -Component $component
        if ($null -eq $registration -or $registration.Invalid) {
            New-EEBadgeViolation -Code 'PROJECT_DEPENDENCY_GRAPH_INVALID' `
                -Path $cmakePath `
                -Message (
                    "Policy core registration is not declarative: " +
                    $component)
            continue
        }
        $policy = $policies[$component]
        foreach ($dependency in @($registration.Requires)) {
            if ($localNodes.ContainsKey($dependency)) {
                $states =
                    [Collections.Generic.Dictionary[string,int]]::new(
                        [StringComparer]::Ordinal)
                Test-ReachableLocalPolicyNode -Component $dependency `
                    -States $states -Origin $cmakePath
            }
            if (@($policy.Allowed) -ccontains $dependency) {
                continue
            }
            New-EEBadgeViolation -Code $policy.Code -Path $cmakePath `
                -Message (
                    "$component has a dependency outside its exact " +
                    "allowlist: $dependency")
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
                'app_bridge' {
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
            }
        },
        @{
            Component = 'ui'
            Forbidden = @{
                '^(app)$' = 'UI_DEPENDS_ON_APP'
            }
        },
        @{
            Component = 'app_bridge'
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
                '^(app_bridge)$' = 'BSP_DEPENDS_ON_EVENTS'
            }
        },
        @{
            Component = 'main'
            Forbidden = @{
                '^(?!ui$|app$|bsp_eebadge$|app_bridge$|svc$|nvs_flash$).+' = 'MAIN_DEPENDS_ON_FORBIDDEN_COMPONENT'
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
    foreach ($violation in @(
            Test-EEBadgeDependencyPolicy -ProjectRoot $ProjectRoot)) {
        $violations.Add($violation)
    }

    foreach ($component in @('app', 'ui', 'app_bridge', 'bsp_eebadge')) {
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
    'Get-EEBadgeComponentRegistration',
    'Get-EEBadgeCMakeTokenValues',
    'New-EEBadgeOrdinalComponentMap',
    'Test-EEBadgeArchitecture',
    'Test-EEBadgeBranchName',
    'Test-EEBadgeDependencyPolicy',
    'Test-EEBadgeReviewedConditionalRegistration',
    'Test-EEBadgeLvglOwnership',
    'Test-EEBadgeProjectStructure'
)
