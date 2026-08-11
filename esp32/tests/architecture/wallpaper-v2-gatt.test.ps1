Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$transportPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_transport.c')
$transportHeaderPath = Join-Path $projectRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_transport.h')
$source = Get-Content -Raw -LiteralPath $transportPath
$header = Get-Content -Raw -LiteralPath $transportHeaderPath

function Assert-Contains {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$Needle
    )

    if (-not $Text.Contains($Needle)) {
        throw "Missing GATT contract: $Needle"
    }
}

function Get-CFunctionBody {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$Name
    )

    $match = [regex]::Match(
        $Text,
        "(?s)\b$([regex]::Escape($Name))\s*\([^;]*?\)\s*\{")
    if (-not $match.Success) {
        throw "Missing function: $Name"
    }
    $open = $match.Index + $match.Length - 1
    $depth = 0
    for ($index = $open; $index -lt $Text.Length; ++$index) {
        if ($Text[$index] -eq '{') {
            ++$depth
        } elseif ($Text[$index] -eq '}') {
            --$depth
            if ($depth -eq 0) {
                return $Text.Substring($open, $index - $open + 1)
            }
        }
    }
    throw "Unterminated function: $Name"
}

function Get-CInitializerBody {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$Name
    )

    $initializerIndex = $Text.IndexOf("$Name[] = {")
    if ($initializerIndex -lt 0) {
        throw "Missing initializer: $Name"
    }
    $open = $Text.IndexOf('{', $initializerIndex)
    $depth = 0
    for ($index = $open; $index -lt $Text.Length; ++$index) {
        if ($Text[$index] -eq '{') {
            ++$depth
        } elseif ($Text[$index] -eq '}') {
            --$depth
            if ($depth -eq 0) {
                return $Text.Substring($open, $index - $open + 1)
            }
        }
    }
    throw "Unterminated initializer: $Name"
}

function Assert-UuidArray {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$Name,
        [Parameter(Mandatory = $true)][byte[]]$Expected
    )

    $definitionPattern = (
        '(?s)static\s+const\s+ble_uuid128_t\s+' +
        [regex]::Escape($Name) +
        '\s*=\s*BLE_UUID128_INIT\s*\((?<bytes>.*?)\)\s*;')
    $definitions = [regex]::Matches($Text, $definitionPattern)
    if ($definitions.Count -ne 1) {
        throw "UUID definition must be unique: $Name (found $($definitions.Count))"
    }
    $byteTokens = [regex]::Matches(
        $definitions[0].Groups['bytes'].Value, '0x[0-9a-fA-F]+')
    if ($byteTokens.Count -ne 16) {
        throw "UUID definition must contain exactly 16 bytes: $Name"
    }
    for ($index = 0; $index -lt $Expected.Length; ++$index) {
        $actual = [Convert]::ToByte(
            $byteTokens[$index].Value.Substring(2), 16)
        if ($actual -ne $Expected[$index]) {
            throw (
                "Frozen UUID changed: $Name byte $index " +
                "expected 0x$($Expected[$index].ToString('x2')) " +
                "got 0x$($actual.ToString('x2'))")
        }
    }
}

function Get-CharacteristicBlock {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$UuidName
    )

    $start = $Text.IndexOf("&$UuidName.u")
    if ($start -lt 0) {
        throw "Missing characteristic UUID: $UuidName"
    }
    $end = $Text.IndexOf('},', $start)
    if ($end -lt 0) {
        throw "Unterminated characteristic: $UuidName"
    }
    $Text.Substring($start, $end - $start)
}

function Assert-ExactCharacteristicFlags {
    param(
        [Parameter(Mandatory = $true)][string]$Block,
        [Parameter(Mandatory = $true)][string[]]$Expected,
        [Parameter(Mandatory = $true)][string]$Name
    )

    $actual = @(
        [regex]::Matches($Block, 'BLE_GATT_CHR_F_[A-Z0-9_]+') |
            ForEach-Object { $_.Value } |
            Sort-Object)
    $wanted = @($Expected | Sort-Object)
    if (($actual -join ',') -cne ($wanted -join ',')) {
        throw (
            "Frozen flags changed for $Name; expected=" +
            ($wanted -join ',') + ' actual=' + ($actual -join ','))
    }
}

$uuidPrefix = [byte[]] @(
    0x01, 0xe0, 0xb2, 0xc6, 0xe0, 0x42, 0x71, 0x8a,
    0x62, 0x4f, 0x3b, 0x7d)
$uuidArrays = @(
    @{ Name = 'k_service_uuid'; Suffix = 0x00 },
    @{ Name = 'k_control_uuid'; Suffix = 0x01 },
    @{ Name = 'k_data_uuid'; Suffix = 0x02 },
    @{ Name = 'k_status_uuid'; Suffix = 0x03 },
    @{ Name = 'k_device_info_uuid'; Suffix = 0x04 },
    @{ Name = 'k_capabilities_uuid'; Suffix = 0x05 },
    @{ Name = 'k_storage_info_uuid'; Suffix = 0x06 },
    @{ Name = 'k_rebind_uuid'; Suffix = 0x07 }
)
foreach ($uuid in $uuidArrays) {
    $expected = [byte[]] @($uuidPrefix + @(
            $uuid.Suffix, 0x00, 0xe5, 0xa7))
    Assert-UuidArray -Text $source -Name $uuid.Name -Expected $expected
}

$prefixMutatedSource = $source -replace (
    '(?s)(static\s+const\s+ble_uuid128_t\s+k_service_uuid\s*=\s*' +
    'BLE_UUID128_INIT\s*\(\s*)0x01'),
    '10x02'
$prefixMutationRejected = $false
try {
    Assert-UuidArray -Text $prefixMutatedSource -Name 'k_service_uuid' -Expected (
        [byte[]] @($uuidPrefix + @(0x00, 0x00, 0xe5, 0xa7)))
} catch {
    $prefixMutationRejected = $true
}
if (-not $prefixMutationRejected) {
    throw 'UUID source-contract mutation did not reject a shared-prefix change'
}

Assert-Contains $source 'static const char k_device_info[] = "EEPaki Wallpaper Transfer v1";'
Assert-Contains $source 'k_capabilities_uuid'
Assert-Contains $source 'wallpaper_protocol_encode_capabilities('
Assert-Contains $header 'uint16_t capabilities_value_handle;'
Assert-Contains $header 'uint8_t capabilities_value[WALLPAPER_CAPABILITIES_BYTES];'
Assert-Contains $header 'uint16_t storage_info_value_handle;'
Assert-Contains $header 'uint8_t storage_info_value[WALLPAPER_STORAGE_INFO_BYTES];'
Assert-Contains $header 'bool storage_info_notify_subscribed;'

if ([regex]::Matches(
        $source, '\bwallpaper_protocol_encode_capabilities\s*\(').Count -ne 1) {
    throw 'Capabilities must be encoded exactly once by transport initialization'
}

$characteristicsBody = Get-CInitializerBody $source 'k_characteristics'
$frozenCharacteristics = @(
    @{
        Uuid = 'k_control_uuid'; Name = 'Control';
        Flags = @(
            'BLE_GATT_CHR_F_WRITE',
            'BLE_GATT_CHR_F_INDICATE',
            'BLE_GATT_CHR_F_WRITE_ENC',
            'BLE_GATT_CHR_F_WRITE_AUTHEN')
    },
    @{
        Uuid = 'k_data_uuid'; Name = 'Data';
        Flags = @(
            'BLE_GATT_CHR_F_WRITE_NO_RSP',
            'BLE_GATT_CHR_F_WRITE_ENC',
            'BLE_GATT_CHR_F_WRITE_AUTHEN')
    },
    @{
        Uuid = 'k_status_uuid'; Name = 'Status';
        Flags = @(
            'BLE_GATT_CHR_F_READ',
            'BLE_GATT_CHR_F_NOTIFY',
            'BLE_GATT_CHR_F_READ_ENC',
            'BLE_GATT_CHR_F_READ_AUTHEN')
    },
    @{
        Uuid = 'k_device_info_uuid'; Name = 'Device Info';
        Flags = @(
            'BLE_GATT_CHR_F_READ',
            'BLE_GATT_CHR_F_READ_ENC',
            'BLE_GATT_CHR_F_READ_AUTHEN')
    },
    @{
        Uuid = 'k_capabilities_uuid'; Name = 'Capabilities';
        Flags = @(
            'BLE_GATT_CHR_F_READ',
            'BLE_GATT_CHR_F_READ_ENC',
            'BLE_GATT_CHR_F_READ_AUTHEN')
    },
    @{
        Uuid = 'k_rebind_uuid'; Name = 'Rebind';
        Flags = @(
            'BLE_GATT_CHR_F_WRITE',
            'BLE_GATT_CHR_F_NOTIFY')
    }
)
foreach ($characteristic in $frozenCharacteristics) {
    $block = Get-CharacteristicBlock `
        -Text $characteristicsBody -UuidName $characteristic.Uuid
    Assert-ExactCharacteristicFlags `
        -Block $block -Expected $characteristic.Flags `
        -Name $characteristic.Name
}
if ([regex]::Matches(
        $characteristicsBody,
        '(?m)^\s*\.uuid\s*=\s*&k_[a-z_]+_uuid\.u\s*,').Count -ne 7) {
    throw 'Wallpaper service must expose frozen 00..05 plus Storage Info 06 and Rebind 07'
}
$deviceInfoIndex = $characteristicsBody.IndexOf('&k_device_info_uuid.u')
$capabilitiesIndex = $characteristicsBody.IndexOf('&k_capabilities_uuid.u')
if ($deviceInfoIndex -lt 0 -or $capabilitiesIndex -le $deviceInfoIndex) {
    throw 'Capabilities characteristic must be registered immediately after Device Info'
}
$betweenDeviceInfoAndCapabilities = $characteristicsBody.Substring(
    $deviceInfoIndex, $capabilitiesIndex - $deviceInfoIndex)
if ($betweenDeviceInfoAndCapabilities -notmatch (
        '(?s)&k_device_info_uuid\.u.*?\},\s*\{\s*\.uuid\s*=\s*$')) {
    throw 'Capabilities characteristic must directly follow Device Info'
}
$capabilitiesBlock = $characteristicsBody.Substring(
    $capabilitiesIndex, $characteristicsBody.IndexOf('},', $capabilitiesIndex) - $capabilitiesIndex)
foreach ($required in @(
        'BLE_GATT_CHR_F_READ',
        'BLE_GATT_CHR_F_READ_ENC',
        'BLE_GATT_CHR_F_READ_AUTHEN',
        '(void *)(uintptr_t)5U')) {
    Assert-Contains $capabilitiesBlock $required
}
$storageInfoIndex = $characteristicsBody.IndexOf('&k_storage_info_uuid.u')
if ($storageInfoIndex -le $capabilitiesIndex) {
    throw 'Storage Info characteristic must be appended after frozen UUID 05'
}
$storageInfoBlock = $characteristicsBody.Substring(
    $storageInfoIndex,
    $characteristicsBody.IndexOf('},', $storageInfoIndex) - $storageInfoIndex)
foreach ($required in @(
        'BLE_GATT_CHR_F_READ',
        'BLE_GATT_CHR_F_NOTIFY',
        'BLE_GATT_CHR_F_READ_ENC',
        'BLE_GATT_CHR_F_READ_AUTHEN',
        '(void *)(uintptr_t)6U')) {
    Assert-Contains $storageInfoBlock $required
}
foreach ($forbidden in @('BLE_GATT_CHR_F_WRITE', 'BLE_GATT_CHR_F_INDICATE')) {
    if ($storageInfoBlock.Contains($forbidden)) {
        throw "Storage Info has forbidden GATT flag: $forbidden"
    }
}
foreach ($forbidden in @('BLE_GATT_CHR_F_WRITE', 'BLE_GATT_CHR_F_NOTIFY', 'BLE_GATT_CHR_F_INDICATE')) {
    if ($capabilitiesBlock.Contains($forbidden)) {
        throw "Capabilities must be read-only: $forbidden"
    }
}

$accessBody = Get-CFunctionBody $source 'wallpaper_ble_gatt_access_callback'
$rebindGateIndex = $accessBody.IndexOf('characteristic == 7U')
$ownerGateIndex = $accessBody.IndexOf('!event_value.security.encrypted')
if ($rebindGateIndex -lt 0 -or
    $ownerGateIndex -le $rebindGateIndex) {
    throw 'Unauthenticated Rebind dispatch must precede the Owner security gate'
}
foreach ($token in @(
        'WALLPAPER_BLE_EVENT_REBIND_FRAME',
        'WALLPAPER_REBIND_REQUEST_BYTES',
        'length != WALLPAPER_REBIND_REQUEST_BYTES',
        'event_value.connection_handle = connection_handle',
        'stamp_connection_event(',
        '&event_value.peer',
        'xQueueSend(transport->event_queue, &event_value, 0)')) {
    Assert-Contains $accessBody $token
}
if ($accessBody -notmatch (
        '(?s)ble_hs_mbuf_to_flat\s*\(\s*context->om\s*,\s*' +
        'event_value\.frame\s*,\s*WALLPAPER_REBIND_REQUEST_BYTES\s*,\s*' +
        '&event_value\.frame_length\s*\).*?' +
        'event_value\.frame_length\s*!=\s*' +
        'WALLPAPER_REBIND_REQUEST_BYTES')) {
    throw 'Rebind callback copy is not bounded to exactly 28 bytes'
}
$rebindGate = $accessBody.Substring(
    $rebindGateIndex, $ownerGateIndex - $rebindGateIndex)
if ($rebindGate -notmatch (
        'context->op\s*!=\s*BLE_GATT_ACCESS_OP_WRITE_CHR')) {
    throw 'Rebind must accept Write With Response only'
}
foreach ($forbidden in @(
        'wallpaper_owner_', 'wallpaper_rebind_journal_',
        'wallpaper_rebind_service_', 'nvs_', 'esp_partition_', 'lv_')) {
    if ($accessBody -match "(?i)\b$([regex]::Escape($forbidden))") {
        throw "GATT callback contains forbidden side effect: $forbidden"
    }
}
foreach ($ownerCheck in @(
        '!event_value.security.encrypted',
        '!event_value.security.authenticated',
        '!connection_is_authorized(transport, &event_value)')) {
    Assert-Contains $accessBody $ownerCheck
}
Assert-Contains $accessBody 'characteristic == 5U'
Assert-Contains $accessBody 'append_capabilities_value(transport, context->om)'
Assert-Contains $accessBody 'characteristic == 6U'
Assert-Contains $accessBody 'append_storage_info_value(transport, context->om)'

$initBody = Get-CFunctionBody $source 'wallpaper_ble_transport_init'
Assert-Contains $initBody 'wallpaper_protocol_encode_capabilities('
if ($initBody -notmatch '!=\s*WALLPAPER_CAPABILITIES_BYTES') {
    throw 'Capabilities codec failure must fail closed'
}
Assert-Contains $initBody 'return ESP_FAIL;'

$publishBody = Get-CFunctionBody $source 'wallpaper_ble_transport_publish_status'
if ($publishBody -match 'bytes\s*\[\s*4\s*\]\s*=|status_value\s*\[\s*4\s*\]\s*=') {
    throw 'BLE transport must publish encoder-supplied Status bytes verbatim'
}
$publishStorageBody = Get-CFunctionBody $source 'wallpaper_ble_transport_publish_storage_info'
Assert-Contains $publishStorageBody 'length != WALLPAPER_STORAGE_INFO_BYTES'
Assert-Contains $publishStorageBody 'snapshot_authorized_notification('
Assert-Contains $publishStorageBody '&authorized_peer, true'
if ($publishStorageBody -match 'return\s+notified\s*;') {
    throw 'Storage Info cache refresh must succeed without a subscriber'
}

Write-Output (
    'EEBADGE_WALLPAPER_V2_GATT_OK v1=frozen characteristics=7 ' +
    'rebind=write-notify-unauthenticated-28-byte capabilities=encrypted-mitm-read ' +
    'codec=init-only status=verbatim mutation=shared-prefix-rejected')
