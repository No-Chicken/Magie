Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$workspaceRoot = Split-Path -Parent $projectRoot
$importer = Join-Path $projectRoot 'tools/import-source.ps1'
. $importer -NoRun

# Animated-wallpaper handoff is a byte-level integration artifact.  Keep this
# list explicit so a partial handoff cannot silently pass the porting gate.
$animatedWallpaperRequiredPaths = @(
    'docs/protocols/wallpaper-animation-package-v1.md',
    'docs/protocols/wallpaper-transfer-v2.md',
    'docs/handover/2026-08-07-animated-wallpaper-flutter-handoff.md',
    'tools/README.md',
    'tools/wallpaper-animation/README.md',
    'tools/wallpaper-animation/eepa_conformance.py',
    'tools/wallpaper-animation/ble_upload.ps1',
    'tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin',
    'tests/fixtures/wallpaper-animation/eepa-bad-frame-crc.bin',
    'tests/fixtures/wallpaper-animation/eepa-bad-rle.bin',
    'tests/fixtures/wallpaper-animation/transfer-v2-golden.json'
)
foreach ($requiredPath in $animatedWallpaperRequiredPaths) {
    $artifactPath = if ($requiredPath.StartsWith('docs/', [StringComparison]::Ordinal)) {
        Join-Path $workspaceRoot $requiredPath
    } else {
        Join-Path $projectRoot $requiredPath
    }
    if (-not (Test-Path -LiteralPath $artifactPath -PathType Leaf)) {
        throw "Missing required animated-wallpaper handoff artifact: $requiredPath"
    }
}

$handoffPath = Join-Path $workspaceRoot 'docs/handover/2026-08-07-animated-wallpaper-flutter-handoff.md'
$handoffText = Get-Content -Raw -LiteralPath $handoffPath
foreach ($requiredPath in $animatedWallpaperRequiredPaths | Where-Object { $_ -ne 'docs/handover/2026-08-07-animated-wallpaper-flutter-handoff.md' }) {
    $artifactPath = if ($requiredPath.StartsWith('docs/', [StringComparison]::Ordinal)) {
        Join-Path $workspaceRoot $requiredPath
    } else {
        Join-Path $projectRoot $requiredPath
    }
    $manifestPath = if ($requiredPath.StartsWith('docs/', [StringComparison]::Ordinal)) {
        $requiredPath
    } else {
        'esp32/' + $requiredPath
    }
    $escaped = [Regex]::Escape($manifestPath)
    $pattern = '\| `' + $escaped + '` \| `([0-9a-f]{64})` \|'
    $match = [Regex]::Match($handoffText, $pattern)
    if (-not $match.Success) {
        throw "Handoff does not record SHA-256 for $manifestPath"
    }
    $actual = (Get-FileHash -LiteralPath $artifactPath -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($actual -cne $match.Groups[1].Value) {
        throw "Handoff SHA-256 mismatch for $manifestPath"
    }
}
if ($handoffText -match '2026-08-07-animated-wallpaper-flutter-handoff\.md` \|') {
    throw 'Handoff must not hash itself'
}

$conformance = Join-Path $projectRoot 'tools/wallpaper-animation/eepa_conformance.py'
$uploader = Join-Path $projectRoot 'tools/wallpaper-animation/ble_upload.ps1'
$uploaderSource = Get-Content -Raw -LiteralPath $uploader
foreach ($liveRequirement in @(
    'System.WindowsRuntimeSystemExtensions',
    'EncryptionAndAuthentication',
    'WriteClientCharacteristicConfigurationDescriptorAsync',
    'Register-ObjectEvent',
    'Wait-Status',
    'Send-Control',
    'Send-Data',
    'Abort-ActiveTransfer',
    'MaxPduSize',
    'logical_window',
    'Read-EepaHeader',
    'Build-BeginFrame',
    'ComputeHash')) {
    if ($uploaderSource -notmatch [Regex]::Escape($liveRequirement)) {
        throw "Live uploader contract is missing: $liveRequirement"
    }
}
if ($uploaderSource -match 'intentionally diagnostic-only') {
    throw 'Live uploader retains a diagnostic placeholder instead of transferring'
}
if ($uploaderSource -match 'HashData') {
    throw 'Live uploader must remain compatible with Windows PowerShell 5.1 SHA-256 APIs'
}
# Parse only: this proves DryRun can remain radio-free while malformed script
# syntax cannot hide until a device is present.
[void][scriptblock]::Create($uploaderSource)
$windowsTypeLiterals = @(
    [regex]::Matches(
        $uploaderSource,
        '\[(?<type>Windows(?:\.[A-Za-z_][A-Za-z0-9_]*)+)(?:,\s*(?<assembly>[^,\]\r\n]+)\s*,\s*ContentType=(?<contentType>[A-Za-z0-9]+))?\]')
)
if ($windowsTypeLiterals.Count -eq 0) {
    throw 'Live uploader must declare its WinRT type surface explicitly'
}
if ($PSVersionTable.PSEdition -ne 'Desktop' -or
    $PSVersionTable.PSVersion.Major -ne 5) {
    throw 'WinRT uploader type-surface check requires Windows PowerShell 5.1'
}
Add-Type -AssemblyName System.Runtime.WindowsRuntime
foreach ($literal in $windowsTypeLiterals) {
    $typeName = $literal.Groups['type'].Value
    $assembly = $literal.Groups['assembly'].Value
    $contentType = $literal.Groups['contentType'].Value
    if ($assembly -cne 'Windows.Devices' -or
        $contentType -cne 'WindowsRuntime') {
        throw "Live uploader WinRT type must use Windows.Devices, ContentType=WindowsRuntime: $typeName"
    }
    $resolved = [type]::GetType(
        "$typeName, Windows.Devices, ContentType=WindowsRuntime")
    if ($null -eq $resolved) {
        throw "Live uploader WinRT type does not resolve in Windows PowerShell 5.1: $typeName"
    }
}
$liveWinRtTypes = @(
    $windowsTypeLiterals | ForEach-Object { $_.Groups['type'].Value } |
        Sort-Object -Unique
)
$preflightMatch = [regex]::Match(
    $uploaderSource,
    '(?ms)^function\s+Initialize-WinRtTypeSurface\s*\{(?<body>.*?)^\}')
if (-not $preflightMatch.Success) {
    throw 'Live uploader must eagerly preflight its WinRT type surface'
}
$preflightTypes = @(
    [regex]::Matches(
        $preflightMatch.Groups['body'].Value,
        '\[(?<type>Windows(?:\.[A-Za-z_][A-Za-z0-9_]*)+),\s*Windows\.Devices,\s*ContentType=WindowsRuntime\]') |
        ForEach-Object { $_.Groups['type'].Value } | Sort-Object -Unique
)
$typeDifference = Compare-Object -ReferenceObject $liveWinRtTypes -DifferenceObject $preflightTypes
if ($typeDifference) {
    throw 'WinRT type preflight must contain every unique live uploader type literal'
}
$addTypeIndex = $uploaderSource.IndexOf('Add-Type -AssemblyName System.Runtime.WindowsRuntime')
$preflightInvocation = [regex]::Match(
    $uploaderSource, '(?m)^Initialize-WinRtTypeSurface\s*$')
$libraryReturnIndex = $uploaderSource.IndexOf('if ($Library) { return }')
$selectorIndex = $uploaderSource.IndexOf('::GetDeviceSelector()')
$scanIndex = $uploaderSource.IndexOf('::FindAllAsync($selector)')
if ($addTypeIndex -lt 0 -or -not $preflightInvocation.Success -or
    $libraryReturnIndex -lt 0 -or $selectorIndex -lt 0 -or $scanIndex -lt 0 -or
    $preflightInvocation.Index -le $addTypeIndex -or
    $preflightInvocation.Index -ge $libraryReturnIndex -or
    $preflightInvocation.Index -ge $selectorIndex -or
    $preflightInvocation.Index -ge $scanIndex) {
    throw 'WinRT type preflight must run after Add-Type and before Library return, selector, and scan'
}
$dryRunIndex = $uploaderSource.IndexOf('if ($DryRunTrace) {')
$dryRunExitIndex = $uploaderSource.IndexOf('exit 0', $dryRunIndex)
if ($dryRunIndex -lt 0 -or $dryRunExitIndex -lt $dryRunIndex -or
    $dryRunExitIndex -ge $addTypeIndex -or $dryRunExitIndex -ge $selectorIndex -or
    $dryRunExitIndex -ge $scanIndex) {
    throw 'DryRunTrace must return before Add-Type and radio acquisition'
}
$fixtureRoot = Join-Path $projectRoot 'tests/fixtures/wallpaper-animation'
$validFixture = Join-Path $fixtureRoot 'eepa-two-frame-valid.bin'
$badFrameCrcFixture = Join-Path $fixtureRoot 'eepa-bad-frame-crc.bin'
$badRleFixture = Join-Path $fixtureRoot 'eepa-bad-rle.bin'
$goldenTrace = Join-Path $fixtureRoot 'transfer-v2-golden.json'
$metadataFixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-begin-metadata-' + [Guid]::NewGuid().ToString('N') + '.bin')
& python $conformance build-fixture --frame-duration 150 --output $metadataFixture
if ($LASTEXITCODE -ne 0) { throw 'Could not build non-fixture EEPA metadata package' }
. $uploader -DeviceName Library -Package $validFixture -WallpaperName Blink -Library
$folderOperation = [Windows.Storage.StorageFolder, Windows.Storage, ContentType=WindowsRuntime]::GetFolderFromPathAsync($projectRoot)
$resolvedFolder = Await-WinRt $folderOperation ([Windows.Storage.StorageFolder, Windows.Storage, ContentType=WindowsRuntime]) 15
if ($resolvedFolder.Path -cne $projectRoot) {
    throw 'Await-WinRt did not return the radio-free IAsyncOperation result'
}
$awaitLines = @(
    Get-Content -LiteralPath $uploader | Where-Object {
        $_ -match '\bAwait-WinRt\b' -and $_ -notmatch '^\s*function\s+'
    }
)
$expectedAwaitResults = @(
    @{ Operation = 'WriteValueWithResultAsync'; Type = 'Windows.Devices.Bluetooth.GenericAttributeProfile.GattWriteResult'; Count = 2 },
    @{ Operation = 'FindAllAsync'; Type = 'Windows.Devices.Enumeration.DeviceInformationCollection'; Count = 1 },
    @{ Operation = 'FromIdAsync'; Type = 'Windows.Devices.Bluetooth.BluetoothLEDevice'; Count = 1 },
    @{ Operation = 'PairAsync'; Type = 'Windows.Devices.Enumeration.DevicePairingResult'; Count = 1 },
    @{ Operation = 'GetGattServicesForUuidAsync'; Type = 'Windows.Devices.Bluetooth.GenericAttributeProfile.GattDeviceServicesResult'; Count = 1 },
    @{ Operation = 'GetCharacteristicsAsync'; Type = 'Windows.Devices.Bluetooth.GenericAttributeProfile.GattCharacteristicsResult'; Count = 1 },
    @{ Operation = 'ReadValueAsync'; Type = 'Windows.Devices.Bluetooth.GenericAttributeProfile.GattReadResult'; Count = 1 },
    @{ Operation = 'WriteClientCharacteristicConfigurationDescriptorAsync'; Type = 'Windows.Devices.Bluetooth.GenericAttributeProfile.GattCommunicationStatus'; Count = 2 }
)
$expectedAwaitCallCount = ($expectedAwaitResults | ForEach-Object { $_.Count } |
    Measure-Object -Sum).Sum
if ($awaitLines.Count -ne $expectedAwaitCallCount) {
    throw 'Every live Await-WinRt call must supply an explicit projected result type'
}
foreach ($awaitLine in $awaitLines) {
    if ($awaitLine -notmatch 'Await-WinRt\s+-Operation\s+\(' -or
        $awaitLine -notmatch '-ResultType\s+\(\[Windows(?:\.[A-Za-z_][A-Za-z0-9_]*)+,\s*Windows\.Devices,\s*ContentType=WindowsRuntime\]\)' -or
        $awaitLine -notmatch '-TimeoutSeconds\s+\d+') {
        throw 'Every live Await-WinRt call must use named Operation, parenthesized ResultType, and TimeoutSeconds arguments'
    }
}
foreach ($expected in $expectedAwaitResults) {
    $pattern = 'Await-WinRt\s+-Operation\s+\([^\r\n]*' +
        [regex]::Escape($expected.Operation) + '[^\r\n]*\)\s+-ResultType\s+\(\[' +
        [regex]::Escape($expected.Type) +
        ',\s*Windows\.Devices,\s*ContentType=WindowsRuntime\]\)\s+-TimeoutSeconds\s+\d+'
    if ([regex]::Matches($uploaderSource, $pattern).Count -ne $expected.Count) {
        throw "Await-WinRt must explicitly use $($expected.Type) for $($expected.Operation)"
    }
}
$metadataBytes = [IO.File]::ReadAllBytes($metadataFixture)
$metadataBegin = Build-BeginFrame 0x01020304 $metadataBytes ([Text.Encoding]::UTF8.GetBytes('Meta'))
if ((Read-U16 $metadataBegin 24) -ne 2 -or (Read-U32 $metadataBegin 28) -ne 300 -or
    (Read-U32 $metadataBegin 20) -ne $metadataBytes.Length -or $metadataBegin.Length -ne 72) {
    throw 'Live BEGIN does not derive frame count, duration, length, and name from EEPA bytes'
}
$caps = New-Object byte[] 32
[Text.Encoding]::ASCII.GetBytes('EEPC').CopyTo($caps, 0)
$caps[4] = 1; $caps[5] = 3; $caps[6] = 3; $caps[7] = 1
Put-U16 $caps 8 466; Put-U16 $caps 10 466; Put-U32 $caps 12 5242880
Put-U16 $caps 16 120; Put-U16 $caps 18 12; Put-U32 $caps 20 12000
$caps[24] = 16; $caps[25] = 16; $caps[26] = 1; $caps[27] = 0; Put-U32 $caps 28 (Crc32 $caps[0..27])
Assert-Capabilities $caps
foreach ($mutation in @(
    @{ Offset = 5; Value = 2; Width = 1 }, @{ Offset = 6; Value = 7; Width = 1 },
    @{ Offset = 12; Value = 5242879; Width = 4 }, @{ Offset = 12; Value = 5242881; Width = 4 },
    @{ Offset = 16; Value = 119; Width = 2 }, @{ Offset = 18; Value = 11; Width = 2 },
    @{ Offset = 20; Value = 11999; Width = 4 }, @{ Offset = 24; Value = 15; Width = 1 })) {
    $candidate = [byte[]]$caps.Clone()
    if ($mutation.Width -eq 1) { $candidate[$mutation.Offset] = [byte]$mutation.Value }
    elseif ($mutation.Width -eq 2) { Put-U16 $candidate $mutation.Offset ([uint16]$mutation.Value) }
    else { Put-U32 $candidate $mutation.Offset ([uint32]$mutation.Value) }
    Put-U32 $candidate 28 (Crc32 $candidate[0..27])
    $rejected = $false
    try { Assert-Capabilities $candidate } catch { $rejected = $true }
    if (-not $rejected) { throw "Capabilities mutation was accepted at offset $($mutation.Offset)" }
}
$validInspection = & python $conformance inspect $validFixture 2>&1
if ($LASTEXITCODE -ne 0 -or ($validInspection -join "`n") -notmatch '^EEPA_INSPECT_OK ') {
    throw 'Valid EEPA fixture did not inspect successfully'
}
$invalidInspections = @(
    @{ Path = $badFrameCrcFixture; Diagnostic = 'frame 1: decoded frame CRC32 mismatch' },
    @{ Path = $badRleFixture; Diagnostic = 'frame 0 tile 0: PackBits input truncated' }
)
foreach ($invalidInspection in $invalidInspections) {
    $previousErrorAction = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $output = & python $conformance inspect $invalidInspection.Path 2>&1
    $inspectionExitCode = $LASTEXITCODE
    $ErrorActionPreference = $previousErrorAction
    if ($inspectionExitCode -eq 0 -or ($output -join "`n") -notmatch [Regex]::Escape($invalidInspection.Diagnostic)) {
        throw "Invalid EEPA fixture did not fail at its required validation layer: $($invalidInspection.Path)"
    }
}
$negativeFixtures = @(
    @{ Variant = 'bad-frame0-padding'; Diagnostic = 'frame 0: first record must begin at payload offset' },
    @{ Variant = 'truncated-directory'; Diagnostic = 'directory entry is truncated' },
    @{ Variant = 'truncated-tile'; Diagnostic = 'frame 0: tile record is truncated' }
)
foreach ($negativeFixture in $negativeFixtures) {
    $negativePath = Join-Path ([IO.Path]::GetTempPath()) (
        'eebadge-negative-' + [Guid]::NewGuid().ToString('N') + '.bin')
    & python $conformance build-fixture --variant $negativeFixture.Variant --output $negativePath
    if ($LASTEXITCODE -ne 0) { throw "Could not build negative fixture: $($negativeFixture.Variant)" }
    $previousErrorAction = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $output = & python $conformance inspect $negativePath 2>&1
    $inspectionExitCode = $LASTEXITCODE
    $ErrorActionPreference = $previousErrorAction
    if ($inspectionExitCode -eq 0 -or ($output -join "`n") -notmatch [Regex]::Escape($negativeFixture.Diagnostic)) {
        throw "Negative fixture did not fail deterministically: $($negativeFixture.Variant)"
    }
}
& python $conformance verify-trace $goldenTrace
if ($LASTEXITCODE -ne 0) { throw 'Golden v2 trace did not verify' }
$animatedTemporary = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-animated-wallpaper-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $animatedTemporary -Force | Out-Null
$rebuiltFixture = Join-Path $animatedTemporary 'rebuilt.bin'
& python $conformance build-fixture --output $rebuiltFixture
if ($LASTEXITCODE -ne 0 -or (Get-FileHash -LiteralPath $rebuiltFixture -Algorithm SHA256).Hash -cne (Get-FileHash -LiteralPath $validFixture -Algorithm SHA256).Hash) {
    throw 'EEPA fixture rebuild was not byte deterministic'
}
$generatedTrace = Join-Path $animatedTemporary 'generated.json'
& python $conformance make-trace --package $validFixture --output $generatedTrace --name Blink
if ($LASTEXITCODE -ne 0 -or (Get-Content -Raw -LiteralPath $generatedTrace) -cne (Get-Content -Raw -LiteralPath $goldenTrace)) {
    throw 'Generated v2 trace differs from golden fixture'
}
$dryRunTrace = Join-Path $animatedTemporary 'dry-run.json'
& (Join-Path $projectRoot 'tools/wallpaper-animation/ble_upload.ps1') -DeviceName EEPaki -Package $validFixture -WallpaperName Blink -DryRunTrace $dryRunTrace
if ($LASTEXITCODE -ne 0 -or (Get-Content -Raw -LiteralPath $dryRunTrace) -cne (Get-Content -Raw -LiteralPath $goldenTrace)) {
    throw 'BLE uploader dry-run does not equal the deterministic v2 trace'
}

function Assert-Rejected {
    param(
        [Parameter(Mandatory = $true)][scriptblock]$Action,
        [Parameter(Mandatory = $true)][string]$Message
    )

    $rejected = $false
    try {
        & $Action
    } catch {
        $rejected = $true
    }
    if (-not $rejected) {
        throw $Message
    }
}

$lockPath = Join-Path $projectRoot 'porting/source-lock.json'
$mapPath = Join-Path $projectRoot 'porting/source-map.json'
if (-not (Test-Path -LiteralPath $lockPath -PathType Leaf) -or
    -not (Test-Path -LiteralPath $mapPath -PathType Leaf)) {
    throw 'Missing source lock or source map'
}

$lock = Get-Content -Raw -LiteralPath $lockPath | ConvertFrom-Json
if ($lock.schemaVersion -ne 1 -or
    [string]$lock.sources.eepakiFirmware.commit -cne
        '2e0e6af7a3f4e065b4a0da4cb6090fe983ff0ca2' -or
    [string]$lock.sources.simulator.commit -cne
        '8c680fed0d8af7aadf08e38ac7f8d51e468fc04f' -or
    [string]$lock.sources.pomodoroSimulator.commit -cne
        '0aa5353a5f4aba38bd76200d44fe8db16766de26' -or
    [string]$lock.sources.pomodoroSimulator.allowedPrefix -cne
        'simulator/apps/pomodoro/') {
    throw 'Migration sources are not locked to the reviewed commits'
}

$map = Get-Content -Raw -LiteralPath $mapPath | ConvertFrom-Json
if ($map.schemaVersion -ne 1 -or @($map.files).Count -lt 20) {
    throw 'Source map must cover the firmware migration responsibilities'
}
if ([string]$map.sourceSetSha256 -notmatch '^[0-9a-f]{64}$') {
    throw 'Source map must pin a canonical SHA-256 for the complete source set'
}
$obsoleteWeatherDestinations = @(
    'components/app/providers/demo/weather/weather_service_fake.c',
    'components/app/providers/demo/weather/weather_service_fake.h'
)
foreach ($destination in $obsoleteWeatherDestinations) {
    if ($destination -in @($map.files.destination)) {
        throw "Source map retains obsolete Weather demo provider: $destination"
    }
}
$obsoleteWallpaperDestinations = @(
    'components/app/providers/demo/wallpaper/wallpaper_repository.c',
    'components/app/providers/demo/wallpaper/wallpaper_repository.h',
    'components/ui/assets/wallpaper/wallpaper_assets.c',
    'components/ui/assets/wallpaper/wallpaper_assets.h'
)
foreach ($destination in $obsoleteWallpaperDestinations) {
    if ($destination -in @($map.files.destination)) {
        throw "Source map retains obsolete Wallpaper mapping: $destination"
    }
    if ($destination.StartsWith(
            'components/app/providers/demo/', [StringComparison]::Ordinal) -and
        (Test-Path -LiteralPath (Join-Path $projectRoot $destination))) {
        throw "Obsolete Wallpaper demo provider was reintroduced: $destination"
    }
}
$responsibilities = @($map.files.responsibility | Sort-Object -Unique)
foreach ($required in @('bsp', 'app-domain', 'app-provider', 'ui')) {
    if ($required -notin $responsibilities) {
        throw "Source map does not cover responsibility: $required"
    }
}
$pomodoroViewMappings = @(
    $map.files | Where-Object {
        [string]$_.sourceId -ceq 'pomodoroSimulator' -and
        [string]$_.source -in @(
            'simulator/apps/pomodoro/src/pomodoro_view.c',
            'simulator/apps/pomodoro/src/pomodoro_view.h'
        )
    }
)
if ($pomodoroViewMappings.Count -ne 2) {
    throw 'Source map must cover both Pomodoro View implementation files'
}
foreach ($mapping in $pomodoroViewMappings) {
    if ([string]$mapping.classification -cne 'adapt-required' -or
        [string]$mapping.responsibility -cne 'ui') {
        throw "Pomodoro View mapping is not adapt-required UI: $($mapping.source)"
    }
}
$pomodoroMappings = @(
    $map.files | Where-Object {
        ([string]$_.source).StartsWith(
            'simulator/apps/pomodoro/', [StringComparison]::Ordinal)
    }
)
if ($pomodoroMappings.Count -ne 5 -or
    @($pomodoroMappings | Where-Object {
        [string]$_.sourceId -cne 'pomodoroSimulator'
    }).Count -ne 0) {
    throw 'Every Pomodoro mapping must use the locked Pomodoro authority'
}

Assert-Rejected -Message 'Parent traversal was accepted' -Action {
    Assert-EEBadgeSourceMapEntry -Entry ([pscustomobject]@{
        sourceId = 'simulator'
        source = 'simulator/apps/weather/../secret.c'
        destination = 'components/ui/apps/weather/secret.c'
        classification = 'adapt-required'
        responsibility = 'ui'
    }) -ProjectRoot $projectRoot -Lock $lock
}
Assert-Rejected -Message 'Backslash source path was accepted' -Action {
    Assert-EEBadgeSourceMapEntry -Entry ([pscustomobject]@{
        sourceId = 'simulator'
        source = 'simulator\apps\weather\src\weather_view.c'
        destination = 'components/ui/apps/weather/weather_view.c'
        classification = 'adapt-required'
        responsibility = 'ui'
    }) -ProjectRoot $projectRoot -Lock $lock
}
Assert-Rejected -Message 'Destination escape was accepted' -Action {
    Assert-EEBadgeSourceMapEntry -Entry ([pscustomobject]@{
        sourceId = 'eepakiFirmware'
        source = 'firmware/board.c'
        destination = '../outside/board.c'
        classification = 'adapt-required'
        responsibility = 'bsp'
    }) -ProjectRoot $projectRoot -Lock $lock
}

$eepakiRoot = Resolve-EEBadgeSourceRepository `
    -SourceId 'eepakiFirmware' -SourceLock $lock
Assert-Rejected -Message 'Source repository commit drift was accepted' -Action {
    Assert-EEBadgeSourceRepository `
        -RepositoryRoot $eepakiRoot `
        -ExpectedCommit '0000000000000000000000000000000000000000'
}

$temporary = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-source-integrity-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $temporary | Out-Null
try {
    $reparseMessage = ''
    try {
        Assert-EEBadgeSourceRepository `
            -RepositoryRoot $temporary `
            -ExpectedCommit '0000000000000000000000000000000000000000' `
            -ItemResolver {
                param($Path)
                [pscustomobject]@{
                    Attributes = [IO.FileAttributes]::ReparsePoint
                }
            }
    } catch {
        $reparseMessage = $_.Exception.Message
    }
    if ($reparseMessage -notmatch 'reparse point') {
        throw 'Source repository reparse point was not explicitly rejected'
    }

    $destination = Join-Path $temporary 'unchanged.txt'
    [IO.File]::WriteAllText(
        $destination, 'modified', [Text.UTF8Encoding]::new($false))
    Assert-Rejected -Message 'Changed unchanged destination was accepted' -Action {
        Assert-EEBadgeUnchangedDestination `
            -DestinationPath $destination `
            -SourceBytes ([Text.Encoding]::UTF8.GetBytes('baseline'))
    }

    $cmake = Join-Path $temporary 'CMakeLists.txt'
    [IO.File]::WriteAllText(
        $cmake,
        'target_include_directories(app PRIVATE C:/EEPaki/simulator/apps/weather)',
        [Text.UTF8Encoding]::new($false))
    Assert-Rejected -Message 'Direct simulator include was accepted' -Action {
        Assert-EEBadgeNoDirectSourceReferences -ProjectRoot $temporary
    }
} finally {
    Remove-Item -LiteralPath $temporary -Recurse -Force
}

Invoke-EEBadgeSourceImport -ProjectRoot $projectRoot -VerifyOnly
Write-Output 'EEBADGE_SOURCE_INTEGRITY_OK locked=3 mapped=1'
