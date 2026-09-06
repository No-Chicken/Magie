[CmdletBinding()]
param(
    [switch]$ForceInstall
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')

$projectRoot = Get-EEBadgeProjectRoot
$lock = Read-EEBadgeEnvironmentLock -ProjectRoot $projectRoot
$layout = Get-EEBadgeEnvironmentLayout -ProjectRoot $projectRoot

foreach ($path in @(
    $layout.ToolchainRoot,
    $layout.IdfToolsPath,
    $layout.CacheRoot,
    $layout.ArtifactsRoot
)) {
    New-EEBadgeWorkspaceDirectory -ProjectRoot $projectRoot -Path $path |
        Out-Null
}

if (-not (Test-Path -LiteralPath $layout.IdfPath -PathType Container)) {
    $staging = "$($layout.IdfPath).bootstrap-$([Guid]::NewGuid().ToString('N'))"
    Assert-EEBadgeWorkspacePath -ProjectRoot $projectRoot -Path $staging |
        Out-Null
    try {
        $env:GIT_SSH_COMMAND = 'ssh -o BatchMode=yes -o ConnectTimeout=30 -o StrictHostKeyChecking=accept-new'
        Invoke-EEBadgeExternal -Name 'ESP-IDF clone' -Command {
            & git -c 'url.git@github.com:.insteadOf=https://github.com/' `
                clone --recursive --single-branch --depth 1 `
                --shallow-submodules --branch $lock.espIdf.tag `
                $lock.espIdf.repository $staging
        }
        $tagRef = "refs/tags/$($lock.espIdf.tag)"
        $tagObject = (& git -C $staging rev-parse $tagRef).Trim()
        if ($LASTEXITCODE -ne 0 -or
            $tagObject -cne [string]$lock.espIdf.tagObject) {
            throw "Cloned ESP-IDF tag object does not match environment.lock.json: $tagObject"
        }
        $head = (& git -C $staging rev-parse "$tagRef^{}").Trim()
        if ($LASTEXITCODE -ne 0 -or $head -cne [string]$lock.espIdf.commit) {
            throw "Cloned ESP-IDF commit does not match environment.lock.json: $head"
        }
        Move-Item -LiteralPath $staging -Destination $layout.IdfPath
    } finally {
        if (Test-Path -LiteralPath $staging) {
            Assert-EEBadgeWorkspacePath `
                -ProjectRoot $projectRoot -Path $staging | Out-Null
            Remove-Item -LiteralPath $staging -Recurse -Force
        }
    }
}

Assert-EEBadgeIdfCheckout -Lock $lock -Layout $layout
$pythonEnvironments = Join-Path $layout.IdfToolsPath 'python_env'
$installed = @(
    Get-ChildItem -LiteralPath $pythonEnvironments -Directory `
        -Filter 'idf5.5_py*' -ErrorAction SilentlyContinue
).Count -gt 0
if ($ForceInstall -or -not $installed) {
    $env:IDF_TOOLS_PATH = $layout.IdfToolsPath
    Invoke-EEBadgeExternal -Name 'ESP-IDF tool install' -Command {
        & (Join-Path $layout.IdfPath 'install.ps1') $lock.target
    }
}

Enter-EEBadgeIdfEnvironment -ProjectRoot $projectRoot `
    -Lock $lock -Layout $layout
$idfVersion = (& python (Join-Path $layout.IdfPath 'tools/idf.py') --version)
if ($LASTEXITCODE -ne 0) {
    throw 'Could not run project-local idf.py'
}

Write-Output "EEBADGE_BOOTSTRAP_OK target=$($lock.target) idf=$($idfVersion.Trim())"
