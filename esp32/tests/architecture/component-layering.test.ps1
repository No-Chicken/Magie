Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path $PSScriptRoot 'architecture-gate.psm1') -Force

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$baseline = @(Test-EEBadgeArchitecture -ProjectRoot $projectRoot)
if ($baseline.Count -ne 0) {
    throw "Baseline architecture violations: $($baseline.Code -join ', ')"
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
