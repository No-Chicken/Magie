[CmdletBinding()]
param(
    [ValidateSet('all', 'main', 'legacy', 'architecture', 'workflow', 'porting', 'bsp', 'host')]
    [string]$Suite = 'all'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$patterns = switch ($Suite) {
    'architecture' { @('architecture/*.test.ps1') }
    'workflow' { @('workflow/*.test.ps1') }
    'porting' { @('porting/*.test.ps1') }
    'bsp' { @('bsp/*.test.ps1') }
    'host' { @('host/*.test.ps1') }
    default { @('*/*.test.ps1') }
}

$tests = @(
    foreach ($pattern in $patterns) {
        Get-ChildItem -Path (Join-Path $PSScriptRoot $pattern) -File |
            Sort-Object FullName
    }
)

if ($Suite -in @('all', 'main')) {
    # `all` certifies the current product; `main` is its explicit alias.
    # `legacy` selects remaining directory tests. Retired Launcher audits in
    # historical/*.historical.ps1 are explicitly unavailable and not discovered.
    $activeTests = @(
        'workflow/environment-contract.test.ps1',
        'workflow/build-contract.test.ps1',
        'workflow/device-safety.test.ps1',
        'workflow/profile-validation.test.ps1',
        'workflow/ota-flash-plan.test.ps1',
        'porting/i18n-generator.test.ps1',
        'integration/main-ui.test.ps1',
        'integration/eegf-bank.test.ps1',
        'integration/retained-business.test.ps1',
        'integration/eegf-conformance.test.ps1'
    )
    $tests = @($activeTests | ForEach-Object {
        Get-Item -LiteralPath (Join-Path $PSScriptRoot $_) -ErrorAction Stop
    })
}

if ($tests.Count -eq 0) {
    throw "No tests found for suite '$Suite'"
}

$failures = [Collections.Generic.List[string]]::new()
foreach ($test in $tests) {
    try {
        & $test.FullName
        Write-Output "PASS $($test.Name)"
    } catch {
        $failures.Add("$($test.Name): $($_.Exception.Message)")
        Write-Output "FAIL $($test.Name)"
    }
}

if ($failures.Count -gt 0) {
    throw "Test failures ($($failures.Count)):`n$($failures -join "`n")"
}

Write-Output "EEBADGE_TESTS_OK suite=$Suite count=$($tests.Count) failures=0"
