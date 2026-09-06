Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path $PSScriptRoot 'architecture-gate.psm1') -Force

foreach ($allowed in @(
    'codex/integrate-main-dev-hybrid',
    'feature/eebadge-firmware-port',
    'fix/weather-swipe',
    'docs/firmware-architecture',
    'refactor/app-events'
)) {
    $violations = @(Test-EEBadgeBranchName -BranchName $allowed)
    if ($violations.Count -ne 0) {
        throw "Allowed branch rejected: $allowed"
    }
}

foreach ($forbidden in @(
    'codex/eebadge-port',
    'feature/agent-weather',
    'agents/pomodoro',
    'fix/CODEX-launcher'
)) {
    $violations = @(Test-EEBadgeBranchName -BranchName $forbidden)
    if ($violations.Count -ne 1 -or
        $violations[0].Code -cne 'BRANCH_AUTOMATION_IDENTITY') {
        throw "Forbidden branch was not rejected with the expected code: $forbidden"
    }
}

$current = (& git -C (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) `
    branch --show-current).Trim()
$currentViolations = @(Test-EEBadgeBranchName -BranchName $current)
if ($currentViolations.Count -ne 0) {
    throw "Current branch violates policy: $current"
}

Write-Output 'EEBADGE_BRANCH_POLICY_OK'
