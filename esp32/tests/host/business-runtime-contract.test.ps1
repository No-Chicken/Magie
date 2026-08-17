Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$projectRoot=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$runtime=Get-Content -Raw "$projectRoot/components/app/tasks/task_runtime.c"
$router=Get-Content -Raw "$projectRoot/components/app/tasks/task_runtime_command_router.c"
function Require([string]$pattern,[string]$reason){
 if(($runtime+"`n"+$router) -notmatch $pattern){throw $reason}
}
Require 'while\s*\(\s*app_wallpaper_navigation_take\s*\(' 'durable lane is not drained'
Require 's_wallpaper_page_queue' 'page lifecycle mailbox missing'
Require 's_playback_stop_queue' 'playback stop mailbox missing'
Require 's_playback_lifecycle_queue' 'playback lifecycle mailbox missing'
Require 's_radio_stop_queue' 'radio stop mailbox missing'
Require 's_radio_lifecycle_queue' 'radio lifecycle mailbox missing'
Require 'task_runtime_command_order_after' 'lifecycle ordering fence missing'
if(($runtime+"`n"+$router) -match 's_wallpaper_selection_queue|selection_overwrite'){
 throw 'retired selection overwrite remains'
}
$laneMatch=[regex]::Match($runtime,'app_wallpaper_navigation_take')
$normalMatch=[regex]::Match($runtime,'xQueueReceive\s*\(\s*s_command_queue')
$pageMatch=[regex]::Match($runtime,'xQueueReceive\s*\(\s*s_wallpaper_page_queue')
if(-not $laneMatch.Success -or -not $normalMatch.Success -or
   -not $pageMatch.Success){throw 'required runtime drains missing'}
$lane=$laneMatch.Index;$normal=$normalMatch.Index;$page=$pageMatch.Index
if($lane -ge $normal -or $lane -ge $page){throw 'navigation lane must drain first'}
'business-runtime-contract: PASS'
