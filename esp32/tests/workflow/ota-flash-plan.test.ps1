Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $project 'tools/common.ps1')
$fixture = Join-Path ([IO.Path]::GetTempPath()) ('eebadge-ota-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path (Join-Path $fixture 'bootloader') -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $fixture 'partition_table') -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $fixture 'config') -Force | Out-Null
function Write-Fixture {
    param([int]$FlashMb, [switch]$Factory, [switch]$WrongOffset, [switch]$Oversize, [switch]$MissingOta, [switch]$Keep, [switch]$MissingConfig, [switch]$UnknownConfig, [switch]$MismatchFlash, [switch]$MismatchBoard, [switch]$CrossCapacity)
    $configPath = Join-Path $fixture 'config/sdkconfig.json'
    $configMb = if ($CrossCapacity) { 48 - $FlashMb } else { $FlashMb }
    $config = @{
        ESPTOOLPY_FLASHSIZE = "${configMb}MB"
        EEBADGE_BOARD_EEBADGE_V1 = ($configMb -eq 16)
        EEBADGE_BOARD_EEBADGE_S3 = ($configMb -eq 32)
    }
    if ($UnknownConfig) { $config.ESPTOOLPY_FLASHSIZE = '64MB' }
    if ($MismatchBoard) { $config.EEBADGE_BOARD_EEBADGE_V1 = -not $config.EEBADGE_BOARD_EEBADGE_V1 }
    $config | ConvertTo-Json | Set-Content -LiteralPath $configPath
    if ($MissingConfig) { Remove-Item -LiteralPath $configPath }
    $flashArgument = if ($Keep) { 'keep' } else { "${FlashMb}MB" }
    if ($MismatchFlash) { $flashArgument = "$(48 - $FlashMb)MB" }
    $slot = if ($FlashMb -eq 16) { 2MB } else { 4MB }
    $table = New-Object byte[] 128
    $rows = @(@(1, 0, 0xd000, 0x2000), @(0, 0x10, 0x10000, $slot), @(0, 0x11, (0x10000 + $slot), $slot))
    if ($Factory) { $rows[1][1] = 0 }
    for ($i = 0; $i -lt 3; $i++) {
        $at = 32 * $i
        [BitConverter]::GetBytes([uint16]0x50aa).CopyTo($table, $at)
        $table[$at + 2] = $rows[$i][0]
        $table[$at + 3] = $rows[$i][1]
        [BitConverter]::GetBytes([uint32]$rows[$i][2]).CopyTo($table, $at + 4)
        [BitConverter]::GetBytes([uint32]$rows[$i][3]).CopyTo($table, $at + 8)
    }
    $table[96] = 255; $table[97] = 255
    [IO.File]::WriteAllBytes((Join-Path $fixture 'partition_table/partition-table.bin'), $table)
    foreach ($name in @('bootloader/bootloader.bin','ota_data_initial.bin','eebadge.bin')) {
        [IO.File]::WriteAllBytes((Join-Path $fixture $name), [byte[]]@(1,2,3))
    }
    if ($Oversize) { [IO.File]::WriteAllBytes((Join-Path $fixture 'eebadge.bin'), (New-Object byte[] ($slot + 1))) }
    $files = [ordered]@{'0x0'='bootloader/bootloader.bin'; '0x8000'='partition_table/partition-table.bin'; '0xd000'='ota_data_initial.bin'}
    $offset = if ($WrongOffset) { '0x810000' } else { '0x10000' }
    $files[$offset] = 'eebadge.bin'
    if ($MissingOta) { $files.Remove('0xd000') }
    @{flash_settings=@{flash_size=$flashArgument};flash_files=$files} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $fixture 'flasher_args.json')
}
try {
    foreach ($mb in @(16,32)) {
        foreach ($keep in @($false, $true)) {
            Write-Fixture -FlashMb $mb -Keep:$keep
            $before = Get-EEBadgeSha256 -Path (Join-Path $fixture 'flasher_args.json')
            $plan = Get-EEBadgeValidatedOtaFlashPlan -ProjectRoot $fixture -BuildRoot $fixture
            if ($plan.Images.Count -ne 4 -or $plan.ApplicationOffset -ne 0x10000) { throw 'Valid OTA plan mismatch' }
            if ($before -cne (Get-EEBadgeSha256 -Path (Join-Path $fixture 'flasher_args.json'))) { throw 'Validator modified signed flasher arguments' }
        }
        foreach ($bad in @('Factory','WrongOffset','Oversize','MissingOta','MissingConfig','UnknownConfig','MismatchFlash','MismatchBoard','CrossCapacity')) {
            $argsForFixture = @{FlashMb=$mb;Keep=$true}; $argsForFixture[$bad] = $true
            Write-Fixture @argsForFixture
            $rejected = $false
            try { Get-EEBadgeValidatedOtaFlashPlan -ProjectRoot $fixture -BuildRoot $fixture | Out-Null } catch { $rejected = $true }
            if (-not $rejected) { throw "Accepted invalid $mb MB case: $bad" }
        }
    }
} finally {
    $resolved = [IO.Path]::GetFullPath($fixture)
    $temporary = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\') + '\'
    if ($resolved.StartsWith($temporary, [StringComparison]::OrdinalIgnoreCase)) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
Write-Output 'EEBADGE_OTA_PLAN_OK profiles=2 valid_cases=4 rejection_cases=18 device_access=0'
