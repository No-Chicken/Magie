# Historical audit: original path tests/architecture/project-structure.test.ps1; retired 2026-09-06.
throw 'RETIRED_LAUNCHER_AUDIT: this historical audit requires deleted Launcher UI. Use tests/run-tests.ps1 -Suite all for the current product.'

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path $PSScriptRoot 'architecture-gate.psm1') -Force

function Test-WallpaperRuntimeContracts {
    param([Parameter(Mandatory = $true)][string]$ProjectRoot)

    $violations = [Collections.Generic.List[object]]::new()
    function Add-RuntimeViolation {
        param(
            [Parameter(Mandatory = $true)][string]$Code,
            [Parameter(Mandatory = $true)][string]$Path
        )
        $violations.Add([pscustomobject]@{
            Code = $Code
            Path = $Path
        })
    }
    function Read-RuntimeFile {
        param([Parameter(Mandatory = $true)][string]$Path)
        if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
            return ''
        }
        [IO.File]::ReadAllText($Path, [Text.Encoding]::UTF8)
    }
    function Get-CRuntimeCode {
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
    function Get-CExecutableBodyCode {
        param(
            [Parameter(Mandatory = $true)]
            [AllowEmptyString()][string]$Text
        )
        $code = Get-CRuntimeCode -Text $Text
        $output = [Text.StringBuilder]::new()
        $braceDepth = 0
        foreach ($character in $code.ToCharArray()) {
            if ($character -ceq '{') {
                $braceDepth++
                [void]$output.Append(' ')
                continue
            }
            if ($character -ceq '}') {
                if ($braceDepth -gt 0) { $braceDepth-- }
                [void]$output.Append(' ')
                continue
            }
            if ($braceDepth -gt 0) {
                [void]$output.Append($character)
            } elseif ($character -ceq "`r" -or $character -ceq "`n") {
                [void]$output.Append($character)
            } else {
                [void]$output.Append(' ')
            }
        }
        $output.ToString()
    }
    function Test-CIdentifier {
        param([Parameter(Mandatory = $true)][string]$Token)
        $Token -match '^[A-Za-z_][A-Za-z0-9_]*$'
    }
    function Get-CTokenSlice {
        param(
            [Parameter(Mandatory = $true)][object[]]$Tokens,
            [Parameter(Mandatory = $true)][int]$Start,
            [Parameter(Mandatory = $true)][int]$EndExclusive
        )
        if ($EndExclusive -le $Start) {
            return @()
        }
        @($Tokens[$Start..($EndExclusive - 1)])
    }
    function Get-CMatchingTokenIndex {
        param(
            [Parameter(Mandatory = $true)][object[]]$Tokens,
            [Parameter(Mandatory = $true)][int]$Start,
            [Parameter(Mandatory = $true)][string]$Open,
            [Parameter(Mandatory = $true)][string]$Close
        )
        $depth = 0
        for ($index = $Start; $index -lt $Tokens.Count; $index++) {
            if ($Tokens[$index] -ceq $Open) {
                $depth++
            } elseif ($Tokens[$index] -ceq $Close) {
                $depth--
                if ($depth -eq 0) {
                    return $index
                }
            }
        }
        -1
    }
    function Get-CStatementEndIndex {
        param(
            [Parameter(Mandatory = $true)][object[]]$Tokens,
            [Parameter(Mandatory = $true)][int]$Start
        )
        $braceDepth = 0
        $bracketDepth = 0
        $parenDepth = 0
        for ($index = $Start; $index -lt $Tokens.Count; $index++) {
            switch -CaseSensitive ($Tokens[$index]) {
                '{' { $braceDepth++; break }
                '}' { $braceDepth--; break }
                '[' { $bracketDepth++; break }
                ']' { $bracketDepth--; break }
                '(' { $parenDepth++; break }
                ')' { $parenDepth--; break }
                ';' {
                    if ($braceDepth -eq 0 -and
                        $bracketDepth -eq 0 -and
                        $parenDepth -eq 0) {
                        return $index
                    }
                    break
                }
            }
        }
        -1
    }
    function Get-CTypeTokens {
        param([Parameter(Mandatory = $true)][string]$Text)
        $withoutComments = Get-CRuntimeCode -Text $Text
        $withoutDirectives = [regex]::Replace(
            $withoutComments, '(?m)^\s*#.*$', ' ')
        @(
            [regex]::Matches(
                $withoutDirectives,
                '[A-Za-z_][A-Za-z0-9_]*|' +
                '0[xX][0-9A-Fa-f]+|[0-9]+|[{}()\[\]*;,]') |
                ForEach-Object { $_.Value }
        )
    }
    function Get-ActiveCIncludes {
        param([Parameter(Mandatory = $true)][string]$Text)
        $logicalText = [regex]::Replace($Text, '\\\r?\n', ' ')
        $output = [Text.StringBuilder]::new()
        $state = 'code'
        for ($index = 0; $index -lt $logicalText.Length; $index++) {
            $character = $logicalText[$index]
            $next = if ($index + 1 -lt $logicalText.Length) {
                $logicalText[$index + 1]
            } else { [char]0 }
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
                if ($character -ceq '"') { $state = 'string' }
                elseif ($character -ceq "'") { $state = 'char' }
                continue
            }
            if ($character -ceq "`r" -or $character -ceq "`n") {
                [void]$output.Append($character)
                if ($state -ceq 'line') { $state = 'code' }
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
        $activeText = [Text.StringBuilder]::new()
        $activeDirectives = [Text.StringBuilder]::new()
        $invalid = $false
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
            if ($active -and $line -match '^\s*#\s*include\b') {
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
            }
            if ($active -and $line -notmatch '^\s*#') {
                [void]$activeText.AppendLine($line)
            } elseif ($active -and $line -match '^\s*#') {
                [void]$activeDirectives.AppendLine($line)
            }
        }
        if ($frames.Count -ne 0) {
            $invalid = $true
        }
        [pscustomobject]@{
            Includes = @($includes)
            ActiveText = $activeText.ToString()
            ActiveDirectives = $activeDirectives.ToString()
            Invalid = $invalid
        }
    }
    function Get-ReachableProjectHeaderText {
        param(
            [Parameter(Mandatory = $true)][string]$EntryPath,
            [Parameter(Mandatory = $true)][string]$Root,
            [switch]$AllowExternalQuoted
        )
        $approvedRoots = @(
            (Join-Path $Root 'components'),
            (Join-Path $Root 'main')
        ) | Where-Object {
            Test-Path -LiteralPath $_ -PathType Container
        } | ForEach-Object {
            [IO.Path]::GetFullPath($_).TrimEnd('\')
        }
        function Test-ApprovedCanonicalHeader {
            param([Parameter(Mandatory = $true)][string]$Path)
            $fullPath = [IO.Path]::GetFullPath($Path)
            $approved = $false
            foreach ($approvedRoot in $approvedRoots) {
                $rootPrefix = $approvedRoot + '\'
                if ($fullPath -ceq $approvedRoot -or
                    $fullPath.StartsWith(
                        $rootPrefix,
                        [StringComparison]::OrdinalIgnoreCase)) {
                    $approved = $true
                    break
                }
            }
            if (-not $approved) {
                return $false
            }
            $volumeRoot = [IO.Path]::GetPathRoot($fullPath)
            $current = $volumeRoot
            foreach ($segment in @(
                $fullPath.Substring($volumeRoot.Length) -split '\\'
            )) {
                if ($segment.Length -eq 0) {
                    continue
                }
                $current = Join-Path $current $segment
                if (-not (Test-Path -LiteralPath $current)) {
                    return $false
                }
                $item = Get-Item -LiteralPath $current -Force
                if (($item.Attributes -band
                        [IO.FileAttributes]::ReparsePoint) -ne 0) {
                    return $false
                }
            }
            $true
        }
        $projectHeaders = @()
        foreach ($sourceRoot in $approvedRoots) {
            if (Test-ApprovedCanonicalHeader -Path $sourceRoot) {
                $projectHeaders += @(
                    Get-ChildItem -LiteralPath $sourceRoot -Recurse -File |
                        Where-Object { $_.Extension -in @('.h', '.hpp') })
            }
        }
        $pending = [Collections.Generic.Queue[string]]::new()
        $pending.Enqueue([IO.Path]::GetFullPath($EntryPath))
        $visited = [Collections.Generic.HashSet[string]]::new(
            [StringComparer]::OrdinalIgnoreCase)
        $texts = [Collections.Generic.List[string]]::new()
        $directives = [Collections.Generic.List[string]]::new()
        $unresolved = [Collections.Generic.List[string]]::new()
        $boundaryViolations = [Collections.Generic.List[string]]::new()
        while ($pending.Count -gt 0) {
            $path = $pending.Dequeue()
            if (-not $visited.Add($path)) {
                continue
            }
            if (-not (Test-ApprovedCanonicalHeader -Path $path)) {
                $boundaryViolations.Add($path)
                continue
            }
            if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
                $unresolved.Add($path)
                continue
            }
            $text = Read-RuntimeFile -Path $path
            $activeSource = Get-ActiveCIncludes -Text $text
            $texts.Add($activeSource.ActiveText)
            $directives.Add($activeSource.ActiveDirectives)
            if ($activeSource.Invalid) {
                $unresolved.Add("$path -> invalid include")
            }
            foreach ($includeRecord in @($activeSource.Includes)) {
                $include = $includeRecord.Path
                if (-not $includeRecord.Quoted) {
                    continue
                }
                $includeSegments = @($include -split '[\\/]+')
                if ([IO.Path]::IsPathRooted($include) -or
                    $includeSegments -contains '..') {
                    $boundaryViolations.Add("$path -> $include")
                    continue
                }
                $relativeInclude = $include.Replace('/', '\')
                $includeSuffix = '\' + $relativeInclude.TrimStart('\')
                $candidatePaths =
                    [Collections.Generic.HashSet[string]]::new(
                        [StringComparer]::OrdinalIgnoreCase)
                $relativeCandidate = Join-Path (
                    Split-Path -Parent $path) $relativeInclude
                if (Test-Path -LiteralPath $relativeCandidate -PathType Leaf) {
                    $directFull = [IO.Path]::GetFullPath($relativeCandidate)
                    if (Test-ApprovedCanonicalHeader -Path $directFull) {
                        [void]$candidatePaths.Add($directFull)
                    } else {
                        $boundaryViolations.Add("$path -> $include")
                    }
                }
                if ($candidatePaths.Count -eq 0) {
                    foreach ($header in $projectHeaders) {
                        $headerPath = [IO.Path]::GetFullPath($header.FullName)
                        if ($headerPath.EndsWith(
                                $includeSuffix,
                                [StringComparison]::OrdinalIgnoreCase)) {
                            if (Test-ApprovedCanonicalHeader -Path $headerPath) {
                                [void]$candidatePaths.Add($headerPath)
                            } else {
                                $boundaryViolations.Add("$path -> $include")
                            }
                        }
                    }
                }
                if ($candidatePaths.Count -eq 1) {
                    $pending.Enqueue(@($candidatePaths)[0])
                } elseif ($candidatePaths.Count -eq 0 -and
                    $AllowExternalQuoted -and
                    $include -match
                        '^(?:esp_[A-Za-z0-9_./-]+|' +
                        'freertos/[A-Za-z0-9_./-]+|' +
                        'driver/[A-Za-z0-9_./-]+|' +
                        'hal/[A-Za-z0-9_./-]+|' +
                        'host/[A-Za-z0-9_./-]+|' +
                        'nimble/[A-Za-z0-9_./-]+|' +
                        'os/[A-Za-z0-9_./-]+|' +
                        'services/[A-Za-z0-9_./-]+|' +
                        'nvs(?:_[A-Za-z0-9_./-]+)?|' +
                        'sdkconfig|lvgl)\.h$') {
                    continue
                } elseif ($boundaryViolations.Count -eq 0 -or
                    $boundaryViolations[
                        $boundaryViolations.Count - 1] -cne
                        "$path -> $include") {
                    $unresolved.Add("$path -> $include")
                }
            }
        }
        [pscustomobject]@{
            Text = $texts -join "`n"
            Directives = $directives -join "`n"
            UnresolvedIncludes = @($unresolved)
            BoundaryViolations = @($boundaryViolations)
        }
    }
    function Get-CTypeDefinitions {
        param([Parameter(Mandatory = $true)][object[]]$Tokens)
        $definitions = @{}
        $duplicates = [Collections.Generic.HashSet[string]]::new(
            [StringComparer]::Ordinal)
        function Set-CTypeDefinition {
            param(
                [Parameter(Mandatory = $true)][string]$Name,
                [Parameter(Mandatory = $true)][object]$Definition
            )
            if ($definitions.ContainsKey($Name)) {
                [void]$duplicates.Add($Name)
            }
            $definitions[$Name] = $Definition
        }

        for ($index = 0; $index -lt $Tokens.Count; $index++) {
            $kind = $Tokens[$index]
            if ($kind -cnotin @('struct', 'union', 'enum')) {
                continue
            }
            $cursor = $index + 1
            $tag = ''
            if ($cursor -lt $Tokens.Count -and
                (Test-CIdentifier -Token $Tokens[$cursor])) {
                $tag = $Tokens[$cursor]
                $cursor++
            }
            if ($tag.Length -eq 0 -or
                $cursor -ge $Tokens.Count -or
                $Tokens[$cursor] -cne '{') {
                continue
            }
            $close = Get-CMatchingTokenIndex `
                -Tokens $Tokens -Start $cursor -Open '{' -Close '}'
            if ($close -lt 0) {
                continue
            }
            $key = "$kind`:$tag"
            if ($kind -ceq 'enum') {
                Set-CTypeDefinition -Name $key `
                    -Definition ([pscustomobject]@{ Kind = 'enum' })
            } else {
                Set-CTypeDefinition -Name $key -Definition ([pscustomobject]@{
                    Kind = 'composite'
                    Tokens = @(
                        Get-CTokenSlice -Tokens $Tokens `
                            -Start ($cursor + 1) -EndExclusive $close)
                })
            }
        }

        for ($index = 0; $index -lt $Tokens.Count; $index++) {
            if ($Tokens[$index] -cne 'typedef') {
                continue
            }
            $end = Get-CStatementEndIndex `
                -Tokens $Tokens -Start ($index + 1)
            if ($end -lt 0) {
                continue
            }
            $statement = @(
                Get-CTokenSlice -Tokens $Tokens `
                    -Start ($index + 1) -EndExclusive $end)
            if ($statement.Count -eq 0) {
                $index = $end
                continue
            }
            $kind = $statement[0]
            $brace = [Array]::IndexOf($statement, '{')
            if ($kind -cin @('struct', 'union', 'enum') -and
                $brace -ge 0) {
                $close = Get-CMatchingTokenIndex `
                    -Tokens $statement -Start $brace -Open '{' -Close '}'
                if ($close -ge 0) {
                    $alias = ''
                    for ($cursor = $close + 1;
                         $cursor -lt $statement.Count;
                         $cursor++) {
                        if (Test-CIdentifier -Token $statement[$cursor]) {
                            $alias = $statement[$cursor]
                            break
                        }
                    }
                    if ($alias.Length -gt 0) {
                        if ($kind -ceq 'enum') {
                            Set-CTypeDefinition -Name $alias `
                                -Definition (
                                    [pscustomobject]@{ Kind = 'enum' })
                        } else {
                            Set-CTypeDefinition -Name $alias `
                                -Definition ([pscustomobject]@{
                                Kind = 'composite'
                                Tokens = @(
                                    Get-CTokenSlice -Tokens $statement `
                                        -Start ($brace + 1) `
                                        -EndExclusive $close)
                            })
                        }
                    }
                }
                $index = $end
                continue
            }

            $bracketDepth = 0
            $aliasIndex = -1
            for ($cursor = $statement.Count - 1;
                 $cursor -ge 0;
                 $cursor--) {
                if ($statement[$cursor] -ceq ']') {
                    $bracketDepth++
                    continue
                }
                if ($statement[$cursor] -ceq '[') {
                    $bracketDepth--
                    continue
                }
                if ($bracketDepth -eq 0 -and
                    (Test-CIdentifier -Token $statement[$cursor])) {
                    $aliasIndex = $cursor
                    break
                }
            }
            if ($aliasIndex -gt 0) {
                $alias = $statement[$aliasIndex]
                if ($kind -ceq 'enum') {
                    Set-CTypeDefinition -Name $alias `
                        -Definition ([pscustomobject]@{ Kind = 'enum' })
                } else {
                    $declaration =
                        [Collections.Generic.List[string]]::new()
                    for ($cursor = 0;
                         $cursor -lt $statement.Count;
                         $cursor++) {
                        if ($cursor -ne $aliasIndex) {
                            $declaration.Add($statement[$cursor])
                        }
                    }
                    Set-CTypeDefinition -Name $alias `
                        -Definition ([pscustomobject]@{
                        Kind = 'alias'
                        Tokens = @($declaration)
                    })
                }
            }
            $index = $end
        }
        [pscustomobject]@{
            Definitions = $definitions
            Duplicates = $duplicates
        }
    }
    function Test-WallpaperUiTypeClosure {
        param(
            [Parameter(Mandatory = $true)][string]$EntryPath,
            [Parameter(Mandatory = $true)][string]$Root
        )
        $closure = Get-ReachableProjectHeaderText `
            -EntryPath $EntryPath -Root $Root
        $tokens = @(Get-CTypeTokens -Text $closure.Text)
        $typeIndex = Get-CTypeDefinitions -Tokens $tokens
        $definitions = $typeIndex.Definitions
        $knownPrimitives = [Collections.Generic.HashSet[string]]::new(
            [StringComparer]::Ordinal)
        foreach ($primitive in @(
            'void', 'char', 'signed', 'unsigned', 'short', 'int', 'long',
            'float', 'double', '_Bool', 'bool', 'size_t', 'ssize_t',
            'intptr_t', 'uintptr_t', 'ptrdiff_t', 'wchar_t',
            'int8_t', 'uint8_t', 'int16_t', 'uint16_t',
            'int32_t', 'uint32_t', 'int64_t', 'uint64_t',
            'int_least8_t', 'uint_least8_t', 'int_least16_t',
            'uint_least16_t', 'int_least32_t', 'uint_least32_t',
            'int_least64_t', 'uint_least64_t', 'int_fast8_t',
            'uint_fast8_t', 'int_fast16_t', 'uint_fast16_t',
            'int_fast32_t', 'uint_fast32_t', 'int_fast64_t',
            'uint_fast64_t', 'intmax_t', 'uintmax_t'
        )) {
            [void]$knownPrimitives.Add($primitive)
        }
        $qualifiers = [Collections.Generic.HashSet[string]]::new(
            [StringComparer]::Ordinal)
        foreach ($qualifier in @(
            'const', 'volatile', 'restrict', '_Atomic',
            'static', 'extern', 'register'
        )) {
            [void]$qualifiers.Add($qualifier)
        }
        $findings = [pscustomobject]@{
            Pointer = $false
            Pixels = $false
            Unknown = $false
            MissingInclude = ($closure.UnresolvedIncludes.Count -ne 0)
            HeaderBoundary = ($closure.BoundaryViolations.Count -ne 0)
            Duplicate = $false
            ReachedItem = $false
        }
        $pendingTypes = [Collections.Generic.Queue[string]]::new()
        $visitedTypes = [Collections.Generic.HashSet[string]]::new(
            [StringComparer]::Ordinal)

        function Test-UnsafeCTypeTokens {
            param(
                [Parameter(Mandatory = $true)][object[]]$DeclarationTokens,
                [string]$Name = ''
            )
            if ($DeclarationTokens -ccontains '*') {
                $findings.Pointer = $true
            }
            foreach ($token in @($Name) + $DeclarationTokens) {
                $tokenText = [string]$token
                if ($tokenText.Length -eq 0) {
                    continue
                }
                if (-not (Test-CIdentifier -Token $tokenText)) {
                    if ($tokenText -ceq '434312') {
                        $findings.Pixels = $true
                    }
                    continue
                }
                $parts = @($tokenText -split '_')
                if ($parts -contains 'pixel' -or
                    $parts -contains 'pixels' -or
                    $parts -contains 'rgb565') {
                    $findings.Pixels = $true
                }
            }
        }
        function Add-ReachableCType {
            param(
                [Parameter(Mandatory = $true)][object[]]$DeclarationTokens
            )
            $cursor = 0
            while ($cursor -lt $DeclarationTokens.Count -and
                $qualifiers.Contains([string]$DeclarationTokens[$cursor])) {
                $cursor++
            }
            if ($cursor -ge $DeclarationTokens.Count) {
                return
            }
            $first = [string]$DeclarationTokens[$cursor]
            if ($first -cin @('struct', 'union')) {
                $kind = $first
                $cursor++
                $tag = ''
                if ($cursor -lt $DeclarationTokens.Count -and
                    (Test-CIdentifier `
                        -Token ([string]$DeclarationTokens[$cursor]))) {
                    $tag = [string]$DeclarationTokens[$cursor]
                    $cursor++
                }
                if ($cursor -lt $DeclarationTokens.Count -and
                    $DeclarationTokens[$cursor] -ceq '{') {
                    $close = Get-CMatchingTokenIndex `
                        -Tokens $DeclarationTokens -Start $cursor `
                        -Open '{' -Close '}'
                    if ($close -lt 0) {
                        $findings.Unknown = $true
                    } else {
                        Test-CCompositeBody -BodyTokens @(
                            Get-CTokenSlice -Tokens $DeclarationTokens `
                                -Start ($cursor + 1) -EndExclusive $close)
                    }
                    return
                }
                $key = "$kind`:$tag"
                if ($tag.Length -eq 0 -or
                    -not $definitions.ContainsKey($key)) {
                    $findings.Unknown = $true
                } else {
                    $pendingTypes.Enqueue($key)
                }
                return
            }
            if ($first -ceq 'enum') {
                $cursor++
                if ($cursor -lt $DeclarationTokens.Count -and
                    $DeclarationTokens[$cursor] -ceq '{') {
                    return
                }
                if ($cursor -ge $DeclarationTokens.Count) {
                    $findings.Unknown = $true
                    return
                }
                $key = "enum`:$($DeclarationTokens[$cursor])"
                if (-not $definitions.ContainsKey($key)) {
                    $findings.Unknown = $true
                }
                return
            }
            if ($knownPrimitives.Contains($first)) {
                return
            }
            if ($definitions.ContainsKey($first)) {
                $pendingTypes.Enqueue($first)
            } else {
                $findings.Unknown = $true
            }
        }
        function Test-CCompositeBody {
            param([Parameter(Mandatory = $true)][object[]]$BodyTokens)
            $start = 0
            $braceDepth = 0
            $bracketDepth = 0
            $parenDepth = 0
            for ($index = 0; $index -lt $BodyTokens.Count; $index++) {
                switch -CaseSensitive ($BodyTokens[$index]) {
                    '{' { $braceDepth++; break }
                    '}' { $braceDepth--; break }
                    '[' { $bracketDepth++; break }
                    ']' { $bracketDepth--; break }
                    '(' { $parenDepth++; break }
                    ')' { $parenDepth--; break }
                    ';' {
                        if ($braceDepth -eq 0 -and
                            $bracketDepth -eq 0 -and
                            $parenDepth -eq 0) {
                            $declaration = @(
                                Get-CTokenSlice -Tokens $BodyTokens `
                                    -Start $start -EndExclusive $index)
                            if ($declaration.Count -gt 0) {
                                Test-UnsafeCTypeTokens `
                                    -DeclarationTokens $declaration
                                Add-ReachableCType `
                                    -DeclarationTokens $declaration
                            }
                            $start = $index + 1
                        }
                        break
                    }
                }
            }
            if ($start -lt $BodyTokens.Count) {
                $findings.Unknown = $true
            }
        }

        $stateType = 'app_ui_wallpaper_state_t'
        $itemType = 'app_ui_wallpaper_item_t'
        if (-not $definitions.ContainsKey($stateType) -or
            -not $definitions.ContainsKey($itemType)) {
            $findings.Pointer = $true
            $findings.Pixels = $true
            $findings.Unknown = $true
            return $findings
        }
        $pendingTypes.Enqueue($stateType)
        while ($pendingTypes.Count -gt 0) {
            $name = $pendingTypes.Dequeue()
            if (-not $visitedTypes.Add($name)) {
                continue
            }
            if ($typeIndex.Duplicates.Contains($name)) {
                $findings.Duplicate = $true
            }
            if ($name -ceq $itemType) {
                $findings.ReachedItem = $true
            }
            $definition = $definitions[$name]
            if ($definition.Kind -ceq 'enum') {
                continue
            }
            $definitionTokens = @($definition.Tokens)
            Test-UnsafeCTypeTokens `
                -DeclarationTokens $definitionTokens -Name $name
            if ($definition.Kind -ceq 'composite') {
                Test-CCompositeBody -BodyTokens $definitionTokens
            } else {
                Add-ReachableCType -DeclarationTokens $definitionTokens
            }
        }
        if (-not $findings.ReachedItem) {
            $findings.Unknown = $true
        }
        $findings
    }

    $appRoot = Join-Path $ProjectRoot 'components/app'
    $transportHeaderPath = Join-Path $appRoot (
        'providers/ble/wallpaper/wallpaper_ble_transport.h')
    $transportPath = Join-Path $appRoot (
        'providers/ble/wallpaper/wallpaper_ble_transport.c')
    $taskHeaderPath = Join-Path $appRoot 'tasks/task_wallpaper.h'
    $taskPath = Join-Path $appRoot 'tasks/task_wallpaper.c'
    $workerHeaderPath = Join-Path $appRoot (
        'services/wallpaper/wallpaper_io_worker.h')
    $workerPath = Join-Path $appRoot (
        'services/wallpaper/wallpaper_io_worker.c')
    $runtimePath = Join-Path $appRoot 'tasks/task_runtime.c'
    $animationWorkerPath = Join-Path $ProjectRoot (
        'components/wallpaper_animation/wallpaper_animation_player.c')
    $eventsPath = Join-Path $ProjectRoot 'components/app_bridge/app_bridge.c'
    $uiStatePath = Join-Path $ProjectRoot (
        'components/app_bridge/include/eebadge/events/ui_state.h')
    $uiPath = Join-Path $ProjectRoot 'components/ui/ui.c'

    $transportHeader = Read-RuntimeFile -Path $transportHeaderPath
    $transport = Read-RuntimeFile -Path $transportPath
    if ($transportHeader -notmatch
            '#define\s+WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH\s+8U' -or
        $transport -notmatch
            '(?s)\bxQueueCreate\s*\(\s*' +
            'WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH\s*,') {
        Add-RuntimeViolation -Code 'CALLBACK_CAPACITY_NOT_WIRED' `
            -Path $transportPath
    }
    $sendCount = [regex]::Matches(
        $transport, '\bxQueueSend\s*\(').Count
    $zeroSendCount = [regex]::Matches(
        $transport, '(?s)\bxQueueSend\s*\([^;]*?,\s*0\s*\)').Count
    $receiveCount = [regex]::Matches(
        $transport, '\bxQueueReceive\s*\(').Count
    $zeroReceiveCount = [regex]::Matches(
        $transport, '(?s)\bxQueueReceive\s*\([^;]*?,\s*0\s*\)').Count
    if ($sendCount -eq 0 -or $sendCount -ne $zeroSendCount -or
        $receiveCount -eq 0 -or $receiveCount -ne $zeroReceiveCount) {
        Add-RuntimeViolation -Code 'CALLBACK_QUEUE_NOT_ZERO_WAIT' `
            -Path $transportPath
    }

    $taskHeader = Read-RuntimeFile -Path $taskHeaderPath
    $task = Read-RuntimeFile -Path $taskPath
    if ($taskHeader -notmatch
            '#define\s+TASK_WALLPAPER_WORKER_RESULT_CAPACITY\s+8U' -or
        $taskHeader -notmatch
            '#define\s+TASK_WALLPAPER_WORKER_COMMAND_CAPACITY\s+8U' -or
        $task -notmatch
            '%\s*TASK_WALLPAPER_WORKER_RESULT_CAPACITY' -or
        $task -notmatch
            '>=\s*TASK_WALLPAPER_WORKER_RESULT_CAPACITY' -or
        $task -notmatch
            '%\s*TASK_WALLPAPER_WORKER_COMMAND_CAPACITY' -or
        [regex]::Matches(
            $task,
            '\bTASK_WALLPAPER_WORKER_COMMAND_CAPACITY\b').Count -lt 2) {
        Add-RuntimeViolation -Code 'SPSC_CAPACITY_NOT_WIRED' -Path $taskPath
    }

    $events = Read-RuntimeFile -Path $eventsPath
    $uiState = Read-RuntimeFile -Path $uiStatePath
    $ui = Read-RuntimeFile -Path $uiPath
    if ($uiState -notmatch '#define\s+APP_UI_QUEUE_CAPACITY\s+16U' -or
        $events -notmatch
            '(?s)\bxQueueCreate\s*\(\s*APP_UI_QUEUE_CAPACITY\s*,' -or
        $events -notmatch
            '(?s)\bxQueueSend\s*\([^;]*?,\s*0\s*\)' -or
        $ui -notmatch
            '(?s)\bapp_ui_receive\s*\([^;]*?,\s*0U?\s*\)') {
        Add-RuntimeViolation -Code 'APP_UI_QUEUE_NOT_WIRED' -Path $eventsPath
    }

    $workerHeader = Read-RuntimeFile -Path $workerHeaderPath
    $worker = Read-RuntimeFile -Path $workerPath
    $workerContract = $workerHeader + "`n" + $worker
    if ($workerContract -notmatch
            '#define\s+WALLPAPER_IO_WORKER_COMMAND_POLL_MS\s+10U' -or
        $worker -notmatch
            'pdMS_TO_TICKS\s*\(\s*WALLPAPER_IO_WORKER_COMMAND_POLL_MS\s*\)') {
        Add-RuntimeViolation -Code 'WORKER_POLL_BUDGET' -Path $workerPath
    }
    $takeCommandCount = [regex]::Matches(
        $worker, '\btask_wallpaper_take_worker_command\s*\(').Count
    if ($takeCommandCount -ne 1 -or
        $worker -notmatch
            '(?s)\bif\s*\([^)]*task_wallpaper_take_worker_command\s*\(' -or
        $worker -match
            '(?s)\bwhile\s*\([^)]*task_wallpaper_take_worker_command\s*\(') {
        Add-RuntimeViolation -Code 'WORKER_MULTIPLE_COMMAND_ACTIONS' `
            -Path $workerPath
    }

    $runtime = Read-RuntimeFile -Path $runtimePath
    if ($runtime -notmatch '#define\s+TASK_RUNTIME_PERIOD_MS\s+20U' -or
        $runtime -notmatch
            'pdMS_TO_TICKS\s*\(\s*TASK_RUNTIME_PERIOD_MS\s*\)' -or
        $ui -notmatch '\blv_timer_create\s*\(\s*ui_poll_timer\s*,\s*20\s*,') {
        Add-RuntimeViolation -Code 'CADENCE_BUDGET' -Path $runtimePath
    }
    if ($runtime -notmatch
            '#define\s+TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK\s+2U' -or
        $runtime -notmatch
            '(?s)task_wallpaper_configure_result_drain_limit\s*\(' +
            '.*?TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK\s*\)') {
        Add-RuntimeViolation -Code 'RESULT_DRAIN_BUDGET' -Path $runtimePath
    }
    $runtimeClosure = Get-ReachableProjectHeaderText `
        -EntryPath $runtimePath -Root $ProjectRoot -AllowExternalQuoted
    $runtimeClosureInvalid =
        $runtimeClosure.UnresolvedIncludes.Count -gt 0 -or
        $runtimeClosure.BoundaryViolations.Count -gt 0
    $runtimeActiveSource = Get-ActiveCIncludes -Text $runtime
    $runtimeCode = Get-CRuntimeCode -Text $runtimeActiveSource.ActiveText
    $runtimeClosureBodyCode =
        Get-CExecutableBodyCode -Text $runtimeClosure.Text
    $runtimeClosureCode = Get-CRuntimeCode -Text $runtimeClosure.Text
    $runtimeAliasText = @(
        [regex]::Matches(
            $runtimeClosure.Directives,
            '(?im)^\s*#\s*define\b[^\r\n]*') |
            ForEach-Object { $_.Value }
    ) -join "`n"
    $runtimeForbiddenAliasPattern =
        '(?i)\b(?:eebadge_(?:blob|kv)|' +
        'wallpaper_(?:transfer_service|manifest|owner_store|protocol|' +
        'ble(?:_[A-Za-z0-9_]+)?|repository)|bsp_wallpaper_image|' +
        'nvs|esp_vfs_spiffs)_\w+\b'
    $runtimeForbiddenNonCallReferencePattern =
        $runtimeForbiddenAliasPattern + '(?!\s*\()'
    $runtimeForbiddenIncludePattern =
        '(?i)^(?:' +
        'eebadge/storage\.h|' +
        '(?:.*/)?wallpaper_(?:transfer_service|manifest|' +
        'owner_store|protocol|ble(?:_[A-Za-z0-9_]+)?|repository)\.h|' +
        '(?:.*/)?bsp_wallpaper_image\.h)$'
    $runtimeForbiddenCodePattern =
        '(?i)\b(?:eebadge_(?:blob|kv)|' +
        'wallpaper_(?:transfer_service|manifest|owner_store|protocol|' +
        'ble(?:_[A-Za-z0-9_]+)?|repository)|bsp_wallpaper_image|' +
        'nvs|esp_vfs_spiffs)_\w+\s*\(|' +
        '\bwallpaper_io_worker_(?!(?:start|stop)\b)\w+\s*\(|' +
        '(?:->|\.)\s*frame\b|' +
        '\b(?:[A-Za-z0-9]+_)*(?:pixel|pixels|rgb565)' +
        '(?:_[A-Za-z0-9]+)*\b'
    $runtimeHasForbiddenInclude = @(
        $runtimeActiveSource.Includes |
            Where-Object { $_.Path -match $runtimeForbiddenIncludePattern }
    ).Count -gt 0
    if ($runtimeActiveSource.Invalid -or $runtimeClosureInvalid -or
        $runtimeHasForbiddenInclude -or
        $runtimeCode -match $runtimeForbiddenCodePattern -or
        $runtimeCode -match $runtimeForbiddenAliasPattern -or
        $runtimeClosureBodyCode -match $runtimeForbiddenCodePattern -or
        $runtimeClosureBodyCode -match $runtimeForbiddenAliasPattern -or
        $runtimeClosureCode -match
            $runtimeForbiddenNonCallReferencePattern -or
        $runtimeAliasText -match $runtimeForbiddenAliasPattern -or
        $runtimeClosure.Directives -match '##') {
        Add-RuntimeViolation -Code 'RUNTIME_WALLPAPER_IO' `
            -Path $runtimePath
    }

    $workerFullPath = [IO.Path]::GetFullPath($workerPath)
    $runtimeFullPath = [IO.Path]::GetFullPath($runtimePath)
    $animationWorkerFullPath = [IO.Path]::GetFullPath($animationWorkerPath)
    $taskCreatePattern = '\bxTaskCreate[A-Za-z0-9_]*\s*\('
    $knownWallpaperIoPaths =
        [Collections.Generic.HashSet[string]]::new(
            [StringComparer]::OrdinalIgnoreCase)
    foreach ($relativePath in @(
        'components/app/tasks/task_wallpaper.c',
        'components/app/services/wallpaper/wallpaper_io_worker.c',
        'components/app/services/wallpaper/wallpaper_protocol.c',
        'components/app/services/wallpaper/wallpaper_transfer_service.c',
        'components/app/services/wallpaper/wallpaper_io_reset_guard.c',
        'components/app/services/wallpaper/wallpaper_io_shutdown_guard.c',
        'components/app/providers/storage/wallpaper/wallpaper_repository.c',
        'components/app/providers/storage/wallpaper/wallpaper_manifest.c',
        'components/app/providers/ble/wallpaper/wallpaper_ble_transport.c',
        'components/app/providers/ble/wallpaper/wallpaper_ble_fence.c',
        'components/app/providers/ble/wallpaper/wallpaper_ble_notify_guard.c',
        'components/app/providers/ble/wallpaper/wallpaper_owner_store.c'
    )) {
        [void]$knownWallpaperIoPaths.Add(
            [IO.Path]::GetFullPath((Join-Path $ProjectRoot $relativePath)))
    }
    $wallpaperIoDirectories = @(
        'components/app/services/wallpaper',
        'components/app/providers/ble/wallpaper',
        'components/app/providers/storage/wallpaper'
    ) | ForEach-Object {
        [IO.Path]::GetFullPath(
            (Join-Path $ProjectRoot $_)).TrimEnd('\') + '\'
    }
    $wallpaperSpecificIncludePattern =
        '(?i)^(?:' +
        '(?:.*/)?task_wallpaper\.h|' +
        '(?:.*/)?wallpaper_(?:io_worker|protocol|transfer_service|' +
        'repository|ble_transport|manifest|owner_store)\.h|' +
        '(?:.*/)?bsp_wallpaper_image\.h)$'
    $wallpaperSpecificCodePattern =
        '(?i)\b(?:task_wallpaper|' +
        'wallpaper_(?:io_worker|protocol|transfer_service|repository|' +
        'ble_transport|manifest|owner_store)|' +
        'bsp_wallpaper_image)_\w+\s*\('
    $blockingIoIncludePattern =
        '(?i)^(?:' +
        'eebadge/storage\.h|' +
        '(?:.*/)?wallpaper_(?:io_worker|protocol|transfer_service|' +
        'repository|ble_transport|manifest|owner_store)\.h|' +
        '(?:.*/)?bsp_wallpaper_image\.h)$'
    $blockingIoCodePattern =
        '(?i)\b(?:eebadge_(?:blob|kv)|' +
        'wallpaper_(?:io_worker|protocol|transfer_service|repository|' +
        'ble_transport|manifest|owner_store)|' +
        'bsp_wallpaper_image)_\w+\s*\(|' +
        '\b(?:nvs|esp_vfs_spiffs|ble|nimble)_\w+\s*\(|' +
        '\b(?:fopen|fclose|fread|fwrite|fflush|fsync|open|close|' +
        'read|write|lseek|rename|remove|unlink|stat|mkdir|opendir|' +
        'readdir|closedir)\s*\(|' +
        '(?:->|\.)\s*frame\b|' +
        '\b(?:[A-Za-z0-9]+_)*(?:pixel|pixels|rgb565)' +
        '(?:_[A-Za-z0-9]+)*\b'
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
                    $_.Extension -in @('.c', '.cc', '.cpp', '.cxx')
                }
        )) {
            $text = Read-RuntimeFile -Path $file.FullName
            $taskCode = Get-CRuntimeCode -Text $text
            $count = [regex]::Matches($taskCode, $taskCreatePattern).Count
            $fullPath = [IO.Path]::GetFullPath($file.FullName)
            $isWallpaperWorker = $fullPath -ceq $workerFullPath
            $isRuntimeTask = $fullPath -ceq $runtimeFullPath
            $isAnimationWorker = $fullPath -ceq $animationWorkerFullPath
            $inWallpaperIoDirectory =
                @($wallpaperIoDirectories | Where-Object {
                    $fullPath.StartsWith(
                        $_, [StringComparison]::OrdinalIgnoreCase)
                }).Count -gt 0
            if ($count -eq 0) {
                if ($isWallpaperWorker -or $isRuntimeTask) {
                    Add-RuntimeViolation -Code 'EXTRA_TASK_CREATE' `
                        -Path $file.FullName
                }
                continue
            }
            $ownsWallpaperIo =
                $knownWallpaperIoPaths.Contains($fullPath) -or
                $inWallpaperIoDirectory
            if (-not $ownsWallpaperIo) {
                $taskActiveSource = Get-ActiveCIncludes -Text $text
                $includePaths = @(
                    $taskActiveSource.Includes |
                        ForEach-Object { $_.Path })
                $hasWallpaperEvidence =
                    @($includePaths | Where-Object {
                        $_ -match $wallpaperSpecificIncludePattern
                    }).Count -gt 0 -or
                    $taskCode -match $wallpaperSpecificCodePattern
                $hasBlockingIo =
                    @($includePaths | Where-Object {
                        $_ -match $blockingIoIncludePattern
                    }).Count -gt 0 -or
                    $taskCode -match $blockingIoCodePattern
                $ownsWallpaperIo =
                    $hasWallpaperEvidence -and $hasBlockingIo
            }
            $taskContractInvalid = if ($isAnimationWorker) {
                $count -ne 1 -or
                    $taskCode -notmatch
                        '\bxTaskCreate\s*\(\s*player_worker\s*,'
            } else {
                ($isWallpaperWorker -or $isRuntimeTask) -and
                    ($count -ne 1 -or
                     $taskCode -notmatch '\bxTaskCreate\s*\(')
            }
            if ($taskContractInvalid -or
                (-not $isWallpaperWorker -and
                    -not $isRuntimeTask -and
                    -not $isAnimationWorker -and
                    $count -gt 0 -and
                    $ownsWallpaperIo)) {
                Add-RuntimeViolation -Code 'EXTRA_TASK_CREATE' `
                    -Path $file.FullName
            }
        }
    }

    $uiTypeFindings = Test-WallpaperUiTypeClosure `
        -EntryPath $uiStatePath -Root $ProjectRoot
    if ($uiTypeFindings.Pointer) {
        Add-RuntimeViolation -Code 'WALLPAPER_UI_POINTER' -Path $uiStatePath
    }
    if ($uiTypeFindings.Pixels) {
        Add-RuntimeViolation -Code 'WALLPAPER_UI_PIXELS' -Path $uiStatePath
    }
    if ($uiTypeFindings.Unknown) {
        Add-RuntimeViolation -Code 'WALLPAPER_UI_UNKNOWN_TYPE' `
            -Path $uiStatePath
    }
    if ($uiTypeFindings.MissingInclude) {
        Add-RuntimeViolation -Code 'WALLPAPER_UI_HEADER_INCLUDE' `
            -Path $uiStatePath
    }
    if ($uiTypeFindings.HeaderBoundary) {
        Add-RuntimeViolation -Code 'WALLPAPER_UI_HEADER_BOUNDARY' `
            -Path $uiStatePath
    }
    if ($uiTypeFindings.Duplicate) {
        Add-RuntimeViolation -Code 'WALLPAPER_UI_DUPLICATE_TYPE' `
            -Path $uiStatePath
    }

    $violations
}

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
foreach ($relativePath in @(
    'components/ui/apps/wallpaper/wallpaper_root.c',
    'components/ui/apps/wallpaper/wallpaper_root.h',
    'tests/host/wallpaper_root_test.c',
    'tests/host/fakes/fake_wallpaper_surface.c'
)) {
    if (Test-Path -LiteralPath (Join-Path $projectRoot $relativePath)) {
        throw "Superseded Wallpaper artifact remains: $relativePath"
    }
}
$violations = @(Test-EEBadgeProjectStructure -ProjectRoot $projectRoot)
if ($violations.Count -ne 0) {
    throw "Project structure violations: $($violations.Code -join ', ')"
}

$architecturePath = Join-Path (
    Split-Path -Parent $projectRoot) 'docs/architecture/firmware-architecture.md'
$architectureText = [IO.File]::ReadAllText(
    $architecturePath, [Text.Encoding]::UTF8)
$requiredWallpaperContracts = [ordered]@{
    queue_ownership = 'Callback queue: capacity 8, produced by NimBLE callbacks and consumed by the Wallpaper I/O worker; command queue: capacity 8, produced by task_wallpaper and consumed by the worker; result queue: capacity 8, produced by the worker and consumed by task_wallpaper; app_bridge UI queue: capacity 16, produced by the business task and consumed by the LVGL timer'
    time_budgets = 'NimBLE callbacks use zero-wait bounded copies, the Wallpaper I/O worker polls every 10 ms and performs at most one command action per iteration, and the LVGL timer polls every 20 ms'
    persistence = 'NVS owns the Wallpaper Owner record and both manifest slots; SPIFFS owns the staging blob and committed custom blobs'
    recovery = 'Recovery selects the newest valid manifest from the two slots, cleans staging, reconciles interrupted commits, and preserves valid data across normal upgrades'
    factory_reset = 'Factory reset removes Owner, both manifests, staging, and all custom blobs; the four immutable compiled built-ins remain'
    gallery = 'The repository provides four immutable compiled built-ins plus dynamically reported custom capacity; the UI publishes only a pointer-free previous/current/next carousel window while stable item IDs remain value-owned'
    one_worker = 'The Wallpaper I/O worker is the only allowed long-running non-UI Wallpaper read/write I/O task; a bounded read-only wallpaper_animation player worker may read committed blobs and terminates on preview stop'
    state_values = 'UI state contains values and metadata only, never image pixels or owning pointers'
    bsp_image = 'The BSP image API allocates the exact 434,312-byte RGB565 buffer from PSRAM, validates the canonical blob key and exact size, and owns descriptor lifetime'
}
foreach ($contract in $requiredWallpaperContracts.GetEnumerator()) {
    if (-not $architectureText.Contains($contract.Value)) {
        throw "Missing Wallpaper architecture contract: $($contract.Key)"
    }
}

$requiredWallpaperFiles = @(
    'components/eebadge_storage/CMakeLists.txt',
    'components/app/services/wallpaper/wallpaper_protocol.c',
    'components/app/services/wallpaper/wallpaper_transfer_service.c',
    'components/app/providers/ble/wallpaper/wallpaper_ble_transport.c',
    'components/app/providers/storage/wallpaper/wallpaper_repository.c',
    'components/app/tasks/task_wallpaper.c',
    'components/ui/apps/wallpaper/wallpaper_controller.c',
    'components/ui/apps/wallpaper/wallpaper_runtime.c',
    'components/ui/apps/wallpaper/wallpaper_surface.c',
    'components/ui/apps/wallpaper/wallpaper_view.c',
    'components/ui/pages/ui_global_settings_sheet.c',
    'components/ui/pages/ui_settings_panel.c',
    'components/ui/pages/ui_wallpaper_rebind_modal.c',
    'components/ui/assets/wallpaper/wallpaper_asset_registry.c',
    'components/ui/common/ui_page_lifecycle.c',
    'components/bsp_eebadge/bsp_wallpaper_image.c'
)
foreach ($relativePath in $requiredWallpaperFiles) {
    if (-not (Test-Path -LiteralPath (
            Join-Path $projectRoot $relativePath) -PathType Leaf)) {
        throw "Missing separated Wallpaper responsibility: $relativePath"
    }
}

$bleHeader = [IO.File]::ReadAllText(
    (Join-Path $projectRoot (
        'components/app/providers/ble/wallpaper/' +
        'wallpaper_ble_transport.h')),
    [Text.Encoding]::UTF8)
$taskHeader = [IO.File]::ReadAllText(
    (Join-Path $projectRoot 'components/app/tasks/task_wallpaper.h'),
    [Text.Encoding]::UTF8)
$uiStateHeader = [IO.File]::ReadAllText(
    (Join-Path $projectRoot (
        'components/app_bridge/include/eebadge/events/ui_state.h')),
    [Text.Encoding]::UTF8)
if ($bleHeader -notmatch
    '#define WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH 8U' -or
    $taskHeader -notmatch
    '#define TASK_WALLPAPER_WORKER_RESULT_CAPACITY 8U' -or
    $taskHeader -notmatch
    '#define TASK_WALLPAPER_WORKER_COMMAND_CAPACITY 8U' -or
    $uiStateHeader -notmatch '#define APP_UI_QUEUE_CAPACITY 16U') {
    throw 'Wallpaper bounded queue capacities changed'
}
$wallpaperState = [regex]::Match(
    $uiStateHeader,
    '(?s)typedef struct \{\s*' +
    'app_ui_wallpaper_carousel_state_t carousel;.*?' +
    '\}\s*app_ui_wallpaper_state_t;')
if (-not $wallpaperState.Success -or
    $wallpaperState.Value.Contains('*') -or
    $wallpaperState.Value -match '(?i)(?:pixel|rgb565)') {
    throw 'Wallpaper UI state must remain pointer-free metadata'
}

$bspHeader = [IO.File]::ReadAllText(
    (Join-Path $projectRoot (
        'components/bsp_eebadge/include/bsp_wallpaper_image.h')),
    [Text.Encoding]::UTF8)
$bspSource = [IO.File]::ReadAllText(
    (Join-Path $projectRoot 'components/bsp_eebadge/bsp_wallpaper_image.c'),
    [Text.Encoding]::UTF8)
if ($bspHeader -notmatch
    '#define BSP_WALLPAPER_RGB565_BYTES 434312U' -or
    $bspSource -notmatch '\bcanonical_blob_key\s*\(' -or
    $bspSource -notmatch '\bMALLOC_CAP_SPIRAM\b' -or
    $bspSource -notmatch
    '\bBSP_WALLPAPER_RGB565_BYTES\b' -or
    $bspSource -notmatch '\bbsp_wallpaper_image_release\s*\(') {
    throw 'BSP Wallpaper image ownership contract changed'
}

$runtimeViolations = @(
    Test-WallpaperRuntimeContracts -ProjectRoot $projectRoot)
if ($runtimeViolations.Count -ne 0) {
    throw "Wallpaper runtime-contract violations: $(
        $runtimeViolations.Code -join ', ')"
}

foreach ($legacy in @('Core', 'BSP', 'Middlewares', 'User', 'power_pico')) {
    $fixture = Join-Path ([IO.Path]::GetTempPath()) (
        'eebadge-structure-' + [Guid]::NewGuid().ToString('N'))
    try {
        foreach ($required in @(
            'main',
            'components/app',
            'components/ui',
            'components/app_bridge',
            'components/bsp_eebadge',
            'components/esp_lcd_touch_cst9217'
        )) {
            New-Item -ItemType Directory -Path (Join-Path $fixture $required) `
                -Force | Out-Null
        }
        New-Item -ItemType Directory -Path (Join-Path $fixture $legacy) -Force |
            Out-Null
        $fixtureViolations = @(
            Test-EEBadgeProjectStructure -ProjectRoot $fixture)
        if ($fixtureViolations.Code -cnotcontains 'LEGACY_TOP_LEVEL_STRUCTURE') {
            throw "Legacy directory was not rejected: $legacy"
        }
    } finally {
        $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
        $fixtureFull = [IO.Path]::GetFullPath($fixture)
        if ($fixtureFull.StartsWith(
                $tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
            (Test-Path -LiteralPath $fixtureFull)) {
            Remove-Item -LiteralPath $fixtureFull -Recurse -Force
        }
    }
}

$runtimeFixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-wallpaper-runtime-' + [Guid]::NewGuid().ToString('N'))
$outsideHeader = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-wallpaper-outside-' + [Guid]::NewGuid().ToString('N') + '.h')
try {
    foreach ($path in @(
        'components/app/providers/ble/wallpaper',
        'components/app/services/wallpaper',
        'components/app/tasks',
        'components/app_bridge/include/eebadge/events',
        'components/app_bridge',
        'components/ui',
        'components/misc',
        'main'
    )) {
        New-Item -ItemType Directory -Path (
            Join-Path $runtimeFixture $path) -Force | Out-Null
    }
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app/providers/ble/wallpaper/wallpaper_ble_transport.h')) `
        -Encoding utf8 -Value @'
#define WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH 8U
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app/providers/ble/wallpaper/wallpaper_ble_transport.c')) `
        -Encoding utf8 -Value @'
void bad(void) {
    queue = xQueueCreate(8U, sizeof(event));
    xQueueSend(queue, &event, 1);
    xQueueReceive(queue, &event, 1);
}
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_wallpaper.h') `
        -Encoding utf8 -Value @'
#define TASK_WALLPAPER_WORKER_RESULT_CAPACITY 8U
#define TASK_WALLPAPER_WORKER_COMMAND_CAPACITY 8U
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_wallpaper.c') `
        -Encoding utf8 -Value 'void queues(void) { entries[head % 8U] = value; }'
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
#define WALLPAPER_IO_WORKER_COMMAND_POLL_MS 11U
void worker(void) {
    while (task_wallpaper_take_worker_command(task, &command)) {
        handle_command(&command);
    }
    vTaskDelay(pdMS_TO_TICKS(WALLPAPER_IO_WORKER_COMMAND_POLL_MS));
}
void start(void) { xTaskCreate(worker, "wallpaper_io", 1, 0, 1, 0); }
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_runtime.c') `
        -Encoding utf8 -Value @'
#define TASK_RUNTIME_PERIOD_MS 21U
#define TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK 3U
void start(void) {
    task_wallpaper_configure_result_drain_limit(
        task, TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK);
    /* xTaskCreatePinnedToCore(fake, "fake", 1, 0, 1, 0, 0); */
    const char *fake_call = "xTaskCreateStatic(fake)";
    xTaskCreate(runtime, "business_runtime", 1, 0, 1, 0);
}
'@
    $cleanExtraHeader = @'
typedef uint32_t app_ui_included_value_t;
'@
    $cleanUiHeader = @'
#include "wallpaper_ui_extra.h"
#define APP_UI_QUEUE_CAPACITY 16U
typedef enum {
    APP_UI_WALLPAPER_KIND_BUILT_IN = 0
} app_ui_wallpaper_kind_t;
typedef union app_ui_wallpaper_union {
    app_ui_included_value_t value;
    uint16_t channels[4];
} app_ui_wallpaper_union_t;
struct app_ui_wallpaper_tagged {
    app_ui_wallpaper_union_t value;
    union {
        uint16_t words[4];
    } metadata;
};
typedef
    struct app_ui_wallpaper_tagged
    app_ui_multiline_alias_t;
typedef struct {
    app_ui_wallpaper_kind_t kind;
    char name[16];
} app_ui_wallpaper_item_t;
typedef struct {
    app_ui_multiline_alias_t metadata;
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app_bridge/include/eebadge/events/' +
            'wallpaper_ui_extra.h')) `
        -Encoding utf8 -Value $cleanExtraHeader
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app_bridge/include/eebadge/events/ui_state.h')) `
        -Encoding utf8 -Value $cleanUiHeader
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app_bridge/app_bridge.c') `
        -Encoding utf8 -Value @'
void events(void) {
    queue = xQueueCreate(16U, sizeof(message));
    xQueueSend(queue, &message, 1);
}
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/ui/ui.c') `
        -Encoding utf8 -Value 'void ui(void) { lv_timer_create(poll, 30, 0); }'
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/misc/background.c') `
        -Encoding utf8 -Value @'
void unrelated_start(void) {
    xTaskCreate(sensor_task, "sensor", 1, 0, 1, 0);
}
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/misc/sensor_persistence.c') `
        -Encoding utf8 -Value @'
#include "eebadge/storage.h"
void sensor_persistence_start(void) {
    eebadge_blob_read("sensor", 0, 0, 0, 0, 0);
    xTaskCreateStatic(sensor_task, "sensor_store", 1, 0, 1, 0, 0, 0);
}
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/misc/persistence_bridge.c') `
        -Encoding utf8 -Value @'
#include "task_wallpaper.h"
#include "eebadge/storage.h"
void bad_extra(void) {
    task_wallpaper_take_state(0, 0);
    allowed(); // storage follows on the next line
    eebadge_blob_read("wallpaper", 0, 0, 0, 0, 0);
    xTaskCreatePinnedToCore(io_task, "hidden_io", 1, 0, 1, 0, 0);
}
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app/services/wallpaper/new_store.c')) `
        -Encoding utf8 -Value @'
#include "eebadge/storage.h"
void start_new_store(void) {
    eebadge_blob_read("wallpaper", 0, 0, 0, 0, 0);
    xTaskCreateAffinitySet(store_task, "new_store", 1, 0, 1, 0, 0);
}
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app/services/wallpaper/raw_nvs_task.c')) `
        -Encoding utf8 -Value @'
void start_raw_nvs_task(void) {
    nvs_open("wallpaper", 0, 0);
    xTaskCreateStatic(raw_nvs_task, "raw_nvs", 1, 0, 1, 0, 0, 0);
}
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app/services/wallpaper/raw_spiffs_task.c')) `
        -Encoding utf8 -Value @'
void start_raw_spiffs_task(void) {
    esp_vfs_spiffs_register(0);
    xTaskCreatePinnedToCore(
        raw_spiffs_task, "raw_spiffs", 1, 0, 1, 0, 0);
}
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app/services/wallpaper/raw_nimble_task.c')) `
        -Encoding utf8 -Value @'
void start_raw_nimble_task(void) {
    ble_gap_adv_start(0, 0, 0, 0, 0, 0);
    xTaskCreateAffinitySet(
        raw_nimble_task, "raw_nimble", 1, 0, 1, 0, 0);
}
'@
    foreach ($posixFixture in @(
        @{ Name = 'raw_fopen_task.c'; Call = 'fopen("wallpaper", "rb");' },
        @{ Name = 'raw_fwrite_task.c'; Call = 'fwrite(0, 1, 1, stream);' },
        @{ Name = 'raw_fsync_task.c'; Call = 'fsync(fd);' },
        @{ Name = 'raw_rename_task.c'; Call = 'rename("old", "new");' },
        @{ Name = 'raw_remove_task.c'; Call = 'remove("wallpaper");' }
    )) {
        Set-Content -LiteralPath (
            Join-Path $runtimeFixture (
                'components/app/services/wallpaper/' +
                $posixFixture.Name)) -Encoding utf8 -Value @"
void start_posix_task(void) {
    $($posixFixture.Call)
    xTaskCreateStatic(posix_task, "posix", 1, 0, 1, 0, 0, 0);
}
"@
    }
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app/services/wallpaper/unrecognized_io_task.c')) `
        -Encoding utf8 -Value @'
#define TASK_HEADER "unrecognized_io.h"
#include TASK_HEADER
void start_unrecognized_io_task(void) {
    open64("wallpaper", 0);
    xTaskCreateStatic(unrecognized_task, "unrecognized", 1, 0, 1, 0, 0, 0);
}
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/misc/unrelated_open64_task.c')) `
        -Encoding utf8 -Value @'
void start_unrelated_open64_task(void) {
    open64("sensor", 0);
    xTaskCreateStatic(unrelated_task, "unrelated", 1, 0, 1, 0, 0, 0);
}
'@
    $runtimeFixtureViolations = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture)
    $runtimeFixtureCodes = @(
        $runtimeFixtureViolations |
            ForEach-Object { $_.Code } |
            Sort-Object -Unique)
    $runtimeFixtureFailures = [Collections.Generic.List[string]]::new()
    foreach ($requiredCode in @(
        'CALLBACK_CAPACITY_NOT_WIRED',
        'CALLBACK_QUEUE_NOT_ZERO_WAIT',
        'SPSC_CAPACITY_NOT_WIRED',
        'APP_UI_QUEUE_NOT_WIRED',
        'WORKER_POLL_BUDGET',
        'WORKER_MULTIPLE_COMMAND_ACTIONS',
        'CADENCE_BUDGET',
        'RESULT_DRAIN_BUDGET',
        'EXTRA_TASK_CREATE'
    )) {
        if ($runtimeFixtureCodes -cnotcontains $requiredCode) {
            $runtimeFixtureFailures.Add("missing:$requiredCode")
        }
    }
    $extraTaskViolations = @(
        $runtimeFixtureViolations |
            Where-Object { $_.Code -ceq 'EXTRA_TASK_CREATE' })
    $extraTaskNames = @(
        $extraTaskViolations |
            ForEach-Object { [IO.Path]::GetFileName($_.Path) } |
            Sort-Object -Unique)
    if ($extraTaskNames.Count -ne 11 -or
        $extraTaskNames -cnotcontains 'persistence_bridge.c' -or
        $extraTaskNames -cnotcontains 'new_store.c' -or
        $extraTaskNames -cnotcontains 'raw_nvs_task.c' -or
        $extraTaskNames -cnotcontains 'raw_spiffs_task.c' -or
        $extraTaskNames -cnotcontains 'raw_nimble_task.c' -or
        $extraTaskNames -cnotcontains 'raw_fopen_task.c' -or
        $extraTaskNames -cnotcontains 'raw_fwrite_task.c' -or
        $extraTaskNames -cnotcontains 'raw_fsync_task.c' -or
        $extraTaskNames -cnotcontains 'raw_rename_task.c' -or
        $extraTaskNames -cnotcontains 'raw_remove_task.c') {
        $runtimeFixtureFailures.Add(
            'task-scope:expected-storage+raw-io-families+ancestry')
    } elseif ($extraTaskNames -cnotcontains 'unrecognized_io_task.c' -or
        $extraTaskNames -ccontains 'unrelated_open64_task.c') {
        $runtimeFixtureFailures.Add(
            'task-scope:ancestry-vs-unrelated')
    }

    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_runtime.c') `
        -Encoding utf8 -Value @'
#define TASK_RUNTIME_PERIOD_MS 21U
#define TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK 3U
void start(void) {
    task_wallpaper_configure_result_drain_limit(
        task, TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK);
    allowed(); // blocking I/O follows
    eebadge_blob_read("wallpaper", 0, 0, 0, 0, 0);
    xTaskCreate(runtime, "business_runtime", 1, 0, 1, 0);
}
'@
    $pollutedRuntimeCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } |
            Sort-Object -Unique)
    if ($pollutedRuntimeCodes -cnotcontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add('missing:RUNTIME_WALLPAPER_IO')
    }
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_runtime.c') `
        -Encoding utf8 -Value @'
#define TASK_RUNTIME_PERIOD_MS 21U
#define TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK 3U
#define REPOSITORY_HEADER "wallpaper_repository.h"
#include REPOSITORY_HEADER
void start(void) {
    task_wallpaper_configure_result_drain_limit(
        task, TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK);
    xTaskCreate(runtime, "business_runtime", 1, 0, 1, 0);
}
'@
    $macroRuntimeCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($macroRuntimeCodes -cnotcontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add('missing:RUNTIME_MACRO_INCLUDE')
    }
    $runtimeAliasPath = Join-Path $runtimeFixture (
        'components/app/tasks/runtime_storage_alias.h')
    Set-Content -LiteralPath $runtimeAliasPath -Encoding utf8 -Value (
        '#define RUNTIME_STORAGE_READ eebadge_blob_read')
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_runtime.c') `
        -Encoding utf8 -Value @'
#include "runtime_storage_alias.h"
#define TASK_RUNTIME_PERIOD_MS 21U
#define TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK 3U
void start(void) {
    task_wallpaper_configure_result_drain_limit(
        task, TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK);
    RUNTIME_STORAGE_READ("wallpaper", 0, 0, 0, 0, 0);
    xTaskCreate(runtime, "business_runtime", 1, 0, 1, 0);
}
'@
    $aliasRuntimeCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($aliasRuntimeCodes -cnotcontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add('missing:RUNTIME_HEADER_ALIAS')
    }
    Set-Content -LiteralPath $runtimeAliasPath -Encoding utf8 -Value (
        '#define RUNTIME_STORAGE_READ safe_runtime_read')
    $cleanClosureCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($cleanClosureCodes -ccontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add('false-positive:RUNTIME_CLEAN_CLOSURE')
    }
    Set-Content -LiteralPath $runtimeAliasPath -Encoding utf8 -Value @'
static inline void runtime_storage_wrapper(void) {
    eebadge_blob_read("wallpaper", 0, 0, 0, 0, 0);
}
#define RUNTIME_STORAGE_READ safe_runtime_read
'@
    $inlineWrapperCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($inlineWrapperCodes -cnotcontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add('missing:RUNTIME_HEADER_INLINE_WRAPPER')
    }
    Set-Content -LiteralPath $runtimeAliasPath -Encoding utf8 -Value @'
#define RUNTIME_STORAGE_READ(...) eebadge_blob_read(__VA_ARGS__)
'@
    $functionAliasCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($functionAliasCodes -cnotcontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add('missing:RUNTIME_HEADER_FUNCTION_ALIAS')
    }
    Set-Content -LiteralPath $runtimeAliasPath -Encoding utf8 -Value @'
#define RUNTIME_STORAGE_READ \
    eebadge_blob_read
'@
    $continuedAliasCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($continuedAliasCodes -cnotcontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add('missing:RUNTIME_HEADER_CONTINUED_ALIAS')
    }
    Set-Content -LiteralPath $runtimeAliasPath -Encoding utf8 -Value @'
#if 0
static inline void inactive_runtime_storage_wrapper(void) {
    eebadge_blob_read("wallpaper", 0, 0, 0, 0, 0);
}
#define RUNTIME_STORAGE_READ \
    eebadge_blob_read
#endif
#define RUNTIME_STORAGE_READ safe_runtime_read
/* eebadge_blob_read("wallpaper", 0, 0, 0, 0, 0); */
// continued comment \
eebadge_blob_read("wallpaper", 0, 0, 0, 0, 0);
static const char *runtime_example =
    "eebadge_blob_read(\"wallpaper\", 0, 0, 0, 0, 0)";
'@
    $inactiveClosureCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($inactiveClosureCodes -ccontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add(
            'false-positive:RUNTIME_HEADER_INACTIVE_OR_LITERAL')
    }
    Set-Content -LiteralPath $runtimeAliasPath -Encoding utf8 -Value @'
static inline void runtime_indirect_storage(void) {
    void *reader = eebadge_blob_read;
    ((void (*)(void))reader)();
}
#define RUNTIME_STORAGE_READ safe_runtime_read
'@
    $headerPointerCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($headerPointerCodes -cnotcontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add('missing:RUNTIME_HEADER_API_POINTER')
    }
    Set-Content -LiteralPath $runtimeAliasPath -Encoding utf8 -Value @'
static void (*const safe_read)(void) = eebadge_blob_read;
#define RUNTIME_STORAGE_READ safe_runtime_read
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_runtime.c') `
        -Encoding utf8 -Value @'
#include "runtime_storage_alias.h"
#define TASK_RUNTIME_PERIOD_MS 21U
#define TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK 3U
void start(void) {
    task_wallpaper_configure_result_drain_limit(
        task, TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK);
    safe_read();
    xTaskCreate(runtime, "business_runtime", 1, 0, 1, 0);
}
'@
    $headerTopLevelPointerCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($headerTopLevelPointerCodes -cnotcontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add(
            'missing:RUNTIME_HEADER_TOP_LEVEL_API_POINTER')
    }
    Set-Content -LiteralPath $runtimeAliasPath -Encoding utf8 -Value (
        '#define RUNTIME_STORAGE_READ safe_runtime_read')
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_runtime.c') `
        -Encoding utf8 -Value @'
#include "runtime_storage_alias.h"
#define TASK_RUNTIME_PERIOD_MS 21U
#define TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK 3U
void start(void) {
    task_wallpaper_configure_result_drain_limit(
        task, TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK);
    void *reader = eebadge_blob_read;
    ((void (*)(void))reader)();
    xTaskCreate(runtime, "business_runtime", 1, 0, 1, 0);
}
'@
    $entryPointerCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($entryPointerCodes -cnotcontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add('missing:RUNTIME_ENTRY_API_POINTER')
    }
    Set-Content -LiteralPath $runtimeAliasPath -Encoding utf8 -Value @'
#define RUNTIME_JOIN(left, right) left ## right
#define RUNTIME_STORAGE_READ \
    RUNTIME_JOIN(eebadge_blob_, read)
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_runtime.c') `
        -Encoding utf8 -Value @'
#include "runtime_storage_alias.h"
#define TASK_RUNTIME_PERIOD_MS 21U
#define TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK 3U
void start(void) {
    task_wallpaper_configure_result_drain_limit(
        task, TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK);
    RUNTIME_STORAGE_READ("wallpaper", 0, 0, 0, 0, 0);
    xTaskCreate(runtime, "business_runtime", 1, 0, 1, 0);
}
'@
    $headerPasteCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($headerPasteCodes -cnotcontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add('missing:RUNTIME_HEADER_TOKEN_PASTE')
    }
    Set-Content -LiteralPath $runtimeAliasPath -Encoding utf8 -Value (
        '#define RUNTIME_STORAGE_READ safe_runtime_read')
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_runtime.c') `
        -Encoding utf8 -Value @'
#include "runtime_storage_alias.h"
#define TASK_RUNTIME_PERIOD_MS 21U
#define TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK 3U
#define RUNTIME_JOIN(left, right) left ## right
#define RUNTIME_STORAGE_CALL RUNTIME_JOIN(eebadge_blob_, read)
void start(void) {
    task_wallpaper_configure_result_drain_limit(
        task, TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK);
    RUNTIME_STORAGE_CALL("wallpaper", 0, 0, 0, 0, 0);
    xTaskCreate(runtime, "business_runtime", 1, 0, 1, 0);
}
'@
    $entryPasteCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($entryPasteCodes -cnotcontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add('missing:RUNTIME_ENTRY_TOKEN_PASTE')
    }
    Set-Content -LiteralPath $runtimeAliasPath -Encoding utf8 -Value @'
static void (*const safe_read)(void) = safe_runtime_read;
#define RUNTIME_STORAGE_READ safe_runtime_read
static inline void runtime_safe_pointer(void) {
    void *reader = safe_runtime_read;
    ((void (*)(void))reader)();
}
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_runtime.c') `
        -Encoding utf8 -Value @'
#include "runtime_storage_alias.h"
#define TASK_RUNTIME_PERIOD_MS 21U
#define TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK 3U
#if 0
#define RUNTIME_JOIN(left, right) left ## right
void *inactive_reader = eebadge_blob_read;
#endif
void start(void) {
    task_wallpaper_configure_result_drain_limit(
        task, TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK);
    safe_read();
    void *reader = safe_runtime_read;
    ((void (*)(void))reader)();
    /* eebadge_blob_read; RUNTIME_JOIN(eebadge_blob_, read); */
    const char *example = "eebadge_blob_read RUNTIME_JOIN(a, b)";
    xTaskCreate(runtime, "business_runtime", 1, 0, 1, 0);
}
'@
    $safePointerCodes = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
            ForEach-Object { $_.Code } | Sort-Object -Unique)
    if ($safePointerCodes -ccontains 'RUNTIME_WALLPAPER_IO') {
        $runtimeFixtureFailures.Add(
            'false-positive:RUNTIME_SAFE_POINTER_OR_INACTIVE_PASTE')
    }

    $uiStateFixturePath = Join-Path $runtimeFixture (
        'components/app_bridge/include/eebadge/events/ui_state.h')
    $uiExtraFixturePath = Join-Path $runtimeFixture (
        'components/app_bridge/include/eebadge/events/wallpaper_ui_extra.h')
    function Test-IsolatedUiFixture {
        param(
            [Parameter(Mandatory = $true)][string]$Name,
            [Parameter(Mandatory = $true)][string]$Header,
            [Parameter(Mandatory = $true)]
            [AllowEmptyCollection()][string[]]$ExpectedCodes,
            [string]$ExtraHeader = 'typedef uint32_t app_ui_included_value_t;'
        )
        Set-Content -LiteralPath $uiExtraFixturePath `
            -Encoding utf8 -Value $ExtraHeader
        Set-Content -LiteralPath $uiStateFixturePath `
            -Encoding utf8 -Value $Header
        try {
            $actualCodes = @(
                Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture |
                    Where-Object { $_.Code -like 'WALLPAPER_UI_*' } |
                    ForEach-Object { $_.Code } |
                    Sort-Object -Unique)
        } catch {
            $runtimeFixtureFailures.Add(
                "ui-$Name`:error=$($_.Exception.Message)")
            return
        }
        $expected = @($ExpectedCodes | Sort-Object -Unique)
        $difference = @(
            Compare-Object -ReferenceObject $expected `
                -DifferenceObject $actualCodes)
        if ($difference.Count -ne 0) {
            $runtimeFixtureFailures.Add(
                "ui-$Name`:expected=$($expected -join '+')" +
                ";actual=$($actualCodes -join '+')")
        }
    }

    Test-IsolatedUiFixture -Name 'clean-complex' `
        -Header $cleanUiHeader -ExtraHeader $cleanExtraHeader `
        -ExpectedCodes @()
    Test-IsolatedUiFixture -Name 'pointer' -ExpectedCodes @(
        'WALLPAPER_UI_POINTER') -Header @'
#define APP_UI_QUEUE_CAPACITY 16U
typedef uint8_t *app_ui_pointer_t;
typedef struct { uint8_t kind; } app_ui_wallpaper_item_t;
typedef struct {
    app_ui_pointer_t value;
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    Test-IsolatedUiFixture -Name 'pixels' -ExpectedCodes @(
        'WALLPAPER_UI_PIXELS') -Header @'
#define APP_UI_QUEUE_CAPACITY 16U
typedef struct { uint8_t kind; } app_ui_wallpaper_item_t;
typedef struct {
    union { uint16_t rgb565[4]; } image;
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    Test-IsolatedUiFixture -Name 'missing-include' -ExpectedCodes @(
        'WALLPAPER_UI_HEADER_INCLUDE') -Header @'
#include "missing_wallpaper_type.h"
#define APP_UI_QUEUE_CAPACITY 16U
typedef struct { uint8_t kind; } app_ui_wallpaper_item_t;
typedef struct {
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    Test-IsolatedUiFixture -Name 'unknown-type' -ExpectedCodes @(
        'WALLPAPER_UI_UNKNOWN_TYPE') -Header @'
#define APP_UI_QUEUE_CAPACITY 16U
typedef struct { uint8_t kind; } app_ui_wallpaper_item_t;
typedef struct {
    app_ui_unknown_payload_t unknown;
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    Test-IsolatedUiFixture -Name 'duplicate-definition' -ExpectedCodes @(
        'WALLPAPER_UI_DUPLICATE_TYPE') -Header @'
#define APP_UI_QUEUE_CAPACITY 16U
#if APP_UI_UNSAFE_BRANCH
typedef uint8_t *app_ui_conditional_value_t;
#else
typedef uint32_t app_ui_conditional_value_t;
#endif
typedef struct { uint8_t kind; } app_ui_wallpaper_item_t;
typedef struct {
    app_ui_conditional_value_t value;
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    Set-Content -LiteralPath $outsideHeader -Encoding utf8 -Value @'
typedef uint8_t *app_ui_outside_pointer_t;
'@
    $traversalInclude = '../../../../../../' +
        [IO.Path]::GetFileName($outsideHeader)
    Test-IsolatedUiFixture -Name 'traversal' -ExpectedCodes @(
        'WALLPAPER_UI_HEADER_BOUNDARY') -Header @"
#include "$traversalInclude"
#define APP_UI_QUEUE_CAPACITY 16U
typedef struct { uint8_t kind; } app_ui_wallpaper_item_t;
typedef struct {
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
"@
    Test-IsolatedUiFixture -Name 'commented-include' `
        -ExpectedCodes @() -Header @'
// #include "missing_commented_header.h"
#define APP_UI_QUEUE_CAPACITY 16U
typedef struct { uint8_t kind; } app_ui_wallpaper_item_t;
typedef struct {
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    Test-IsolatedUiFixture -Name 'if-zero-include' `
        -ExpectedCodes @() -Header @'
#if 0
#include "missing_inactive_header.h"
#endif
#define APP_UI_QUEUE_CAPACITY 16U
typedef struct { uint8_t kind; } app_ui_wallpaper_item_t;
typedef struct {
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    Test-IsolatedUiFixture -Name 'elif-one-include' -ExpectedCodes @(
        'WALLPAPER_UI_HEADER_INCLUDE') -Header @'
#if 0
#include "missing_first_inactive_header.h"
#elif 1
#include "missing_active_elif_header.h"
#endif
#define APP_UI_QUEUE_CAPACITY 16U
typedef struct { uint8_t kind; } app_ui_wallpaper_item_t;
typedef struct {
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    Test-IsolatedUiFixture -Name 'else-safe-include' `
        -ExpectedCodes @() -Header @'
#if 0
#include "missing_first_inactive_header.h"
#elif 0
#include "missing_second_inactive_header.h"
#else
#include "wallpaper_ui_extra.h"
#endif
#define APP_UI_QUEUE_CAPACITY 16U
typedef struct { uint8_t kind; } app_ui_wallpaper_item_t;
typedef struct {
    app_ui_included_value_t value;
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    Test-IsolatedUiFixture -Name 'inactive-pointer-active-scalar' `
        -ExpectedCodes @() -Header @'
#if 0
typedef uint8_t *app_ui_branch_value_t;
#elif 1
typedef uint32_t app_ui_branch_value_t;
#endif
#define APP_UI_QUEUE_CAPACITY 16U
typedef struct { uint8_t kind; } app_ui_wallpaper_item_t;
typedef struct {
    app_ui_branch_value_t value;
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    Test-IsolatedUiFixture -Name 'active-pointer-inactive-scalar' `
        -ExpectedCodes @('WALLPAPER_UI_POINTER') -Header @'
#if 1
typedef uint8_t *app_ui_branch_value_t;
#else
typedef uint32_t app_ui_branch_value_t;
#endif
#define APP_UI_QUEUE_CAPACITY 16U
typedef struct { uint8_t kind; } app_ui_wallpaper_item_t;
typedef struct {
    app_ui_branch_value_t value;
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    foreach ($duplicateRoot in @('components/duplicate_a', 'main/duplicate_b')) {
        New-Item -ItemType Directory -Path (
            Join-Path $runtimeFixture $duplicateRoot) -Force | Out-Null
        Set-Content -LiteralPath (
            Join-Path $runtimeFixture (
                "$duplicateRoot/wallpaper_ui_extra.h")) `
            -Encoding utf8 -Value 'typedef uint8_t *wrong_duplicate_t;'
        Set-Content -LiteralPath (
            Join-Path $runtimeFixture (
                "$duplicateRoot/ambiguous_value.h")) `
            -Encoding utf8 -Value 'typedef uint32_t ambiguous_value_t;'
    }
    Test-IsolatedUiFixture -Name 'local-precedence' `
        -ExpectedCodes @() -ExtraHeader $cleanExtraHeader `
        -Header $cleanUiHeader
    Test-IsolatedUiFixture -Name 'ambiguous-nonlocal' -ExpectedCodes @(
        'WALLPAPER_UI_HEADER_INCLUDE') -Header @'
#include "ambiguous_value.h"
#define APP_UI_QUEUE_CAPACITY 16U
typedef struct { uint8_t kind; } app_ui_wallpaper_item_t;
typedef struct {
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    if ($runtimeFixtureFailures.Count -ne 0) {
        throw "Wallpaper runtime fixture failures: $(
            $runtimeFixtureFailures -join ', ')"
    }
} finally {
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    $fixtureFull = [IO.Path]::GetFullPath($runtimeFixture)
    if ($fixtureFull.StartsWith(
            $tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
        (Test-Path -LiteralPath $fixtureFull)) {
        Remove-Item -LiteralPath $fixtureFull -Recurse -Force
    }
    $outsideFull = [IO.Path]::GetFullPath($outsideHeader)
    if ($outsideFull.StartsWith(
            $tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
        (Test-Path -LiteralPath $outsideFull -PathType Leaf)) {
        Remove-Item -LiteralPath $outsideFull -Force
    }
}

$animationApi = Join-Path $projectRoot (
    'components/wallpaper_animation/include/eebadge/' +
    'wallpaper_animation_player.h')
$animationCore = Join-Path $projectRoot (
    'components/wallpaper_animation/wallpaper_animation_player_core.c')
$animationCoreHeader = Join-Path $projectRoot (
    'components/wallpaper_animation/wallpaper_animation_player_core.h')
$animationWorker = Join-Path $projectRoot (
    'components/wallpaper_animation/wallpaper_animation_player.c')
$bspCMakePath = Join-Path $projectRoot (
    'components/bsp_eebadge/CMakeLists.txt')
$rebindContractArtifacts = @(
    (Join-Path (Split-Path -Parent $projectRoot) (
        'docs/protocols/wallpaper-rebind-v1.md')),
    (Join-Path $projectRoot (
        'tests/architecture/wallpaper-rebind-contract.test.ps1'))
)
foreach ($artifact in $rebindContractArtifacts) {
    if (-not (Test-Path -LiteralPath $artifact -PathType Leaf)) {
        throw "Wallpaper rebind contract artifact is missing: $artifact"
    }
}
foreach ($path in @(
        $animationApi, $animationCore, $animationCoreHeader,
        $animationWorker, $bspCMakePath)) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Animated wallpaper player boundary is missing: $path"
    }
}
$animationApiText = Get-Content -Raw -LiteralPath $animationApi
$animationCoreText = Get-Content -Raw -LiteralPath $animationCore
$animationCoreHeaderText = Get-Content -Raw -LiteralPath $animationCoreHeader
$animationWorkerText = Get-Content -Raw -LiteralPath $animationWorker
$bspCMakeText = Get-Content -Raw -LiteralPath $bspCMakePath
if (($animationCoreText + $animationCoreHeaderText) -match
        '(?i)(eebadge/storage|spiffs|freertos|\besp_|\blv_|\bbsp_|\bapp_|\bui_)') {
    throw 'Animated wallpaper core must remain storage/task/LVGL-free'
}
if (($animationApiText + $animationWorkerText) -match
        '(?i)(lvgl|\blv_|esp_lcd|esp_lvgl|bsp_private|bsp_display|\bbsp_|\bapp_|\bui_|GPIO_NUM_|CONFIG_EEBADGE_[A-Z0-9_]*GPIO)') {
    throw 'Animated wallpaper player crossed the LVGL/BSP/app/UI/board boundary'
}
foreach ($token in @(
        'eebadge_directory_blob_reader_open(',
        'eebadge_directory_blob_reader_read(',
        'eebadge_directory_blob_reader_close(',
        'wallpaper_animation_read_frame(')) {
    if (-not $animationWorkerText.Contains($token)) {
        throw "Animated wallpaper player persistent-reader edge is missing: $token"
    }
}
if ($bspCMakeText -match '(?i)\bwallpaper_animation\b' -or
    @(Get-ChildItem -LiteralPath (Split-Path -Parent $bspCMakePath) `
        -Recurse -File | Where-Object {
            $_.Name -match '(?i)wallpaper_animation'
        }).Count -ne 0) {
    throw 'BSP must not contain or depend on the animation player'
}
Write-Output 'EEBADGE_PROJECT_STRUCTURE_OK legacy_paths=0 animation_player=above-bsp'
