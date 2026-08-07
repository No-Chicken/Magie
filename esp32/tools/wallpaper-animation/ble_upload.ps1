[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$DeviceName,
    [Parameter(Mandatory = $true)][string]$Package,
    [Parameter(Mandatory = $true)][ValidateLength(0, 63)][string]$WallpaperName,
    [string]$DryRunTrace,
    [switch]$Library
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$tool = Join-Path $PSScriptRoot 'eepa_conformance.py'
if (-not (Test-Path -LiteralPath $tool -PathType Leaf)) { throw 'EEPA conformance tool is missing' }
if (-not (Test-Path -LiteralPath $Package -PathType Leaf)) { throw "Package does not exist: $Package" }
$nameBytes = [Text.Encoding]::UTF8.GetBytes($WallpaperName)
if ($nameBytes.Length -gt 63) { throw 'WallpaperName exceeds 63 UTF-8 bytes' }

# This preflight and return are deliberately before Add-Type or any WinRT type.
# DryRunTrace is therefore usable on an offline host with no Bluetooth adapter.
& python $tool inspect $Package
if ($LASTEXITCODE -ne 0) { throw 'Package failed independent EEPA inspection' }
if ($DryRunTrace) {
    $traceParent = Split-Path -Parent $DryRunTrace
    if ($traceParent -and -not (Test-Path -LiteralPath $traceParent)) {
        New-Item -ItemType Directory -Force -Path $traceParent | Out-Null
    }
    & python $tool make-trace --package $Package --output $DryRunTrace --name $WallpaperName
    if ($LASTEXITCODE -ne 0) { throw 'Unable to generate deterministic DryRunTrace' }
    & python $tool verify-trace $DryRunTrace
    if ($LASTEXITCODE -ne 0) { throw 'DryRunTrace fails independent verification' }
    Write-Output "EEPA_DRY_RUN_OK trace=$DryRunTrace"
    exit 0
}

Add-Type -AssemblyName System.Runtime.WindowsRuntime
$asTaskGenericMethods = @(
    [System.WindowsRuntimeSystemExtensions].GetMethods(
        [Reflection.BindingFlags]::Public -bor [Reflection.BindingFlags]::Static) |
        Where-Object {
            $_.Name -ceq 'AsTask' -and $_.IsGenericMethodDefinition -and
            $_.GetGenericArguments().Count -eq 1 -and $_.GetParameters().Count -eq 1 -and
            $_.GetParameters()[0].ParameterType.IsGenericType -and
            $_.GetParameters()[0].ParameterType.GetGenericTypeDefinition().FullName -ceq
                'Windows.Foundation.IAsyncOperation`1'
        }
)
if ($asTaskGenericMethods.Count -ne 1) {
    throw 'Expected exactly one one-argument generic WinRT AsTask method'
}
$script:asTaskGenericMethod = $asTaskGenericMethods[0]
$serviceUuid = [Guid]'A7E50000-7D3B-4F62-8A71-42E0C6B2E001'
$controlUuid = [Guid]'A7E50001-7D3B-4F62-8A71-42E0C6B2E001'
$dataUuid = [Guid]'A7E50002-7D3B-4F62-8A71-42E0C6B2E001'
$statusUuid = [Guid]'A7E50003-7D3B-4F62-8A71-42E0C6B2E001'
$capabilitiesUuid = [Guid]'A7E50005-7D3B-4F62-8A71-42E0C6B2E001'
$stableErrors = @{ 1='UNSUPPORTED_VERSION'; 2='NOT_OWNER'; 3='AUTH_REQUIRED'; 4='BUSY'; 5='INVALID_FORMAT'; 6='INVALID_LENGTH'; 7='INVALID_OFFSET'; 8='CHUNK_CRC_MISMATCH'; 9='IMAGE_SHA_MISMATCH'; 10='FLASH_FULL'; 11='FLASH_IO'; 12='TIMEOUT'; 13='TRANSFER_NOT_FOUND'; 14='INTERNAL'; 15='UNSUPPORTED_MEDIA'; 16='INVALID_ANIMATION'; 17='RESOURCE_LIMIT' }
$script:activeTransferId = $null
$script:controlCharacteristic = $null

function Await-WinRt {
    param(
        [Parameter(Mandatory = $true)][object]$Operation,
        [Parameter(Mandatory = $true)][Type]$ResultType,
        [int]$TimeoutSeconds = 15
    )
    $task = $script:asTaskGenericMethod.MakeGenericMethod($ResultType).Invoke(
        $null, [object[]]@($Operation))
    if (-not $task.Wait([TimeSpan]::FromSeconds($TimeoutSeconds))) {
        throw "WinRT operation timed out after $TimeoutSeconds seconds"
    }
    return $task.GetAwaiter().GetResult()
}
function Read-U16([byte[]]$Bytes, [int]$Offset) { [BitConverter]::ToUInt16($Bytes, $Offset) }
function Read-U32([byte[]]$Bytes, [int]$Offset) { [BitConverter]::ToUInt32($Bytes, $Offset) }
function Put-U16([byte[]]$Bytes, [int]$Offset, [uint16]$Value) { [BitConverter]::GetBytes($Value).CopyTo($Bytes, $Offset) }
function Put-U32([byte[]]$Bytes, [int]$Offset, [uint32]$Value) { [BitConverter]::GetBytes($Value).CopyTo($Bytes, $Offset) }
function Crc32([byte[]]$Bytes) {
    [uint32]$crc = [uint32]::MaxValue
    [uint32]$polynomial = [Convert]::ToUInt32('EDB88320', 16)
    foreach ($b in $Bytes) { $crc = $crc -bxor $b; for ($i = 0; $i -lt 8; $i++) { $crc = if (($crc -band 1) -ne 0) { ($crc -shr 1) -bxor $polynomial } else { $crc -shr 1 } } }
    return ([uint32]::MaxValue -bxor $crc)
}
function Read-EepaHeader([byte[]]$Bytes) {
    if ($Bytes.Length -lt 64 -or [Text.Encoding]::ASCII.GetString($Bytes, 0, 4) -cne 'EEPA') { throw 'EEPA header is missing or has bad magic' }
    $version = $Bytes[4]; $pixel = $Bytes[5]; $tileWidth = $Bytes[6]; $tileHeight = $Bytes[7]
    $width = Read-U16 $Bytes 8; $height = Read-U16 $Bytes 10; $frames = Read-U16 $Bytes 12; $directoryBytes = Read-U16 $Bytes 14
    $duration = Read-U32 $Bytes 16; $directoryOffset = Read-U32 $Bytes 20; $payloadOffset = Read-U32 $Bytes 24; $total = Read-U32 $Bytes 28; $flags = Read-U32 $Bytes 32
    if ($version -ne 1 -or $pixel -ne 1 -or $tileWidth -ne 16 -or $tileHeight -ne 16 -or $width -ne 466 -or $height -ne 466 -or $directoryBytes -ne 20 -or $directoryOffset -ne 64 -or $flags -ne 0 -or $frames -lt 2 -or $frames -gt 120 -or $duration -gt 12000 -or $payloadOffset -ne (64 + 20 * $frames) -or $total -ne $Bytes.Length -or $total -gt 5242880 -or (Crc32 $Bytes[0..35]) -ne (Read-U32 $Bytes 36)) { throw 'EEPA header is not a frozen v1 animation package' }
    for ($index = 40; $index -lt 64; $index++) { if ($Bytes[$index] -ne 0) { throw 'EEPA header reserved bytes are nonzero' } }
    return [pscustomobject]@{ Version=$version; PixelFormat=$pixel; TileWidth=$tileWidth; TileHeight=$tileHeight; Width=$width; Height=$height; FrameCount=$frames; TotalDurationTicks=$duration; TotalLength=$total }
}
function To-Buffer([byte[]]$Bytes) {
    $writer = [Windows.Storage.Streams.DataWriter, Windows.Devices, ContentType=WindowsRuntime]::new()
    $writer.WriteBytes($Bytes)
    return $writer.DetachBuffer()
}
function From-Buffer([object]$Buffer) {
    $reader = [Windows.Storage.Streams.DataReader, Windows.Devices, ContentType=WindowsRuntime]::FromBuffer($Buffer)
    $bytes = New-Object byte[] ([int]$reader.UnconsumedBufferLength)
    $reader.ReadBytes($bytes)
    return $bytes
}
function Assert-GattSuccess([object]$Result, [string]$Operation) {
    if ($null -eq $Result -or $Result.Status.ToString() -ne 'Success') { throw "$Operation failed: $($Result.Status)" }
}
function Assert-Capabilities([byte[]]$Value) {
    if ($Value.Length -ne 32 -or [Text.Encoding]::ASCII.GetString($Value, 0, 4) -cne 'EEPC') { throw 'Capabilities has invalid length or magic' }
    if ((Crc32 $Value[0..27]) -ne (Read-U32 $Value 28)) { throw 'Capabilities CRC32 mismatch' }
    if ($Value[4] -ne 1 -or $Value[5] -ne 3 -or $Value[6] -ne 3 -or $Value[7] -ne 1 -or (Read-U16 $Value 8) -ne 466 -or (Read-U16 $Value 10) -ne 466 -or (Read-U32 $Value 12) -ne 5242880 -or (Read-U16 $Value 16) -ne 120 -or (Read-U16 $Value 18) -ne 12 -or (Read-U32 $Value 20) -ne 12000 -or $Value[24] -ne 16 -or $Value[25] -ne 16 -or $Value[26] -ne 1 -or $Value[27] -ne 0) { throw 'Capabilities fields do not exactly match the frozen v2 contract' }
}
function New-Frame([byte]$Opcode, [uint32]$TransferId, [byte[]]$Payload) {
    $frame = New-Object byte[] (12 + $Payload.Length)
    [Text.Encoding]::ASCII.GetBytes('EEPW').CopyTo($frame, 0); $frame[4] = 2; $frame[5] = $Opcode
    Put-U16 $frame 6 ([uint16]$Payload.Length); Put-U32 $frame 8 $TransferId; $Payload.CopyTo($frame, 12)
    return $frame
}
function Build-BeginFrame([uint32]$TransferId, [byte[]]$PackageBytes, [byte[]]$NameBytes) {
    if ($NameBytes.Length -gt 63) { throw 'WallpaperName exceeds 63 UTF-8 bytes' }
    $header = Read-EepaHeader $PackageBytes
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $digest = $sha.ComputeHash($PackageBytes) } finally { $sha.Dispose() }
    $payload = New-Object byte[] (56 + $NameBytes.Length)
    Put-U16 $payload 0 $header.Width; Put-U16 $payload 2 $header.Height
    $payload[4] = $header.PixelFormat; $payload[5] = 2; $payload[6] = [byte]$NameBytes.Length
    Put-U32 $payload 8 $header.TotalLength; Put-U16 $payload 12 $header.FrameCount
    $payload[14] = $header.Version; Put-U32 $payload 16 $header.TotalDurationTicks
    $payload[20] = $header.TileWidth; $payload[21] = $header.TileHeight
    $digest.CopyTo($payload, 24); $NameBytes.CopyTo($payload, 56)
    return New-Frame 1 $TransferId $payload
}
function Send-Control([byte]$Opcode, [uint32]$TransferId, [byte[]]$Payload = [byte[]]@()) {
    $result = Await-WinRt -Operation ($script:controlCharacteristic.WriteValueWithResultAsync((To-Buffer (New-Frame $Opcode $TransferId $Payload)), [Windows.Devices.Bluetooth.GenericAttributeProfile.GattWriteOption, Windows.Devices, ContentType=WindowsRuntime]::WriteWithResponse)) -ResultType ([Windows.Devices.Bluetooth.GenericAttributeProfile.GattWriteResult, Windows.Devices, ContentType=WindowsRuntime]) -TimeoutSeconds 15
    Assert-GattSuccess $result 'Control write'
}
function Send-Data([object]$Characteristic, [uint32]$TransferId, [uint32]$Offset, [byte[]]$Chunk) {
    $payload = New-Object byte[] (12 + $Chunk.Length)
    Put-U32 $payload 0 $Offset; Put-U16 $payload 4 ([uint16]$Chunk.Length); Put-U16 $payload 6 0; Put-U32 $payload 8 (Crc32 $Chunk); $Chunk.CopyTo($payload, 12)
    $result = Await-WinRt -Operation ($Characteristic.WriteValueWithResultAsync((To-Buffer (New-Frame 5 $TransferId $payload)), [Windows.Devices.Bluetooth.GenericAttributeProfile.GattWriteOption, Windows.Devices, ContentType=WindowsRuntime]::WriteWithoutResponse)) -ResultType ([Windows.Devices.Bluetooth.GenericAttributeProfile.GattWriteResult, Windows.Devices, ContentType=WindowsRuntime]) -TimeoutSeconds 15
    Assert-GattSuccess $result 'DATA write'
}
function Parse-Status([byte[]]$Bytes, [uint32]$ExpectedTransferId) {
    if ($Bytes.Length -ne 32 -or [Text.Encoding]::ASCII.GetString($Bytes, 0, 4) -cne 'EEPW' -or $Bytes[4] -ne 2 -or (Read-U16 $Bytes 6) -ne 20 -or $Bytes[13] -ne 0 -or (Read-U16 $Bytes 26) -ne 0) { throw 'Malformed v2 Status frame' }
    $opcode = $Bytes[5]; $transfer = Read-U32 $Bytes 8; $state = $Bytes[12]; $error = Read-U16 $Bytes 14; $next = Read-U32 $Bytes 16; $window = Read-U16 $Bytes 20; $count = Read-U16 $Bytes 22; $capacity = Read-U16 $Bytes 24; $item = Read-U32 $Bytes 28
    if ($count -gt $capacity -or $state -gt 5 -or $opcode -notin @(0x80,0x81,0x82,0x83,0x84,0xff)) { throw 'Malformed v2 Status semantics' }
    if (($opcode -eq 0x80 -and ($state -ne 0 -or $transfer -ne 0 -or $error -ne 0 -or $next -ne 0 -or $window -ne 0 -or $item -ne 0)) -or ($opcode -ne 0x80 -and $transfer -ne $ExpectedTransferId)) { throw 'Unexpected v2 Status transfer/state' }
    if ($opcode -eq 0xff) { if ($state -ne 5 -or -not $stableErrors.ContainsKey($error) -or $item -ne 0) { throw 'Malformed stable-error Status' }; return [pscustomobject]@{ Opcode=$opcode; State=$state; Error=$error; Next=$next; Window=$window; Item=$item; Stable=$true } }
    if ($error -ne 0 -or ($opcode -eq 0x81 -and ($state -ne 1 -or $item -ne 0)) -or ($opcode -eq 0x82 -and ($state -notin @(1,2) -or $item -ne 0)) -or ($opcode -eq 0x83 -and ($state -ne 3 -or $item -eq 0)) -or ($opcode -eq 0x84 -and ($state -ne 4 -or $item -ne 0))) { throw 'Malformed non-error Status semantics' }
    return [pscustomobject]@{ Opcode=$opcode; State=$state; Error=0; Next=$next; Window=$window; Item=$item; Stable=$false }
}
function Abort-ActiveTransfer {
    if ($null -ne $script:activeTransferId -and $null -ne $script:controlCharacteristic) {
        try { Send-Control 4 $script:activeTransferId } catch { Write-Verbose "Best-effort ABORT failed: $($_.Exception.Message)" }
    }
}
function Wait-Status([string]$SourceIdentifier, [uint32]$TransferId, [int]$TimeoutSeconds = 20) {
    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    while ([DateTime]::UtcNow -lt $deadline) {
        $event = Wait-Event -SourceIdentifier $SourceIdentifier -Timeout 1
        if ($null -eq $event) { continue }
        try {
            $status = Parse-Status (From-Buffer $event.SourceEventArgs.CharacteristicValue) $TransferId
        } finally { Remove-Event -EventIdentifier $event.EventIdentifier -ErrorAction SilentlyContinue }
        if ($status.Stable) { Abort-ActiveTransfer; throw "Device stable error $($status.Error) $($stableErrors[$status.Error])" }
        return $status
    }
    Abort-ActiveTransfer; throw "Timed out waiting $TimeoutSeconds seconds for Status"
}
function Initialize-WinRtTypeSurface {
    $null = [Windows.Storage.Streams.DataWriter, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Storage.Streams.DataReader, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Devices.Bluetooth.GenericAttributeProfile.GattWriteOption, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Devices.Bluetooth.BluetoothLEDevice, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Devices.Enumeration.DeviceInformation, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Devices.Enumeration.DevicePairingProtectionLevel, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Devices.Bluetooth.BluetoothCacheMode, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Devices.Bluetooth.GenericAttributeProfile.GattClientCharacteristicConfigurationDescriptorValue, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Devices.Enumeration.DeviceInformationCollection, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Devices.Enumeration.DevicePairingResult, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Devices.Bluetooth.GenericAttributeProfile.GattDeviceServicesResult, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Devices.Bluetooth.GenericAttributeProfile.GattCharacteristicsResult, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Devices.Bluetooth.GenericAttributeProfile.GattReadResult, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Devices.Bluetooth.GenericAttributeProfile.GattWriteResult, Windows.Devices, ContentType=WindowsRuntime]
    $null = [Windows.Devices.Bluetooth.GenericAttributeProfile.GattCommunicationStatus, Windows.Devices, ContentType=WindowsRuntime]
}

Initialize-WinRtTypeSurface
if ($Library) { return }

$ble = $null; $service = $null; $statusSubscription = $null; $statusCharacteristic = $null; $sourceId = $null
try {
    $selector = [Windows.Devices.Bluetooth.BluetoothLEDevice, Windows.Devices, ContentType=WindowsRuntime]::GetDeviceSelector()
    $allDevices = Await-WinRt -Operation ([Windows.Devices.Enumeration.DeviceInformation, Windows.Devices, ContentType=WindowsRuntime]::FindAllAsync($selector)) -ResultType ([Windows.Devices.Enumeration.DeviceInformationCollection, Windows.Devices, ContentType=WindowsRuntime]) -TimeoutSeconds 20
    $devices = @($allDevices | Where-Object { $_.Name -ceq $DeviceName })
    if ($devices.Count -ne 1) { throw "Expected exactly one Bluetooth device named '$DeviceName'; found $($devices.Count)" }
    $ble = Await-WinRt -Operation ([Windows.Devices.Bluetooth.BluetoothLEDevice, Windows.Devices, ContentType=WindowsRuntime]::FromIdAsync($devices[0].Id)) -ResultType ([Windows.Devices.Bluetooth.BluetoothLEDevice, Windows.Devices, ContentType=WindowsRuntime]) -TimeoutSeconds 20
    if ($null -eq $ble) { throw 'Unable to open selected Bluetooth LE device' }
    if (-not $ble.DeviceInformation.Pairing.IsPaired) {
        $pair = Await-WinRt -Operation ($ble.DeviceInformation.Pairing.PairAsync([Windows.Devices.Enumeration.DevicePairingProtectionLevel, Windows.Devices, ContentType=WindowsRuntime]::EncryptionAndAuthentication)) -ResultType ([Windows.Devices.Enumeration.DevicePairingResult, Windows.Devices, ContentType=WindowsRuntime]) -TimeoutSeconds 60
        if ($pair.Status.ToString() -ne 'Paired') { throw "OS MITM pairing did not complete: $($pair.Status)" }
    }
    $services = Await-WinRt -Operation ($ble.GetGattServicesForUuidAsync($serviceUuid, [Windows.Devices.Bluetooth.BluetoothCacheMode, Windows.Devices, ContentType=WindowsRuntime]::Uncached)) -ResultType ([Windows.Devices.Bluetooth.GenericAttributeProfile.GattDeviceServicesResult, Windows.Devices, ContentType=WindowsRuntime]) -TimeoutSeconds 20
    Assert-GattSuccess $services 'Service discovery'; if ($services.Services.Count -ne 1) { throw 'Frozen Wallpaper service was not discovered exactly once' }; $service = $services.Services[0]
    $allCharacteristics = Await-WinRt -Operation ($service.GetCharacteristicsAsync([Windows.Devices.Bluetooth.BluetoothCacheMode, Windows.Devices, ContentType=WindowsRuntime]::Uncached)) -ResultType ([Windows.Devices.Bluetooth.GenericAttributeProfile.GattCharacteristicsResult, Windows.Devices, ContentType=WindowsRuntime]) -TimeoutSeconds 20
    Assert-GattSuccess $allCharacteristics 'Characteristic discovery'
    $selected = @{}; foreach ($uuid in @($controlUuid,$dataUuid,$statusUuid,$capabilitiesUuid)) { $matches = @($allCharacteristics.Characteristics | Where-Object { $_.Uuid -eq $uuid }); if ($matches.Count -ne 1) { throw "Frozen characteristic $uuid was not discovered exactly once" }; $selected[$uuid] = $matches[0] }
    $script:controlCharacteristic = $selected[$controlUuid]; $statusCharacteristic = $selected[$statusUuid]
    $capRead = Await-WinRt -Operation ($selected[$capabilitiesUuid].ReadValueAsync([Windows.Devices.Bluetooth.BluetoothCacheMode, Windows.Devices, ContentType=WindowsRuntime]::Uncached)) -ResultType ([Windows.Devices.Bluetooth.GenericAttributeProfile.GattReadResult, Windows.Devices, ContentType=WindowsRuntime]) -TimeoutSeconds 15; Assert-GattSuccess $capRead 'Capabilities read'; $caps = From-Buffer $capRead.Value; Assert-Capabilities $caps
    $session = $service.Session # Synchronous GattDeviceService property; do not await it.
    $pdu = [int]$session.MaxPduSize; $beginMinimum = 71 + $nameBytes.Length; $minimumPdu = [Math]::Max(35, [Math]::Max(28, $beginMinimum))
    if ($pdu -lt $minimumPdu) { throw "Negotiated GATT PDU $pdu is below required Status=35, BEGIN=$beginMinimum, DATA=28 maximum=$minimumPdu" }
    $chunkSize = [Math]::Min(65523, $pdu - 27); $packageBytes = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $Package)); if ($packageBytes.Length -gt (Read-U32 $caps 12)) { throw 'Package exceeds advertised animation limit' }
    $sourceId = 'eepa-status-' + [Guid]::NewGuid().ToString('N'); $statusSubscription = Register-ObjectEvent -InputObject $statusCharacteristic -EventName ValueChanged -SourceIdentifier $sourceId
    $cccd = Await-WinRt -Operation ($statusCharacteristic.WriteClientCharacteristicConfigurationDescriptorAsync([Windows.Devices.Bluetooth.GenericAttributeProfile.GattClientCharacteristicConfigurationDescriptorValue, Windows.Devices, ContentType=WindowsRuntime]::Notify)) -ResultType ([Windows.Devices.Bluetooth.GenericAttributeProfile.GattCommunicationStatus, Windows.Devices, ContentType=WindowsRuntime]) -TimeoutSeconds 15; Assert-GattSuccess $cccd 'Status Notify subscription'
    [uint32]$transferId = 0x01020304; $script:activeTransferId = $transferId
    Send-Control 2 $transferId; $null = Wait-Status $sourceId $transferId
    $beginFrame = Build-BeginFrame $transferId $packageBytes $nameBytes
    $beginPayload = $beginFrame[12..($beginFrame.Length - 1)]
    Send-Control 1 $transferId $beginPayload; $status = Wait-Status $sourceId $transferId; if ($status.Opcode -ne 0x81) { throw 'BEGIN was not ACCEPTED' }
    [uint32]$offset = $status.Next; [uint16]$logical_window = $status.Window; $resumed = $false
    while ($offset -lt $packageBytes.Length) {
        if ($logical_window -eq 0) { $status = Wait-Status $sourceId $transferId; $offset = $status.Next; $logical_window = $status.Window; continue }
        while ($logical_window -gt 0 -and $offset -lt $packageBytes.Length) { $length = [Math]::Min($chunkSize, $packageBytes.Length - $offset); $slice = New-Object byte[] $length; [Array]::Copy($packageBytes, [int]$offset, $slice, 0, $length); Send-Data $selected[$dataUuid] $transferId $offset $slice; $offset += $length; $logical_window-- }
        $status = Wait-Status $sourceId $transferId; $offset = $status.Next; $logical_window = $status.Window; Write-Progress -Activity 'Uploading animated wallpaper' -Status "$offset / $($packageBytes.Length) bytes" -PercentComplete (100 * $offset / $packageBytes.Length)
        if (-not $resumed -and $offset -ge ($packageBytes.Length / 2)) { Send-Control 2 $transferId; $status = Wait-Status $sourceId $transferId; $offset = $status.Next; $logical_window = $status.Window; $resumed = $true }
    }
    Send-Control 2 $transferId; $status = Wait-Status $sourceId $transferId; if ($status.Next -ne $packageBytes.Length) { throw "QUERY resume offset $($status.Next) does not equal package length" }
    Send-Control 3 $transferId
    do { $status = Wait-Status $sourceId $transferId 30 } while ($status.Opcode -eq 0x82 -and $status.State -eq 2)
    if ($status.Opcode -ne 0x83 -or $status.State -ne 3 -or $status.Item -eq 0) { throw 'COMMIT did not produce COMMITTED Status' }
    $script:activeTransferId = $null; Write-Progress -Activity 'Uploading animated wallpaper' -Completed; Write-Output "EEPA_LIVE_UPLOAD_OK item_id=$($status.Item)"
} catch { Abort-ActiveTransfer; throw } finally {
    if ($null -ne $statusCharacteristic) { try { $null = Await-WinRt -Operation ($statusCharacteristic.WriteClientCharacteristicConfigurationDescriptorAsync([Windows.Devices.Bluetooth.GenericAttributeProfile.GattClientCharacteristicConfigurationDescriptorValue, Windows.Devices, ContentType=WindowsRuntime]::None)) -ResultType ([Windows.Devices.Bluetooth.GenericAttributeProfile.GattCommunicationStatus, Windows.Devices, ContentType=WindowsRuntime]) -TimeoutSeconds 10 } catch {} }
    if ($null -ne $statusSubscription) { Unregister-Event -SourceIdentifier $sourceId -ErrorAction SilentlyContinue; Remove-Job -Name $sourceId -Force -ErrorAction SilentlyContinue }
    if ($null -ne $service) { $service.Dispose() }; if ($null -ne $ble) { $ble.Dispose() }
}
