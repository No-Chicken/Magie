# S31 community application trust

The default S31 manifest trusts only key_id 100, unrestricted app IDs and release
AOT authority. Its public SEC1 P-256 key is pinned by SHA-256 in the generator.
Private signing material is held by the website signing operator and is not in
this repository. Public scalar-1 development signatures are not trusted.

The website validates an upload, records review approval, then produces a newly
signed distribution artifact and manifest while retaining the original upload.
Signing is not a replacement for source/AOT provenance review or device checks.

Depends on the companion Core/SDK policy PRs. Update both submodule pointers only
after those changes merge; this PR deliberately retains current main pointers.
Existing development-key apps will be quarantined after key rotation; reinstall
the reviewed community-signed package for the same app ID to preserve its KV.
This needs the Core replacement fix, including equal/lower-version replacements.

This changes application trust only. OTA firmware signing remains independent.
Loss of the private application key requires a firmware update to rotate trust.
