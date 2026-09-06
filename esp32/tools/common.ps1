Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Get-EEBadgeProjectRoot {
    [IO.Path]::GetFullPath((Split-Path -Parent $PSScriptRoot))
}

function Read-EEBadgeEnvironmentLock {
    param([string]$ProjectRoot = (Get-EEBadgeProjectRoot))

    $path = Join-Path $ProjectRoot 'environment.lock.json'
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Missing environment lock: $path"
    }
    $lock = [IO.File]::ReadAllText(
        (Resolve-Path -LiteralPath $path), [Text.Encoding]::UTF8) |
        ConvertFrom-Json
    if ($lock.schemaVersion -ne 1 -or
        [string]::IsNullOrWhiteSpace([string]$lock.target) -or
        [string]::IsNullOrWhiteSpace([string]$lock.espIdf.commit)) {
        throw "Invalid environment lock: $path"
    }
    $lock
}

function Assert-EEBadgeWorkspacePath {
    param(
        [Parameter(Mandatory = $true)][string]$ProjectRoot,
        [Parameter(Mandatory = $true)][string]$Path
    )

    $root = [IO.Path]::GetFullPath($ProjectRoot).TrimEnd(
        [IO.Path]::DirectorySeparatorChar,
        [IO.Path]::AltDirectorySeparatorChar)
    $candidate = [IO.Path]::GetFullPath($Path)
    $prefix = $root + [IO.Path]::DirectorySeparatorChar
    if ($candidate -cne $root -and
        -not $candidate.StartsWith(
            $prefix, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Path escapes the EEBadge project: $candidate"
    }

    $cursor = $candidate
    while ($cursor.Length -ge $root.Length) {
        if (Test-Path -LiteralPath $cursor) {
            $item = Get-Item -LiteralPath $cursor -Force
            if (($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
                throw "Reparse points are not trusted in controlled paths: $cursor"
            }
        }
        if ($cursor -ceq $root) {
            break
        }
        $parent = Split-Path -Parent $cursor
        if ([string]::IsNullOrWhiteSpace($parent) -or $parent -ceq $cursor) {
            break
        }
        $cursor = $parent
    }

    $candidate
}

function Get-EEBadgeEnvironmentLayout {
    param([string]$ProjectRoot = (Get-EEBadgeProjectRoot))

    $root = [IO.Path]::GetFullPath($ProjectRoot)
    $lock = Read-EEBadgeEnvironmentLock -ProjectRoot $root
    $toolchain = Join-Path $root '.toolchain'
    [pscustomobject]@{
        ProjectRoot = $root
        ToolchainRoot = Assert-EEBadgeWorkspacePath `
            -ProjectRoot $root -Path $toolchain
        IdfPath = Assert-EEBadgeWorkspacePath `
            -ProjectRoot $root -Path (Join-Path $root $lock.espIdf.directory)
        IdfToolsPath = Assert-EEBadgeWorkspacePath `
            -ProjectRoot $root -Path (Join-Path $root $lock.paths.idfTools)
        BuildRoot = Assert-EEBadgeWorkspacePath `
            -ProjectRoot $root -Path (Join-Path $root $lock.paths.build)
        ArtifactsRoot = Assert-EEBadgeWorkspacePath `
            -ProjectRoot $root -Path (Join-Path $root $lock.paths.artifacts)
        CacheRoot = Assert-EEBadgeWorkspacePath `
            -ProjectRoot $root -Path (Join-Path $root $lock.paths.cache)
        ManifestPath = Assert-EEBadgeWorkspacePath `
            -ProjectRoot $root `
            -Path (Join-Path $root "$($lock.paths.artifacts)/build-manifest.json")
    }
}

function Get-EEBadgeBoardProfile {
    param(
        [string]$ProjectRoot = (Get-EEBadgeProjectRoot),
        [Parameter(Mandatory = $true)]
        [ValidateSet('eebadge_v1', 'eebadge_s3')]
        [string]$Board
    )

    $root = [IO.Path]::GetFullPath($ProjectRoot)
    $layout = Get-EEBadgeEnvironmentLayout -ProjectRoot $root
    $settings = switch ($Board) {
        'eebadge_v1' {
            @{
                Build = 'build-v1'
                Sdkconfig = 'sdkconfig.v1'
                Overlay = 'sdkconfig.defaults.eebadge_v1'
                Manifest = 'build-manifest-v1.json'
            }
        }
        'eebadge_s3' {
            @{
                Build = 'build-s3'
                Sdkconfig = 'sdkconfig.s3'
                Overlay = 'sdkconfig.defaults.eebadge_s3'
                Manifest = 'build-manifest-s3.json'
            }
        }
    }

    [pscustomobject]@{
        Board = $Board
        BuildRoot = Assert-EEBadgeWorkspacePath `
            -ProjectRoot $root -Path (Join-Path $root $settings.Build)
        Sdkconfig = Assert-EEBadgeWorkspacePath `
            -ProjectRoot $root -Path (Join-Path $root $settings.Sdkconfig)
        Overlay = Assert-EEBadgeWorkspacePath `
            -ProjectRoot $root -Path (Join-Path $root $settings.Overlay)
        ManifestPath = Assert-EEBadgeWorkspacePath `
            -ProjectRoot $root `
            -Path (Join-Path $layout.ArtifactsRoot $settings.Manifest)
    }
}

function New-EEBadgeWorkspaceDirectory {
    param(
        [Parameter(Mandatory = $true)][string]$ProjectRoot,
        [Parameter(Mandatory = $true)][string]$Path
    )

    $validated = Assert-EEBadgeWorkspacePath `
        -ProjectRoot $ProjectRoot -Path $Path
    if (-not (Test-Path -LiteralPath $validated)) {
        New-Item -ItemType Directory -Path $validated | Out-Null
    }
    Assert-EEBadgeWorkspacePath -ProjectRoot $ProjectRoot -Path $validated
}

function Get-EEBadgeSha256 {
    param([Parameter(Mandatory = $true)][string]$Path)

    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "Missing file for SHA-256: $Path"
    }
    (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Get-EEBadgeGitCommit {
    param([string]$ProjectRoot = (Get-EEBadgeProjectRoot))

    $commit = (& git -C $ProjectRoot rev-parse HEAD)
    if ($LASTEXITCODE -ne 0) {
        throw 'Could not resolve the EEBadge Git commit'
    }
    $commit.Trim()
}

function Get-EEBadgeSourceDigest {
    param([string]$ProjectRoot = (Get-EEBadgeProjectRoot))

    $root = [IO.Path]::GetFullPath($ProjectRoot).TrimEnd(
        [IO.Path]::DirectorySeparatorChar,
        [IO.Path]::AltDirectorySeparatorChar)
    $excluded = '(?i)^(?:\.git|\.toolchain|\.cache|build(?:-(?:v1|s3))?|artifacts|managed_components)(?:/|$)|^(?:dependencies\.lock(?:\.eebadge_(?:v1|s3))?|sdkconfig(?:\.(?:v1|s3))?(?:\.old)?)$'
    $gitPaths = @(
        & git -c core.quotepath=false -C $root ls-files `
            --cached --others --exclude-standard -- 2>$null
    )
    if ($LASTEXITCODE -ne 0) {
        throw 'Could not resolve the EEBadge Git source set'
    }

    $paths = [Collections.Generic.List[object]]::new()
    foreach ($gitPath in $gitPaths) {
        if ($null -eq $gitPath -or $gitPath.Length -eq 0) {
            continue
        }
        $relative = $gitPath.Replace('\', '/')
        if ($relative -match $excluded) {
            continue
        }
        $fullName = Join-Path $root $relative
        if (Test-Path -LiteralPath $fullName -PathType Leaf) {
            $paths.Add([pscustomobject]@{
                Relative = $relative
                FullName = $fullName
            })
        }
    }
    $paths.Sort([Comparison[object]]{
        param($left, $right)
        [StringComparer]::Ordinal.Compare($left.Relative, $right.Relative)
    })
    $lines = foreach ($path in $paths) {
        "$($path.Relative)`0$(Get-EEBadgeSha256 -Path $path.FullName)"
    }
    $payload = [Text.Encoding]::UTF8.GetBytes($lines -join "`n")
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        -join @(
            $sha.ComputeHash($payload) |
                ForEach-Object { $_.ToString('x2') }
        )
    } finally {
        $sha.Dispose()
    }
}

function Get-EEBadgeRequiredBuildArtifacts {
    @(
        'eebadge.bin',
        'eebadge.elf',
        'ota_data_initial.bin',
        'config/sdkconfig.json',
        'bootloader/bootloader.bin',
        'partition_table/partition-table.bin',
        'flasher_args.json',
        'flash_args',
        'project_description.json'
    )
}

function New-EEBadgeBuildArtifactRecord {
    param(
        [Parameter(Mandatory = $true)][string]$ProjectRoot,
        [Parameter(Mandatory = $true)][string]$Path
    )

    $validated = Assert-EEBadgeWorkspacePath `
        -ProjectRoot $ProjectRoot -Path $Path
    if (-not (Test-Path -LiteralPath $validated -PathType Leaf)) {
        throw "Missing build artifact: $validated"
    }
    $item = Get-Item -LiteralPath $validated
    [ordered]@{
        path = $validated
        size = [int64]$item.Length
        sha256 = Get-EEBadgeSha256 -Path $validated
    }
}

function New-EEBadgeBuildManifest {
    param(
        [Parameter(Mandatory = $true)][string]$ProjectRoot,
        [Parameter(Mandatory = $true)][string]$BuildRoot,
        [Parameter(Mandatory = $true)][string]$GitCommit,
        [Parameter(Mandatory = $true)][string]$SourceDigest,
        [Parameter(Mandatory = $true)][string]$OutputPath
    )

    $root = [IO.Path]::GetFullPath($ProjectRoot)
    $build = Assert-EEBadgeWorkspacePath `
        -ProjectRoot $root -Path $BuildRoot
    $output = Assert-EEBadgeWorkspacePath `
        -ProjectRoot $root -Path $OutputPath
    $records = @(
        foreach ($relative in Get-EEBadgeRequiredBuildArtifacts) {
            New-EEBadgeBuildArtifactRecord -ProjectRoot $root `
                -Path (Join-Path $build $relative)
        }
    )
    $manifest = [ordered]@{
        schemaVersion = 1
        projectRoot = $root
        buildRoot = $build
        gitCommit = $GitCommit
        sourceDigest = $SourceDigest
        target = 'esp32s3'
        createdUtc = [DateTime]::UtcNow.ToString('o')
        artifacts = $records
    }
    $parent = Split-Path -Parent $output
    New-EEBadgeWorkspaceDirectory -ProjectRoot $root -Path $parent | Out-Null
    $temporary = "$output.$([Guid]::NewGuid().ToString('N')).tmp"
    [IO.File]::WriteAllText(
        $temporary,
        ($manifest | ConvertTo-Json -Depth 8),
        [Text.UTF8Encoding]::new($false))
    Move-Item -LiteralPath $temporary -Destination $output -Force
    $manifest
}

function Get-ValidatedEEBadgeBuildManifest {
    param(
        [Parameter(Mandatory = $true)][string]$ManifestPath,
        [Parameter(Mandatory = $true)][string]$ExpectedProjectRoot,
        [Parameter(Mandatory = $true)][string]$ExpectedBuildRoot,
        [Parameter(Mandatory = $true)][string]$ExpectedGitCommit,
        [Parameter(Mandatory = $true)][string]$ExpectedSourceDigest
    )

    $root = [IO.Path]::GetFullPath($ExpectedProjectRoot)
    $expectedBuild = Assert-EEBadgeWorkspacePath `
        -ProjectRoot $root -Path $ExpectedBuildRoot
    $path = Assert-EEBadgeWorkspacePath `
        -ProjectRoot $root -Path $ManifestPath
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Missing build manifest: $path"
    }
    $manifest = [IO.File]::ReadAllText(
        (Resolve-Path -LiteralPath $path), [Text.Encoding]::UTF8) |
        ConvertFrom-Json
    if ($manifest.schemaVersion -ne 1 -or
        [IO.Path]::GetFullPath([string]$manifest.projectRoot) -cne $root -or
        [string]$manifest.gitCommit -cne $ExpectedGitCommit -or
        [string]$manifest.sourceDigest -cne $ExpectedSourceDigest -or
        [string]$manifest.target -cne 'esp32s3') {
        throw 'Build manifest provenance does not match the current source'
    }

    $expected = @(Get-EEBadgeRequiredBuildArtifacts)
    if (@($manifest.artifacts).Count -ne $expected.Count) {
        throw 'Build manifest does not contain the required artifact set'
    }
    $buildRoot = Assert-EEBadgeWorkspacePath `
        -ProjectRoot $root -Path ([string]$manifest.buildRoot)
    if ($buildRoot -cne $expectedBuild) {
        throw 'Build manifest build root does not match the selected profile'
    }
    foreach ($relative in $expected) {
        $expectedPath = [IO.Path]::GetFullPath((Join-Path $buildRoot $relative))
        $records = @(
            $manifest.artifacts |
                Where-Object {
                    [IO.Path]::GetFullPath([string]$_.path) -ceq $expectedPath
                }
        )
        if ($records.Count -ne 1) {
            throw "Build manifest artifact mismatch: $relative"
        }
        $record = $records[0]
        $validatedPath = Assert-EEBadgeWorkspacePath `
            -ProjectRoot $root -Path ([string]$record.path)
        if (-not (Test-Path -LiteralPath $validatedPath -PathType Leaf)) {
            throw "Build artifact is missing: $validatedPath"
        }
        $item = Get-Item -LiteralPath $validatedPath
        if ([int64]$record.size -ne [int64]$item.Length) {
            throw "Build artifact size changed: $validatedPath"
        }
        $actualHash = Get-EEBadgeSha256 -Path $validatedPath
        if ([string]$record.sha256 -cne $actualHash) {
            throw "Build artifact hash changed: $validatedPath"
        }
    }
    $manifest
}

function Resolve-EEBadgeSerialPort {
    param(
        [string]$RequestedPort,
        [Parameter(Mandatory = $true)][object[]]$Candidates
    )

    $supported = @($Candidates | Where-Object { $_.Supported })
    if (-not [string]::IsNullOrWhiteSpace($RequestedPort)) {
        $matches = @(
            $supported |
                Where-Object {
                    [string]$_.Port -ieq $RequestedPort
                }
        )
        if ($matches.Count -ne 1) {
            throw "Requested port is not a supported ESP32-S3 device: $RequestedPort"
        }
        return $matches[0]
    }
    if ($supported.Count -ne 1) {
        throw "Expected exactly one supported ESP32-S3 serial device, found $($supported.Count)"
    }
    $supported[0]
}

function Get-EEBadgeSerialCandidates {
    $ports = @(
        Get-CimInstance Win32_SerialPort -ErrorAction SilentlyContinue
    )
    foreach ($port in $ports) {
        $instance = [string]$port.PNPDeviceID
        [pscustomobject]@{
            Port = [string]$port.DeviceID
            Supported = $instance -match 'VID_303A&PID_(?:1001|0002)'
            InstanceId = $instance
        }
    }
}

function Assert-EEBadgeIdfCheckout {
    param(
        [Parameter(Mandatory = $true)]$Lock,
        [Parameter(Mandatory = $true)]$Layout
    )

    if (-not (Test-Path -LiteralPath $Layout.IdfPath -PathType Container)) {
        throw "ESP-IDF is not bootstrapped: $($Layout.IdfPath)"
    }
    $head = (& git -C $Layout.IdfPath rev-parse HEAD)
    if ($LASTEXITCODE -ne 0 -or
        $head.Trim() -cne [string]$Lock.espIdf.commit) {
        throw 'ESP-IDF checkout does not match environment.lock.json'
    }
}

function Enter-EEBadgeIdfEnvironment {
    param(
        [string]$ProjectRoot = (Get-EEBadgeProjectRoot),
        $Lock = (Read-EEBadgeEnvironmentLock -ProjectRoot $ProjectRoot),
        $Layout = (Get-EEBadgeEnvironmentLayout -ProjectRoot $ProjectRoot)
    )

    Assert-EEBadgeIdfCheckout -Lock $Lock -Layout $Layout
    $env:IDF_TOOLS_PATH = $Layout.IdfToolsPath
    $env:IDF_PATH = $Layout.IdfPath
    $env:IDF_TARGET = [string]$Lock.target
    $export = Join-Path $Layout.IdfPath 'export.ps1'
    if (-not (Test-Path -LiteralPath $export -PathType Leaf)) {
        throw "Missing ESP-IDF environment script: $export"
    }
    . $export
}

function Invoke-EEBadgeExternal {
    param(
        [Parameter(Mandatory = $true)][string]$Name,
        [Parameter(Mandatory = $true)][scriptblock]$Command
    )

    & $Command
    if ($LASTEXITCODE -ne 0) {
        throw "$Name failed with exit code $LASTEXITCODE"
    }
}


# Validate the generated binary table and flasher plan together. No device access.
function Get-EEBadgeValidatedOtaFlashPlan {
    param(
        [Parameter(Mandatory = $true)][string]$ProjectRoot,
        [Parameter(Mandatory = $true)][string]$BuildRoot
    )
    $build = Assert-EEBadgeWorkspacePath -ProjectRoot $ProjectRoot -Path $BuildRoot
    $table = [IO.File]::ReadAllBytes((Join-Path $build 'partition_table/partition-table.bin'))
    $partitions = @()
    for ($i = 0; $i + 32 -le $table.Length; $i += 32) {
        $magic = [BitConverter]::ToUInt16($table, $i)
        if ($magic -eq 0xebeb -or $magic -eq 0xffff) { break }
        if ($magic -ne 0x50aa) { throw 'Invalid binary partition table entry' }
        $partitions += [pscustomobject]@{
            Type = [int]$table[$i + 2]
            Subtype = [int]$table[$i + 3]
            Offset = [int64][BitConverter]::ToUInt32($table, $i + 4)
            Size = [int64][BitConverter]::ToUInt32($table, $i + 8)
        }
    }
    $ota0 = @($partitions | Where-Object { $_.Type -eq 0 -and $_.Subtype -eq 0x10 })
    $ota1 = @($partitions | Where-Object { $_.Type -eq 0 -and $_.Subtype -eq 0x11 })
    $data = @($partitions | Where-Object { $_.Type -eq 1 -and $_.Subtype -eq 0 })
    $apps = @($partitions | Where-Object { $_.Type -eq 0 })
    if ($ota0.Count -ne 1 -or $ota1.Count -ne 1 -or $data.Count -ne 1 -or $apps.Count -ne 2) {
        throw 'Expected dual OTA application slots and otadata; factory layouts are unsupported'
    }
    if ($ota0[0].Offset -ne 0x10000 -or $data[0].Offset -ne 0xd000 -or
        $data[0].Size -ne 0x2000 -or $ota0[0].Size -ne $ota1[0].Size -or
        $ota1[0].Offset -ne ($ota0[0].Offset + $ota0[0].Size)) {
        throw 'Unexpected OTA partition offsets or capacities'
    }
    $flasher = Get-Content -Raw -LiteralPath (Join-Path $build 'flasher_args.json') | ConvertFrom-Json
    # Signed images use "keep": derive capacity from the generated configuration,
    # and leave the signed image header / esptool argument untouched.
    $configPath = Assert-EEBadgeWorkspacePath -ProjectRoot $ProjectRoot `
        -Path (Join-Path $build 'config/sdkconfig.json')
    $config = Get-Content -Raw -LiteralPath $configPath | ConvertFrom-Json
    $flashSize = [string]$config.ESPTOOLPY_FLASHSIZE
    $v1 = $config.EEBADGE_BOARD_EEBADGE_V1
    $s3 = $config.EEBADGE_BOARD_EEBADGE_S3
    $expectedSlot = switch -CaseSensitive ($flashSize) {
        '16MB' {
            if ($v1 -isnot [bool] -or $s3 -isnot [bool] -or -not $v1 -or $s3) {
                throw 'Generated 16MB configuration must select only eebadge_v1'
            }
            2MB
        }
        '32MB' {
            if ($v1 -isnot [bool] -or $s3 -isnot [bool] -or $v1 -or -not $s3) {
                throw 'Generated 32MB configuration must select only eebadge_s3'
            }
            4MB
        }
        default { throw 'Unsupported flash size in generated configuration' }
    }
    $flashArgument = [string]$flasher.flash_settings.flash_size
    if ($flashArgument -cne 'keep' -and $flashArgument -cne $flashSize) {
        throw 'Flasher flash size does not match generated configuration'
    }
    if ($ota0[0].Size -ne $expectedSlot) { throw 'OTA slot capacity does not match flash profile' }
    $expected = @{
        'bootloader/bootloader.bin' = @{ Offset = 0; Limit = 0x8000 }
        'partition_table/partition-table.bin' = @{ Offset = 0x8000; Limit = 0x1000 }
        'ota_data_initial.bin' = @{ Offset = $data[0].Offset; Limit = $data[0].Size }
        'eebadge.bin' = @{ Offset = $ota0[0].Offset; Limit = $ota0[0].Size }
    }
    $entries = @($flasher.flash_files.PSObject.Properties)
    if ($entries.Count -ne $expected.Count) { throw 'Expected exactly four OTA flash images' }
    $seen = @{}
    $images = foreach ($entry in $entries) {
        $relative = ([string]$entry.Value).Replace('\', '/')
        if (-not $expected.ContainsKey($relative) -or $seen.ContainsKey($relative)) {
            throw "Unexpected or duplicate flash image: $relative"
        }
        $seen[$relative] = $true
        if ($entry.Name -notmatch '^0x[0-9a-fA-F]+$') { throw 'Invalid flash offset' }
        $offset = [Convert]::ToInt64($entry.Name.Substring(2), 16)
        if ($offset -ne $expected[$relative].Offset) { throw "Incorrect flash offset for $relative" }
        $path = Assert-EEBadgeWorkspacePath -ProjectRoot $ProjectRoot -Path (Join-Path $build $relative)
        $size = (Get-Item -LiteralPath $path).Length
        if ($size -le 0 -or $size -gt $expected[$relative].Limit) { throw "Flash image exceeds partition capacity: $relative" }
        [pscustomobject]@{ Offset = [string]$entry.Name; Path = $path }
    }
    [pscustomobject]@{ ApplicationOffset = $ota0[0].Offset; SlotCapacity = $ota0[0].Size; Images = @($images) }
}
