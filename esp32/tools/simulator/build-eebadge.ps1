param(
    [ValidateSet('Release','Debug')][string]$Config='Release',
    [switch]$NoRun,
    [switch]$Capture,
    [ValidateSet('zh','en','ja','ko')][string]$Language='zh',
    [ValidateSet('home','settings','language')][string]$StartPage='home'
)
$ErrorActionPreference='Stop'
$env:PYTHONUTF8='1'
$sourceTools='__EEBADGE_TOOLS__'
$repoRoot=[IO.Path]::GetFullPath((Join-Path $sourceTools '..\..'))
$generator=Join-Path $repoRoot 'components\ui\i18n\gen_i18n.py'
& python $generator (Join-Path $repoRoot 'components\ui\i18n\strings.csv') (Join-Path $repoRoot 'components\ui\common')
if($LASTEXITCODE -ne 0) { throw 'UI translation generation failed.' }
& (Join-Path $PSScriptRoot 'build.ps1') -Config $Config -NoRun
if($LASTEXITCODE -ne 0) { throw 'Simulator build failed.' }
$exe=Join-Path $PSScriptRoot "Output\Binaries\$Config\x64\LvglWindowsSimulator.exe"
if($Capture) {
    $output=Join-Path $PSScriptRoot "Output\Screenshots\$Language"
    New-Item -ItemType Directory -Force -Path $output | Out-Null
    & $exe --capture-dir $output --language $Language
    if($LASTEXITCODE -ne 0) { throw 'Simulator capture/navigation check failed.' }
    Add-Type -AssemblyName System.Drawing
    foreach($bmp in Get-ChildItem -LiteralPath $output -Filter '*.bmp') {
        $picture=[Drawing.Image]::FromFile($bmp.FullName)
        try { $picture.Save([IO.Path]::ChangeExtension($bmp.FullName,'.png'),[Drawing.Imaging.ImageFormat]::Png) }
        finally { $picture.Dispose() }
    }
    Write-Host "Screenshots: $output"
} elseif(-not $NoRun) { & $exe --language $Language --page $StartPage }
