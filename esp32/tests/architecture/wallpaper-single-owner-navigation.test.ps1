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
$wallpaperRuntime = Get-Content -Raw (
    "$projectRoot/components/ui/apps/wallpaper/wallpaper_runtime.c")
$wallpaperRuntimeHeader = Get-Content -Raw (
    "$projectRoot/components/ui/apps/wallpaper/wallpaper_runtime.h")
$wallpaperView = Get-Content -Raw (
    "$projectRoot/components/ui/apps/wallpaper/wallpaper_view.c")
$wallpaperViewHeader = Get-Content -Raw (
    "$projectRoot/components/ui/apps/wallpaper/wallpaper_view.h")
$wallpaperController = Get-Content -Raw (
    "$projectRoot/components/ui/apps/wallpaper/wallpaper_controller.c")
$wallpaperBindings = Get-Content -Raw (
    "$projectRoot/tests/host/app_interaction_bindings_test.c")
$traceParser = Get-Content -Raw (
    "$projectRoot/tools/parse_navigation_trace.py")
$traceWorkflow = Get-Content -Raw (
    "$projectRoot/tests/workflow/navigation-trace-parser.test.ps1")
$traceWorkflowPath =
    "$projectRoot/tests/workflow/navigation-trace-parser.test.ps1"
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
if ($ui -match 'navigation\.receipt\s*=') {
    throw 'UI must not own canonical navigation receipts'
}

$closer = Get-Content -Raw (
    "$projectRoot/components/ui/apps/wallpaper/" +
    'wallpaper_navigation_session_closer.c')
if ($closer -notmatch '\bapp_wallpaper_navigation_enqueue\s*\(' -or
    $closer -match '\bapp_ui_command_post\s*\(' -or
    $closer -match '#\s*include\s*[<"](?:task_wallpaper|task_runtime)\.h[>"]') {
    throw 'Session closer bypassed its public app_events boundary'
}

if ($wallpaperRuntimeHeader -notmatch
        'wallpaper_runtime_neighbor_result_t\s+wallpaper_runtime_resolve_neighbor' -or
    $wallpaperRuntimeHeader -notmatch
        'wallpaper_runtime_neighbor_result_t\s+wallpaper_runtime_resolve_item' -or
    $wallpaperRuntime -notmatch
        'static\s+wallpaper_runtime_neighbor_result_t\s+resolve_slot' -or
    $wallpaperRuntime -notmatch '\bfind_cache_entry_const\s*\(' -or
    $wallpaperRuntime -notmatch '\bprojected_slot_at\s*\(') {
    throw 'Task 3 Runtime pure lookup seam is incomplete'
}
foreach ($viewTerminal in @(
    'WALLPAPER_NAV_PRESENTATION_COMPLETED',
    'WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED',
    'WALLPAPER_NAV_PRESENTATION_ALLOCATION_FAILED',
    'WALLPAPER_NAV_PRESENTATION_PREEMPTED',
    'WALLPAPER_NAV_PRESENTATION_TIMEOUT_RECOVERED'
)) {
    if (-not $wallpaperViewHeader.Contains($viewTerminal)) {
        throw "Task 3 View terminal contract missing: $viewTerminal"
    }
}
if ($wallpaperView -notmatch '\bnavigation_terminal_once\s*\(' -or
    $wallpaperView -notmatch '\bwallpaper_view_present_queued\s*\(' -or
    $wallpaperView -notmatch
        '\bwallpaper_view_cancel_navigation_presentation\s*\(' -or
    $wallpaperView -notmatch '\blv_tick_get\s*\(') {
    throw 'Task 3 View local presentation seam is incomplete'
}
foreach ($committedSettleReason in @(
    'WALLPAPER_NAV_PREEMPT_SETTINGS',
    'WALLPAPER_NAV_PREEMPT_REBIND_MODAL')) {
    if ($wallpaperView -notmatch
            ([regex]::Escape($committedSettleReason) +
             '(?s:.{0,240})WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED')) {
        throw "Committed settle no longer promotes for $committedSettleReason"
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
    if (-not $wallpaperView.Contains($identityFence)) {
        throw "Task 3 View tuple/token identity fence missing: $identityFence"
    }
}
if ($wallpaperView.Contains('s_navigation_terminal_seen')) {
    throw 'Task 3 View retained mutable terminal-only generation fence'
}
$queuedPresentationStart = $wallpaperView.IndexOf(
    'bool wallpaper_view_present_queued(')
$queuedPresentationEnd = $wallpaperView.IndexOf(
    'wallpaper_view_cancel_navigation_presentation(', $queuedPresentationStart)
$queuedPresentationBody = $wallpaperView.Substring(
    $queuedPresentationStart,
    $queuedPresentationEnd - $queuedPresentationStart)
if ($queuedPresentationBody -match 's_navigation_gesture_id\s*=') {
    throw 'Queued presentation rewinds the process-lifetime gesture id'
}
foreach ($identityTest in @(
    'test_failed_queued_presentation_retires_identity',
    'test_navigation_tuple_replay_and_uint32_wrap_are_fenced',
    'test_navigation_callback_compares_each_tuple_field',
    'test_terminal_callback_reentry_preserves_new_presentation'
)) {
    if (-not $wallpaperBindings.Contains($identityTest)) {
        throw "Task 3 View identity regression coverage missing: $identityTest"
    }
}
foreach ($compatibilityContract in @(
    'swipe_begin', 'transition_complete', 'transition_cancel'
)) {
    if (-not $wallpaperViewHeader.Contains($compatibilityContract)) {
        throw "Task 3 removed compatibility before the Controller switch: $compatibilityContract"
    }
}
foreach ($compatibilityContract in @(
    'wallpaper_runtime_move', 'wallpaper_runtime_transition'
)) {
    if (-not $wallpaperRuntimeHeader.Contains($compatibilityContract)) {
        throw "Task 3 removed compatibility before the Controller switch: $compatibilityContract"
    }
}
function Assert-Task4ControllerText {
    param([Parameter(Mandatory = $true)][string]$Source)

    foreach ($required in @(
            '.navigation_preview = navigation_preview',
            '.navigation_release = navigation_release',
            '.navigation_presentation_terminal = navigation_presentation_terminal',
            'active_commit_payload_valid',
            'WALLPAPER_NAVIGATION_QUEUE_CAPACITY',
            'wallpaper_controller_navigation_tick',
            'wallpaper_controller_navigation_snapshot',
            'wallpaper_navigation_session_closer_request_begin',
            'wallpaper_navigation_session_closer_request_end',
            'APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT',
            'APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS')) {
        if (-not $Source.Contains($required)) {
            throw "Task 4 Controller ownership seam missing: $required"
        }
    }
    foreach ($forbidden in @(
            ('wallpaper_runtime_' + 'move'),
            ('wallpaper_runtime_' + 'transition'),
            ('transition_' + 'complete'),
            ('transition_' + 'cancel'),
            'APP_UI_CMD_WALLPAPER_NEXT_PAGE',
            'APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE',
            'APP_UI_CMD_WALLPAPER_SELECT')) {
        if ($Source.Contains($forbidden)) {
            throw "Task 4 Controller retained a split navigation caller: $forbidden"
        }
    }
}

Assert-Task4ControllerText -Source $wallpaperController
$fallback = [regex]::Match(
    $wallpaperRuntime,
    '(?s)static void update_fallback\s*\([^)]*\)\s*\{(?<Body>.*?)\n\}')
if (-not $fallback.Success -or
    $fallback.Groups['Body'].Value -match
        '\b(?:post_select|APP_UI_CMD_WALLPAPER_(?:SELECT|NEXT_PAGE|PREVIOUS_PAGE))\b') {
    throw 'Runtime fallback still produces legacy navigation commands'
}
if ([regex]::Matches($wallpaperRuntime,
        'APP_UI_CMD_WALLPAPER_(?:NEXT_PAGE|PREVIOUS_PAGE)').Count -ne 2 -or
    [regex]::Matches($wallpaperRuntime,
        'APP_UI_CMD_WALLPAPER_SELECT').Count -ne 1) {
    throw 'Runtime legacy navigation symbols escaped the Task 5 compatibility allowlist'
}
if ($wallpaperController -match 'head->release_ms' -or
    $wallpaperController -match 'fifo_admitted_ms' -or
    $wallpaperController -notmatch 'navigation_clock_observe' -or
    $wallpaperController -notmatch
        'sizeof\(\(\(wallpaper_navigation_controller_private_t \*\)0\)->fifo\) == 1536U') {
    throw 'Controller queue deadline is not owned by one 64-bit monotonic clock'
}
$releaseStart = $wallpaperController.IndexOf(
    'static wallpaper_navigation_release_result_t navigation_release(')
$releaseEnd = $wallpaperController.IndexOf(
    'static bool navigation_begin_visit(', $releaseStart)
$releaseBody = $wallpaperController.Substring(
    $releaseStart, $releaseEnd - $releaseStart)
if ($releaseBody.IndexOf('navigation_trace_gesture(') -gt
        $releaseBody.LastIndexOf('navigation_trace_submit(') -or
    $wallpaperController -notmatch
        'EEBADGE_NAV_PROJECTION session=%" PRIu64') {
    throw 'Production trace does not establish gesture-before-submit session tuples'
}
foreach ($traceConstraint in @(
        'global FIFO submit order',
        'summary submitted profile',
        'summary queued profile',
        'non-monotonic process gesture sequence',
        'orphan projection')) {
    if (-not $traceParser.Contains($traceConstraint)) {
        throw "Trace parser constraint missing: $traceConstraint"
    }
}
foreach ($traceMutation in @(
        'session-tuple-mismatch',
        'submit-before-gesture',
        'global-fifo-reorder',
        'submitted-queued-profile',
        'multiple-consistent-summaries',
        'malformed-prefixed-line')) {
    if (-not $traceWorkflow.Contains($traceMutation)) {
        throw "Trace workflow mutation missing: $traceMutation"
    }
}
function Assert-ProductionModelRunner([string]$Source) {
    $runner=[regex]::Match($Source,
        '(?s)static void run_task4_navigation_production_model\s*\(void\)\s*\{(?<Body>.*?)\n\}')
    if(-not $runner.Success){throw 'Task 4 production model runner is missing'}
    foreach($required in @(
        'test_navigation_catalog_size_matrix_twenty_releases();',
        'test_navigation_capacity_thirty_three_and_rejects_thirty_four();',
        'test_navigation_deadline_and_uncertainty_matrix();',
        'test_navigation_preemption_invalidation_and_reentry_matrix();',
        'test_navigation_rebind_settlement_retry_lifecycle();',
        'test_navigation_rebind_destroy_only_retry_lifecycle();',
        'test_navigation_one_item_and_load_failure_rebound();',
        'test_navigation_rebind_promotes_committed_settle_and_next_preview();',
        'test_navigation_replacement_retires_post_retry_before_receipt();',
        'test_navigation_replacement_retires_uncertain_status_before_receipt();')) {
        if(-not $runner.Groups['Body'].Value.Contains($required)) {
            throw "Task 4 production model runner omitted: $required"
        }
    }
    $main=[regex]::Match($Source,'(?s)int main\s*\(void\)\s*\{(?<Body>.*)\}\s*#endif')
    if(-not $main.Success -or
       $main.Groups['Body'].Value -notmatch
           '(?m)^\s{4}run_task4_navigation_production_model\(\);\s*$' -or
       $main.Groups['Body'].Value -match
           '(?s)if\s*\(\s*false\s*\).*run_task4_navigation_production_model') {
        throw 'Task 4 production model runner is not unconditionally called'
    }
}
Assert-ProductionModelRunner $wallpaperBindings
$wrappedModel=$wallpaperBindings.Replace(
    '    run_task4_navigation_production_model();',
    '    if (false) { run_task4_navigation_production_model(); }')
$modelMutationRejected=$false
try { Assert-ProductionModelRunner $wrappedModel }
catch { $modelMutationRejected=$true }
if(-not $modelMutationRejected) {
    throw 'Task 4 model if(false) mutation escaped the architecture gate'
}
foreach($enabledRegression in @(
    'test_wallpaper_non_top_down_owns_delete();',
    'test_rebind_modal_settles_admitted_horizontal_move();',
    'test_wallpaper_full_cache_warms_before_input();',
    'test_wallpaper_layout_contract_is_round_safe();',
    'test_wallpaper_delete_second_tap_only_and_busy_suppression();',
    'test_wallpaper_empty_compiled_swipe_and_hold_routes();',
    'test_wallpaper_failed_selected_falls_forward_to_ready();',
    'test_wallpaper_carousel_initial_full_cache();',
    'test_carousel_release_and_fresh_visit_are_balanced();',
    'test_wallpaper_deferred_failed_selection_deletes_visible_fallback();',
    'test_navigation_new_visit_build_reclaims_commit();',
    'test_navigation_one_item_and_load_failure_rebound();',
    'test_navigation_rebind_settlement_retry_lifecycle();',
    'test_navigation_rebind_destroy_only_retry_lifecycle();')) {
    if($wallpaperBindings -notmatch ('(?m)^\s{4}'+[regex]::Escape($enabledRegression)+'\s*$')) {
        throw "Required enabled regression is not called: $enabledRegression"
    }
}
if($wallpaperBindings -notmatch 's_task4_legacy_dispositions\[\]' -or
   $wallpaperBindings -match 'task5_compat_test_fn_t' -or
   $wallpaperBindings -match 'if\s*\(\s*false\s*\)') {
    throw 'Legacy tests do not have explicit Task 4 dispositions'
}
$dispositions=[regex]::Matches($wallpaperBindings,
    '\{"[^"]+",(TASK4_LEGACY_TEST_(?:ENABLED|MIGRATED|TASK5_POSITIVE_DEPENDENCY)),"([^"]+)","([^"]+)"\},')
if($dispositions.Count-ne 41) {
    throw "Expected 41 truthful legacy test dispositions, found $($dispositions.Count)"
}
$expectedLegacyTests=@(
    'test_rebind_modal_closes_admitted_delete_reveal',
    'test_rebind_modal_closes_authoritatively_open_delete',
    'test_rebind_modal_closes_admitted_reveal_after_reverse_drag',
    'test_rebind_move_cancel_retries_then_waits_for_idle',
    'test_rebind_move_retry_preserves_select_posted',
    'test_rebind_move_retry_accepts_authoritative_idle',
    'test_rebind_delete_close_retries_and_rejects_late_revealed',
    'test_rebind_move_cancel_retry_exhaustion_aborts_request',
    'test_rebind_delete_close_retry_exhaustion_aborts_request',
    'test_rebind_settlement_retry_lifecycle_rejects_late_timer',
    'test_wallpaper_real_horizontal_cached_event_chain',
    'test_wallpaper_cached_drag_has_no_loader_calls',
    'test_wallpaper_real_horizontal_cancel_and_new_gesture',
    'test_wallpaper_real_one_item_and_load_failure_rebound',
    'test_wallpaper_horizontal_requires_ready_admitted_neighbor',
    'test_wallpaper_authoritative_mismatch_rebounds_fail_closed',
    'test_wallpaper_ready_authoritative_mismatch_rebinds_from_cache',
    'test_wallpaper_uncached_authoritative_identity_fails_closed',
    'test_wallpaper_cached_reverse_gesture_has_no_loader_calls',
    'test_wallpaper_commit_keeps_target_visible_until_select_ack',
    'test_wallpaper_interaction_fence_defers_latest_cache_state',
    'test_wallpaper_interaction_fence_preserves_delete_ack',
    'test_wallpaper_delete_pending_waits_for_real_settle',
    'test_new_visit_build_reclaims_swipe',
    'test_wallpaper_cancel_post_failure_retries_before_move_ack',
    'test_wallpaper_cancel_is_queued_before_task_snapshot',
    'test_wallpaper_commit_waits_for_task_snapshot',
    'test_wallpaper_ack_timeout_rebounds_silent_transition',
    'test_wallpaper_ack_timer_lifecycle_is_idempotent',
    'test_wallpaper_real_direction_reversal_rebounds',
    'test_wallpaper_task_runtime_direction_reversal_fence',
    'test_wallpaper_task_runtime_repeated_swipes_reopen',
    'test_wallpaper_task_runtime_press_during_commit_settle_reopens',
    'test_wallpaper_real_vertical_delete_and_pending_precedence',
    'test_wallpaper_drag_trailing_click_preserves_reveal',
    'test_wallpaper_carousel_initial_full_cache',
    'test_wallpaper_legacy_gesture_cannot_bypass_thresholds',
    'test_wallpaper_carousel_neighbor_complete_and_cancel',
    'test_wallpaper_carousel_repeated_wrap_stays_bounded',
    'test_carousel_release_and_fresh_visit_are_balanced',
    'test_wallpaper_deferred_failed_selection_deletes_visible_fallback')
$actualLegacyTests=@($dispositions|ForEach-Object{$_.Groups[2].Value})
if(@($actualLegacyTests|Select-Object -Unique).Count-ne 41 -or
   @(Compare-Object $expectedLegacyTests $actualLegacyTests).Count-ne 0) {
    throw 'Legacy dispositions are not a one-to-one mapping of the original 41 tests'
}
$requiredExactMigrations=@{
    'test_rebind_settlement_retry_lifecycle_rejects_late_timer'=
        'test_navigation_rebind_destroy_only_retry_lifecycle'
    'test_wallpaper_real_one_item_and_load_failure_rebound'=
        'test_navigation_one_item_and_load_failure_rebound'
}
foreach($legacy in $requiredExactMigrations.Keys) {
    $target=$requiredExactMigrations[$legacy]
    $mapping=@($dispositions|Where-Object{
        $_.Groups[2].Value-eq $legacy -and
        $_.Groups[1].Value-eq 'TASK4_LEGACY_TEST_MIGRATED' -and
        $_.Groups[3].Value-eq $target})
    if($mapping.Count-ne 1) {
        throw "Legacy test lacks exact production-coupled migration: $legacy -> $target"
    }
}
function Get-StaticVoidBody([string]$Name) {
    $body=[regex]::Match($wallpaperBindings,
        ('(?ms)^static\s+void\s+'+[regex]::Escape($Name)+
         '\s*\([^)]*\)\s*\{.*?^\}'))
    if($body.Success){return $body.Value}
    return ''
}
function Test-PositiveDeletedTokenDependency(
    [string]$Legacy,[string]$Token) {
    if($Token-notin @(
        'APP_UI_CMD_WALLPAPER_NEXT_PAGE',
        'APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE',
        'APP_UI_CMD_WALLPAPER_SELECT')) {
        return $false
    }
    $root=Get-StaticVoidBody $Legacy
    if([string]::IsNullOrEmpty($root)){return $false}
    $scopes=@($root)
    foreach($call in @([regex]::Matches($root,'\b([A-Za-z_]\w*)\s*\(')|
            ForEach-Object{$_.Groups[1].Value}|Select-Object -Unique)) {
        $helper=Get-StaticVoidBody $call
        if(-not [string]::IsNullOrEmpty($helper)){$scopes+=$helper}
    }
    $escaped=[regex]::Escape($Token)
    foreach($scope in $scopes) {
        if(-not $scope.Contains($Token)){continue}
        if($scope-match
            ('(?s)(?:s_command_counts\s*\[\s*'+$escaped+
             '\s*\]\s*(?:==|>=|>)\s*[1-9]\d*U|\.type\s*==\s*'+
             $escaped+'|assert_only_wallpaper_item_command\s*\(\s*'+
             $escaped+')')) {
            return $true
        }
        if($scope-match ('(?s)(?:\?|:)\s*'+$escaped+'\b') -and
           $scope-match
              's_command_counts\s*\[\s*move_type\s*\]\s*==\s*1U' -and
           $scope-match '\.type\s*==\s*move_type') {
            return $true
        }
    }
    return $false
}
foreach($disposition in $dispositions) {
    $kind=$disposition.Groups[1].Value
    $legacy=$disposition.Groups[2].Value
    $evidence=$disposition.Groups[3].Value
    if($kind-ne 'TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY') {
        if(($kind-eq 'TASK4_LEGACY_TEST_ENABLED') -ne ($legacy-eq $evidence)) {
            throw "Legacy disposition kind/evidence mismatch: $legacy -> $evidence"
        }
        if($wallpaperBindings -notmatch
            ('(?m)^\s{4}'+[regex]::Escape($evidence)+'\(\);\s*$')) {
            throw "Enabled/migrated legacy coverage is not called: $legacy -> $evidence"
        }
        continue
    }
    if(-not (Test-PositiveDeletedTokenDependency $legacy $evidence)) {
        throw "Task 5 disposition lacks an exact positive old-token dependency: $legacy -> $evidence"
    }
}
function Assert-TraceParserContract([string]$Source) {
    foreach($constraint in @(
        'unknown projection session',
        'projection precedes accepted',
        'invalid task chain',
        'summary applied bound',
        'local rejection/pending partition')) {
        if(-not $Source.Contains($constraint)) {
            throw "Trace parser semantic constraint missing: $constraint"
        }
    }
}
Assert-TraceParserContract $traceParser
$weakenedParser=$traceParser.Replace(
    'local rejection/pending partition','weakened partition')
$parserMutationRejected=$false
try { Assert-TraceParserContract $weakenedParser }
catch { $parserMutationRejected=$true }
if(-not $parserMutationRejected) {
    throw 'Weakened trace parser mutation escaped the architecture gate'
}
foreach($realTraceSeam in @(
    'EEBADGE_NAV_TRACE_CAPTURE_ONLY',
    'real-production-$Mode',
    'animation-first',
    'worker-first',
    'later-local-reject',
    'terminal-before-final-summary',
    'summary-presented-prefix',
    'duplicate-real-present',
    'applied-without-accepted',
    'task-rejected',
    'task-degraded')) {
    if(-not $traceWorkflow.Contains($realTraceSeam)) {
        throw "Real trace workflow seam missing: $realTraceSeam"
    }
}
$traceWorkflowOutput=& powershell.exe -NoProfile -ExecutionPolicy Bypass `
    -File $traceWorkflowPath
if($LASTEXITCODE-ne 0 -or
   ($traceWorkflowOutput -join "`n") -notmatch
       'EEBADGE_NAVIGATION_TRACE_PARSER_OK real=3 pass=7 mutations=23') {
    throw 'Architecture gate did not execute the real trace producer/parser mutations'
}
$preemptStart = $wallpaperController.IndexOf(
    'void wallpaper_controller_preempt_navigation(')
$preemptEnd = $wallpaperController.IndexOf(
    'bool wallpaper_controller_prepare_modal_preemption(', $preemptStart)
if ($preemptStart -lt 0 -or $preemptEnd -le $preemptStart) {
    throw 'Task 4 Controller preemption body is missing'
}
$preemptBody = $wallpaperController.Substring(
    $preemptStart, $preemptEnd - $preemptStart)
$suppress = $preemptBody.IndexOf('n->suppress_drain = true')
$rejectFifo = $preemptBody.IndexOf('reject_fifo_entries()')
$cancelPresentation = $preemptBody.IndexOf(
    'wallpaper_view_cancel_navigation_presentation(reason)')
$cancelInput = $preemptBody.IndexOf('wallpaper_view_cancel_input()')
if ($suppress -lt 0 -or $rejectFifo -lt 0 -or
    $cancelPresentation -lt 0 -or $cancelInput -lt 0 -or
    $suppress -gt $rejectFifo -or $rejectFifo -gt $cancelPresentation -or
    $cancelPresentation -gt $cancelInput) {
    throw 'Task 4 preemption can reentrantly drain a rejected FIFO descendant'
}
foreach ($mutatedController in @(
        $wallpaperController.Replace(
            '.navigation_release = navigation_release',
            '.navigation_release = NULL'),
        ($wallpaperController + "`nwallpaper_runtime_$('move')();"),
        ($wallpaperController + "`nAPP_UI_CMD_WALLPAPER_NEXT_PAGE;"))) {
    $rejected = $false
    try {
        Assert-Task4ControllerText -Source $mutatedController
    } catch {
        $rejected = $true
    }
    if (-not $rejected) {
        throw 'Task 4 Controller ownership mutation escaped the gate'
    }
}

$controllerRelative = 'apps/wallpaper/wallpaper_controller.c'
foreach ($commandType in @(
        'APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT',
        'APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS')) {
    $producers = @()
    $resolvedUiRoot = (Resolve-Path -LiteralPath (
        Join-Path $projectRoot 'components/ui')).Path.TrimEnd('\', '/')
    foreach ($sourceFile in Get-ChildItem -LiteralPath $resolvedUiRoot `
            -Recurse -File -Filter '*.c') {
        $source = Get-Content -Raw -LiteralPath $sourceFile.FullName
        if ($source.Contains($commandType)) {
            $relative = $sourceFile.FullName.Substring(
                $resolvedUiRoot.Length).TrimStart('\', '/').Replace('\', '/')
            $producers += $relative
        }
    }
    if ($producers.Count -ne 1 -or $producers[0] -ne $controllerRelative) {
        throw "Controller is not sole UI producer for $commandType`: $($producers -join ', ')"
    }
}

foreach ($modelTest in @(
        'test_navigation_two_contact_topological_orders',
        'test_navigation_catalog_size_matrix_twenty_releases',
        'test_navigation_capacity_thirty_three_and_rejects_thirty_four',
        'test_navigation_deadline_and_uncertainty_matrix',
        'test_navigation_preemption_invalidation_and_reentry_matrix')) {
    if (-not $wallpaperBindings.Contains($modelTest)) {
        throw "Task 4 production-coupled model coverage missing: $modelTest"
    }
}

Write-Output (
    'EEBADGE_WALLPAPER_SINGLE_OWNER_NAVIGATION_OK ' +
    'lane=8 fifo=durable owner=task atomic=reserve-first ' +
    'controller=serializer+sole-producer runtime=lookup-pure ' +
    'view=presentation-local+tuple-token-fenced compatibility=dormant ' +
    'ui_boundary=public')
