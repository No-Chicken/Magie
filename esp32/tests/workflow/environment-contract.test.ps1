Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $projectRoot 'tools/common.ps1')

$lock = Read-EEBadgeEnvironmentLock -ProjectRoot $projectRoot
if ($lock.schemaVersion -ne 1) {
    throw 'Unexpected environment lock schema'
}
if ($lock.target -cne 'esp32s3') {
    throw 'Environment target must be esp32s3'
}
if ($lock.espIdf.tag -cne 'v5.5.4' -or
    $lock.espIdf.tagObject -cne 'eebd1d67000d55fcf392711763de30bb3c8ddbcd' -or
    $lock.espIdf.commit -cne '735507283d5b2f9fb363a1901172dbd9e847945d') {
    throw 'ESP-IDF lock must distinguish the reviewed v5.5.4 tag object from its peeled commit'
}
if ($lock.espIdf.repository -cne 'git@github.com:espressif/esp-idf.git') {
    throw 'ESP-IDF repository must use the verified SSH transport'
}

$layout = Get-EEBadgeEnvironmentLayout -ProjectRoot $projectRoot
$rootFull = [IO.Path]::GetFullPath($projectRoot)
foreach ($property in @(
    'ToolchainRoot',
    'IdfPath',
    'IdfToolsPath',
    'BuildRoot',
    'ArtifactsRoot',
    'CacheRoot'
)) {
    $value = [IO.Path]::GetFullPath($layout.$property)
    if (-not $value.StartsWith(
            $rootFull + [IO.Path]::DirectorySeparatorChar,
            [StringComparison]::OrdinalIgnoreCase)) {
        throw "$property escapes the project root: $value"
    }
}
if (-not $layout.ToolchainRoot.EndsWith(
        [IO.Path]::Combine('esp32', '.toolchain'),
        [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Toolchain root must be esp32/.toolchain'
}

$outside = Join-Path ([IO.Path]::GetTempPath()) 'eebadge-outside'
$rejected = $false
try {
    Assert-EEBadgeWorkspacePath -ProjectRoot $projectRoot -Path $outside
} catch {
    $rejected = $true
}
if (-not $rejected) {
    throw 'Workspace path guard accepted an external path'
}

foreach ($scriptName in @(
    'bootstrap.ps1',
    'doctor.ps1',
    'build.ps1'
)) {
    $path = Join-Path $projectRoot "tools/$scriptName"
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Missing isolated environment workflow: $scriptName"
    }
    $text = [IO.File]::ReadAllText($path, [Text.Encoding]::UTF8)
    if (-not $text.Contains('Get-EEBadgeEnvironmentLayout')) {
        throw "$scriptName must use the project-local environment layout"
    }
    if ($scriptName -ceq 'bootstrap.ps1' -and
        -not $text.Contains('$lock.espIdf.repository')) {
        throw 'bootstrap.ps1 must consume the repository URL from the lock'
    }
    if ($scriptName -ceq 'bootstrap.ps1' -and
        (-not $text.Contains('--depth') -or
         -not $text.Contains('--shallow-submodules'))) {
        throw 'bootstrap.ps1 must shallow-clone the locked tag and its submodules'
    }
    if ($scriptName -ceq 'bootstrap.ps1' -and
        (-not $text.Contains('$lock.espIdf.tagObject') -or
         -not $text.Contains('refs/tags/$($lock.espIdf.tag)'))) {
        throw 'bootstrap.ps1 must verify both the annotated tag object and peeled source commit'
    }
}

Write-Output 'EEBADGE_ENVIRONMENT_CONTRACT_OK isolated=1 target=esp32s3'
