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
$ui = (Get-ChildItem "$projectRoot/components/ui" -Recurse -File `
    -Include *.c,*.h | ForEach-Object {
        Get-Content -Raw $_.FullName
    }) -join "`n"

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
    'lane=8 fifo=durable owner=app_events ui_boundary=public')
