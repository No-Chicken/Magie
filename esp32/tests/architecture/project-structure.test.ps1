Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path $PSScriptRoot 'architecture-gate.psm1') -Force

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$violations = @(Test-EEBadgeProjectStructure -ProjectRoot $projectRoot)
if ($violations.Count -ne 0) {
    throw "Project structure violations: $($violations.Code -join ', ')"
}

foreach ($legacy in @('Core', 'BSP', 'Middlewares', 'User', 'power_pico')) {
    $fixture = Join-Path ([IO.Path]::GetTempPath()) (
        'eebadge-structure-' + [Guid]::NewGuid().ToString('N'))
    try {
        foreach ($required in @(
            'main',
            'components/app',
            'components/ui',
            'components/app_events',
            'components/bsp_eebadge',
            'components/esp_lcd_touch_cst9217'
        )) {
            New-Item -ItemType Directory -Path (Join-Path $fixture $required) `
                -Force | Out-Null
        }
        New-Item -ItemType Directory -Path (Join-Path $fixture $legacy) -Force |
            Out-Null
        $fixtureViolations = @(
            Test-EEBadgeProjectStructure -ProjectRoot $fixture)
        if ($fixtureViolations.Code -cnotcontains 'LEGACY_TOP_LEVEL_STRUCTURE') {
            throw "Legacy directory was not rejected: $legacy"
        }
    } finally {
        $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
        $fixtureFull = [IO.Path]::GetFullPath($fixture)
        if ($fixtureFull.StartsWith(
                $tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
            (Test-Path -LiteralPath $fixtureFull)) {
            Remove-Item -LiteralPath $fixtureFull -Recurse -Force
        }
    }
}

Write-Output 'EEBADGE_PROJECT_STRUCTURE_OK legacy_paths=0'
