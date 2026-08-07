Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$generator = Join-Path $projectRoot 'components/ui/i18n/gen_i18n.py'
$python = (Get-Command python -ErrorAction Stop).Source

function Invoke-I18nGenerator {
    param(
        [Parameter(Mandatory = $true)][string]$CsvPath,
        [Parameter(Mandatory = $true)][string]$OutputDirectory
    )

    & $python $generator $CsvPath $OutputDirectory
    if ($LASTEXITCODE -ne 0) {
        throw "i18n generator failed with exit code $LASTEXITCODE"
    }
}

function Get-RawFileState {
    param([Parameter(Mandatory = $true)][string]$Path)

    $bytes = [IO.File]::ReadAllBytes($Path)
    [pscustomobject]@{
        Bytes = $bytes
        Hash = (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash
        LastWriteTicks = [IO.File]::GetLastWriteTimeUtc($Path).Ticks
    }
}

function Assert-RawFileStateUnchanged {
    param(
        [Parameter(Mandatory = $true)]$Expected,
        [Parameter(Mandatory = $true)][string]$Path
    )

    $actual = Get-RawFileState -Path $Path
    if ($actual.Hash -cne $Expected.Hash) {
        throw "Generator rewrote logically identical CRLF output: $Path"
    }
    if ($actual.LastWriteTicks -ne $Expected.LastWriteTicks) {
        throw "Generator changed the mtime of logically identical output: $Path"
    }
}

$sandbox = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-i18n-generator-' + [Guid]::NewGuid().ToString('N'))
[void](New-Item -ItemType Directory -Path $sandbox)
try {
    $csvPath = Join-Path $sandbox 'strings.csv'
    $outputDirectory = Join-Path $sandbox 'out'
    [IO.File]::WriteAllText(
        $csvPath,
        "key,english`nHELLO,Hello`n",
        [Text.UTF8Encoding]::new($false))
    Invoke-I18nGenerator -CsvPath $csvPath -OutputDirectory $outputDirectory

    $outputs = @(
        (Join-Path $outputDirectory 'lv_i18n.h')
        (Join-Path $outputDirectory 'lv_i18n.c')
    )
    $expected = @{}
    $sentinelTime = [DateTime]::UtcNow.AddMinutes(-5)
    foreach ($output in $outputs) {
        $logicalText = [IO.File]::ReadAllText(
            $output, [Text.UTF8Encoding]::new($false))
        $crlfText = [regex]::Replace($logicalText, "`r?`n", "`r`n")
        [IO.File]::WriteAllText(
            $output, $crlfText, [Text.UTF8Encoding]::new($false))
        [IO.File]::SetLastWriteTimeUtc($output, $sentinelTime)
        $expected[$output] = Get-RawFileState -Path $output
    }

    Invoke-I18nGenerator -CsvPath $csvPath -OutputDirectory $outputDirectory
    foreach ($output in $outputs) {
        Assert-RawFileStateUnchanged -Expected $expected[$output] -Path $output
    }

    [IO.File]::WriteAllText(
        $csvPath,
        "key,english`nHELLO,Hello updated`nNEW_LABEL,New label`n",
        [Text.UTF8Encoding]::new($false))
    Invoke-I18nGenerator -CsvPath $csvPath -OutputDirectory $outputDirectory
    foreach ($output in $outputs) {
        $actual = Get-RawFileState -Path $output
        if ($actual.Hash -ceq $expected[$output].Hash) {
            throw "Generator did not rewrite semantic CSV change: $output"
        }
        if ($actual.LastWriteTicks -le $expected[$output].LastWriteTicks) {
            throw "Generator did not update mtime for semantic CSV change: $output"
        }
    }
    $header = [IO.File]::ReadAllText(
        (Join-Path $outputDirectory 'lv_i18n.h'), [Text.UTF8Encoding]::new($false))
    if (-not $header.Contains('LV_I18N_NEW_LABEL')) {
        throw 'Generator did not emit semantic CSV change into the header'
    }
} finally {
    Remove-Item -LiteralPath $sandbox -Recurse -Force
}

Write-Output 'EEBADGE_I18N_GENERATOR_OK no_rewrite=crlf_equivalent rewrite=semantic_change'
