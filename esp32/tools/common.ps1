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
