Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $projectRoot 'tools/common.ps1')

$fixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-build-contract-' + [Guid]::NewGuid().ToString('N'))
try {
    $build = Join-Path $fixture 'build'
    $artifacts = Join-Path $fixture 'artifacts'
    foreach ($path in @(
        $build,
        (Join-Path $build 'bootloader'),
        (Join-Path $build 'partition_table'),
        $artifacts
    )) {
        New-Item -ItemType Directory -Path $path -Force | Out-Null
    }

    $files = @{
        'eebadge.bin' = 'application'
        'eebadge.elf' = 'elf'
        'bootloader/bootloader.bin' = 'bootloader'
        'partition_table/partition-table.bin' = 'partition'
        'flasher_args.json' = '{"flash_files":{}}'
        'flash_args' = '0x0 bootloader/bootloader.bin'
        'project_description.json' = '{"project_name":"eebadge"}'
    }
    foreach ($entry in $files.GetEnumerator()) {
        $path = Join-Path $build $entry.Key
        [IO.File]::WriteAllText($path, $entry.Value, [Text.UTF8Encoding]::new($false))
    }

    $manifestPath = Join-Path $artifacts 'build-manifest.json'
    New-EEBadgeBuildManifest -ProjectRoot $fixture -BuildRoot $build `
        -GitCommit '0123456789abcdef' -SourceDigest 'feedface' `
        -OutputPath $manifestPath | Out-Null
    New-EEBadgeBuildManifest -ProjectRoot $fixture -BuildRoot $build `
        -GitCommit '0123456789abcdef' -SourceDigest 'feedface' `
        -OutputPath $manifestPath | Out-Null

    $validated = Get-ValidatedEEBadgeBuildManifest `
        -ManifestPath $manifestPath -ExpectedProjectRoot $fixture `
        -ExpectedGitCommit '0123456789abcdef' -ExpectedSourceDigest 'feedface'
    if ($validated.artifacts.Count -ne 7) {
        throw 'Manifest must bind all seven required build artifacts'
    }

    [IO.File]::AppendAllText(
        (Join-Path $build 'eebadge.bin'), 'tamper', [Text.Encoding]::UTF8)
    $rejected = $false
    try {
        Get-ValidatedEEBadgeBuildManifest `
            -ManifestPath $manifestPath -ExpectedProjectRoot $fixture `
            -ExpectedGitCommit '0123456789abcdef' `
            -ExpectedSourceDigest 'feedface' | Out-Null
    } catch {
        $rejected = $_.Exception.Message -match 'hash|size'
    }
    if (-not $rejected) {
        throw 'Manifest validation accepted a modified application image'
    }

    $sourceFile = Join-Path $fixture 'main.c'
    [IO.File]::WriteAllText(
        $sourceFile, 'void app_main(void) {}', [Text.UTF8Encoding]::new($false))
    $digestBeforeGeneratedFiles = Get-EEBadgeSourceDigest -ProjectRoot $fixture
    New-Item -ItemType Directory -Path (Join-Path $fixture '.git') -Force |
        Out-Null
    [IO.File]::WriteAllText(
        (Join-Path $fixture '.git/generated'),
        'git metadata',
        [Text.UTF8Encoding]::new($false))
    [IO.File]::WriteAllText(
        (Join-Path $fixture 'dependencies.lock'),
        'generated dependency lock',
        [Text.UTF8Encoding]::new($false))
    [IO.File]::WriteAllText(
        (Join-Path $fixture 'dependencies.lock.eebadge_v1'),
        'generated V1 dependency lock',
        [Text.UTF8Encoding]::new($false))
    [IO.File]::WriteAllText(
        (Join-Path $fixture 'dependencies.lock.eebadge_s3'),
        'generated S3 dependency lock',
        [Text.UTF8Encoding]::new($false))
    [IO.File]::WriteAllText(
        (Join-Path $fixture 'sdkconfig'),
        'generated sdkconfig',
        [Text.UTF8Encoding]::new($false))
    New-Item -ItemType Directory -Path (Join-Path $fixture 'build-v1') -Force |
        Out-Null
    [IO.File]::WriteAllText(
        (Join-Path $fixture 'build-v1/generated'),
        'profile build output',
        [Text.UTF8Encoding]::new($false))
    [IO.File]::WriteAllText(
        (Join-Path $fixture 'sdkconfig.v1'),
        'generated V1 sdkconfig',
        [Text.UTF8Encoding]::new($false))
    $digestAfterGeneratedFiles = Get-EEBadgeSourceDigest -ProjectRoot $fixture
    if ($digestBeforeGeneratedFiles -cne $digestAfterGeneratedFiles) {
        throw 'Generated Git/IDF files changed the source digest'
    }

    $buildScript = Join-Path $projectRoot 'tools/build.ps1'
    if (-not (Test-Path -LiteralPath $buildScript -PathType Leaf)) {
        throw 'Missing controlled build workflow'
    }
    $buildText = [IO.File]::ReadAllText(
        $buildScript, [Text.Encoding]::UTF8)
    foreach ($required in @(
        'Get-EEBadgeSourceDigest',
        'New-EEBadgeBuildManifest',
        'Enter-EEBadgeIdfEnvironment',
        '[ValidateSet(''eebadge_v1'', ''eebadge_s3'')]',
        'sdkconfig.defaults.eebadge_v1',
        'sdkconfig.defaults.eebadge_s3',
        'sdkconfig.v1',
        'sdkconfig.s3',
        'build-v1',
        'build-s3',
        'SDKCONFIG_DEFAULTS',
        'EEBADGE_BOARD_PROFILE=$Board',
        '$buildExisted = Test-Path -LiteralPath $profile.BuildRoot',
        'if ($Clean -and $buildExisted)'
    )) {
        if (-not $buildText.Contains($required)) {
            throw "Build workflow is missing $required"
        }
    }

    $projectCmake = [IO.File]::ReadAllText(
        (Join-Path $projectRoot 'CMakeLists.txt'), [Text.Encoding]::UTF8)
    $profileCmake = [IO.File]::ReadAllText(
        (Join-Path $projectRoot 'cmake/eebadge_profile.cmake'),
        [Text.Encoding]::UTF8)
    $profileContract = $projectCmake + "`n" + $profileCmake
    foreach ($required in @(
        'CONFIG_EEBADGE_BOARD_EEBADGE_V1',
        'CONFIG_EEBADGE_BOARD_EEBADGE_S3',
        'CONFIG_ESPTOOLPY_FLASHSIZE_16MB',
        'CONFIG_ESPTOOLPY_FLASHSIZE_32MB',
        'CONFIG_PARTITION_TABLE_CUSTOM',
        'CONFIG_PARTITION_TABLE_FILENAME',
        'EXCLUDE_COMPONENTS',
        'dependencies.lock.${EEBADGE_BOARD_PROFILE}',
        'partitions/partitions_16mb.csv',
        'partitions/partitions_32mb_v2.csv',
        'eebadge_validate_requested_profile()',
        'message(FATAL_ERROR'
    )) {
        if (-not $profileContract.Contains($required)) {
            throw "Configure-time profile validation is missing $required"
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

Write-Output 'EEBADGE_BUILD_CONTRACT_OK artifacts=7 tamper_rejected=1'
