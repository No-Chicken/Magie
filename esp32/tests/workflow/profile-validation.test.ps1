Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$profileModule = Join-Path $projectRoot 'cmake/eebadge_profile.cmake'
$legacyPartitionPath = Join-Path $projectRoot 'partitions/partitions_32mb.csv'
$v2PartitionPath = Join-Path $projectRoot 'partitions/partitions_32mb_v2.csv'
$s3DefaultsPath = Join-Path $projectRoot 'sdkconfig.defaults.eebadge_s3'
$migrationReadmePath = Join-Path $projectRoot 'README.md'
$fixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-profile-validation-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $fixture -Force | Out-Null

function Invoke-ProfileCase {
    param(
        [Parameter(Mandatory)][string]$Name,
        [Parameter(Mandatory)][string]$Requested,
        [Parameter(Mandatory)][string]$Configured,
        [Parameter(Mandatory)][int]$FlashMb,
        [Parameter(Mandatory)][bool]$Custom,
        [Parameter(Mandatory)][string]$CustomFilename,
        [Parameter(Mandatory)][string]$EffectiveFilename,
        [Parameter(Mandatory)][bool]$ShouldPass,
        [string]$ExpectedDriver = '',
        [string]$ExpectedExcluded = '',
        [string]$ExpectedError = ''
    )

    $scriptPath = Join-Path $fixture "$Name.cmake"
    $driverPath = Join-Path $fixture "$Name.driver"
    $v1 = if ($Configured -ceq 'eebadge_v1') { 'TRUE' } else { 'FALSE' }
    $s3 = if ($Configured -ceq 'eebadge_s3') { 'TRUE' } else { 'FALSE' }
    $flash16 = if ($FlashMb -eq 16) { 'TRUE' } else { 'FALSE' }
    $flash32 = if ($FlashMb -eq 32) { 'TRUE' } else { 'FALSE' }
    $customValue = if ($Custom) { 'TRUE' } else { 'FALSE' }
    $moduleForCmake = $profileModule.Replace('\', '/')
    $driverForCmake = $driverPath.Replace('\', '/')
    $script = @"
set(EEBADGE_BOARD_PROFILE "$Requested")
set(CONFIG_EEBADGE_BOARD_EEBADGE_V1 $v1)
set(CONFIG_EEBADGE_BOARD_EEBADGE_S3 $s3)
set(CONFIG_ESPTOOLPY_FLASHSIZE_16MB $flash16)
set(CONFIG_ESPTOOLPY_FLASHSIZE_32MB $flash32)
set(CONFIG_PARTITION_TABLE_CUSTOM $customValue)
set(CONFIG_PARTITION_TABLE_CUSTOM_FILENAME "$CustomFilename")
set(CONFIG_PARTITION_TABLE_FILENAME "$EffectiveFilename")
include("$moduleForCmake")
eebadge_validate_requested_profile()
eebadge_select_touch_driver(selected_driver)
eebadge_select_excluded_touch_driver(excluded_driver)
file(WRITE "$driverForCmake" "`${selected_driver}|`${excluded_driver}")
"@
    [IO.File]::WriteAllText(
        $scriptPath, $script, [Text.UTF8Encoding]::new($false))

    $savedErrorPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $output = (& cmake.exe -P $scriptPath 2>&1 | Out-String)
        $exitCode = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $savedErrorPreference
    }
    if ($ShouldPass) {
        if ($exitCode -ne 0) {
            throw "$Name should pass but cmake exited ${exitCode}: $output"
        }
        $actualSelection = [IO.File]::ReadAllText(
            $driverPath, [Text.Encoding]::UTF8)
        $expectedSelection = "$ExpectedDriver|$ExpectedExcluded"
        if ($actualSelection -cne $expectedSelection) {
            throw "$Name selected '$actualSelection', expected '$expectedSelection'"
        }
    } else {
        if ($exitCode -eq 0) {
            throw "$Name unexpectedly passed profile validation"
        }
        $normalizedOutput = [regex]::Replace($output, '\s+', ' ')
        if (-not $normalizedOutput.Contains($ExpectedError)) {
            throw "$Name failed without '$ExpectedError': $output"
        }
    }
}

function Invoke-EarlyExpansionCase {
    param(
        [Parameter(Mandatory)][string]$Name,
        [Parameter(Mandatory)][string]$Profile,
        [Parameter(Mandatory)][string]$Required,
        [Parameter(Mandatory)][string]$Forbidden
    )

    $scriptPath = Join-Path $fixture "$Name-early.cmake"
    $resultPath = Join-Path $fixture "$Name-early.requires"
    $componentCmake = (Join-Path $projectRoot (
        'components/bsp_eebadge/CMakeLists.txt')).Replace('\', '/')
    $resultForCmake = $resultPath.Replace('\', '/')
    $script = @'
set(EARLY_PROFILE "__PROFILE__")
function(idf_build_get_property output property)
    if(property STREQUAL "EEBADGE_BOARD_PROFILE")
        set(${output} "${EARLY_PROFILE}" PARENT_SCOPE)
    endif()
endfunction()
macro(idf_component_register)
    set(registration_args "${ARGN}")
endmacro()
set(CMAKE_BUILD_EARLY_EXPANSION 1)
include("__COMPONENT_CMAKE__")
file(WRITE "__RESULT_PATH__" "${registration_args}")
'@
    $script = $script.Replace('__PROFILE__', $Profile).
        Replace('__COMPONENT_CMAKE__', $componentCmake).
        Replace('__RESULT_PATH__', $resultForCmake)
    [IO.File]::WriteAllText(
        $scriptPath, $script, [Text.UTF8Encoding]::new($false))
    $output = (& cmake.exe -P $scriptPath 2>&1 | Out-String)
    if ($LASTEXITCODE -ne 0) {
        throw "$Name early expansion failed: $output"
    }
    $requirements = [IO.File]::ReadAllText(
        $resultPath, [Text.Encoding]::UTF8)
    if (-not $requirements.Contains($Required)) {
        throw "$Name early expansion is missing $Required"
    }
    if ($requirements.Contains($Forbidden)) {
        throw "$Name early expansion includes forbidden $Forbidden"
    }
}

try {
    foreach ($requiredPath in @(
        $legacyPartitionPath, $v2PartitionPath,
        $s3DefaultsPath, $migrationReadmePath)) {
        if (-not (Test-Path -LiteralPath $requiredPath -PathType Leaf)) {
            throw "Missing profile contract file: $requiredPath"
        }
    }
    $legacyPartition = Get-Content -Raw -LiteralPath $legacyPartitionPath
    $v2Partition = Get-Content -Raw -LiteralPath $v2PartitionPath
    $s3Defaults = Get-Content -Raw -LiteralPath $s3DefaultsPath
    $migrationReadme = Get-Content -Raw -LiteralPath $migrationReadmePath
    if ($legacyPartition -notmatch '(?m)^factory,\s+app,\s+factory,\s+0x10000,\s+4M,' -or
        $legacyPartition -notmatch '(?m)^storage,\s+data,\s+spiffs,\s+,\s+27M,') {
        throw 'Legacy S3 recovery partition table must remain 4M app / 27M storage'
    }
    if ($v2Partition -notmatch '(?m)^# EEBadge S3 32 MB v2 layout; upgrading requires a full-device reflash\.$' -or
        $v2Partition -notmatch '(?m)^factory,\s+app,\s+factory,\s+0x10000,\s+8M,' -or
        $v2Partition -notmatch '(?m)^storage,\s+data,\s+spiffs,\s+,\s+23M,') {
        throw 'S3 v2 partition table must be the versioned 8M app / 23M storage layout'
    }
    if (-not $s3Defaults.Contains(
            'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions/partitions_32mb_v2.csv"')) {
        throw 'S3 production overlay must select partitions_32mb_v2.csv'
    }
    if ($migrationReadme -notmatch '(?is)legacy.*partitions_32mb\.csv.*full-device reflash.*data migration') {
        throw 'S3 v2 documentation must require full-device reflash and data migration from legacy'
    }
    Invoke-ProfileCase -Name valid_v1 -Requested eebadge_v1 `
        -Configured eebadge_v1 -FlashMb 16 -Custom $true `
        -CustomFilename 'partitions/partitions_16mb.csv' `
        -EffectiveFilename 'partitions/partitions_16mb.csv' `
        -ShouldPass $true `
        -ExpectedDriver 'eebadge_touch_cst820;esp_lcd_touch_cst816s' `
        -ExpectedExcluded esp_lcd_touch_cst9217
    Invoke-ProfileCase -Name valid_s3 -Requested eebadge_s3 `
        -Configured eebadge_s3 -FlashMb 32 -Custom $true `
        -CustomFilename 'partitions/partitions_32mb_v2.csv' `
        -EffectiveFilename 'partitions/partitions_32mb_v2.csv' `
        -ShouldPass $true -ExpectedDriver esp_lcd_touch_cst9217 `
        -ExpectedExcluded eebadge_touch_cst820
    Invoke-ProfileCase -Name legacy_s3_rejected -Requested eebadge_s3 `
        -Configured eebadge_s3 -FlashMb 32 -Custom $true `
        -CustomFilename 'partitions/partitions_32mb.csv' `
        -EffectiveFilename 'partitions/partitions_32mb.csv' `
        -ShouldPass $false `
        -ExpectedError 'requires effective partition file partitions/partitions_32mb_v2.csv'
    Invoke-ProfileCase -Name coherent_wrong_board -Requested eebadge_s3 `
        -Configured eebadge_v1 -FlashMb 16 -Custom $true `
        -CustomFilename 'partitions/partitions_16mb.csv' `
        -EffectiveFilename 'partitions/partitions_16mb.csv' `
        -ShouldPass $false -ExpectedError 'requested eebadge_s3'
    Invoke-ProfileCase -Name retained_custom_filename_noncustom `
        -Requested eebadge_v1 -Configured eebadge_v1 -FlashMb 16 `
        -Custom $false `
        -CustomFilename 'partitions/partitions_16mb.csv' `
        -EffectiveFilename 'partitions_singleapp.csv' `
        -ShouldPass $false -ExpectedError 'custom partition mode'
    Invoke-EarlyExpansionCase -Name v1 -Profile eebadge_v1 `
        -Required esp_lcd_touch_cst816s `
        -Forbidden esp_lcd_touch_cst9217
    Invoke-EarlyExpansionCase -Name s3 -Profile eebadge_s3 `
        -Required esp_lcd_touch_cst9217 `
        -Forbidden esp_lcd_touch_cst816s
} finally {
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    $fixtureFull = [IO.Path]::GetFullPath($fixture)
    if ($fixtureFull.StartsWith($tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
        (Test-Path -LiteralPath $fixtureFull)) {
        Remove-Item -LiteralPath $fixtureFull -Recurse -Force
    }
}

Write-Output (
    'EEBADGE_PROFILE_VALIDATION_OK valid=2 wrong_board_rejected=1 ' +
    'noncustom_rejected=1 legacy_s3_rejected=1 drivers=exclusive')
