[CmdletBinding()]
param(
    [switch]$VerifyOnly,
    [switch]$NoRun
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')

function Get-EEBadgeSourceLock {
    param([string]$ProjectRoot = (Get-EEBadgeProjectRoot))

    $path = Join-Path $ProjectRoot 'porting/source-lock.json'
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Missing migration source lock: $path"
    }
    $lock = Get-Content -Raw -LiteralPath $path | ConvertFrom-Json
    if ($lock.schemaVersion -ne 1 -or
        $null -eq $lock.sources.eepakiFirmware -or
        $null -eq $lock.sources.simulator) {
        throw "Invalid migration source lock: $path"
    }
    $lock
}

function Resolve-EEBadgeSourceRepository {
    param(
        [Parameter(Mandatory = $true)][string]$SourceId,
        [Parameter(Mandatory = $true)]$SourceLock
    )

    $property = $SourceLock.sources.PSObject.Properties[$SourceId]
    if ($null -eq $property) {
        throw "Unknown migration source: $SourceId"
    }
    $source = $property.Value
    $candidates = [Collections.Generic.List[string]]::new()
    $environmentName = [string]$source.rootEnvironmentVariable
    if (-not [string]::IsNullOrWhiteSpace($environmentName)) {
        $environmentPath = [Environment]::GetEnvironmentVariable($environmentName)
        if (-not [string]::IsNullOrWhiteSpace($environmentPath)) {
            $candidates.Add($environmentPath)
        }
    }
    foreach ($candidate in @($source.localCandidates)) {
        if (-not [string]::IsNullOrWhiteSpace([string]$candidate)) {
            $candidates.Add([string]$candidate)
        }
    }
    foreach ($candidate in $candidates) {
        $full = [IO.Path]::GetFullPath($candidate)
        if (Test-Path -LiteralPath $full -PathType Container) {
            $top = (& git -C $full rev-parse --show-toplevel 2>$null)
            if ($LASTEXITCODE -eq 0 -and
                [IO.Path]::GetFullPath($top.Trim()) -ieq $full.TrimEnd('\', '/')) {
                return $full
            }
        }
    }
    throw (
        "Could not resolve source repository '$SourceId'. Set " +
        "$environmentName to the reviewed local clone.")
}

function Assert-EEBadgeSourceRepository {
    param(
        [Parameter(Mandatory = $true)][string]$RepositoryRoot,
        [Parameter(Mandatory = $true)][string]$ExpectedCommit,
        [scriptblock]$ItemResolver
    )

    $root = [IO.Path]::GetFullPath($RepositoryRoot)
    $item = if ($ItemResolver) {
        & $ItemResolver $root
    } else {
        Get-Item -LiteralPath $root -Force
    }
    if (($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
        throw "Source repository root cannot be a reparse point: $root"
    }
    $gitPath = Join-Path $root '.git'
    $gitItem = if ($ItemResolver) {
        & $ItemResolver $gitPath
    } else {
        Get-Item -LiteralPath $gitPath -Force -ErrorAction Stop
    }
    if (($gitItem.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
        throw "Source repository metadata cannot be a reparse point: $root"
    }
    $resolved = (& git -C $root rev-parse "$ExpectedCommit`^{commit}" 2>$null).Trim()
    if ($LASTEXITCODE -ne 0 -or $resolved -cne $ExpectedCommit) {
        throw "Locked source commit is unavailable: $ExpectedCommit"
    }
}

function Test-EEBadgeCanonicalRelativePath {
    param([Parameter(Mandatory = $true)][string]$Path)

    if ([IO.Path]::IsPathRooted($Path) -or
        $Path -match '[\\:"\x00-\x1f]' -or
        $Path.StartsWith('/') -or $Path.EndsWith('/')) {
        return $false
    }
    $segments = @($Path -split '/')
    if ($segments.Count -eq 0 -or
        @($segments | Where-Object { $_ -in @('', '.', '..') }).Count -ne 0) {
        return $false
    }
    $true
}

function Assert-EEBadgeSourceMapEntry {
    param(
        [Parameter(Mandatory = $true)]$Entry,
        [Parameter(Mandatory = $true)][string]$ProjectRoot,
        [Parameter(Mandatory = $true)]$Lock
    )

    foreach ($name in @(
        'sourceId', 'source', 'destination', 'classification', 'responsibility'
    )) {
        if ($null -eq $Entry.PSObject.Properties[$name] -or
            [string]::IsNullOrWhiteSpace([string]$Entry.$name)) {
            throw "Source map entry is missing $name"
        }
    }
    $sourceProperty = $Lock.sources.PSObject.Properties[
        [string]$Entry.sourceId]
    if ($null -eq $sourceProperty) {
        throw "Unknown sourceId: $($Entry.sourceId)"
    }
    if (-not (Test-EEBadgeCanonicalRelativePath ([string]$Entry.source)) -or
        -not ([string]$Entry.source).StartsWith(
            [string]$sourceProperty.Value.allowedPrefix,
            [StringComparison]::Ordinal)) {
        throw "Non-canonical or out-of-scope source path: $($Entry.source)"
    }
    if (-not (Test-EEBadgeCanonicalRelativePath ([string]$Entry.destination))) {
        throw "Non-canonical destination path: $($Entry.destination)"
    }
    if ([string]$Entry.classification -notin @(
        'adapt-required', 'unchanged', 'test-support'
    )) {
        throw "Unsupported source classification: $($Entry.classification)"
    }
    $prefixes = @{
        'bsp' = 'components/bsp_eebadge/'
        'app-domain' = 'components/app/domain/'
        'app-provider' = 'components/app/providers/'
        'app-task' = 'components/app/tasks/'
        'ui' = 'components/ui/'
        'test-support' = 'tests/'
    }
    $responsibility = [string]$Entry.responsibility
    if (-not $prefixes.ContainsKey($responsibility) -or
        -not ([string]$Entry.destination).StartsWith(
            $prefixes[$responsibility], [StringComparison]::Ordinal)) {
        throw (
            "Destination does not match responsibility '$responsibility': " +
            [string]$Entry.destination)
    }
    Assert-EEBadgeWorkspacePath -ProjectRoot $ProjectRoot `
        -Path (Join-Path $ProjectRoot ([string]$Entry.destination)) | Out-Null
}

function ConvertTo-EEBadgeProcessArgument {
    param([Parameter(Mandatory = $true)][string]$Value)

    $escaped = [regex]::Replace($Value, '(\\*)"', '$1$1\\"')
    $escaped = [regex]::Replace($escaped, '(\\+)$', '$1$1')
    '"' + $escaped + '"'
}

function Get-EEBadgeGitBlobBytes {
    param(
        [Parameter(Mandatory = $true)][string]$RepositoryRoot,
        [Parameter(Mandatory = $true)][string]$Revision
    )

    $startInfo = [Diagnostics.ProcessStartInfo]::new()
    $startInfo.FileName = 'git'
    $arguments = @('-C', $RepositoryRoot, 'cat-file', 'blob', $Revision)
    if ($null -ne $startInfo.PSObject.Properties['ArgumentList']) {
        foreach ($argument in $arguments) {
            [void]$startInfo.ArgumentList.Add($argument)
        }
    } else {
        $startInfo.Arguments = (
            $arguments | ForEach-Object {
                ConvertTo-EEBadgeProcessArgument -Value $_
            }) -join ' '
    }
    $startInfo.UseShellExecute = $false
    $startInfo.RedirectStandardOutput = $true
    $startInfo.RedirectStandardError = $true
    $process = [Diagnostics.Process]::new()
    $process.StartInfo = $startInfo
    if (-not $process.Start()) {
        throw 'Could not start git cat-file'
    }
    $memory = [IO.MemoryStream]::new()
    try {
        $process.StandardOutput.BaseStream.CopyTo($memory)
        $stderr = $process.StandardError.ReadToEnd()
        $process.WaitForExit()
        if ($process.ExitCode -ne 0) {
            throw "Git blob read failed for ${Revision}: $stderr"
        }
        $memory.ToArray()
    } finally {
        $memory.Dispose()
        $process.Dispose()
    }
}

function Get-EEBadgeBytesSha256 {
    param([Parameter(Mandatory = $true)][byte[]]$Bytes)

    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        -join @(
            $sha.ComputeHash($Bytes) |
                ForEach-Object { $_.ToString('x2') }
        )
    } finally {
        $sha.Dispose()
    }
}

function Assert-EEBadgeUnchangedDestination {
    param(
        [Parameter(Mandatory = $true)][string]$DestinationPath,
        [Parameter(Mandatory = $true)][byte[]]$SourceBytes
    )

    if (-not (Test-Path -LiteralPath $DestinationPath -PathType Leaf)) {
        return
    }
    $destinationHash = Get-EEBadgeSha256 -Path $DestinationPath
    $sourceHash = Get-EEBadgeBytesSha256 -Bytes $SourceBytes
    if ($destinationHash -cne $sourceHash) {
        throw "Unchanged migration destination drift: $DestinationPath"
    }
}

function Assert-EEBadgeNoDirectSourceReferences {
    param([Parameter(Mandatory = $true)][string]$ProjectRoot)

    $buildFiles = @(
        Get-ChildItem -LiteralPath $ProjectRoot -Recurse -File -Force |
            Where-Object {
                $_.FullName -notmatch
                    '[\\/](?:\.git|\.toolchain|\.cache|build|artifacts|managed_components)[\\/]' -and
                ($_.Name -ceq 'CMakeLists.txt' -or
                 $_.Extension -ceq '.cmake' -or
                 $_.Name -ceq 'idf_component.yml')
            }
    )
    foreach ($file in $buildFiles) {
        $text = [IO.File]::ReadAllText(
            $file.FullName, [Text.Encoding]::UTF8)
        if ($text -match '(?i)(?:^|[/"''])(?:[A-Za-z]:[/\\][^"'']*)?simulator[/\\]') {
            throw "Build metadata directly references simulator source: $($file.FullName)"
        }
    }
}

function Invoke-EEBadgeSourceImport {
    [CmdletBinding()]
    param(
        [string]$ProjectRoot = (Get-EEBadgeProjectRoot),
        [switch]$VerifyOnly
    )

    $root = [IO.Path]::GetFullPath($ProjectRoot)
    $lock = Get-EEBadgeSourceLock -ProjectRoot $root
    $mapPath = Join-Path $root 'porting/source-map.json'
    if (-not (Test-Path -LiteralPath $mapPath -PathType Leaf)) {
        throw "Missing migration source map: $mapPath"
    }
    $map = Get-Content -Raw -LiteralPath $mapPath | ConvertFrom-Json
    if ($map.schemaVersion -ne 1 -or @($map.files).Count -eq 0) {
        throw "Invalid migration source map: $mapPath"
    }

    $repositories = @{}
    foreach ($sourceProperty in $lock.sources.PSObject.Properties) {
        $repository = Resolve-EEBadgeSourceRepository `
            -SourceId $sourceProperty.Name -SourceLock $lock
        Assert-EEBadgeSourceRepository -RepositoryRoot $repository `
            -ExpectedCommit ([string]$sourceProperty.Value.commit)
        $repositories[$sourceProperty.Name] = $repository
    }
    Assert-EEBadgeNoDirectSourceReferences -ProjectRoot $root

    $seenSources = @{}
    $seenDestinations = @{}
    $sourceRecords = [Collections.Generic.List[string]]::new()
    $verified = 0
    $pending = 0
    foreach ($entry in @($map.files)) {
        Assert-EEBadgeSourceMapEntry -Entry $entry `
            -ProjectRoot $root -Lock $lock
        $sourceKey = "$($entry.sourceId)`0$($entry.source)"
        if ($seenSources.ContainsKey($sourceKey) -or
            $seenDestinations.ContainsKey([string]$entry.destination)) {
            throw "Duplicate source or destination mapping: $($entry.source)"
        }
        $seenSources[$sourceKey] = $true
        $seenDestinations[[string]$entry.destination] = $true

        $source = $lock.sources.PSObject.Properties[
            [string]$entry.sourceId].Value
        $revision = "$($source.commit):$($entry.source)"
        $bytes = Get-EEBadgeGitBlobBytes `
            -RepositoryRoot $repositories[[string]$entry.sourceId] `
            -Revision $revision
        $sourceRecords.Add(
            "$($entry.sourceId)`0$($entry.source)`0" +
            (Get-EEBadgeBytesSha256 -Bytes $bytes))
        # The source map remains a historical provenance record. Retired UI
        # mappings must never restore the old Launcher or overwrite main UI.
        if (([string]$entry.destination).StartsWith(
                'components/ui/', [StringComparison]::Ordinal)) {
            Write-Verbose "Retired UI source mapping: $($entry.destination)"
            continue
        }
        $destination = Join-Path $root ([string]$entry.destination)
        if ([string]$entry.classification -eq 'unchanged') {
            Assert-EEBadgeUnchangedDestination `
                -DestinationPath $destination -SourceBytes $bytes
        }
        if (Test-Path -LiteralPath $destination -PathType Leaf) {
            $verified++
            continue
        }
        $pending++
        if (-not $VerifyOnly -and
            [string]$entry.classification -in @('unchanged', 'test-support')) {
            $parent = Split-Path -Parent $destination
            New-EEBadgeWorkspaceDirectory -ProjectRoot $root `
                -Path $parent | Out-Null
            if (Test-Path -LiteralPath $destination) {
                throw "Importer refuses to overwrite destination: $destination"
            }
            [IO.File]::WriteAllBytes($destination, $bytes)
        }
    }
    $sourcePayload = [Text.Encoding]::UTF8.GetBytes(
        (@($sourceRecords | Sort-Object) -join "`n"))
    $sourceSetSha256 = Get-EEBadgeBytesSha256 -Bytes $sourcePayload
    if ([string]$map.sourceSetSha256 -cne $sourceSetSha256) {
        throw (
            "Migration source set SHA-256 drift: expected " +
            "$($map.sourceSetSha256), found $sourceSetSha256")
    }
    $verifyFlag = if ($VerifyOnly) { 1 } else { 0 }
    Write-Output (
        "EEBADGE_SOURCE_IMPORT_OK verify_only=$verifyFlag " +
        "mapped=$(@($map.files).Count) present=$verified pending=$pending " +
        "sha256=$sourceSetSha256")
}

if (-not $NoRun) {
    Invoke-EEBadgeSourceImport -VerifyOnly:$VerifyOnly
}
