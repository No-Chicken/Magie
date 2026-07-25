Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$appCmakePath = Join-Path $projectRoot 'components/app/CMakeLists.txt'
$providerRoot = Join-Path $projectRoot 'components/app/providers/random/weather'
$adapterPath = Join-Path $providerRoot 'weather_random_esp32.c'

$hardwareIncludes = @(
    Get-ChildItem -LiteralPath $providerRoot -File -Include '*.c', '*.h' |
        Where-Object {
            (Get-Content -Raw -LiteralPath $_.FullName) -match
                '(?m)^\s*#\s*include\s*[<"]esp_random\.h[>"]'
        }
)
if ($hardwareIncludes.Count -ne 1 -or
    $hardwareIncludes[0].FullName -ine $adapterPath) {
    throw 'esp_random.h must be isolated to weather_random_esp32.c'
}

$appCmake = Get-Content -Raw -LiteralPath $appCmakePath
$privateRequirements = [regex]::Match(
    $appCmake, '(?s)\bPRIV_REQUIRES\s+(?<dependencies>[^)]*)\)')
if (-not $privateRequirements.Success -or
    'esp_hw_support' -notin @(
        $privateRequirements.Groups['dependencies'].Value -split '\s+' |
            Where-Object { -not [string]::IsNullOrWhiteSpace($_) }
    )) {
    throw (
        'app must directly PRIV_REQUIRES esp_hw_support for esp_random.h')
}

Write-Output 'EEBADGE_RANDOM_PROVIDER_DEPENDENCY_OK owner=esp_hw_support private=1'
