Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$events = Get-Content -Raw (
    "$projectRoot/components/app_events/app_events.c")
$eventsHeader = Get-Content -Raw (
    "$projectRoot/components/app_events/include/app_events.h")
$runtime = Get-Content -Raw (
    "$projectRoot/components/app/tasks/task_runtime.c")
$router = Get-Content -Raw (
    "$projectRoot/components/app/tasks/task_runtime_command_router.c")
$wallpaperTask = Get-Content -Raw (
    "$projectRoot/components/app/tasks/task_wallpaper.c")
$ui = (Get-ChildItem "$projectRoot/components/ui" -Recurse -File `
    -Include *.c,*.h | ForEach-Object {
        Get-Content -Raw $_.FullName
    }) -join "`n"

function Get-NavigationRouterViolations {
    param([string]$Source)

    $violations = @()
    $helper = [regex]::Match(
        $Source,
        '(?s)static bool is_dedicated_navigation_type\s*\([^)]*\)' +
            '\s*\{(?<Body>.*?)\n\}')
    if (-not $helper.Success) {
        $violations += 'missing dedicated navigation type classifier'
        return $violations
    }
    foreach ($type in @(
            'APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN',
            'APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END',
            'APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT',
            'APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS')) {
        if ($helper.Groups['Body'].Value -notmatch "\b$type\b") {
            $violations += "classifier omitted $type"
        }
    }
    if ($helper.Groups['Body'].Value -match '\b(?:app_id|APP_ID_)') {
        $violations += 'classifier depends on app identity'
    }
    $guardIndex = $Source.IndexOf(
        'if (is_dedicated_navigation_type(command->type))')
    $appIdIndex = $Source.IndexOf(
        'const bool wallpaper = command->app_id == APP_ID_WALLPAPER;')
    if ($guardIndex -lt 0 -or $appIdIndex -lt 0 -or
        $guardIndex -gt $appIdIndex) {
        $violations += 'dedicated type guard is not before app-id routing'
    }
    return $violations
}

$routerViolations = @(Get-NavigationRouterViolations -Source $router)
if ($routerViolations.Count -ne 0) {
    throw ('Dedicated navigation commands can reach normal sinks: ' +
        ($routerViolations -join '; '))
}

$mutatedRouter = $router -replace
    'return type == (APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN)',
    'return command->app_id == APP_ID_WALLPAPER && type == $1'
if ($mutatedRouter -eq $router) {
    throw 'Navigation router mutation setup did not match production source'
}
if (@(Get-NavigationRouterViolations -Source $mutatedRouter).Count -eq 0) {
    throw 'Navigation router architecture gate survived app-id mutation'
}

if ($eventsHeader -notmatch
        'APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY\s+8U' -or
    $events -notmatch
        'xQueueCreate\s*\(\s*APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY' -or
    $events -match 'xQueueOverwrite') {
    throw 'Durable navigation lane ownership/capacity regressed'
}
$eventsCMake = Get-Content -Raw (
    "$projectRoot/components/app_events/CMakeLists.txt")
if ($eventsCMake -notmatch
        'SRCS\s+"app_events\.c"\s+"wallpaper_navigation\.c"') {
    throw 'Firmware app_events component omitted wallpaper_navigation.c'
}
if ($runtime -notmatch 'app_wallpaper_navigation_take' -or
    $router -match 'case\s+APP_UI_CMD_WALLPAPER_NAVIGATION_' -or
    $ui -match '#\s*include\s*[<"](?:task_wallpaper|task_runtime)\.h[>"]') {
    throw 'Navigation lane crossed the app_events boundary'
}

foreach ($owned in @(
    'handle_navigation_begin',
    'handle_navigation_end',
    'handle_navigation_commit',
    'handle_navigation_status',
    'install_selection',
    'publish_accepted_receipt',
    'terminalize_accepted_navigation',
    'app_wallpaper_navigation_payload_digest'
)) {
    if (-not $wallpaperTask.Contains($owned)) {
        throw "Wallpaper Task ownership contract missing: $owned"
    }
}
$commitHandler = [regex]::Match(
    $wallpaperTask,
    '(?s)static\s+bool\s+handle_navigation_commit\s*\(.*?^}',
    [Text.RegularExpressions.RegexOptions]::Multiline)
if (-not $commitHandler.Success) {
    throw 'Wallpaper Task authoritative COMMIT handler is missing'
}
$reserve = $commitHandler.Value.IndexOf('reserve_worker_slot(')
$install = $commitHandler.Value.IndexOf('install_selection(')
$receipt = $commitHandler.Value.IndexOf('publish_accepted_receipt(')
$commitQueue = $commitHandler.Value.IndexOf('commit_reserved_worker_slot(')
if ($reserve -lt 0 -or $install -lt 0 -or $receipt -lt 0 -or
    $commitQueue -lt 0 -or $reserve -gt $install -or
    $install -gt $receipt -or $receipt -gt $commitQueue) {
    throw 'Wallpaper COMMIT admission is not reserve/install/receipt/queue atomic'
}
if ($ui -match '\bAPP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT\b' -or
    $ui -match 'navigation\.receipt\s*=') {
    throw 'Task 2 UI must not originate COMMIT or own canonical receipts'
}

$closer = Get-Content -Raw (
    "$projectRoot/components/ui/apps/wallpaper/" +
    'wallpaper_navigation_session_closer.c')
if ($closer -notmatch '\bapp_wallpaper_navigation_enqueue\s*\(' -or
    $closer -match '\bapp_ui_command_post\s*\(' -or
    $closer -match '#\s*include\s*[<"](?:task_wallpaper|task_runtime)\.h[>"]') {
    throw 'Session closer bypassed its public app_events boundary'
}

Write-Output (
    'EEBADGE_WALLPAPER_SINGLE_OWNER_NAVIGATION_OK ' +
    'lane=8 fifo=durable owner=task atomic=reserve-first ui_boundary=public')
