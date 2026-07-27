Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path $PSScriptRoot 'architecture-gate.psm1') -Force

function Test-WallpaperRuntimeContracts {
    param([Parameter(Mandatory = $true)][string]$ProjectRoot)

    $violations = [Collections.Generic.List[object]]::new()
    function Add-RuntimeViolation {
        param(
            [Parameter(Mandatory = $true)][string]$Code,
            [Parameter(Mandatory = $true)][string]$Path
        )
        $violations.Add([pscustomobject]@{
            Code = $Code
            Path = $Path
        })
    }
    function Read-RuntimeFile {
        param([Parameter(Mandatory = $true)][string]$Path)
        if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
            return ''
        }
        [IO.File]::ReadAllText($Path, [Text.Encoding]::UTF8)
    }

    $appRoot = Join-Path $ProjectRoot 'components/app'
    $transportHeaderPath = Join-Path $appRoot (
        'providers/ble/wallpaper/wallpaper_ble_transport.h')
    $transportPath = Join-Path $appRoot (
        'providers/ble/wallpaper/wallpaper_ble_transport.c')
    $taskHeaderPath = Join-Path $appRoot 'tasks/task_wallpaper.h'
    $taskPath = Join-Path $appRoot 'tasks/task_wallpaper.c'
    $workerHeaderPath = Join-Path $appRoot (
        'services/wallpaper/wallpaper_io_worker.h')
    $workerPath = Join-Path $appRoot (
        'services/wallpaper/wallpaper_io_worker.c')
    $runtimePath = Join-Path $appRoot 'tasks/task_runtime.c'
    $eventsPath = Join-Path $ProjectRoot 'components/app_events/app_events.c'
    $uiStatePath = Join-Path $ProjectRoot (
        'components/app_events/include/eebadge/events/ui_state.h')
    $uiPath = Join-Path $ProjectRoot 'components/ui/ui.c'

    $transportHeader = Read-RuntimeFile -Path $transportHeaderPath
    $transport = Read-RuntimeFile -Path $transportPath
    if ($transportHeader -notmatch
            '#define\s+WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH\s+8U' -or
        $transport -notmatch
            '(?s)\bxQueueCreate\s*\(\s*' +
            'WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH\s*,') {
        Add-RuntimeViolation -Code 'CALLBACK_CAPACITY_NOT_WIRED' `
            -Path $transportPath
    }
    $sendCount = [regex]::Matches(
        $transport, '\bxQueueSend\s*\(').Count
    $zeroSendCount = [regex]::Matches(
        $transport, '(?s)\bxQueueSend\s*\([^;]*?,\s*0\s*\)').Count
    $receiveCount = [regex]::Matches(
        $transport, '\bxQueueReceive\s*\(').Count
    $zeroReceiveCount = [regex]::Matches(
        $transport, '(?s)\bxQueueReceive\s*\([^;]*?,\s*0\s*\)').Count
    if ($sendCount -eq 0 -or $sendCount -ne $zeroSendCount -or
        $receiveCount -eq 0 -or $receiveCount -ne $zeroReceiveCount) {
        Add-RuntimeViolation -Code 'CALLBACK_QUEUE_NOT_ZERO_WAIT' `
            -Path $transportPath
    }

    $taskHeader = Read-RuntimeFile -Path $taskHeaderPath
    $task = Read-RuntimeFile -Path $taskPath
    if ($taskHeader -notmatch
            '#define\s+TASK_WALLPAPER_WORKER_RESULT_CAPACITY\s+8U' -or
        $taskHeader -notmatch
            '#define\s+TASK_WALLPAPER_WORKER_COMMAND_CAPACITY\s+8U' -or
        $task -notmatch
            '%\s*TASK_WALLPAPER_WORKER_RESULT_CAPACITY' -or
        $task -notmatch
            '>=\s*TASK_WALLPAPER_WORKER_RESULT_CAPACITY' -or
        $task -notmatch
            '%\s*TASK_WALLPAPER_WORKER_COMMAND_CAPACITY' -or
        [regex]::Matches(
            $task,
            '\bTASK_WALLPAPER_WORKER_COMMAND_CAPACITY\b').Count -lt 2) {
        Add-RuntimeViolation -Code 'SPSC_CAPACITY_NOT_WIRED' -Path $taskPath
    }

    $events = Read-RuntimeFile -Path $eventsPath
    $uiState = Read-RuntimeFile -Path $uiStatePath
    $ui = Read-RuntimeFile -Path $uiPath
    if ($uiState -notmatch '#define\s+APP_UI_QUEUE_CAPACITY\s+16U' -or
        $events -notmatch
            '(?s)\bxQueueCreate\s*\(\s*APP_UI_QUEUE_CAPACITY\s*,' -or
        $events -notmatch
            '(?s)\bxQueueSend\s*\([^;]*?,\s*0\s*\)' -or
        $ui -notmatch
            '(?s)\bapp_ui_receive\s*\([^;]*?,\s*0\s*\)') {
        Add-RuntimeViolation -Code 'APP_UI_QUEUE_NOT_WIRED' -Path $eventsPath
    }

    $workerHeader = Read-RuntimeFile -Path $workerHeaderPath
    $worker = Read-RuntimeFile -Path $workerPath
    $workerContract = $workerHeader + "`n" + $worker
    if ($workerContract -notmatch
            '#define\s+WALLPAPER_IO_WORKER_COMMAND_POLL_MS\s+10U' -or
        $worker -notmatch
            'pdMS_TO_TICKS\s*\(\s*WALLPAPER_IO_WORKER_COMMAND_POLL_MS\s*\)') {
        Add-RuntimeViolation -Code 'WORKER_POLL_BUDGET' -Path $workerPath
    }
    $takeCommandCount = [regex]::Matches(
        $worker, '\btask_wallpaper_take_worker_command\s*\(').Count
    if ($takeCommandCount -ne 1 -or
        $worker -notmatch
            '(?s)\bif\s*\([^)]*task_wallpaper_take_worker_command\s*\(' -or
        $worker -match
            '(?s)\bwhile\s*\([^)]*task_wallpaper_take_worker_command\s*\(') {
        Add-RuntimeViolation -Code 'WORKER_MULTIPLE_COMMAND_ACTIONS' `
            -Path $workerPath
    }

    $runtime = Read-RuntimeFile -Path $runtimePath
    if ($runtime -notmatch '#define\s+TASK_RUNTIME_PERIOD_MS\s+20U' -or
        $runtime -notmatch
            'pdMS_TO_TICKS\s*\(\s*TASK_RUNTIME_PERIOD_MS\s*\)' -or
        $ui -notmatch '\blv_timer_create\s*\(\s*ui_poll_timer\s*,\s*20\s*,') {
        Add-RuntimeViolation -Code 'CADENCE_BUDGET' -Path $runtimePath
    }
    if ($runtime -notmatch
            '#define\s+TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK\s+2U' -or
        $runtime -notmatch
            '(?s)task_wallpaper_configure_result_drain_limit\s*\(' +
            '.*?TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK\s*\)') {
        Add-RuntimeViolation -Code 'RESULT_DRAIN_BUDGET' -Path $runtimePath
    }

    $allowedTaskFiles = @(
        [IO.Path]::GetFullPath($workerPath),
        [IO.Path]::GetFullPath($runtimePath)
    )
    $taskCreatePattern = '\bxTaskCreate[A-Za-z0-9_]*\s*\('
    foreach ($root in @(
        (Join-Path $ProjectRoot 'components'),
        (Join-Path $ProjectRoot 'main')
    )) {
        if (-not (Test-Path -LiteralPath $root -PathType Container)) {
            continue
        }
        foreach ($file in @(
            Get-ChildItem -LiteralPath $root -Recurse -File |
                Where-Object {
                    $_.Extension -in @('.c', '.cc', '.cpp', '.cxx')
                }
        )) {
            $text = Read-RuntimeFile -Path $file.FullName
            $count = [regex]::Matches($text, $taskCreatePattern).Count
            if ($count -eq 0) {
                continue
            }
            $fullPath = [IO.Path]::GetFullPath($file.FullName)
            if ($allowedTaskFiles -cnotcontains $fullPath -or
                $count -ne 1 -or
                $text -notmatch '\bxTaskCreate\s*\(') {
                Add-RuntimeViolation -Code 'EXTRA_TASK_CREATE' `
                    -Path $file.FullName
            }
        }
    }

    $uiStructs = @(
        [regex]::Matches(
            $uiState,
            '(?s)typedef\s+struct\s*\{(?<body>.*?)\}\s*' +
            '(?<name>app_ui_[A-Za-z0-9_]+_t)\s*;')
    )
    $structBodies = @{}
    foreach ($structure in $uiStructs) {
        $structBodies[$structure.Groups['name'].Value] =
            $structure.Groups['body'].Value
    }
    $pendingStructs = [Collections.Generic.Queue[string]]::new()
    foreach ($name in @(
        'app_ui_wallpaper_item_t',
        'app_ui_wallpaper_state_t'
    )) {
        if ($structBodies.ContainsKey($name)) {
            $pendingStructs.Enqueue($name)
        }
    }
    if ($pendingStructs.Count -ne 2) {
        Add-RuntimeViolation -Code 'WALLPAPER_UI_POINTER' -Path $uiStatePath
        Add-RuntimeViolation -Code 'WALLPAPER_UI_PIXELS' -Path $uiStatePath
    } else {
        $visitedStructs = [Collections.Generic.HashSet[string]]::new(
            [StringComparer]::Ordinal)
        while ($pendingStructs.Count -gt 0) {
            $name = $pendingStructs.Dequeue()
            if (-not $visitedStructs.Add($name)) {
                continue
            }
            $body = [string]$structBodies[$name]
            if ($body.Contains('*')) {
                Add-RuntimeViolation -Code 'WALLPAPER_UI_POINTER' `
                    -Path $uiStatePath
            }
            if ($body -match
                '(?i)\b(?:pixel|rgb565)[A-Za-z0-9_]*|\[\s*434312\s*\]') {
                Add-RuntimeViolation -Code 'WALLPAPER_UI_PIXELS' `
                    -Path $uiStatePath
            }
            foreach ($typeMatch in @(
                [regex]::Matches(
                    $body, '\bapp_ui_[A-Za-z0-9_]+_t\b')
            )) {
                $embedded = $typeMatch.Value
                if ($structBodies.ContainsKey($embedded) -and
                    -not $visitedStructs.Contains($embedded)) {
                    $pendingStructs.Enqueue($embedded)
                }
            }
        }
    }

    $violations
}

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

$runtimeViolations = @(
    Test-WallpaperRuntimeContracts -ProjectRoot $projectRoot)
if ($runtimeViolations.Count -ne 0) {
    throw "Wallpaper runtime-contract violations: $(
        $runtimeViolations.Code -join ', ')"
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

$runtimeFixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-wallpaper-runtime-' + [Guid]::NewGuid().ToString('N'))
try {
    foreach ($path in @(
        'components/app/providers/ble/wallpaper',
        'components/app/services/wallpaper',
        'components/app/tasks',
        'components/app_events/include/eebadge/events',
        'components/app_events',
        'components/ui',
        'components/misc',
        'main'
    )) {
        New-Item -ItemType Directory -Path (
            Join-Path $runtimeFixture $path) -Force | Out-Null
    }
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app/providers/ble/wallpaper/wallpaper_ble_transport.h')) `
        -Encoding utf8 -Value @'
#define WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH 8U
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app/providers/ble/wallpaper/wallpaper_ble_transport.c')) `
        -Encoding utf8 -Value @'
void bad(void) {
    queue = xQueueCreate(8U, sizeof(event));
    xQueueSend(queue, &event, 1);
    xQueueReceive(queue, &event, 1);
}
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_wallpaper.h') `
        -Encoding utf8 -Value @'
#define TASK_WALLPAPER_WORKER_RESULT_CAPACITY 8U
#define TASK_WALLPAPER_WORKER_COMMAND_CAPACITY 8U
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_wallpaper.c') `
        -Encoding utf8 -Value 'void queues(void) { entries[head % 8U] = value; }'
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app/services/wallpaper/wallpaper_io_worker.c')) `
        -Encoding utf8 -Value @'
#define WALLPAPER_IO_WORKER_COMMAND_POLL_MS 11U
void worker(void) {
    while (task_wallpaper_take_worker_command(task, &command)) {
        handle_command(&command);
    }
    vTaskDelay(pdMS_TO_TICKS(WALLPAPER_IO_WORKER_COMMAND_POLL_MS));
}
void start(void) { xTaskCreate(worker, "wallpaper_io", 1, 0, 1, 0); }
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app/tasks/task_runtime.c') `
        -Encoding utf8 -Value @'
#define TASK_RUNTIME_PERIOD_MS 21U
#define TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK 3U
void start(void) {
    task_wallpaper_configure_result_drain_limit(
        task, TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK);
    xTaskCreate(runtime, "business_runtime", 1, 0, 1, 0);
}
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture (
            'components/app_events/include/eebadge/events/ui_state.h')) `
        -Encoding utf8 -Value @'
#define APP_UI_QUEUE_CAPACITY 16U
typedef struct { uint8_t rgb565_pixels[434312]; } app_ui_image_metadata_t;
typedef struct { const char *name; } app_ui_wallpaper_item_t;
typedef struct {
    app_ui_image_metadata_t visual;
    app_ui_wallpaper_item_t items[4];
} app_ui_wallpaper_state_t;
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/app_events/app_events.c') `
        -Encoding utf8 -Value @'
void events(void) {
    queue = xQueueCreate(16U, sizeof(message));
    xQueueSend(queue, &message, 1);
}
'@
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/ui/ui.c') `
        -Encoding utf8 -Value 'void ui(void) { lv_timer_create(poll, 30, 0); }'
    Set-Content -LiteralPath (
        Join-Path $runtimeFixture 'components/misc/background.c') `
        -Encoding utf8 -Value @'
void bad_extra(void) {
    xTaskCreatePinnedToCore(io_task, "extra_wallpaper_io", 1, 0, 1, 0, 0);
}
'@
    $runtimeFixtureViolations = @(
        Test-WallpaperRuntimeContracts -ProjectRoot $runtimeFixture)
    $runtimeFixtureCodes = @(
        $runtimeFixtureViolations |
            ForEach-Object { $_.Code } |
            Sort-Object -Unique)
    foreach ($requiredCode in @(
        'CALLBACK_CAPACITY_NOT_WIRED',
        'CALLBACK_QUEUE_NOT_ZERO_WAIT',
        'SPSC_CAPACITY_NOT_WIRED',
        'APP_UI_QUEUE_NOT_WIRED',
        'WORKER_POLL_BUDGET',
        'WORKER_MULTIPLE_COMMAND_ACTIONS',
        'CADENCE_BUDGET',
        'RESULT_DRAIN_BUDGET',
        'EXTRA_TASK_CREATE',
        'WALLPAPER_UI_POINTER',
        'WALLPAPER_UI_PIXELS'
    )) {
        if ($runtimeFixtureCodes -cnotcontains $requiredCode) {
            throw "Wallpaper runtime fixture did not reject $requiredCode"
        }
    }
} finally {
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    $fixtureFull = [IO.Path]::GetFullPath($runtimeFixture)
    if ($fixtureFull.StartsWith(
            $tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
        (Test-Path -LiteralPath $fixtureFull)) {
        Remove-Item -LiteralPath $fixtureFull -Recurse -Force
    }
}

Write-Output 'EEBADGE_PROJECT_STRUCTURE_OK legacy_paths=0'
