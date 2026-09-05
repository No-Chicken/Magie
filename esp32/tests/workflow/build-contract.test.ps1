Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $projectRoot 'tools/common.ps1')

$fixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge build contract ' + [Guid]::NewGuid().ToString('N'))
$nonRepository = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-build-contract-no-git-' + [Guid]::NewGuid().ToString('N'))
try {
    $build = Join-Path $fixture 'build'
    $artifacts = Join-Path $fixture 'artifacts'
    foreach ($path in @(
        $build,
        (Join-Path $build 'bootloader'),
        (Join-Path $build 'config'),
        (Join-Path $build 'partition_table'),
        $artifacts
    )) {
        New-Item -ItemType Directory -Path $path -Force | Out-Null
    }

    $files = @{
        'eebadge.bin' = 'application'
        'eebadge.elf' = 'elf'
        'ota_data_initial.bin' = 'ota'
        'config/sdkconfig.json' = '{"ESPTOOLPY_FLASHSIZE":"16MB"}'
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

    $alternateBuild = Join-Path $fixture 'build-other'
    foreach ($path in @(
        $alternateBuild,
        (Join-Path $alternateBuild 'bootloader'),
        (Join-Path $alternateBuild 'config'),
        (Join-Path $alternateBuild 'partition_table')
    )) {
        New-Item -ItemType Directory -Path $path -Force | Out-Null
    }
    foreach ($entry in $files.GetEnumerator()) {
        $path = Join-Path $alternateBuild $entry.Key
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
        -ExpectedBuildRoot $build `
        -ExpectedGitCommit '0123456789abcdef' -ExpectedSourceDigest 'feedface'
    if ($validated.artifacts.Count -ne 9) {
        throw 'Manifest must bind all nine required build artifacts'
    }

    $crosswiredManifestPath = Join-Path $artifacts 'build-manifest-crosswired.json'
    New-EEBadgeBuildManifest -ProjectRoot $fixture -BuildRoot $alternateBuild `
        -GitCommit '0123456789abcdef' -SourceDigest 'feedface' `
        -OutputPath $crosswiredManifestPath | Out-Null
    $crosswiredArguments = @{
        ManifestPath = $crosswiredManifestPath
        ExpectedProjectRoot = $fixture
        ExpectedGitCommit = '0123456789abcdef'
        ExpectedSourceDigest = 'feedface'
    }
    if ((Get-Command Get-ValidatedEEBadgeBuildManifest).Parameters.ContainsKey(
            'ExpectedBuildRoot')) {
        $crosswiredArguments.ExpectedBuildRoot = $build
    }
    $crosswiredRejected = $false
    try {
        Get-ValidatedEEBadgeBuildManifest @crosswiredArguments | Out-Null
    } catch {
        $crosswiredRejected = $_.Exception.Message -match 'build root|provenance'
    }
    if (-not $crosswiredRejected) {
        throw 'Manifest validation accepted a cross-wired profile build root'
    }

    [IO.File]::AppendAllText(
        (Join-Path $build 'eebadge.bin'), 'tamper', [Text.Encoding]::UTF8)
    $rejected = $false
    try {
        Get-ValidatedEEBadgeBuildManifest `
            -ManifestPath $manifestPath -ExpectedProjectRoot $fixture `
            -ExpectedBuildRoot $build `
            -ExpectedGitCommit '0123456789abcdef' `
            -ExpectedSourceDigest 'feedface' | Out-Null
    } catch {
        $rejected = $_.Exception.Message -match 'hash|size'
    }
    if (-not $rejected) {
        throw 'Manifest validation accepted a modified application image'
    }

    $sourceDirectory = Join-Path $fixture 'source with spaces'
    New-Item -ItemType Directory -Path $sourceDirectory -Force | Out-Null
    $trackedName = (-join [char[]]@(0x8DDF, 0x8E2A, 0x6E90)) + '.c'
    $sourceFile = Join-Path $sourceDirectory $trackedName
    $sourceText = 'void app_main(void) {}'
    [IO.File]::WriteAllText(
        $sourceFile, $sourceText, [Text.UTF8Encoding]::new($false))
    [IO.File]::WriteAllText(
        (Join-Path $fixture '.gitignore'),
        @"
**/__pycache__/
/components/ui/common/lv_i18n.c
/components/ui/common/lv_i18n.h
/build-other/
"@,
        [Text.UTF8Encoding]::new($false))
    & git init --quiet $fixture
    if ($LASTEXITCODE -ne 0) {
        throw 'Could not initialize the source digest Git fixture'
    }
    & git -C $fixture config user.email 'build-contract@example.invalid'
    & git -C $fixture config user.name 'Build Contract'
    & git -C $fixture config core.autocrlf false
    & git -C $fixture add -- '.gitignore' "source with spaces/$trackedName"
    & git -C $fixture commit --quiet -m 'fixture'
    if ($LASTEXITCODE -ne 0) {
        throw 'Could not commit the source digest Git fixture'
    }

    $digestBeforeGeneratedFiles = Get-EEBadgeSourceDigest -ProjectRoot $fixture
    foreach ($ignoredFile in @(
        (Join-Path $fixture '__pycache__/generator.cpython-311.pyc'),
        (Join-Path $fixture 'components/ui/common/lv_i18n.c'),
        (Join-Path $fixture 'components/ui/common/lv_i18n.h')
    )) {
        New-Item -ItemType Directory -Path (Split-Path -Parent $ignoredFile) `
            -Force | Out-Null
        [IO.File]::WriteAllText(
            $ignoredFile, 'ignored generated bytes',
            [Text.UTF8Encoding]::new($false))
    }
    $digestWithIgnoredFiles = Get-EEBadgeSourceDigest -ProjectRoot $fixture
    if ($digestBeforeGeneratedFiles -cne $digestWithIgnoredFiles) {
        throw 'Git-ignored generated files changed the source digest when created'
    }
    foreach ($ignoredFile in @(
        (Join-Path $fixture '__pycache__/generator.cpython-311.pyc'),
        (Join-Path $fixture 'components/ui/common/lv_i18n.c'),
        (Join-Path $fixture 'components/ui/common/lv_i18n.h')
    )) {
        [IO.File]::AppendAllText(
            $ignoredFile, 'modified', [Text.UTF8Encoding]::new($false))
    }
    if ((Get-EEBadgeSourceDigest -ProjectRoot $fixture) -cne
        $digestBeforeGeneratedFiles) {
        throw 'Git-ignored generated files changed the source digest when modified'
    }
    Remove-Item -LiteralPath (Join-Path $fixture '__pycache__') -Recurse -Force
    Remove-Item -LiteralPath (Join-Path $fixture 'components') -Recurse -Force
    if ((Get-EEBadgeSourceDigest -ProjectRoot $fixture) -cne
        $digestBeforeGeneratedFiles) {
        throw 'Git-ignored generated files changed the source digest when deleted'
    }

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
    foreach ($excludedFile in @(
        (Join-Path $fixture '.toolchain/generated'),
        (Join-Path $fixture '.cache/generated'),
        (Join-Path $fixture 'build/generated-after-baseline'),
        (Join-Path $fixture 'artifacts/generated-after-baseline'),
        (Join-Path $fixture 'managed_components/generated')
    )) {
        New-Item -ItemType Directory -Path (Split-Path -Parent $excludedFile) `
            -Force | Out-Null
        [IO.File]::WriteAllText(
            $excludedFile, 'explicitly excluded generated file',
            [Text.UTF8Encoding]::new($false))
    }
    $digestAfterGeneratedFiles = Get-EEBadgeSourceDigest -ProjectRoot $fixture
    if ($digestBeforeGeneratedFiles -cne $digestAfterGeneratedFiles) {
        throw 'Explicitly excluded IDF/build/artifact files changed the source digest'
    }

    $repeatDigests = @(
        1..4 | ForEach-Object {
            Get-EEBadgeSourceDigest -ProjectRoot $fixture
        }
    )
    if (@($repeatDigests | Select-Object -Unique).Count -ne 1) {
        throw 'Source digest file ordering is not deterministic'
    }

    [IO.File]::AppendAllText(
        $sourceFile, 'tracked change', [Text.UTF8Encoding]::new($false))
    if ((Get-EEBadgeSourceDigest -ProjectRoot $fixture) -ceq
        $digestBeforeGeneratedFiles) {
        throw 'Tracked source bytes did not change the source digest'
    }
    [IO.File]::WriteAllText(
        $sourceFile, $sourceText, [Text.UTF8Encoding]::new($false))
    if ((Get-EEBadgeSourceDigest -ProjectRoot $fixture) -cne
        $digestBeforeGeneratedFiles) {
        throw 'Restoring tracked source bytes did not restore the source digest'
    }

    $untrackedName = (-join [char[]]@(0x65B0, 0x589E)) + ' source.c'
    $untrackedSource = Join-Path $sourceDirectory $untrackedName
    [IO.File]::WriteAllText(
        $untrackedSource, 'int untracked_source;',
        [Text.UTF8Encoding]::new($false))
    $digestWithUntrackedSource = Get-EEBadgeSourceDigest -ProjectRoot $fixture
    if ($digestWithUntrackedSource -ceq $digestBeforeGeneratedFiles) {
        throw 'Untracked non-ignored source did not change the source digest'
    }
    [IO.File]::AppendAllText(
        $untrackedSource, ' changed', [Text.UTF8Encoding]::new($false))
    if ((Get-EEBadgeSourceDigest -ProjectRoot $fixture) -ceq
        $digestWithUntrackedSource) {
        throw 'Untracked non-ignored source bytes did not change the source digest'
    }
    Remove-Item -LiteralPath $untrackedSource -Force
    if ((Get-EEBadgeSourceDigest -ProjectRoot $fixture) -cne
        $digestBeforeGeneratedFiles) {
        throw 'Deleting untracked source did not restore the source digest'
    }

    New-Item -ItemType Directory -Path $nonRepository -Force | Out-Null
    [IO.File]::WriteAllText(
        (Join-Path $nonRepository 'main.c'), 'void app_main(void) {}',
        [Text.UTF8Encoding]::new($false))
    $gitFailureRejected = $false
    try {
        Get-EEBadgeSourceDigest -ProjectRoot $nonRepository | Out-Null
    } catch {
        $gitFailureRejected = $_.Exception.Message -match 'Git|source set'
    }
    if (-not $gitFailureRejected) {
        throw 'Source digest did not fail closed outside a Git worktree'
    }

    $buildScript = Join-Path $projectRoot 'tools/build.ps1'
    if (-not (Test-Path -LiteralPath $buildScript -PathType Leaf)) {
        throw 'Missing controlled build workflow'
    }
    $buildText = [IO.File]::ReadAllText(
        $buildScript, [Text.Encoding]::UTF8)
    $commonText = [IO.File]::ReadAllText(
        (Join-Path $projectRoot 'tools/common.ps1'), [Text.Encoding]::UTF8)
    $buildWorkflowText = $buildText + "`n" + $commonText
    foreach ($required in @(
        'Get-EEBadgeSourceDigest',
        'Get-EEBadgeBoardProfile',
        'New-EEBadgeBuildManifest',
        '-ExpectedBuildRoot $profile.BuildRoot',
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
        if (-not $buildWorkflowText.Contains($required)) {
            throw "Build workflow is missing $required"
        }
    }

    $v1Profile = Get-EEBadgeBoardProfile `
        -ProjectRoot $projectRoot -Board eebadge_v1
    $s3Profile = Get-EEBadgeBoardProfile `
        -ProjectRoot $projectRoot -Board eebadge_s3
    foreach ($case in @(
        [pscustomobject]@{
            Actual = $v1Profile
            Build = 'build-v1'
            Sdkconfig = 'sdkconfig.v1'
            Overlay = 'sdkconfig.defaults.eebadge_v1'
            Manifest = 'build-manifest-v1.json'
        },
        [pscustomobject]@{
            Actual = $s3Profile
            Build = 'build-s3'
            Sdkconfig = 'sdkconfig.s3'
            Overlay = 'sdkconfig.defaults.eebadge_s3'
            Manifest = 'build-manifest-s3.json'
        }
    )) {
        if ((Split-Path -Leaf $case.Actual.BuildRoot) -cne $case.Build -or
            (Split-Path -Leaf $case.Actual.Sdkconfig) -cne $case.Sdkconfig -or
            (Split-Path -Leaf $case.Actual.Overlay) -cne $case.Overlay -or
            (Split-Path -Leaf $case.Actual.ManifestPath) -cne $case.Manifest) {
            throw "Board profile artifact paths are not coherent for $($case.Build)"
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
        'partitions/partitions_32mb.csv',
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
    $nonRepositoryFull = [IO.Path]::GetFullPath($nonRepository)
    if ($nonRepositoryFull.StartsWith(
            $tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
        (Test-Path -LiteralPath $nonRepositoryFull)) {
        Remove-Item -LiteralPath $nonRepositoryFull -Recurse -Force
    }
}

Write-Output 'EEBADGE_BUILD_CONTRACT_OK artifacts=9 tamper_rejected=1 crosswired_rejected=1'
