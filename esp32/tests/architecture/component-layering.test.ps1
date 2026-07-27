Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path $PSScriptRoot 'architecture-gate.psm1') -Force

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$baseline = @(Test-EEBadgeArchitecture -ProjectRoot $projectRoot)
if ($baseline.Count -ne 0) {
    throw "Baseline architecture violations: $($baseline.Code -join ', ')"
}

$architecturePath = Join-Path (
    Split-Path -Parent $projectRoot) 'docs/architecture/firmware-architecture.md'
$architectureText = [IO.File]::ReadAllText(
    $architecturePath, [Text.Encoding]::UTF8)
$requiredWallpaperContracts = [ordered]@{
    storage_leaf = 'eebadge_storage is the generic NVS/SPIFFS persistence leaf'
    responsibility_split = 'protocol, transfer service, BLE provider, repository, business task, Controller, View, and BSP image responsibilities remain separate'
    dataflow = 'NimBLE callback -> bounded queue -> Wallpaper I/O worker -> protocol/transfer -> repository -> bounded result queue -> task_wallpaper -> app_events -> Controller/View'
    image_read = 'Controller -> BSP image API -> eebadge_storage (read-only blob)'
    callback_rule = 'Callbacks never call LVGL or Flash'
    ui_value_rule = 'Wallpaper UI state is pointer-free and value-only'
    advertising_scope = 'Advertising is Wallpaper-scoped and has no global, mobile, or Simulator dependency'
    rejected_edges = 'ui -> app/provider/service/storage; app -> bsp_eebadge; BLE callback -> LVGL or Flash; View -> protocol/NimBLE/repository; task_runtime -> raw BLE frame or image pixels'
}
foreach ($contract in $requiredWallpaperContracts.GetEnumerator()) {
    if (-not $architectureText.Contains($contract.Value)) {
        throw "Missing Wallpaper architecture contract: $($contract.Key)"
    }
}

$wallpaperUiRoot = Join-Path $projectRoot 'components/ui/apps/wallpaper'
$controllerText = [IO.File]::ReadAllText(
    (Join-Path $wallpaperUiRoot 'wallpaper_controller.c'),
    [Text.Encoding]::UTF8)
$viewText = [IO.File]::ReadAllText(
    (Join-Path $wallpaperUiRoot 'wallpaper_view.c'),
    [Text.Encoding]::UTF8)
if (-not $controllerText.Contains('#include "bsp_wallpaper_image.h"') -or
    -not $controllerText.Contains('bsp_wallpaper_image_load_rgb565(')) {
    throw 'Wallpaper Controller must use the public BSP image API'
}
if ($controllerText -match
    '(?im)^\s*#include\s+"(?:wallpaper_(?:protocol|repository|ble)[^"]*|eebadge/storage\.h)"' -or
    $controllerText -match
    '(?i)\b(?:wallpaper_repository|wallpaper_ble)_\w+\s*\(') {
    throw 'Wallpaper Controller bypasses its public BSP/app_events boundaries'
}
if ($viewText -match
    '(?im)^\s*#include\s+"(?:wallpaper_(?:protocol|repository|ble)[^"]*|bsp_wallpaper_image[^"]*|eebadge/storage\.h)"' -or
    $viewText -match
    '(?i)\b(?:wallpaper_repository|wallpaper_ble|ble_gap|ble_gatt)_\w+\s*\(') {
    throw 'Wallpaper View bypasses the Controller'
}

$taskRuntimeText = [IO.File]::ReadAllText(
    (Join-Path $projectRoot 'components/app/tasks/task_runtime.c'),
    [Text.Encoding]::UTF8)
if ($taskRuntimeText -match
    '(?i)wallpaper_(?:protocol|repository|ble)|bsp_wallpaper_image|rgb565|image_pixels') {
    throw 'task_runtime contains raw Wallpaper transport or image details'
}

$transportText = [IO.File]::ReadAllText(
    (Join-Path $projectRoot (
        'components/app/providers/ble/wallpaper/' +
        'wallpaper_ble_transport.c')),
    [Text.Encoding]::UTF8)
foreach ($callbackName in @(
    'wallpaper_ble_gatt_access_callback',
    'wallpaper_ble_gap_event_callback'
)) {
    $callback = [regex]::Match(
        $transportText,
        "(?s)(?:int|static int) $callbackName\(.*?" +
        "(?=\r?\n(?:static |bool |void |esp_err_t ))")
    if (-not $callback.Success) {
        throw "Cannot inspect bounded BLE callback: $callbackName"
    }
    if ($callback.Value -match
        '(?i)\blv_|eebadge_(?:kv|blob)|wallpaper_repository|nvs_|spiffs') {
        throw "$callbackName calls LVGL or Flash"
    }
}

$fixture = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-architecture-' + [Guid]::NewGuid().ToString('N'))
try {
    $paths = @(
        'components/app',
        'components/ui',
        'components/app_events',
        'components/bsp_eebadge',
        'components/eebadge_storage',
        'main'
    )
    foreach ($path in $paths) {
        New-Item -ItemType Directory -Path (Join-Path $fixture $path) -Force |
            Out-Null
    }

    Set-Content -LiteralPath (Join-Path $fixture 'components/app/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "bad.c"
    REQUIRES app_events ui)
'@
    Set-Content -LiteralPath (Join-Path $fixture 'components/app/bad.c') `
        -Encoding utf8 -Value '#include "lvgl.h"'

    Set-Content -LiteralPath (Join-Path $fixture 'components/ui/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "bad.c"
    REQUIRES lvgl bsp_eebadge app_events app)
'@
    Set-Content -LiteralPath (Join-Path $fixture 'components/ui/bad.c') `
        -Encoding utf8 -Value '#include "../app/domain/private.h"'

    Set-Content -LiteralPath (
        Join-Path $fixture 'components/app_events/CMakeLists.txt') `
        -Encoding utf8 -Value 'idf_component_register(SRCS "bad.c" REQUIRES esp_event ui)'
    Set-Content -LiteralPath (Join-Path $fixture 'components/app_events/bad.c') `
        -Encoding utf8 -Value '#include "bsp_eebadge.h"'

    Set-Content -LiteralPath (
        Join-Path $fixture 'components/bsp_eebadge/CMakeLists.txt') `
        -Encoding utf8 -Value 'idf_component_register(SRCS "bad.c" REQUIRES ui)'
    Set-Content -LiteralPath (Join-Path $fixture 'components/bsp_eebadge/bad.c') `
        -Encoding utf8 -Value '#include "ui.h"'

    Set-Content -LiteralPath (Join-Path $fixture 'main/CMakeLists.txt') `
        -Encoding utf8 -Value @'
idf_component_register(
    SRCS "main.c" "business.c"
    REQUIRES bsp_eebadge ui app app_events)
'@

    Set-Content -LiteralPath (
        Join-Path $fixture 'components/eebadge_storage/generic.c') `
        -Encoding utf8 -Value @'
/* Wallpaper BLE UI BSP business app application */
static const char *policy = "wallpaper ble ui bsp business app application";
'@

    $violations = @(Test-EEBadgeArchitecture -ProjectRoot $fixture)
    $codes = @($violations.Code | Sort-Object -Unique)
    foreach ($requiredCode in @(
        'APP_DEPENDS_ON_UI',
        'APP_INCLUDES_LVGL',
        'UI_DEPENDS_ON_APP',
        'UI_INCLUDES_APP_PRIVATE',
        'EVENTS_DEPENDS_ON_UI',
        'EVENTS_INCLUDES_BSP',
        'BSP_DEPENDS_ON_UI',
        'BSP_INCLUDES_UI',
        'MAIN_COMPILES_BUSINESS_SOURCE'
    )) {
        if ($codes -cnotcontains $requiredCode) {
            throw "Adversarial fixture did not produce $requiredCode"
        }
    }
    $storageTerms = @(
        $violations |
            Where-Object { $_.Code -ceq 'GENERIC_STORAGE_POLICY_TERM' } |
            Select-Object -ExpandProperty Message -Unique
    )
    foreach ($term in @(
        'wallpaper', 'ble', 'ui', 'bsp', 'business', 'app', 'application'
    )) {
        if ($storageTerms -cnotcontains $term) {
            throw "Generic storage vocabulary gate did not reject $term"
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

Write-Output 'EEBADGE_COMPONENT_LAYERING_OK adversarial=1 storage_policy=generic'
