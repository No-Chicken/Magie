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
    $outsideHelper = $Source.Remove($helper.Index, $helper.Length)
    foreach ($type in @(
            'APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN',
            'APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END',
            'APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT',
            'APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS')) {
        if ($outsideHelper -match "\b$type\b") {
            $violations += "dedicated type routed outside classifier: $type"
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
$mutatedSinkRouter = $router + "`nAPP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT`n"
if (@(Get-NavigationRouterViolations -Source $mutatedSinkRouter).Count -eq 0) {
    throw 'Navigation router architecture gate survived sink-route mutation'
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
            ('APP_UI_CMD_WALLPAPER_' + 'NEXT_PAGE'),
            ('APP_UI_CMD_WALLPAPER_' + 'PREVIOUS_PAGE'),
            ('APP_UI_CMD_WALLPAPER_' + 'SELECT'))) {
        if ($Source.Contains($forbidden)) {
            throw "Task 4 Controller retained a split navigation caller: $forbidden"
        }
    }
}

Assert-Task4ControllerText -Source $wallpaperController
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
        ($wallpaperController +
            "`nAPP_UI_CMD_WALLPAPER_$('NEXT_PAGE');"))) {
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

$retired = @(
    ('APP_UI_CMD_WALLPAPER_' + 'NEXT_PAGE'),
    ('APP_UI_CMD_WALLPAPER_' + 'PREVIOUS_PAGE'),
    ('APP_UI_CMD_WALLPAPER_' + 'SELECT'),
    ('WALLPAPER_TRANSACTION_' + 'MOVE_PENDING'),
    ('WALLPAPER_TRANSACTION_' + 'ACKNOWLEDGED'),
    ('WALLPAPER_TRANSACTION_' + 'SELECT_POSTED'),
    ('WALLPAPER_TRANSACTION_' + 'CANCEL_PENDING'),
    ('WALLPAPER_TRANSACTION_' + 'CANCEL_POSTED'),
    ('wallpaper_runtime_' + 'move'),
    ('wallpaper_runtime_' + 'transition'),
    ('transition_' + 'complete'),
    ('transition_' + 'cancel'),
    ('target_' + 'selected')
)
function Assert-NoRetiredToken([string]$Text, [string]$Path) {
    foreach ($token in $retired) {
        if ($Text.Contains($token)) { throw "Retired token '$token' in $Path" }
    }
}
function Test-RetiredTextFilePath([string]$Path) {
    $normalized = $Path.Replace('\', '/')
    foreach ($excludedSegment in @(
            '/.cache/', '/build/', '/build-', '/__pycache__/',
            '/managed_components/', '/generated/', '/out/', '/dist/')) {
        if ($normalized.Contains($excludedSegment)) {
            return $false
        }
    }
    $name = [IO.Path]::GetFileName($Path)
    if ($name -in @(
            'CMakeLists.txt', 'Kconfig', 'Kconfig.projbuild',
            'sdkconfig.defaults', 'LICENSE')) {
        return $true
    }
    return [IO.Path]::GetExtension($Path).ToLowerInvariant() -in @(
        '.c', '.h', '.cc', '.cpp', '.cxx', '.hpp',
        '.ps1', '.psm1', '.py', '.cmake', '.txt', '.md',
        '.yml', '.yaml', '.json', '.toml', '.sh', '.csv',
        '.ini', '.cfg', '.conf', '.xml')
}
foreach ($excludedFixture in @(
        'root\.cache\mutation.py',
        'root/build/mutation.psm1',
        'root/generated/CMakeLists.txt',
        'root/out/mutation.c',
        'root/dist/mutation.yaml')) {
    if (Test-RetiredTextFilePath -Path $excludedFixture) {
        throw "Retired-token scanner admitted generated/cache fixture: $excludedFixture"
    }
}
Assert-NoRetiredToken -Text "clean`n" -Path '<clean-control>'
$mutationRejects = 0
foreach ($token in $retired) {
    $rejected = $false
    try {
        Assert-NoRetiredToken -Text ("clean`n" + $token) -Path '<mutation>'
    } catch {
        if (-not $_.Exception.Message.Contains($token)) { throw }
        $rejected = $true
    }
    if (-not $rejected) { throw "Mutation was not rejected: $token" }
    ++$mutationRejects
}
if ($mutationRejects -ne $retired.Count) {
    throw "Mutation rejection count $mutationRejects != $($retired.Count)"
}
$representativeMutations = @(
    @('mutation.c', '<mutation.c>'),
    @('mutation.h', '<mutation.h>'),
    @('mutation.ps1', '<mutation.ps1>'),
    @('mutation.psm1', '<mutation.psm1>'),
    @('mutation.py', '<mutation.py>'),
    @('CMakeLists.txt', '<mutation.CMakeLists.txt>'))
$representativeMutationRejects = 0
foreach ($fixture in $representativeMutations) {
    if (-not (Test-RetiredTextFilePath -Path $fixture[0])) {
        throw "Retired-token scanner skipped representative text: $($fixture[0])"
    }
    $rejected = $false
    try {
        Assert-NoRetiredToken -Text ("clean`n" + $retired[0]) `
            -Path $fixture[1]
    } catch {
        if (-not $_.Exception.Message.Contains($retired[0])) { throw }
        $rejected = $true
    }
    if (-not $rejected) {
        throw "Representative mutation was not rejected: $($fixture[1])"
    }
    ++$representativeMutationRejects
}
if ($representativeMutationRejects -ne $representativeMutations.Count) {
    throw 'Representative retired-token mutation coverage is incomplete'
}
$activeDocs = @(
    (Join-Path $projectRoot 'README.md'),
    (Join-Path $projectRoot 'components/ui/README.md'),
    (Join-Path $projectRoot '../docs/architecture/firmware-architecture.md'),
    (Join-Path $projectRoot '../docs/handover/2026-08-11-main-dev-hybrid-integration.md'))
$scanFiles = @(
    Get-ChildItem -Path @(
        (Join-Path $projectRoot 'components'),
        (Join-Path $projectRoot 'tests')) -Recurse -File |
        Where-Object {
            Test-RetiredTextFilePath -Path $_.FullName
        }
    Get-Item -LiteralPath $activeDocs
)
foreach ($file in $scanFiles) {
    Assert-NoRetiredToken -Text (
        Get-Content -Raw -LiteralPath $file.FullName) -Path $file.FullName
}
foreach ($doc in $activeDocs) {
    if ((Get-Content -Raw -LiteralPath $doc) -notmatch
            '2026-08-16-wallpaper-single-owner-navigation-design\.md') {
        throw "Active navigation doc does not cite the final design: $doc"
    }
}
if ($wallpaperRuntimeHeader -notmatch 'wallpaper_runtime_resolve_neighbor' -or
    $wallpaperRuntimeHeader -notmatch 'wallpaper_runtime_resolve_item' -or
    $wallpaperController -notmatch 'APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT' -or
    @(Get-NavigationRouterViolations -Source $router).Count -ne 0) {
    throw 'single-owner producer/lookup contract regressed'
}

Write-Output (
    'EEBADGE_WALLPAPER_SINGLE_OWNER_NAVIGATION_OK ' +
    'lane=8 fifo=durable owner=task atomic=reserve-first ' +
    'controller=serializer+sole-producer runtime=lookup-pure ' +
    'view=presentation-local+tuple-token-fenced compatibility=removed ' +
    'ui_boundary=public')
