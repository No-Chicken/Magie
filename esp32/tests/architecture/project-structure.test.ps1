Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path $PSScriptRoot 'architecture-gate.psm1') -Force

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$violations = @(Test-EEBadgeProjectStructure -ProjectRoot $projectRoot)
if ($violations.Count -ne 0) {
    throw "Project structure violations: $($violations.Code -join ', ')"
}

$architecturePath = Join-Path (
    Split-Path -Parent $projectRoot) 'docs/architecture/firmware-architecture.md'
$architectureText = [IO.File]::ReadAllText(
    $architecturePath, [Text.Encoding]::UTF8)
$requiredWallpaperContracts = [ordered]@{
    queue_ownership = 'Callback queue: capacity 8, produced by NimBLE callbacks and consumed by the Wallpaper I/O worker; command queue: capacity 8, produced by task_wallpaper and consumed by the worker; result queue: capacity 8, produced by the worker and consumed by task_wallpaper; app_events UI queue: capacity 16, produced by the business task and consumed by the LVGL timer'
    time_budgets = 'NimBLE callbacks use zero-wait bounded copies, the Wallpaper I/O worker polls every 10 ms and performs at most one command action per iteration, and the LVGL timer polls every 20 ms'
    persistence = 'NVS owns the Wallpaper Owner record and both manifest slots; SPIFFS owns the staging blob and committed custom blobs'
    recovery = 'Recovery selects the newest valid manifest from the two slots, cleans staging, reconciles interrupted commits, and preserves valid data across normal upgrades'
    factory_reset = 'Factory reset removes Owner, both manifests, staging, and all custom blobs; the immutable built-in remains'
    gallery = 'The current gallery is one immutable EEPaki built-in plus three custom FIFO entries; repository count, capacity, and stable item IDs remain dynamic and future-page-safe'
    one_worker = 'The Wallpaper I/O worker is the only allowed long-running non-UI Wallpaper I/O task'
    state_values = 'UI state contains values and metadata only, never image pixels or owning pointers'
    bsp_image = 'The BSP image API allocates the exact 434,312-byte RGB565 buffer from PSRAM, validates the canonical blob key and exact size, and owns descriptor lifetime'
}
foreach ($contract in $requiredWallpaperContracts.GetEnumerator()) {
    if (-not $architectureText.Contains($contract.Value)) {
        throw "Missing Wallpaper architecture contract: $($contract.Key)"
    }
}

$requiredWallpaperFiles = @(
    'components/eebadge_storage/CMakeLists.txt',
    'components/app/services/wallpaper/wallpaper_protocol.c',
    'components/app/services/wallpaper/wallpaper_transfer_service.c',
    'components/app/providers/ble/wallpaper/wallpaper_ble_transport.c',
    'components/app/providers/storage/wallpaper/wallpaper_repository.c',
    'components/app/tasks/task_wallpaper.c',
    'components/ui/apps/wallpaper/wallpaper_controller.c',
    'components/ui/apps/wallpaper/wallpaper_view.c',
    'components/bsp_eebadge/bsp_wallpaper_image.c'
)
foreach ($relativePath in $requiredWallpaperFiles) {
    if (-not (Test-Path -LiteralPath (
            Join-Path $projectRoot $relativePath) -PathType Leaf)) {
        throw "Missing separated Wallpaper responsibility: $relativePath"
    }
}

$wallpaperSources = @(
    Get-ChildItem -LiteralPath (Join-Path $projectRoot 'components') `
        -Recurse -File -Filter '*wallpaper*.c')
$workerSourcePath = Join-Path $projectRoot (
    'components/app/services/wallpaper/wallpaper_io_worker.c')
$workerText = [IO.File]::ReadAllText(
    $workerSourcePath, [Text.Encoding]::UTF8)
if ([regex]::Matches($workerText, '\bxTaskCreate\s*\(').Count -ne 1) {
    throw 'Wallpaper I/O worker must own exactly one long-running task'
}
foreach ($source in $wallpaperSources) {
    if ($source.FullName -cne $workerSourcePath -and
        [IO.File]::ReadAllText(
            $source.FullName, [Text.Encoding]::UTF8) -match
        '\bxTaskCreate\s*\(') {
        throw "Additional long-running Wallpaper task: $($source.FullName)"
    }
}

$bleHeader = [IO.File]::ReadAllText(
    (Join-Path $projectRoot (
        'components/app/providers/ble/wallpaper/' +
        'wallpaper_ble_transport.h')),
    [Text.Encoding]::UTF8)
$taskHeader = [IO.File]::ReadAllText(
    (Join-Path $projectRoot 'components/app/tasks/task_wallpaper.h'),
    [Text.Encoding]::UTF8)
$uiStateHeader = [IO.File]::ReadAllText(
    (Join-Path $projectRoot (
        'components/app_events/include/eebadge/events/ui_state.h')),
    [Text.Encoding]::UTF8)
if ($bleHeader -notmatch
    '#define WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH 8U' -or
    $taskHeader -notmatch
    '#define TASK_WALLPAPER_WORKER_RESULT_CAPACITY 8U' -or
    $taskHeader -notmatch
    '#define TASK_WALLPAPER_WORKER_COMMAND_CAPACITY 8U' -or
    $uiStateHeader -notmatch '#define APP_UI_QUEUE_CAPACITY 16U') {
    throw 'Wallpaper bounded queue capacities changed'
}
$wallpaperState = [regex]::Match(
    $uiStateHeader,
    '(?s)typedef struct \{\s*uint32_t selected_item_id;.*?' +
    '\}\s*app_ui_wallpaper_state_t;')
if (-not $wallpaperState.Success -or
    $wallpaperState.Value.Contains('*') -or
    $wallpaperState.Value -match '(?i)(?:pixel|rgb565)') {
    throw 'Wallpaper UI state must remain pointer-free metadata'
}

$bspHeader = [IO.File]::ReadAllText(
    (Join-Path $projectRoot (
        'components/bsp_eebadge/include/bsp_wallpaper_image.h')),
    [Text.Encoding]::UTF8)
$bspSource = [IO.File]::ReadAllText(
    (Join-Path $projectRoot 'components/bsp_eebadge/bsp_wallpaper_image.c'),
    [Text.Encoding]::UTF8)
if ($bspHeader -notmatch
    '#define BSP_WALLPAPER_RGB565_BYTES 434312U' -or
    $bspSource -notmatch '\bcanonical_blob_key\s*\(' -or
    $bspSource -notmatch '\bMALLOC_CAP_SPIRAM\b' -or
    $bspSource -notmatch
    '\bBSP_WALLPAPER_RGB565_BYTES\b' -or
    $bspSource -notmatch '\bbsp_wallpaper_image_release\s*\(') {
    throw 'BSP Wallpaper image ownership contract changed'
}

foreach ($legacy in @('Core', 'BSP', 'Middlewares', 'User', 'power_pico')) {
    $fixture = Join-Path ([IO.Path]::GetTempPath()) (
        'eebadge-structure-' + [Guid]::NewGuid().ToString('N'))
    try {
        foreach ($required in @(
            'main',
            'components/app',
            'components/ui',
            'components/app_events',
            'components/bsp_eebadge',
            'components/esp_lcd_touch_cst9217'
        )) {
            New-Item -ItemType Directory -Path (Join-Path $fixture $required) `
                -Force | Out-Null
        }
        New-Item -ItemType Directory -Path (Join-Path $fixture $legacy) -Force |
            Out-Null
        $fixtureViolations = @(
            Test-EEBadgeProjectStructure -ProjectRoot $fixture)
        if ($fixtureViolations.Code -cnotcontains 'LEGACY_TOP_LEVEL_STRUCTURE') {
            throw "Legacy directory was not rejected: $legacy"
        }
    } finally {
        $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
        $fixtureFull = [IO.Path]::GetFullPath($fixture)
        if ($fixtureFull.StartsWith(
                $tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
            (Test-Path -LiteralPath $fixtureFull)) {
            Remove-Item -LiteralPath $fixtureFull -Recurse -Force
        }
    }
}

Write-Output 'EEBADGE_PROJECT_STRUCTURE_OK legacy_paths=0'
