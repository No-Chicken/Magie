Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$espRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$repoRoot = [IO.Path]::GetFullPath((Join-Path $espRoot '..'))

function Read-Utf8File {
    param([Parameter(Mandatory = $true)][string]$Path)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "Missing Wallpaper rebind contract artifact: $Path"
    }
    [IO.File]::ReadAllText($Path, [Text.Encoding]::UTF8)
}

function Assert-Contains {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$Needle,
        [Parameter(Mandatory = $true)][string]$Message
    )
    if (-not $Text.Contains($Needle)) { throw $Message }
}

function Assert-Matches {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$Pattern,
        [Parameter(Mandatory = $true)][string]$Message
    )
    if ($Text -notmatch $Pattern) { throw $Message }
}

function Get-DefineValue {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$Name
    )
    $match = [regex]::Match(
        $Text, "(?m)^\s*#define\s+$([regex]::Escape($Name))\s+([^\s/]+)")
    if (-not $match.Success) { throw "Missing firmware define: $Name" }
    $match.Groups[1].Value.TrimEnd('U', 'u', 'L', 'l')
}

function Get-EnumValues {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$TypeName,
        [Parameter(Mandatory = $true)][string]$Prefix
    )
    $match = [regex]::Match(
        $Text,
        "(?s)typedef\s+enum\s*\{(?<body>.*?)\}\s*$([regex]::Escape($TypeName))\s*;")
    if (-not $match.Success) { throw "Missing firmware enum: $TypeName" }
    $values = [ordered]@{}
    foreach ($entry in [regex]::Matches(
            $match.Groups['body'].Value,
            "(?m)^\s*($([regex]::Escape($Prefix))[A-Z0-9_]+)\s*=\s*(0x[0-9a-fA-F]+|[0-9]+)\s*,")) {
        $wireValue = $entry.Groups[2].Value
        $values[$entry.Groups[1].Value] = if ($wireValue.StartsWith('0x')) {
            [Convert]::ToUInt32($wireValue.Substring(2), 16)
        } else {
            [Convert]::ToUInt32($wireValue, 10)
        }
    }
    if ($values.Count -eq 0) { throw "Empty firmware enum: $TypeName" }
    $values
}

function Get-MarkdownRows {
    param([Parameter(Mandatory = $true)][string]$Text)
    $rows = [Collections.Generic.List[object]]::new()
    foreach ($line in ($Text -split "`r?`n")) {
        $trimmed = $line.Trim()
        if (-not ($trimmed.StartsWith('|') -and $trimmed.EndsWith('|'))) {
            continue
        }
        $cells = @(
            $trimmed.Trim('|').Split('|') |
                ForEach-Object { $_.Trim().Replace('`', '') })
        if ($cells.Count -gt 1 -and
            -not (($cells | ForEach-Object { $_ -match '^:?-{3,}:?$' }) -notcontains $false)) {
            $rows.Add($cells)
        }
    }
    @($rows)
}

function Assert-MarkdownRow {
    param(
        [Parameter(Mandatory = $true)][object[]]$Rows,
        [Parameter(Mandatory = $true)][string[]]$Cells,
        [Parameter(Mandatory = $true)][string]$Message
    )
    foreach ($row in $Rows) {
        if ($row.Count -ne $Cells.Count) { continue }
        $same = $true
        for ($index = 0; $index -lt $Cells.Count; $index++) {
            if ($row[$index] -cne $Cells[$index]) { $same = $false; break }
        }
        if ($same) { return }
    }
    throw $Message
}

function Get-MarkdownSection {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$StartHeading,
        [Parameter(Mandatory = $true)][string]$EndHeading
    )
    $start = $Text.IndexOf($StartHeading, [StringComparison]::Ordinal)
    $end = $Text.IndexOf($EndHeading, $start + $StartHeading.Length,
        [StringComparison]::Ordinal)
    if ($start -lt 0 -or $end -le $start) {
        throw "Missing Markdown section boundary: $StartHeading -> $EndHeading"
    }
    $Text.Substring($start, $end - $start)
}

function Assert-ExactFrameTable {
    param(
        [Parameter(Mandatory = $true)][string]$Section,
        [Parameter(Mandatory = $true)][object[]]$ExpectedRows,
        [Parameter(Mandatory = $true)][int]$FrameBytes,
        [Parameter(Mandatory = $true)][string]$Name,
        [switch]$SkipAdversarial
    )
    $tableRows = @(Get-MarkdownRows $Section | Where-Object {
            $_.Count -eq 4 })
    if ($tableRows.Count -ne $ExpectedRows.Count + 1 -or
        $tableRows[0][0] -cne 'Offset' -or
        $tableRows[0][1] -cne 'Size' -or
        $tableRows[0][2] -cne 'Field' -or
        $tableRows[0][3] -cne 'Value / rule') {
        throw "$Name table contains an extra/missing field row or wrong header"
    }
    $fieldRows = @($tableRows[1..($tableRows.Count - 1)])
    if ($fieldRows.Count -ne $ExpectedRows.Count) {
        throw "$Name field count changed: expected=$($ExpectedRows.Count) actual=$($fieldRows.Count)"
    }
    $nextOffset = 0
    for ($index = 0; $index -lt $ExpectedRows.Count; $index++) {
        $actual = $fieldRows[$index]
        $expected = $ExpectedRows[$index]
        for ($cell = 0; $cell -lt 4; $cell++) {
            if ($actual[$cell] -cne $expected[$cell]) {
                throw "$Name field set changed at row $index cell $cell"
            }
        }
        $offset = [int]$actual[0]
        $size = [int]$actual[1]
        if ($offset -ne $nextOffset -or $size -le 0 -or
            $offset + $size -gt $FrameBytes) {
            throw "$Name field overlap/gap/range violation at offset $offset"
        }
        if ($actual[2] -match '(?i)passkey') {
            throw "$Name must not contain a passkey field"
        }
        $nextOffset = $offset + $size
    }
    if ($nextOffset -ne $FrameBytes) {
        throw "$Name fields do not cover exactly $FrameBytes bytes"
    }

    if ($SkipAdversarial) { return }
    foreach ($mutation in @('extra', 'overlap', 'passkey')) {
        $mutated = [Collections.Generic.List[object]]::new()
        foreach ($row in $ExpectedRows) { $mutated.Add(@($row)) }
        if ($mutation -ceq 'extra') {
            $mutated.Add(@("$FrameBytes", '1', 'reserved', '0'))
        } elseif ($mutation -ceq 'overlap') {
            $mutated[1] = @('0', $mutated[1][1], $mutated[1][2], $mutated[1][3])
        } else {
            $mutated[0] = @(
                $mutated[0][0], $mutated[0][1], 'passkey', $mutated[0][3])
        }
        $fixture = [Text.StringBuilder]::new()
        [void]$fixture.AppendLine('| Offset | Size | Field | Value / rule |')
        [void]$fixture.AppendLine('| ---: | ---: | --- | --- |')
        foreach ($row in $mutated) {
            [void]$fixture.AppendLine("| $($row -join ' | ') |")
        }
        $rejected = $false
        try {
            Assert-ExactFrameTable $fixture.ToString() $ExpectedRows `
                $FrameBytes "$Name-$mutation" -SkipAdversarial
        } catch { $rejected = $true }
        if (-not $rejected) {
            throw "$Name adversarial table mutation accepted: $mutation"
        }
    }
}

function Get-Crc32IsoHdlc {
    param([Parameter(Mandatory = $true)][byte[]]$Bytes)
    [uint32]$crc = [uint32]::MaxValue
    foreach ($value in $Bytes) {
        $crc = $crc -bxor [uint32]$value
        for ($bit = 0; $bit -lt 8; $bit++) {
            if (($crc -band [uint32]1) -ne [uint32]0) {
                $polynomial = [uint32]::Parse(
                    'edb88320', [Globalization.NumberStyles]::HexNumber)
                $crc = ($crc -shr 1) -bxor $polynomial
            } else {
                $crc = $crc -shr 1
            }
        }
    }
    [uint32]((-bnot $crc) -band [uint32]::MaxValue)
}

function Convert-HexBytes {
    param([Parameter(Mandatory = $true)][string]$Hex)
    $compact = $Hex -replace '[^0-9a-fA-F]', ''
    if (($compact.Length % 2) -ne 0) { throw "Odd-length hex vector: $Hex" }
    [byte[]]@(
        for ($index = 0; $index -lt $compact.Length; $index += 2) {
            [Convert]::ToByte($compact.Substring($index, 2), 16)
        })
}

function Assert-NoContradictoryRebindText {
    param([Parameter(Mandatory = $true)][string]$Text)
    $forbidden = @(
        '(?i)opening Wallpaper alone (?:shows|displays|opens|generates) (?:a )?(?:code|passkey|pairing pane)',
        '(?i)(?:timeout|failure) (?:removes|deletes|replaces|clears) (?:the )?(?:old |previous )?Owner',
        '(?i)passkey (?:is|will be) (?:sent|returned|included|exposed) (?:over|through|in) GATT',
        '(?i)BUSY (?:extends|restarts|reassigns) (?:the )?(?:window|deadline)',
        "(?i)(?:a |every )?valid REQUEST/CANCEL decision echoes (?:that|the|its) request'?s nonce"
    )
    foreach ($pattern in $forbidden) {
        if ($Text -match $pattern) {
            throw "Contradictory Wallpaper rebind documentation: $($matches[0])"
        }
    }
}

function Get-CFunctionText {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$Name
    )
    $signature = [regex]::Match(
        $Text, "(?m)^.*\b$([regex]::Escape($Name))\s*\(")
    if (-not $signature.Success) { throw "Missing C function: $Name" }
    $open = $Text.IndexOf('{', $signature.Index + $signature.Length)
    if ($open -lt 0) { throw "Missing C function body: $Name" }
    $depth = 0
    for ($index = $open; $index -lt $Text.Length; $index++) {
        if ($Text[$index] -ceq '{') { ++$depth }
        if ($Text[$index] -ceq '}') {
            --$depth
            if ($depth -eq 0) {
                return $Text.Substring(
                    $signature.Index, $index - $signature.Index + 1)
            }
        }
    }
    throw "Unterminated C function body: $Name"
}

function Assert-OrderedNeedles {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string[]]$Needles,
        [Parameter(Mandatory = $true)][string]$Name
    )
    $cursor = -1
    foreach ($needle in $Needles) {
        $next = $Text.IndexOf(
            $needle, $cursor + 1, [StringComparison]::Ordinal)
        if ($next -lt 0) { throw "$Name missing ordered fact: $needle" }
        if ($next -le $cursor) { throw "$Name reordered fact: $needle" }
        $cursor = $next
    }
}

function Assert-ProductionTransactionSemantics {
    param(
        [Parameter(Mandatory = $true)][string]$ServiceSource,
        [switch]$SkipAdversarial
    )
    $requestFunction = Get-CFunctionText `
        $ServiceSource 'wallpaper_rebind_service_request'
    Assert-OrderedNeedles $requestFunction @(
        'if (!service->session.active && request != NULL &&',
        'journal_open(',
        'if (recovery_present)',
        'WALLPAPER_REBIND_ERROR_BUSY',
        'wallpaper_rebind_session_request(',
        'decision != WALLPAPER_REBIND_DECISION_ARM',
        'reset_transaction(service);',
        'journal_next_generation(',
        'service->snapshot.owner_committed = false;',
        'journal_write(',
        'service->ports.arm_passkey(',
        'PUBLICATION_ARMED') 'Rebind PREPARED-before-arm transaction'

    $identityResolvedFunction = Get-CFunctionText `
        $ServiceSource 'wallpaper_rebind_service_identity_resolved'
    Assert-OrderedNeedles $identityResolvedFunction @(
        'service->ports.migrate_candidate_identity(',
        'service->snapshot.candidate_owner = resolved_candidate->peer;',
        'journal_write(service, &service->snapshot)',
        'WALLPAPER_REBIND_ERROR_PERSIST_FAILED') `
        'Resolved candidate identity must durably rewrite PREPARED before Owner commit'

    $securedFunction = Get-CFunctionText `
        $ServiceSource 'wallpaper_rebind_service_secured'
    Assert-OrderedNeedles $securedFunction @(
        'service->ports.candidate_bond_exists(',
        'wallpaper_owner_store_replace(',
        'service->ports.authorize_candidate(',
        'journal_mark_owner_committed(',
        'service->snapshot.owner_committed = true;',
        'service->ports.delete_identity_bond(',
        'service->ports.abort_staging(',
        'journal_clear(',
        'WALLPAPER_REBIND_STATE_SUCCEEDED') `
        'Rebind Owner commit and cleanup transaction'
    foreach ($cleanupPattern in @(
            '(?s)if\s*\(service->previous_owner_present\s*&&\s*!service->same_identity\)\s*\{\s*if\s*\(!service->ports\.delete_identity_bond\(.*?\)\)\s*\{\s*return\s+committed_failure\(service\);',
            '(?s)if\s*\(!service->ports\.abort_staging\(service->ports\.ctx\)\)\s*\{\s*return\s+committed_failure\(service\);',
            '(?s)if\s*\(!journal_clear\(service\)\)\s*\{\s*return\s+committed_failure\(service\);')) {
        Assert-Matches $securedFunction $cleanupPattern `
            'Post-commit cleanup must fail through committed_failure'
    }
    $commitBoundary = $securedFunction.IndexOf(
        'service->snapshot.owner_committed = true;',
        [StringComparison]::Ordinal)
    $postCommit = $securedFunction.Substring($commitBoundary)
    if ($postCommit.Contains('rollback_active(')) {
        throw 'Post-commit transaction must not roll back the new Owner'
    }
    if ([regex]::Matches(
            $ServiceSource, 'service->ports\.abort_staging\(').Count -ne 3) {
        throw 'Staging abort must remain limited to runtime, inferred-forward boot, and committed boot cleanup'
    }
    $bootFunction = Get-CFunctionText `
        $ServiceSource 'wallpaper_rebind_service_reconcile_boot'
    Assert-Contains $bootFunction `
        'identity_equal(owner, record.candidate_owner)' `
        'Reboot reconciliation must match the exact candidate Owner'
    Assert-OrderedNeedles $bootFunction @(
        'if (!record.owner_committed)',
        '} else {',
        'service->ports.reconcile_owner_bonds(',
        'service->ports.abort_staging(',
        'journal_clear(') `
        'Committed boot cleanup transaction'
    $committedFailure = Get-CFunctionText $ServiceSource 'committed_failure'
    Assert-OrderedNeedles $committedFailure @(
        'WALLPAPER_REBIND_STATE_ERROR',
        'WALLPAPER_REBIND_ERROR_INTERNAL',
        'PUBLICATION_TERMINAL',
        'true') 'Committed failure result'
    if ($committedFailure.Contains('rollback_active(') -or
        $committedFailure.Contains('recover_previous_owner_durable(') -or
        $committedFailure.Contains('wallpaper_owner_store_replace(')) {
        throw 'Committed failure must preserve the new durable Owner'
    }

    if (-not $SkipAdversarial) {
        $mutations = [ordered]@{
            removed_prepared = $ServiceSource.Replace(
                'journal_write(',
                'journal_write_unverified(')
            reordered_commit = $ServiceSource.Replace(
                'service->ports.authorize_candidate(',
                'service->ports.__commit_swap(').Replace(
                'journal_mark_owner_committed(',
                'service->ports.authorize_candidate(').Replace(
                'service->ports.__commit_swap(',
                'journal_mark_owner_committed(')
            changed_cleanup = [regex]::Replace(
                $ServiceSource,
                'return\s+committed_failure\(service\);',
                'return rollback_active(service);', 1)
        }
        foreach ($mutation in $mutations.GetEnumerator()) {
            $rejected = $false
            try {
                Assert-ProductionTransactionSemantics `
                    $mutation.Value -SkipAdversarial
            } catch { $rejected = $true }
            if (-not $rejected) {
                throw "Production transaction mutation accepted: $($mutation.Key)"
            }
        }
    }

    [pscustomobject]@{
        PreparedBeforeArm = 'Production preflight rejects an existing recovery journal; an accepted request then advances generation and writes/verifies PREPARED before arming the passkey.'
        CommitOrder = 'Production commits in this order: persist the new Owner, authorize the exact candidate, verify OWNER_COMMITTED, clean up the distinct old bond, abort staging, clear the journal, then report success.'
        CommittedFailure = 'Every old-bond, staging, or journal cleanup failure after verified OWNER_COMMITTED reports ERROR/INTERNAL through committed_failure and never rolls the new Owner back.'
    }
}

function Assert-ProductionCancelNonceSemantics {
    param(
        [Parameter(Mandatory = $true)][string]$SessionSource,
        [switch]$SkipAdversarial
    )
    $currentStatus = Get-CFunctionText `
        $SessionSource 'write_current_status'
    Assert-OrderedNeedles $currentStatus @(
        'write_status(',
        'session->state',
        'wallpaper_rebind_session_remaining_seconds(session, now_ms)',
        'session->nonce') 'Current status active nonce'

    $requestFunction = Get-CFunctionText `
        $SessionSource 'wallpaper_rebind_session_request'
    Assert-Matches $requestFunction `
        '(?s)if\s*\(request->opcode\s*==\s*WALLPAPER_REBIND_OPCODE_CANCEL\)\s*\{\s*if\s*\(wallpaper_rebind_session_matches_active\(session, candidate, now_ms\)\s*&&\s*memcmp\(session->nonce, request->nonce, sizeof\(session->nonce\)\)\s*==\s*0\)\s*\{.*?return\s+WALLPAPER_REBIND_DECISION_CANCEL;\s*\}\s*write_current_status\(session, now_ms, status\);\s*return\s+WALLPAPER_REBIND_DECISION_NO_CHANGE;' `
        'Nonmatching ordinary CANCEL must return current active status'

    if (-not $SkipAdversarial) {
        $mutations = [ordered]@{
            removed_current_status = $SessionSource.Replace(
                'write_current_status(session, now_ms, status);',
                'write_incoming_cancel_status(session, now_ms, status);')
            changed_active_nonce = $SessionSource.Replace(
                'session->nonce);',
                'incoming_cancel_nonce);')
        }
        foreach ($mutation in $mutations.GetEnumerator()) {
            $rejected = $false
            try {
                Assert-ProductionCancelNonceSemantics `
                    $mutation.Value -SkipAdversarial
            } catch { $rejected = $true }
            if (-not $rejected) {
                throw "CANCEL nonce mutation accepted: $($mutation.Key)"
            }
        }
    }

    [pscustomobject]@{
        OrdinaryCancel = 'During an active session, an ordinary stale or nonmatching CANCEL returns the current active status with the active transaction nonce, not the incoming CANCEL nonce.'
        FlutterCancel = 'When decoding a CANCEL result during an active session, do not require every status nonce to equal the just-sent CANCEL nonce: an ordinary stale or nonmatching CANCEL returns the active transaction nonce.'
    }
}

# Keep the negative guard executable instead of relying only on its source.
foreach ($bad in @(
        'Opening Wallpaper alone displays a code.',
        'Timeout removes the old Owner.',
        'The passkey is sent over GATT.',
        'BUSY extends the window.',
        "A valid REQUEST/CANCEL decision echoes that request's nonce.")) {
    $rejected = $false
    try { Assert-NoContradictoryRebindText -Text $bad } catch { $rejected = $true }
    if (-not $rejected) { throw "Contradiction guard accepted: $bad" }
}

$protocolHeaderPath = Join-Path $espRoot (
    'components/app/services/wallpaper/wallpaper_rebind_protocol.h')
$protocolSourcePath = Join-Path $espRoot (
    'components/app/services/wallpaper/wallpaper_rebind_protocol.c')
$sessionSourcePath = Join-Path $espRoot (
    'components/app/services/wallpaper/wallpaper_rebind_session.c')
$serviceSourcePath = Join-Path $espRoot (
    'components/app/services/wallpaper/wallpaper_rebind_service.c')
$workerSourcePath = Join-Path $espRoot (
    'components/app/services/wallpaper/wallpaper_io_worker.c')
$transportPath = Join-Path $espRoot (
    'components/app/providers/ble/wallpaper/wallpaper_ble_transport.c')
$journalHeaderPath = Join-Path $espRoot (
    'components/app/providers/ble/wallpaper/wallpaper_rebind_journal.h')
$journalSourcePath = Join-Path $espRoot (
    'components/app/providers/ble/wallpaper/wallpaper_rebind_journal.c')
$sdkconfigPath = Join-Path $espRoot 'sdkconfig.defaults'
$sdkconfigV1Path = Join-Path $espRoot 'sdkconfig.v1'
$sdkconfigS3Path = Join-Path $espRoot 'sdkconfig.s3'
$protocolDocumentPath = Join-Path $repoRoot (
    'docs/protocols/wallpaper-rebind-v1.md')
$architecturePath = Join-Path $repoRoot (
    'docs/architecture/firmware-architecture.md')

$header = Read-Utf8File $protocolHeaderPath
$source = Read-Utf8File $protocolSourcePath
$session = Read-Utf8File $sessionSourcePath
$service = Read-Utf8File $serviceSourcePath
$worker = Read-Utf8File $workerSourcePath
$transport = Read-Utf8File $transportPath
$journalHeader = Read-Utf8File $journalHeaderPath
$journalSource = Read-Utf8File $journalSourcePath
$sdkconfig = Read-Utf8File $sdkconfigPath
$sdkconfigV1 = Read-Utf8File $sdkconfigV1Path
$sdkconfigS3 = Read-Utf8File $sdkconfigS3Path
$protocolDocument = Read-Utf8File $protocolDocumentPath
$architecture = Read-Utf8File $architecturePath
$transactionFacts = Assert-ProductionTransactionSemantics $service
$cancelNonceFacts = Assert-ProductionCancelNonceSemantics $session

if ((Get-DefineValue $header 'WALLPAPER_REBIND_REQUEST_BYTES') -cne '28' -or
    (Get-DefineValue $header 'WALLPAPER_REBIND_STATUS_BYTES') -cne '32' -or
    (Get-DefineValue $header 'WALLPAPER_REBIND_NONCE_BYTES') -cne '16' -or
    (Get-DefineValue $header 'WALLPAPER_REBIND_WINDOW_MS') -cne '30000') {
    throw 'Firmware rebind size/deadline constants changed'
}

$expectedOpcodes = [ordered]@{
    WALLPAPER_REBIND_OPCODE_REQUEST = 1
    WALLPAPER_REBIND_OPCODE_CANCEL = 2
}
$expectedStates = [ordered]@{
    WALLPAPER_REBIND_STATE_IDLE = 0
    WALLPAPER_REBIND_STATE_ARMED = 1
    WALLPAPER_REBIND_STATE_BUSY = 2
    WALLPAPER_REBIND_STATE_SUCCEEDED = 3
    WALLPAPER_REBIND_STATE_EXPIRED = 4
    WALLPAPER_REBIND_STATE_CANCELED = 5
    WALLPAPER_REBIND_STATE_ERROR = 6
}
$expectedErrors = [ordered]@{
    WALLPAPER_REBIND_ERROR_NONE = 0x0000
    WALLPAPER_REBIND_ERROR_BAD_FORMAT = 0x0001
    WALLPAPER_REBIND_ERROR_UNSUPPORTED_VERSION = 0x0002
    WALLPAPER_REBIND_ERROR_BAD_CRC = 0x0003
    WALLPAPER_REBIND_ERROR_INVALID_NONCE = 0x0004
    WALLPAPER_REBIND_ERROR_BUSY = 0x0005
    WALLPAPER_REBIND_ERROR_NOT_ARMED = 0x0006
    WALLPAPER_REBIND_ERROR_EXPIRED = 0x0007
    WALLPAPER_REBIND_ERROR_SECURITY_FAILED = 0x0008
    WALLPAPER_REBIND_ERROR_PERSIST_FAILED = 0x0009
    WALLPAPER_REBIND_ERROR_INTERNAL = 0x000a
}
foreach ($spec in @(
        @{ Actual = Get-EnumValues $header 'wallpaper_rebind_opcode_t' 'WALLPAPER_REBIND_OPCODE_'; Expected = $expectedOpcodes; Name = 'opcode' },
        @{ Actual = Get-EnumValues $header 'wallpaper_rebind_state_t' 'WALLPAPER_REBIND_STATE_'; Expected = $expectedStates; Name = 'state' },
        @{ Actual = Get-EnumValues $header 'wallpaper_rebind_error_t' 'WALLPAPER_REBIND_ERROR_'; Expected = $expectedErrors; Name = 'error' })) {
    if ($spec.Actual.Count -ne $spec.Expected.Count) {
        throw "Firmware rebind $($spec.Name) enum count changed"
    }
    foreach ($entry in $spec.Expected.GetEnumerator()) {
        if (-not $spec.Actual.Contains($entry.Key) -or
            $spec.Actual[$entry.Key] -ne $entry.Value) {
            throw "Firmware rebind $($spec.Name) changed: $($entry.Key)"
        }
    }
}

foreach ($sourceNeedle in @(
        '#define WALLPAPER_REBIND_VERSION 1U',
        '#define WALLPAPER_REBIND_REQUEST_PAYLOAD_BYTES 16U',
        '#define WALLPAPER_REBIND_STATUS_PAYLOAD_BYTES 20U',
        'UINT32_C(0xedb88320)',
        'uint32_t crc = UINT32_MAX;',
        'return ~crc;',
        'read_u16(&bytes[6])',
        'read_u32(&bytes[24])',
        'write_u16(&encoded[24]',
        'write_u16(&encoded[26]',
        'write_u32(&encoded[28]')) {
    Assert-Contains $source $sourceNeedle "Firmware codec contract missing: $sourceNeedle"
}
if (($header + $source) -match '(?i)\bpasskey\b') {
    throw 'Passkey must not enter the Rebind request/status codec'
}
Assert-Contains $session '(remaining_ms + 999U) / 1000U' `
    'Firmware countdown no longer rounds up'
Assert-Contains $session 'now_ms >= session->deadline_ms' `
    'Firmware deadline no longer expires at the exact boundary'
Assert-Matches $worker '(?s)wallpaper_io_rebind_worker_radio_start_current\s*\(.*?is_current\(current_ctx\).*?is_current\(current_ctx\).*?ports\.start_advertising\s*\(\s*worker->ports\.ctx,\s*false,\s*0U,\s*session_epoch\s*\)' `
    'Opening Wallpaper must start advertising without a passkey'
foreach ($rollbackNeedle in @(
        'recover_previous_owner_durable(',
        'service->ports.restore_snapshot(',
        'service->ports.reconcile_owner_bonds(',
        'decision == WALLPAPER_REBIND_DECISION_CANCEL',
        'decision == WALLPAPER_REBIND_DECISION_EXPIRE')) {
    Assert-Contains $service $rollbackNeedle `
        "Old-Owner rollback contract missing: $rollbackNeedle"
}

Assert-Contains $transport 'A7E50007-7D3B-4F62-8A71-42E0C6B2E001 Rebind' `
    'Firmware Rebind UUID changed'
Assert-Matches $transport '(?s)k_rebind_uuid\s*=\s*BLE_UUID128_INIT\(\s*0x01,\s*0xe0,\s*0xb2,\s*0xc6,\s*0xe0,\s*0x42,\s*0x71,\s*0x8a,\s*0x62,\s*0x4f,\s*0x3b,\s*0x7d,\s*0x07,\s*0x00,\s*0xe5,\s*0xa7\s*\)' `
    'Firmware Rebind UUID bytes changed'

$characteristicFlags = [ordered]@{
    control = @('BLE_GATT_CHR_F_WRITE', 'BLE_GATT_CHR_F_INDICATE', 'BLE_GATT_CHR_F_WRITE_ENC', 'BLE_GATT_CHR_F_WRITE_AUTHEN')
    data = @('BLE_GATT_CHR_F_WRITE_NO_RSP', 'BLE_GATT_CHR_F_WRITE_ENC', 'BLE_GATT_CHR_F_WRITE_AUTHEN')
    status = @('BLE_GATT_CHR_F_READ', 'BLE_GATT_CHR_F_NOTIFY', 'BLE_GATT_CHR_F_READ_ENC', 'BLE_GATT_CHR_F_READ_AUTHEN')
    device_info = @('BLE_GATT_CHR_F_READ', 'BLE_GATT_CHR_F_READ_ENC', 'BLE_GATT_CHR_F_READ_AUTHEN')
    capabilities = @('BLE_GATT_CHR_F_READ', 'BLE_GATT_CHR_F_READ_ENC', 'BLE_GATT_CHR_F_READ_AUTHEN')
    storage_info = @('BLE_GATT_CHR_F_READ', 'BLE_GATT_CHR_F_NOTIFY', 'BLE_GATT_CHR_F_READ_ENC', 'BLE_GATT_CHR_F_READ_AUTHEN')
    rebind = @('BLE_GATT_CHR_F_WRITE', 'BLE_GATT_CHR_F_NOTIFY')
}
foreach ($entry in $characteristicFlags.GetEnumerator()) {
    $block = [regex]::Match(
        $transport,
        "(?s)\.uuid\s*=\s*&k_$([regex]::Escape($entry.Key))_uuid\.u,(?<body>.*?)(?=\n\s*\},)")
    if (-not $block.Success) { throw "Missing GATT characteristic: $($entry.Key)" }
    $actualFlags = @([regex]::Matches(
            $block.Groups['body'].Value, 'BLE_GATT_CHR_F_[A-Z0-9_]+') |
            ForEach-Object { $_.Value } | Sort-Object -Unique)
    $expectedFlags = @($entry.Value | Sort-Object -Unique)
    if (@(Compare-Object $expectedFlags $actualFlags).Count -ne 0) {
        throw "GATT flags changed for $($entry.Key): $($actualFlags -join ',')"
    }
}
if ($transport -notmatch (
        '(?s)if\s*\(characteristic\s*==\s*7U\).*?' +
        'WALLPAPER_REBIND_REQUEST_BYTES.*?' +
        'stamp_connection_event.*?peer_from_descriptor.*?' +
        'enqueue_rebind_request.*?return\s+0;.*?' +
        'event_value\.security\.encrypted.*?' +
        'event_value\.security\.authenticated.*?' +
        'wallpaper_ble_transport_event_is_authorized') -or
    $transport -notmatch (
        '(?s)static\s+bool\s+enqueue_rebind_request\s*\(.*?' +
        'pending_rebind_request_candidate\s*=\s*candidate.*?' +
        'pending_rebind_request_valid\s*=\s*true.*?' +
        'xQueueSend\s*\(\s*transport->event_queue\s*,\s*event\s*,\s*0\s*\)')) {
    throw 'Rebind must be the only pre-authenticated Wallpaper GATT entry'
}
foreach ($securityNeedle in @(
        'ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;',
        'ble_hs_cfg.sm_bonding = 1U;',
        'ble_hs_cfg.sm_mitm = 1U;',
        'ble_hs_cfg.sm_sc = 1U;')) {
    Assert-Contains $transport $securityNeedle "NimBLE security changed: $securityNeedle"
}

Assert-Matches $sdkconfig '(?m)^CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1\r?$' `
    'CONFIG_BT_NIMBLE_MAX_CONNECTIONS must remain 1'
Assert-Matches $sdkconfig '(?m)^CONFIG_BT_NIMBLE_MAX_BONDS=2\r?$' `
    'CONFIG_BT_NIMBLE_MAX_BONDS must remain 2'
foreach ($profile in @(
        @{ Name = 'V1'; Text = $sdkconfigV1 },
        @{ Name = 'S3'; Text = $sdkconfigS3 })) {
    Assert-Matches $profile.Text `
        '(?m)^CONFIG_BT_NIMBLE_MAX_BONDS=2\r?$' `
        "$($profile.Name) profile must retain two physical bond slots"
}
if ((Get-DefineValue $journalHeader 'WALLPAPER_REBIND_SECURITY_RECORD_BYTES') -cne '77' -or
    (Get-DefineValue $journalHeader 'WALLPAPER_REBIND_JOURNAL_BYTES') -cne '234') {
    throw 'Portable rebind journal sizes changed'
}
foreach ($journalNeedle in @(
        '#define JOURNAL_VERSION 1U',
        '#define JOURNAL_FLAGS_OFFSET 5U',
        '#define JOURNAL_OWNER_LENGTH_OFFSET 6U',
        '#define JOURNAL_CANDIDATE_LENGTH_OFFSET 7U',
        '#define JOURNAL_GENERATION_OFFSET 8U',
        '#define JOURNAL_OWNER_OFFSET 12U',
        '#define JOURNAL_CANDIDATE_OFFSET 44U',
        '#define JOURNAL_OUR_SECURITY_OFFSET 76U',
        '#define JOURNAL_PEER_SECURITY_OFFSET 153U',
        '#define JOURNAL_CRC_OFFSET 230U')) {
    Assert-Contains $journalSource $journalNeedle "Journal layout changed: $journalNeedle"
}
Assert-Contains $journalHeader `
    'wallpaper_owner_identity_t candidate_owner;' `
    'Journal must persist the exact candidate Owner identity'

$rows = Get-MarkdownRows $protocolDocument
Assert-MarkdownRow $rows @('Offset', 'Size', 'Field', 'Value / rule') `
    'Protocol byte tables are missing their canonical columns'
$requestRows = @(
    @('0', '4', 'magic', 'ASCII EEPR'),
    @('4', '1', 'version', '1'),
    @('5', '1', 'opcode', 'REQUEST=1, CANCEL=2'),
    @('6', '2', 'payload length', '16, unsigned little-endian'),
    @('8', '16', 'client nonce', 'Cryptographically random; not all zero'),
    @('24', '4', 'CRC-32/ISO-HDLC', 'CRC32(bytes[0..23]), unsigned little-endian'))
$statusRows = @(
    @('0', '4', 'magic', 'ASCII EEPR'),
    @('4', '1', 'version', '1'),
    @('5', '1', 'state', 'IDLE=0, ARMED=1, BUSY=2, SUCCEEDED=3, EXPIRED=4, CANCELED=5, ERROR=6'),
    @('6', '2', 'payload length', '20, unsigned little-endian'),
    @('8', '16', 'client nonce', 'Echoes available request bytes for the decision; structurally always 16 bytes'),
    @('24', '2', 'stable error', 'Unsigned little-endian'),
    @('26', '2', 'remaining seconds', '0..30, rounded up, unsigned little-endian'),
    @('28', '4', 'CRC-32/ISO-HDLC', 'CRC32(bytes[0..27]), unsigned little-endian'))
Assert-ExactFrameTable `
    (Get-MarkdownSection $protocolDocument '## Request frame:' '## Status notification:') `
    $requestRows 28 'request'
Assert-ExactFrameTable `
    (Get-MarkdownSection $protocolDocument '## Status notification:' '## Arbitration, deadline, and cancellation') `
    $statusRows 32 'status'
foreach ($row in @($requestRows + $statusRows)) {
    Assert-MarkdownRow $rows $row "Protocol byte row missing: $($row -join ' | ')"
}
foreach ($entry in $expectedErrors.GetEnumerator()) {
    $wireName = $entry.Key.Substring('WALLPAPER_REBIND_ERROR_'.Length)
    Assert-MarkdownRow $rows @(
        ('0x{0:x4}' -f $entry.Value), $wireName) `
        "Protocol error row missing: $wireName"
}

$goldenHex = @([regex]::Matches(
        $protocolDocument, '(?im)^(?<hex>[0-9a-f]{2,})\r?$') |
        ForEach-Object { $_.Groups['hex'].Value })
if ($goldenHex.Count -ne 3) {
    throw "Published golden vector count changed: $($goldenHex.Count)"
}
$expectedGoldenHex = @(
    '45455052010110000102030405060708090a0b0c0d0e0f10de8272b2',
    '45455052010210000102030405060708090a0b0c0d0e0f1077042411',
    '45455052010114000102030405060708090a0b0c0d0e0f1000001e0053bbf8b5')
if (@(Compare-Object ($expectedGoldenHex | Sort-Object) `
        ($goldenHex | ForEach-Object { $_.ToLowerInvariant() } | Sort-Object)).Count -ne 0) {
    throw 'Published golden vectors changed from the production fixtures'
}
foreach ($hex in $goldenHex) {
    $bytes = Convert-HexBytes $hex
    if ($bytes.Length -eq 28) {
        $covered = 24
        $crcOffset = 24
    } elseif ($bytes.Length -eq 32) {
        $covered = 28
        $crcOffset = 28
    } else {
        throw "Published golden vector has invalid length: $($bytes.Length)"
    }
    $calculated = Get-Crc32IsoHdlc $bytes[0..($covered - 1)]
    $encoded = [BitConverter]::ToUInt32($bytes, $crcOffset)
    if ($calculated -ne $encoded) {
        throw "Protocol golden vector CRC mismatch: $hex"
    }
}

$reviewFailures = [Collections.Generic.List[string]]::new()
$reviewProtocol = [regex]::Replace(
    $protocolDocument.Replace('`', ''), '\s+', ' ')
$reviewCompanion = [regex]::Replace(
    $protocolDocument.Replace('`', ''), '\s+', ' ')
$reviewArchitecture = [regex]::Replace(
    $architecture.Replace('`', ''), '\s+', ' ')
foreach ($requirement in @(
        @{ Text = $reviewProtocol; Needle = 'Before durable Owner commit, timeout, cancel, disconnect, pairing/security failure, and persistence/authorization failure preserve or restore the old Owner and bond.'; Code = 'OWNER_PRECOMMIT' },
        @{ Text = $reviewProtocol; Needle = 'After the new Owner is durably persisted, authorized, and marked OWNER_COMMITTED, cleanup failure may report ERROR/INTERNAL while the new Owner remains authoritative.'; Code = 'OWNER_POSTCOMMIT' },
        @{ Text = $reviewCompanion; Needle = 'Do not interpret every ERROR as proof that the old Owner remains authoritative.'; Code = 'COMPANION_ERROR_OWNER' },
        @{ Text = $reviewCompanion; Needle = 'const int rebindOpcodeRequest = 0x01;'; Code = 'DART_REQUEST_OPCODE' },
        @{ Text = $reviewCompanion; Needle = 'const int rebindOpcodeCancel = 0x02;'; Code = 'DART_CANCEL_OPCODE' },
        @{ Text = $reviewCompanion; Needle = 'bytes.setAll(0, const [0x45, 0x45, 0x50, 0x52]);'; Code = 'DART_MAGIC_OFFSETS' },
        @{ Text = $reviewCompanion; Needle = 'request.setUint8(4, 0x01);'; Code = 'DART_VERSION_OFFSET' },
        @{ Text = $reviewCompanion; Needle = 'request.setUint8(5, opcodeWire);'; Code = 'DART_BYTE5' },
        @{ Text = $reviewCompanion; Needle = 'request.setUint16(6, 16, Endian.little);'; Code = 'DART_LENGTH_OFFSET' },
        @{ Text = $reviewCompanion; Needle = 'bytes.setRange(8, 24, nonce);'; Code = 'DART_NONCE_OFFSET' },
        @{ Text = $reviewCompanion; Needle = 'request.setUint32(24, crc32IsoHdlc(bytes.sublist(0, 24)), Endian.little);'; Code = 'DART_CRC_OFFSET' },
        @{ Text = $reviewProtocol; Needle = 'A pending terminal result is handled first as BUSY; during the identity-collision rollback fence, an exact matching CANCEL requests disconnect/rollback, a REQUEST returns BUSY, and other requests may be suppressed before session arbitration.'; Code = 'CANCEL_BARRIERS' },
        @{ Text = $reviewProtocol; Needle = 'The status nonce field is structurally always 16 bytes, but it is not universally nonzero or matching.'; Code = 'STATUS_NONCE_STRUCTURE' },
        @{ Text = $reviewProtocol; Needle = 'An exact-length malformed request may produce an error status whose echoed nonce is all zero.'; Code = 'STATUS_ZERO_NONCE' },
        @{ Text = $reviewProtocol; Needle = $transactionFacts.PreparedBeforeArm; Code = 'PRODUCTION_PREPARED_ORDER' },
        @{ Text = $reviewProtocol; Needle = $transactionFacts.CommitOrder; Code = 'PRODUCTION_COMMIT_ORDER' },
        @{ Text = $reviewProtocol; Needle = $transactionFacts.CommittedFailure; Code = 'PRODUCTION_COMMITTED_FAILURE' },
        @{ Text = $reviewProtocol; Needle = 'Outside pending-terminal and identity-collision barriers, a stale or nonmatching CANCEL that reaches ordinary active-session arbitration returns the current active status unchanged.'; Code = 'CANCEL_ORDINARY_SCOPE' },
        @{ Text = $reviewProtocol; Needle = $cancelNonceFacts.OrdinaryCancel; Code = 'CANCEL_ACTIVE_NONCE' },
        @{ Text = $reviewCompanion; Needle = $cancelNonceFacts.FlutterCancel; Code = 'COMPANION_CANCEL_NONCE' },
        @{ Text = $reviewArchitecture; Needle = 'The worker may journal and arm the current connection descriptor before a later accepted IDENTITY_RESOLVED event migrates it to a distinct resolved identity or enters the previous-Owner collision rollback fence.'; Code = 'ARCH_RPA_ORDER' },
        @{ Text = $reviewArchitecture; Needle = 'After the new Owner is durably written, the exact current connection is authorized, and OWNER_COMMITTED is verified, rollback is no longer permitted.'; Code = 'ARCH_POSTCOMMIT' },
        @{ Text = $reviewArchitecture; Needle = 'Failure to delete the distinct old bond, abort staging, or clear the journal publishes terminal ERROR/INTERNAL while the persisted new Owner remains the sole logical authority'; Code = 'ARCH_CLEANUP_ERROR' })) {
    if (-not $requirement.Text.Contains($requirement.Needle)) {
        $reviewFailures.Add($requirement.Code)
    }
}
if ($protocolDocument -match '(?m)^\s*(?:final|var|return)?.*\bopcode\.index\b') {
    $reviewFailures.Add('DART_ENUM_INDEX_FORBIDDEN')
}
if ($reviewFailures.Count -ne 0) {
    throw "Task 9 review contract missing: $($reviewFailures -join ',')"
}

$protocolFlat = [regex]::Replace($protocolDocument, '\s+', ' ')
foreach ($required in @(
        'Opening Wallpaper alone never displays a code.',
        'The six-digit passkey is device-display-only and never appears in a GATT request, status, read, write, or notification value.',
        'The original deadline is accepted-at plus 30,000 ms and is never extended.',
        'At 29,999 ms the request is still live; at exactly 30,000 ms it is expired.',
        'Subscribe to Notify before writing REQUEST with response.',
        'If the Rebind characteristic is absent, this firmware is unsupported for request-driven rebind.',
        'A same-connection, same-nonce REQUEST retry is idempotent.',
        'A conflicting request returns BUSY and never extends or reassigns the active window.')) {
    Assert-Contains $protocolFlat $required "Protocol rule missing: $required"
}
Assert-NoContradictoryRebindText $protocolDocument
Assert-NoContradictoryRebindText $architecture

$exactOrder = @'
connect while Wallpaper is open
discover A7E50007-7D3B-4F62-8A71-42E0C6B2E001
subscribe Notify
generate a cryptographically random nonzero 16-byte nonce
write REQUEST with response
wait for matching ARMED
call createBond() on the same connection
confirm the device-displayed code before the original deadline
wait for matching SUCCEEDED
disconnect, reconnect, rediscover encrypted characteristics
read Capabilities and issue the existing v1/v2 QUERY
'@
Assert-Contains ($protocolDocument -replace "`r`n?", "`n") `
    ($exactOrder.Trim() -replace "`r`n?", "`n") `
    'Companion rebind executable order is incomplete or reordered'
$companionFlat = [regex]::Replace(
    $protocolDocument.Replace('`', ''), '\s+', ' ')
foreach ($companionNeedle in @(
        'ByteData.setUint16(offset, value, Endian.little)',
        'ByteData.setUint32(offset, value, Endian.little)',
        'Local removeBond does not change the device Owner',
        'device busy or Wallpaper not open',
        'Production capability negotiation replaces local defaults',
        'Missing Rebind characteristic means unsupported firmware')) {
    Assert-Contains $companionFlat $companionNeedle `
        "Companion protocol rule missing: $companionNeedle"
}

$architectureFlat = [regex]::Replace(
    $architecture.Replace('`', ''), '\s+', ' ').ToLowerInvariant()
foreach ($architectureNeedle in @(
        'NimBLE callback -> bounded queue -> Wallpaper I/O worker',
        'one logical Owner and at most two physical bonds',
        'RPA identity resolution',
        'same-identity repeat pairing',
        'PREPARED',
        'OWNER_COMMITTED',
        'boot reconciliation',
        'success-only staging cleanup',
        'request-driven MITM',
        'first-request arbitration',
        'accepted proximity availability risk')) {
    Assert-Contains $architectureFlat $architectureNeedle.ToLowerInvariant() `
        "Architecture rebind rule missing: $architectureNeedle"
}

$handoverRoot = Join-Path $repoRoot (Join-Path 'docs' 'handover')
$nonNormativeHandoffs = @(
    Get-ChildItem -LiteralPath $handoverRoot -File -Filter '*.md' |
        Where-Object {
            (Read-Utf8File $_.FullName) -match
                '(?i)historical,\s+non-normative'
        }
)
$currentTestReferences = [Collections.Generic.List[string]]::new()
foreach ($testFile in Get-ChildItem -LiteralPath (Join-Path $espRoot 'tests') `
        -Recurse -File | Where-Object {
            $_.Extension -in @('.ps1', '.psm1', '.py', '.c', '.h', '.txt')
        }) {
    $testText = [IO.File]::ReadAllText(
        $testFile.FullName, [Text.Encoding]::UTF8)
    foreach ($handoffFile in $nonNormativeHandoffs) {
        $forward = 'docs' + '/' + 'handover' + '/' + $handoffFile.Name
        $backward = 'docs' + '\' + 'handover' + '\' + $handoffFile.Name
        if ($testText.Contains($forward) -or $testText.Contains($backward)) {
            $currentTestReferences.Add($testFile.FullName)
        }
    }
}
if ($currentTestReferences.Count -ne 0) {
    throw "Current tests reference non-normative handoff: $($currentTestReferences -join ', ')"
}

Write-Output (
    'EEBADGE_WALLPAPER_REBIND_CONTRACT_OK ' +
    'uuid=A7E50007 frames=28/32 deadline_ms=30000 bonds=2 owner=1')
