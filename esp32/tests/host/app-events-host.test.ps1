Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$sourceRoot = Join-Path $projectRoot 'tests/host'
$buildRoot = Join-Path $projectRoot '.cache/host-tests/app-events'

$repositoryTestSource = Get-Content -Raw -LiteralPath `
    (Join-Path $sourceRoot 'wallpaper_repository_test.c')
if ($repositoryTestSource -match `
    '(?s)fprintf\s*\(\s*stderr\s*,\s*"animation_cold_open') {
    throw 'Successful animation cold-open metrics must not be written to stderr'
}

function Test-OwnedPointer {
    param([Parameter(Mandatory = $true)][string]$Text)
    return $Text -match '(?m)\b[A-Za-z_][A-Za-z0-9_]*\s*\*+\s*[A-Za-z_][A-Za-z0-9_]*\s*;'
}

$eventHeaders = @(
    (Join-Path $projectRoot 'components/app_bridge/include/eebadge/events/ui_state.h'),
    (Join-Path $projectRoot 'components/app_bridge/include/eebadge/events/ui_command.h')
)
foreach ($header in $eventHeaders) {
    if (Test-OwnedPointer -Text (Get-Content -Raw -LiteralPath $header)) {
        throw "Typed event value contains a bare owned pointer: $header"
    }
}
if (-not (Test-OwnedPointer -Text 'typedef struct { void *owned; } bad_t;')) {
    throw 'Owned-pointer contract checker did not reject its adversarial fixture'
}

$businessRoots = @(
    (Join-Path $projectRoot 'components/app/domain'),
    (Join-Path $projectRoot 'components/app/providers')
)
$forbiddenBusinessPattern =
    '(?i)#\s*include\s*[<"](?:lvgl|bsp_eebadge)|\b(?:lv_obj_t|CO5300|CST9217|GPIO_NUM_)'
foreach ($root in $businessRoots) {
    if (-not (Test-Path -LiteralPath $root -PathType Container)) {
        continue
    }
    foreach ($file in Get-ChildItem -LiteralPath $root -Recurse -File `
        -Include '*.c', '*.h') {
        if ((Get-Content -Raw -LiteralPath $file.FullName) -match
            $forbiddenBusinessPattern) {
            throw "Business Domain/Provider leaks UI or BSP: $($file.FullName)"
        }
    }
}
if ('#include "lvgl.h"' -notmatch $forbiddenBusinessPattern) {
    throw 'Business-layer isolation checker missed its adversarial fixture'
}

& cmake -S $sourceRoot -B $buildRoot -G 'MinGW Makefiles' `
    "-DEEBADGE_PROJECT_ROOT=$projectRoot"
if ($LASTEXITCODE -ne 0) {
    throw "Host-test configure failed with exit code $LASTEXITCODE"
}
& cmake --build $buildRoot
if ($LASTEXITCODE -ne 0) {
    throw "Host-test build failed with exit code $LASTEXITCODE"
}

foreach ($name in @(
    'app_bridge_test.exe',
    'domain_models_test.exe',
    'page_manager_test.exe',
    'gesture_arena_test.exe',
    'home_navigation_test.exe',
    'lvgl_timer_ownership_test.exe',
    'wallpaper_view_footer_test.exe',
    'app_interaction_bindings_test.exe'
)) {
    $executable = Join-Path $buildRoot $name
    & $executable
    if ($LASTEXITCODE -ne 0) {
        throw "Host test failed for $name with exit code $LASTEXITCODE"
    }
}
