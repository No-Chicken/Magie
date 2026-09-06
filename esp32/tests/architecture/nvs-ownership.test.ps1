$projectRoot = Resolve-Path (Join-Path $PSScriptRoot '..\..')
$sourceRoots = @(
    Join-Path $projectRoot 'main'
    Join-Path $projectRoot 'components'
)

$owners = @(rg -l --glob '*.c' 'nvs_flash_init\s*\(' @sourceRoots)
$expectedOwner = Join-Path $projectRoot 'main\main.c'
if ($owners.Count -ne 1 -or
    [IO.Path]::GetFullPath($owners[0]) -ne [IO.Path]::GetFullPath($expectedOwner)) {
    throw "nvs_flash_init must have exactly one owner: main.c (found: $($owners -join ', '))"
}

$eraseOwners = @(rg -l --glob '*.c' 'nvs_flash_erase\s*\(' @sourceRoots)
if ($eraseOwners.Count -ne 0) {
    throw "global NVS erase is forbidden (found: $($eraseOwners -join ', '))"
}

$requiredNamespaces = @('svc_settings', 'wp_repo', 'wp_auth', 'app_state')
foreach ($namespace in $requiredNamespaces) {
    $matches = @(rg -l --glob '*.c' ('"' + [regex]::Escape($namespace) + '"') @sourceRoots)
    if ($matches.Count -eq 0) {
        throw "required NVS namespace is missing: $namespace"
    }
}

Write-Output 'NVS_OWNERSHIP_OK owner=main.c erase=forbidden namespaces=isolated'
