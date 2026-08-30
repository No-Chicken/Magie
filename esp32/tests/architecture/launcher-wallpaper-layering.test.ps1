Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$repoRoot = Split-Path -Parent $projectRoot
$uiRoot = Join-Path $projectRoot 'components/ui'

function Assert-NoAnimationMainBoundary {
    param(
        [Parameter(Mandatory = $true)][string]$BoundaryText,
        [Parameter(Mandatory = $true)][string]$ViewText,
        [Parameter(Mandatory = $true)][string]$WorkerText
    )
    if ($BoundaryText -match '\bwallpaper_animation') {
        throw 'Main display/BSP/built-in sources must remain animation-free'
    }
    if ($WorkerText -match
        '\bwallpaper_animation_(?:player_|cover_)') {
        throw 'App workers must not call the UI-owned animation player'
    }
    if ($ViewText -match
        '\b(?:wallpaper_animation|eebadge_storage|blob_key|wp_[A-Za-z0-9_])') {
        throw 'Wallpaper View must remain free of player and storage identity calls'
    }
}

$boundaryFiles = @(
    (Join-Path $projectRoot 'components/bsp_eebadge/bsp_display.c'),
    (Join-Path $projectRoot 'components/bsp_eebadge/bsp_private.h'),
    (Join-Path $projectRoot 'components/ui/assets/wallpaper/wallpaper_assets.c')
) + @(Get-ChildItem -LiteralPath (
        Join-Path $projectRoot 'components/ui/images') -File -Filter '*.c' |
        ForEach-Object { $_.FullName })
$boundaryText = ($boundaryFiles | ForEach-Object {
    Get-Content -Raw -LiteralPath $_
}) -join "`n"
$viewBoundaryText = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'components/ui/apps/wallpaper/wallpaper_view.c')
$workerBoundaryText = (Get-ChildItem -LiteralPath (
        Join-Path $projectRoot 'components/app') -Recurse -File |
        Where-Object { $_.Extension -in @('.c', '.h') } |
        ForEach-Object { Get-Content -Raw -LiteralPath $_.FullName }) -join "`n"
Assert-NoAnimationMainBoundary -BoundaryText $boundaryText `
    -ViewText $viewBoundaryText -WorkerText $workerBoundaryText
foreach ($mutation in @(
    @{ B = $boundaryText + "`nwallpaper_animation_player_poll();";
       V = $viewBoundaryText; W = $workerBoundaryText },
    @{ B = $boundaryText;
       V = $viewBoundaryText + "`nconst char *blob_key = `"wp_bad.bin`";";
       W = $workerBoundaryText },
    @{ B = $boundaryText; V = $viewBoundaryText;
       W = $workerBoundaryText + "`nwallpaper_animation_cover_load();" }
)) {
    $rejected = $false
    try {
        Assert-NoAnimationMainBoundary -BoundaryText $mutation.B `
            -ViewText $mutation.V -WorkerText $mutation.W
    } catch {
        $rejected = $true
    }
    if (-not $rejected) {
        throw 'Wallpaper main-boundary mutation escaped the layering gate'
    }
}

foreach ($relativePath in @(
    'components/ui/apps/wallpaper/wallpaper_root.c',
    'components/ui/apps/wallpaper/wallpaper_root.h',
    'tests/host/wallpaper_root_test.c',
    'tests/host/fakes/fake_wallpaper_surface.c'
)) {
    if (Test-Path -LiteralPath (Join-Path $projectRoot $relativePath)) {
        throw "Superseded Wallpaper artifact remains: $relativePath"
    }
}

function Read-UiFile {
    param([Parameter(Mandatory = $true)][string]$RelativePath)
    Get-Content -Raw -LiteralPath (Join-Path $uiRoot $RelativePath)
}

function Get-SettingsPanelCallSites {
    param([Parameter(Mandatory = $true)][string]$Root)

    $sites = @()
    $resolvedRoot = (Resolve-Path -LiteralPath $Root).Path.TrimEnd('\', '/')
    foreach ($sourceFile in Get-ChildItem -LiteralPath $Root -Recurse -File -Filter '*.c') {
        $relativePath = $sourceFile.FullName.Substring($resolvedRoot.Length).
            TrimStart('\', '/').Replace('\', '/')
        $source = Get-Content -Raw -LiteralPath $sourceFile.FullName
        foreach ($match in [regex]::Matches(
                $source, '\bui_settings_panel_create\s*\(')) {
            if ($relativePath -eq 'pages/ui_settings_panel.c') {
                $prefix = $source.Substring(0, $match.Index)
                if ($prefix -match 'lv_obj_t\s*\*\s*$') {
                    continue
                }
            }
            $sites += "$relativePath@$($match.Index)"
        }
    }
    return @($sites)
}

function Assert-SoleGlobalSettingsPanelCall {
    param([Parameter(Mandatory = $true)][string]$Root)

    $sites = @(Get-SettingsPanelCallSites -Root $Root)
    if ($sites.Count -ne 1 -or
        -not $sites[0].StartsWith('pages/ui_global_settings_sheet.c@')) {
        throw "Settings panel must have exactly one production call site in the global sheet; found: $($sites -join ', ')"
    }
}

function Assert-NoDualWallpaperTopology {
    param([Parameter(Mandatory = $true)][string]$Text)
    foreach ($token in @(
        ('wallpaper_root_' + 'page'), ('wallpaper_' + 'manage'),
        ('WALLPAPER_PRESENTATION_' + 'BROWSE'),
        ('WALLPAPER_PRESENTATION_' + 'MANAGEMENT')
    )) {
        if ($Text.Contains($token)) {
            throw "Superseded Wallpaper topology remains: $token"
        }
    }
}

foreach ($relativePath in @(
    'pages/ui_page_home.c',
    'pages/ui_page_home.h',
    'pages/ui_page_home_wallpaper.c',
    'pages/ui_page_home_wallpaper.h',
    'pages/ui_page_home_panel.c',
    'pages/ui_page_home_panel.h',
    'pages/ui_page_settings.c',
    'pages/ui_page_settings.h',
    'apps/wallpaper/wallpaper_rgb565_blit.c',
    'apps/wallpaper/wallpaper_rgb565_blit.h'
)) {
    if (Test-Path -LiteralPath (Join-Path $uiRoot $relativePath)) {
        throw "Retired Wallpaper layering path remains: $relativePath"
    }
}

$launcher = Read-UiFile 'pages/ui_page_launcher.c'
$startup = Read-UiFile 'pages/ui_page_startup.c'
$controller = Read-UiFile 'apps/wallpaper/wallpaper_controller.c'
$runtime = Read-UiFile 'apps/wallpaper/wallpaper_runtime.c'
$runtimeHeader = Read-UiFile 'apps/wallpaper/wallpaper_runtime.h'
$surface = Read-UiFile 'apps/wallpaper/wallpaper_surface.c'
$view = Read-UiFile 'apps/wallpaper/wallpaper_view.c'
$viewHeader = Read-UiFile 'apps/wallpaper/wallpaper_view.h'
$wallpaperView = Read-UiFile 'apps/wallpaper/wallpaper_view.c'
$wallpaperApp = Read-UiFile 'apps/wallpaper/wallpaper_app.c'
$globalSettings = Read-UiFile 'pages/ui_global_settings_sheet.c'
$settingsBridge = Read-UiFile 'pages/ui_global_settings_bridge.c'
$settingsPanel = Read-UiFile 'pages/ui_settings_panel.c'
$rebindModal = Read-UiFile 'pages/ui_wallpaper_rebind_modal.c'
$assetRegistry = Read-UiFile 'assets/wallpaper/wallpaper_asset_registry.c'
$uiSource = Read-UiFile 'ui.c'
$uiCmake = Read-UiFile 'CMakeLists.txt'
$hostNavigation = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'tests/host/home_navigation_test.c')
$hostCmake = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'tests/host/CMakeLists.txt')
$runtimeTest = Get-Content -Raw -LiteralPath (
    Join-Path $projectRoot 'tests/host/wallpaper_runtime_test.c')
$architectureDocPaths = @(
    (Join-Path $repoRoot 'docs/architecture/firmware-architecture.md'),
    (Join-Path $repoRoot 'docs/handover/2026-08-11-main-dev-hybrid-integration.md'),
    (Join-Path $projectRoot 'README.md'),
    (Join-Path $uiRoot 'README.md')
)
$architectureDocs = ($architectureDocPaths | ForEach-Object {
    Get-Content -Raw -LiteralPath $_
}) -join "`n"
$topologyLines = @(
    'startup -> launcher (only resident root)',
    'launcher -> wallpaper / weather / pomodoro / codex_usage',
    'app back -> launcher at the same selected item',
    'top-edge down on any page -> one global Settings Sheet overlay',
    'non-top down on wallpaper -> delete menu'
)
foreach ($architectureDocPath in $architectureDocPaths) {
    $activeDocument = Get-Content -Raw -LiteralPath $architectureDocPath
    foreach ($topologyLine in $topologyLines) {
        if (-not $activeDocument.Contains($topologyLine)) {
            throw "Active topology documentation missing in $architectureDocPath`: $topologyLine"
        }
    }
    if (-not $activeDocument.Contains(
            '2026-08-15-launcher-root-single-wallpaper-design.md')) {
        throw "Current corrective design link missing in $architectureDocPath"
    }
}
$uiKconfigPath = Join-Path $uiRoot 'Kconfig'
$uiKconfig = if (Test-Path -LiteralPath $uiKconfigPath) {
    Get-Content -Raw -LiteralPath $uiKconfigPath
} else {
    ''
}

$production = (Get-ChildItem $uiRoot -Recurse -File -Include *.c,*.h |
    ForEach-Object { Get-Content -Raw -LiteralPath $_.FullName }) -join "`n"
Assert-NoDualWallpaperTopology -Text $production
foreach ($mutation in @(
    $production + "`n.name = `"wallpaper_$('manage')`";",
    $production + "`nWALLPAPER_PRESENTATION_$('BROWSE')"
)) {
    $rejected = $false
    try {
        Assert-NoDualWallpaperTopology -Text $mutation
    } catch {
        $rejected = $true
    }
    if (-not $rejected) {
        throw 'Dual-Wallpaper topology mutation escaped the gate'
    }
}
if ([regex]::Matches(
        $wallpaperApp, 'static\s+const\s+lv_lib_pm_page_t').Count -ne 1) {
    throw 'Wallpaper must register exactly one app page descriptor'
}

function Assert-WallpaperOriginBehavior {
    param([Parameter(Mandatory = $true)][string]$Text)
    $handlerStart = $Text.IndexOf('static void input_event_cb')
    if ($handlerStart -lt 0) {
        throw 'Wallpaper input handler is missing'
    }
    $handler = $Text.Substring($handlerStart)
    $pressed = [regex]::Match(
        $handler,
        '(?s)if\s*\(\s*code\s*==\s*LV_EVENT_PRESSED\s*\).*?(?=const\s+bool\s+cancel_event)').Value
    $pressing = [regex]::Match(
        $handler,
        '(?s)if\s*\(\s*code\s*==\s*LV_EVENT_PRESSING\s*\).*?(?=if\s*\(\s*code\s*==\s*LV_EVENT_RELEASED)').Value
    $released = [regex]::Match(
        $handler,
        '(?s)if\s*\(\s*code\s*==\s*LV_EVENT_RELEASED\s*\).*?(?=if\s*\(\s*cancel_event\s*\))').Value
    $cancelBlocks = [regex]::Matches(
        $handler, '(?s)if\s*\(\s*cancel_event\s*\).*?\r?\n\s*}')
    $cancelled = if ($cancelBlocks.Count -eq 0) {
        ''
    } else {
        $cancelBlocks[$cancelBlocks.Count - 1].Value
    }
    $classifier = [regex]::Match(
        $Text,
        '(?s)static\s+void\s+reserve_origin_owner\s*\(int32_t\s+origin_y\).*?\r?\n}').Value
    if (-not $pressed.Contains('reserve_origin_owner(point.y);')) {
        throw 'PRESSED does not classify the immutable origin owner'
    }
    if ($classifier -notmatch
        'origin_y\s*>=\s*0\s*&&\s*origin_y\s*<\s*ui_metrics_top_edge\s*\(\)' -or
        -not $classifier.Contains('WALLPAPER_ORIGIN_RESERVED_TOP') -or
        -not $classifier.Contains('WALLPAPER_ORIGIN_LOCAL')) {
        throw 'Origin classifier does not reserve only y below top edge'
    }
    if ($pressing -match 'reserve_origin_owner|s_origin_owner\s*=(?!=)') {
        throw 'PRESSING reclassifies the immutable origin owner'
    }
    if (-not $released.Contains('clear_origin_owner();')) {
        throw 'RELEASED does not clear the origin owner'
    }
    foreach ($cancelCode in @(
        'LV_EVENT_PRESS_LOST', 'LV_EVENT_INDEV_RESET', 'LV_EVENT_CANCEL')) {
        if (-not $Text.Contains("code == $cancelCode")) {
            throw "Cancel classification missing: $cancelCode"
        }
    }
    if (-not $cancelled.Contains('clear_origin_owner();')) {
        throw 'Cancel path does not clear the origin owner'
    }
}

Assert-WallpaperOriginBehavior -Text $wallpaperView
$behaviorMutations = @(
    $wallpaperView.Replace(
        'reserve_origin_owner(point.y);',
        's_origin_owner = WALLPAPER_ORIGIN_LOCAL;'),
    $wallpaperView.Replace(
        'origin_y < ui_metrics_top_edge()',
        'origin_y >= ui_metrics_top_edge()'),
    $wallpaperView.Replace(
        'if (code == LV_EVENT_PRESSING) {',
        "if (code == LV_EVENT_PRESSING) {`n        s_origin_owner = WALLPAPER_ORIGIN_LOCAL;"),
    $wallpaperView.Replace('clear_origin_owner();', '')
)
foreach ($mutated in $behaviorMutations) {
    $rejected = $false
    try {
        Assert-WallpaperOriginBehavior -Text $mutated
    } catch {
        $rejected = $true
    }
    if (-not $rejected) {
        throw 'Wallpaper origin behavior mutation escaped the gate'
    }
}

if ($launcher -notmatch '\bapp_registry_(?:count|at)\b' -or
    $launcher -match 'wallpaper_(?:controller|runtime|view)|task_|domain/') {
    throw 'Launcher must use only public App descriptors'
}
if ($launcher -notmatch '\blv_indev_wait_release\s*\(' -or
    $launcher -match 'lv_lib_pm_pop_ex\s*\(\s*LV_LIB_PM_TRANSITION_DOWN' -or
    $launcher -match 'goto_root_ex\s*\(\s*"wallpaper"') {
    throw 'Launcher input does not suppress click as the terminal root'
}
if ($launcher -notmatch 'LV_OBJ_FLAG_GESTURE_BUBBLE' -or
    $launcher -notmatch
        'lv_obj_set_style_clip_corner\s*\(\s*s_surface\s*,\s*true') {
    throw 'Launcher round-screen input boundary regressed'
}

foreach ($hostContract in @(
    'test_invalid_state_does_not_fallback',
    'test_transition_active_blocks_navigation',
    'test_single_app_swipe_is_stable',
    'test_reverse_vertical_gesture_consumes_click',
    'test_duplicate_release_navigates_once',
    'test_right_transition_tracks_runtime_width'
)) {
    if (-not $hostNavigation.Contains($hostContract)) {
        throw "Launcher host integration coverage missing: $hostContract"
    }
}

if ($wallpaperApp -notmatch '\.name\s*=\s*"wallpaper"') {
    throw 'Single Wallpaper page identity missing'
}
if ($uiSource -match 'wallpaper_root' -or
    $uiCmake -match 'wallpaper_root\.c' -or
    $hostCmake -match
        'wallpaper_root_test|wallpaper_root\.c|fake_wallpaper_surface' -or
    ($runtime + $runtimeHeader + $controller + $view) -match
        (('WALLPAPER_' + 'PRESENTATION_') + '|' +
         ('wallpaper_' + 'manage'))) {
    throw 'Compiled dual Wallpaper topology remains'
}
if ([regex]::Matches($surface, 'lv_image_create\s*\(').Count -ne 3 -or
    $surface -notmatch 'lv_image_set_src\s*\(' -or
    $surface -notmatch 'lv_obj_invalidate\s*\(') {
    throw 'Wallpaper native LVGL refresh path is incomplete'
}

$bindings = Get-Content -Raw `
    (Join-Path $projectRoot 'tests/host/app_interaction_bindings_test.c')
foreach ($retiredTestToken in @(
    'wallpaper_root_',
    ('WALLPAPER_PRESENTATION_' + 'BROWSE'),
    'test_wallpaper_controller_handoff_retains_shared_runtime',
    'test_management_delayed_destroy_cannot_mutate_new_presentation',
    'test_wallpaper_destroy_rejects_all_late_state',
    'test_wallpaper_direct_exit_requires_strictly_newer_reentry'
)) {
    if ($bindings.Contains($retiredTestToken)) {
        throw "Task 2 app test retains root/direct-Browse handoff: $retiredTestToken"
    }
}
if ($bindings -match '\bwallpaper_runtime_attach\s*\(') {
    throw 'App test directly attaches a runtime instead of a fresh visit'
}
if ([regex]::Matches(
        $bindings, '\bbuild_and_enter_wallpaper_controller\s*\(').Count -ne 64) {
    throw 'Successful Wallpaper controller builds did not migrate to enter helper'
}
if ([regex]::Matches(
        $bindings, '\bwallpaper_controller_build\s*\(').Count -ne 4) {
    throw 'Only helper body and three failed-build injections may call raw build'
}

$runtimeProduction = @(
    (Read-UiFile 'apps/wallpaper/wallpaper_runtime.c'),
    (Read-UiFile 'apps/wallpaper/wallpaper_controller.c')
) -join "`n"
if ([regex]::IsMatch(
        $runtimeTest + "`n" + $runtimeProduction,
        'wallpaper_runtime_attach\s*\([^;]{0,180}NULL\s*\)')) {
    throw 'Final Wallpaper runtime/controller retains a logical NULL attach'
}
if ([regex]::Matches(
        $runtimeTest,
        '\bbuild_and_attach_runtime_surface\s*\(').Count -ne 4) {
    throw 'Final Runtime surface fixtures did not retain explicit attach ownership'
}

$runtimeConsumers = @(
    (Read-UiFile 'apps/wallpaper/wallpaper_runtime.h'),
    (Read-UiFile 'apps/wallpaper/wallpaper_runtime.c'),
    (Read-UiFile 'apps/wallpaper/wallpaper_controller.c'),
    $runtimeTest,
    $bindings
) -join "`n"
foreach ($retired in @(
    ('WALLPAPER_' + 'PRESENTATION_'),
    'wallpaper_runtime_compat_',
    'wallpaper_runtime_management_move',
    'wallpaper_runtime_management_transition'
)) {
    if ($runtimeConsumers.Contains($retired)) {
        throw "Retired Wallpaper presentation API remains: $retired"
    }
}
if ([regex]::IsMatch(
        $runtimeConsumers,
        ('wallpaper_runtime_attach\s*\([^;]*' +
         ('WALLPAPER_' + 'PRESENTATION_')))) {
    throw 'Wallpaper attach still receives a presentation argument'
}
$slideAudit = & rg -n `
    '\b(slide_complete|slide_active|slide_visual_committed|slide_count|slide_direction|slides|wallpaper_surface_can_slide|wallpaper_surface_slide)\b|surface_slide_complete|original_slide_complete|test_obscured_cancels_animation_without_clearing_sources' `
    (Join-Path $uiRoot 'apps/wallpaper') `
    (Join-Path $projectRoot 'tests/host/wallpaper_runtime_test.c') `
    (Join-Path $projectRoot 'tests/host/wallpaper_surface_test.c')
$slideExit = $LASTEXITCODE
if ($slideExit -eq 0 -or $slideAudit) {
    throw "Retired surface slide API/test remains:`n$slideAudit"
}
if ($slideExit -ne 1) {
    throw "rg slide audit failed with exit $slideExit"
}

if (($uiSource + $wallpaperApp) -match '\bwallpaper_app_state\s*\(') {
    throw 'Wallpaper state compatibility adapter remains'
}

foreach ($shape in @(
    'wallpaper_cache_entry_t\s+entries\s*\[\s*WALLPAPER_RUNTIME_CACHE_SLOTS\s*\]\s*;',
    'uint32_t\s+desired_item_ids\s*\[\s*WALLPAPER_RUNTIME_CACHE_SLOTS\s*\]\s*;',
    'uint8_t\s+desired_count\s*;',
    'uint8_t\s+warm_cursor\s*;',
    'uint32_t\s+generation\s*;',
    'bool\s+warming\s*;',
    'bool\s+warm_scheduled\s*;',
    'bool\s+any_failed\s*;'
)) {
    if ($runtimeHeader -notmatch $shape) {
        throw "Shared Wallpaper runtime cache contract missing: $shape"
    }
}
if ($runtimeHeader -notmatch
        '(?m)^#define\s+WALLPAPER_RUNTIME_CACHE_SLOTS\s+3U\s*$' -or
    $runtime -notmatch 'bsp_wallpaper_image_load_rgb565\s*\(' -or
    $runtime -notmatch 'bsp_wallpaper_image_release\s*\(' -or
    $runtime -notmatch
        'lv_timer_create\s*\(\s*warm_timer_cb\s*,\s*WALLPAPER_RUNTIME_WARM_DELAY_MS') {
    throw 'Shared runtime does not own the bounded paced BSP image lifetime'
}
if ($controller -match
        'bsp_wallpaper_image_(?:load_rgb565|release)\s*\(' -or
    $controller -match 'wallpaper_image_cache_t\s+s_cache' -or
    $controller -notmatch '\bapp_ui_command_post\b') {
    throw 'Management Controller bypasses the shared runtime/typed-event boundary'
}

foreach ($runtimeContract in @(
    'WALLPAPER_RUNTIME_NEIGHBOR_READY',
    'WALLPAPER_RUNTIME_NEIGHBOR_LOADING',
    'WALLPAPER_RUNTIME_NEIGHBOR_FAILED',
    'WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE',
    'wallpaper_runtime_resolve_neighbor',
    'wallpaper_runtime_resolve_item',
    'catalog_revision',
    'cache_generation',
    'visible_index'
)) {
    if (-not $runtimeHeader.Contains($runtimeContract)) {
        throw "Final Runtime lookup contract missing: $runtimeContract"
    }
}
$lookupStart = $runtime.IndexOf(
    'wallpaper_runtime_resolve_neighbor(')
$lookupEnd = $runtime.IndexOf(
    'bool wallpaper_runtime_snapshot(', $lookupStart)
if ($lookupStart -lt 0 -or $lookupEnd -le $lookupStart) {
    throw 'Final Runtime lookup implementation region is missing'
}
$lookupRegion = $runtime.Substring($lookupStart, $lookupEnd - $lookupStart)
if ($lookupRegion -match
        '\b(?:post_command|materialize|release_image|lv_timer_create|expire_pending)\s*\(') {
    throw 'Runtime pure lookup performs a transaction/resource side effect'
}

foreach ($viewContract in @(
    'WALLPAPER_NAV_PREVIEW_READY',
    'WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED',
    'WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED',
    'WALLPAPER_NAV_PRESENTATION_TIMEOUT_RECOVERED',
    'navigation_preview',
    'navigation_release',
    'navigation_presentation_terminal',
    'wallpaper_view_present_queued',
    'wallpaper_view_cancel_navigation_presentation'
)) {
    if (-not ($viewHeader + "`n" + $view).Contains($viewContract)) {
        throw "Final View presentation contract missing: $viewContract"
    }
}
foreach ($identityFence in @(
    'wallpaper_navigation_tuple_t',
    's_navigation_active',
    's_navigation_last_terminal',
    's_navigation_animation_token',
    'navigation_animation_context_matches',
    'navigation_animation_deleted'
)) {
    if (-not $view.Contains($identityFence)) {
        throw "Final View tuple/token identity fence missing: $identityFence"
    }
}
if ($view.Contains('s_navigation_terminal_seen')) {
    throw 'Final View retained mutable terminal-only generation fence'
}
foreach ($identityTest in @(
    'test_failed_queued_presentation_retires_identity',
    'test_navigation_tuple_replay_and_uint32_wrap_are_fenced',
    'test_navigation_callback_compares_each_tuple_field',
    'test_terminal_callback_reentry_preserves_new_presentation'
)) {
    if (-not $bindings.Contains($identityTest)) {
        throw "Final View identity regression coverage missing: $identityTest"
    }
}
foreach ($controllerContract in @(
    '.navigation_preview = navigation_preview',
    '.navigation_release = navigation_release',
    '.navigation_presentation_terminal = navigation_presentation_terminal',
    'wallpaper_runtime_resolve_neighbor',
    'wallpaper_runtime_resolve_item',
    'wallpaper_view_present_queued',
    'APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT',
    'APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS')) {
    if (-not $controller.Contains($controllerContract)) {
        throw "Task 4 Controller switch missing: $controllerContract"
    }
}
if ($controller -notmatch 'wallpaper_controller_prepare_modal_preemption' -or
    $controller -notmatch 'wallpaper_controller_preempt_navigation' -or
    $view -notmatch
        'WALLPAPER_NAV_PREEMPT_SETTINGS|WALLPAPER_NAV_PREEMPT_DELETE') {
    throw 'Launcher/Settings/delete preemption topology regressed'
}
foreach ($oldCaller in @(
    ('wallpaper_runtime_' + 'move'),
    ('wallpaper_runtime_' + 'transition'),
    ('transition_' + 'complete'),
    ('transition_' + 'cancel'))) {
    if ($controller.Contains($oldCaller)) {
        throw "Task 4 Controller still calls split navigation: $oldCaller"
    }
}

$routeState = $uiSource.IndexOf('app_registry_route_state(&message)')
$rebindState = $uiSource.IndexOf('ui_wallpaper_rebind_modal_state(&message)')
$closerTick = $uiSource.IndexOf('wallpaper_navigation_session_closer_tick(now_ms)')
$controllerTick = $uiSource.IndexOf('wallpaper_controller_navigation_tick(now_ms)')
if ($routeState -lt 0 -or $rebindState -lt 0 -or $closerTick -lt 0 -or
    $controllerTick -lt 0 -or $routeState -gt $rebindState -or
    $rebindState -gt $closerTick -or $closerTick -gt $controllerTick) {
    throw 'UI poll is not state-first, session-closer-next, Controller-tick-last'
}
if ($settingsBridge.IndexOf('wallpaper_controller_preempt_navigation') -lt 0 -or
    $settingsBridge.IndexOf('wallpaper_controller_preempt_navigation') -gt
        $settingsBridge.IndexOf('wallpaper_controller_set_settings_obscured')) {
    throw 'Settings bridge does not preempt navigation before obscuring Runtime'
}
if ($rebindModal -notmatch
        'message->sequence\s*-\s*s_state_sequence\)\s*<=\s*0') {
    throw 'Rebind modal does not reject equal/stale state before preemption'
}
if ($uiCmake -notmatch
        'EEBADGE_NAVIGATION_TRACE\s*=\s*1') {
    throw 'Firmware UI component omitted navigation trace production'
}

$productionWallpaper = $controller + "`n" + $runtime +
    "`n" + $surface + "`n" + $view
foreach ($retiredToken in @(
    'bsp_display_set_rgb565_pre_submit_callback',
    'compose_rgb565_before_submit',
    'wallpaper_rgb565_blit',
    'wallpaper_rgb565_copy_rect_under_nonzero'
)) {
    if ($productionWallpaper.Contains($retiredToken)) {
        throw "Retired Wallpaper compositor remains: $retiredToken"
    }
}

if ($startup -notmatch
        'lv_lib_pm_goto_root_ex\s*\(\s*"launcher"\s*,\s*LV_LIB_PM_TRANSITION_NONE' -or
    ($startup + $uiKconfig) -match
        'WALLPAPER_AUTOSTART|EEBADGE_WALLPAPER_AUTOSTART_DIAGNOSTICS') {
    throw 'Startup must finish at Launcher without diagnostic autostart'
}
if ($uiSource -notmatch
        'lv_lib_pm_set_resident_root\s*\(\s*"launcher"\s*,\s*NULL' -or
    $uiSource -match 'ui_page_(?:home|settings)' -or
    $uiSource -notmatch
        'ui_global_settings_sheet_init\s*\(\s*ui_global_settings_bridge_callbacks') {
    throw 'UI registration does not retain Launcher as the sole root owner'
}
foreach ($source in @(
    'apps/wallpaper/wallpaper_runtime.c',
    'apps/wallpaper/wallpaper_surface.c',
    'pages/ui_settings_panel.c',
    'pages/ui_global_settings_sheet.c'
)) {
    if (-not $uiCmake.Contains($source)) {
        throw "Unified UI source is not registered: $source"
    }
}
if ($uiCmake -match
        'ui_page_home|ui_page_settings|wallpaper_rgb565_blit') {
    throw 'UI component still registers a retired implementation'
}
Assert-SoleGlobalSettingsPanelCall -Root $uiRoot
if ($settingsPanel -notmatch 'svc_settings_brightness_get\s*\(' -or
    $rebindModal -notmatch 'APP_UI_CMD_WALLPAPER_REBIND_CANCEL' -or
    $rebindModal -match
        'ui_global_settings_sheet_set_modal_blocked|ui_global_settings_bridge_prepare_wallpaper_modal') {
    throw 'Global Settings panel or nonblocking rebind popup ownership is incomplete'
}

$mutationRoot = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-settings-owner-' + [guid]::NewGuid().ToString('N'))
try {
    $mutationPages = Join-Path $mutationRoot 'pages'
    New-Item -ItemType Directory -Path $mutationPages -Force | Out-Null
    Copy-Item -LiteralPath (
        Join-Path $uiRoot 'pages/ui_global_settings_sheet.c') -Destination $mutationPages
    Copy-Item -LiteralPath (
        Join-Path $uiRoot 'pages/ui_settings_panel.c') -Destination $mutationPages
    Add-Content -LiteralPath (
        Join-Path $mutationPages 'ui_settings_panel.c') -Value @'
void second_owner(void)
{
    (void)ui_settings_panel_create(0);
}
'@
    $mutationRejected = $false
    try {
        Assert-SoleGlobalSettingsPanelCall -Root $mutationRoot
    } catch {
        if ($_.Exception.Message -notlike
                'Settings panel must have exactly one production call site*') {
            throw
        }
        $mutationRejected = $true
    }
    if (-not $mutationRejected) {
        throw 'Settings panel second-owner mutation was accepted'
    }
} finally {
    if (Test-Path -LiteralPath $mutationRoot) {
        Remove-Item -LiteralPath $mutationRoot -Recurse -Force
    }
}

foreach ($retiredDocPattern in @(
    'goto_root\("home"\)',
    'did_hide.+frame/cache',
    'Controller-owned cache',
    'Controller-to-public-BSP',
    'Wallpaper runtime -> public BSP animation API',
    'Controller only polls and releases borrowed descriptors',
    'after the Controller resolves a',
    'During that interval the Controller retains',
    'record a sequence floor',
    'strictly newer than that floor'
)) {
    if ($architectureDocs -match $retiredDocPattern) {
        throw "Retired Wallpaper architecture documentation remains: $retiredDocPattern"
    }
}
foreach ($currentDocPattern in @(
    'Launcher is the only resident root',
    'posts a fresh\s+catalog request',
    'wallpaper_surface.+private native image/lifetime helper',
    'Wallpaper runtime -> BSP image API -> eebadge_storage \(read-only blob\)',
    'Wallpaper runtime -> wallpaper_animation player -> eebadge_storage \(read-only blob\)'
)) {
    if ($architectureDocs -notmatch $currentDocPattern) {
        throw "Current Wallpaper architecture documentation missing: $currentDocPattern"
    }
}
if ([regex]::Matches(
        $assetRegistry, '\{"builtin/[^"\r\n]+",\s*&').Count -ne 4) {
    throw 'Wallpaper asset registry must contain four stable built-ins'
}

Write-Output (
    'EEBADGE_LAUNCHER_WALLPAPER_OK root=launcher page=wallpaper ' +
    'runtime=typed-3-slot+pure-lookup surface=lv_image ' +
    'view=local-presentation+tuple-token-fenced compatibility=removed ' +
    'settings=global+sole+mutation ' +
    'launcher=integration legacy=absent')
