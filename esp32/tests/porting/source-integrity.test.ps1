Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$importer = Join-Path $projectRoot 'tools/import-source.ps1'
. $importer -NoRun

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
