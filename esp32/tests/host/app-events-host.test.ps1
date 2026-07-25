Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$sourceRoot = Join-Path $projectRoot 'tests/host'
$buildRoot = Join-Path $projectRoot '.cache/host-tests/app-events'

function Test-OwnedPointer {
    param([Parameter(Mandatory = $true)][string]$Text)
    return $Text -match '(?m)\b[A-Za-z_][A-Za-z0-9_]*\s*\*+\s*[A-Za-z_][A-Za-z0-9_]*\s*;'
}

$eventHeaders = @(
    (Join-Path $projectRoot 'components/app_events/include/eebadge/events/ui_state.h'),
    (Join-Path $projectRoot 'components/app_events/include/eebadge/events/ui_command.h')
)
foreach ($header in $eventHeaders) {
    if (Test-OwnedPointer -Text (Get-Content -Raw -LiteralPath $header)) {
        throw "Typed event value contains a bare owned pointer: $header"
    }
}
if (-not (Test-OwnedPointer -Text 'typedef struct { void *owned; } bad_t;')) {
    throw 'Owned-pointer contract checker did not reject its adversarial fixture'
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

$executable = Join-Path $buildRoot 'app_events_test.exe'
& $executable
if ($LASTEXITCODE -ne 0) {
    throw "Host test failed with exit code $LASTEXITCODE"
}
