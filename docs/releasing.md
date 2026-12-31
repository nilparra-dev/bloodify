# Releasing

A release is a GitHub Release with three files: the installer, `update.json` and its signature. Installed copies read them to update themselves.

## Publish a version

1. Merge the work and check that `scripts\check.cmd` passes on `main`.
2. In `CHANGELOG.md`, turn `Unreleased` into the version and its date: `## [0.1.1] - 2027-01-15`. The app shows that section as "What's new", so write it for users and keep it under 4000 bytes.
3. Change `VERSION` in `packages/music/product.blood` and `version` in `apps/desktop/package.blood` to the same number. Commit it as `release: <version>`.
4. Merge it and run the **Release** workflow on `main`, from the Actions tab or with `gh workflow run release.yml`. It checks, builds and signs everything, and creates a draft. Don't push a tag: publishing creates `v<version>` on the same commit.
5. Download the draft's installer and try it on a clean PC: setup, a song, tray, media keys, reinstall and uninstall.
6. Upload the installer to [VirusTotal](https://www.virustotal.com). If Microsoft Defender flags it, [send it to Microsoft](https://www.microsoft.com/wdsi/filesubmission) as a false positive before publishing.
7. Read the draft's notes, which come from the changelog, and publish it as a normal release. Keep the part that explains how to check the download.

Use `0.1.1` for fixes and `0.2.0` for new features.

Installed copies ignore drafts and prereleases, so use those for tests. If a draft is wrong, fix it on `main`, delete the draft and run the workflow again. A published release can't be changed, so if one is wrong, publish the next patch.

## Secrets

| GitHub secret | Required | Use |
|---|---|---|
| `UPDATE_SIGNING_KEY_PEM` | yes | Private key that signs `update.json` (P-256, PKCS#8 PEM) |
| `WINDOWS_CODESIGN_PFX_BASE64` | no | Certificate that signs the app and the installer |
| `WINDOWS_CODESIGN_PFX_PASSWORD` | with the certificate | Its password |

Without a certificate the build works, but Windows SmartScreen may warn whoever installs it.

## Publish by hand

Use this when GitHub Actions is not available. Run it in PowerShell 7 from the repository root, on the release commit and after `scripts\check.cmd` passes. It creates the same files as the workflow, but no proof of where they were built, so the notes can't offer that check.

```powershell
$version = "0.1.0"
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File installer\build-installer.ps1
New-Item -ItemType Directory -Force dist | Out-Null
Copy-Item "build\installer\Bloodify-$version-setup.exe" "dist\Bloodify-Setup-$version.exe"
$installer = (Resolve-Path "dist\Bloodify-Setup-$version.exe").Path
$hash = (Get-FileHash -LiteralPath $installer -Algorithm SHA256).Hash.ToLowerInvariant()
$size = (Get-Item -LiteralPath $installer).Length
$url = "https://github.com/nilparra-dev/bloodify/releases/download/v$version/Bloodify-Setup-$version.exe"
$manifest = [ordered]@{
    version = $version
    installer_url = $url
    sha256 = $hash
    size_bytes = $size
    notes = & .\scripts\changelog-section.ps1 -Version $version
} | ConvertTo-Json -Compress
$utf8 = [Text.UTF8Encoding]::new($false)
$manifestPath = (Join-Path (Resolve-Path dist).Path "update.json")
[IO.File]::WriteAllBytes($manifestPath, $utf8.GetBytes($manifest))
$bytes = [IO.File]::ReadAllBytes($manifestPath)

$pem = [IO.File]::ReadAllText("<path to update-signing-key.pem outside the repository>")
$ecdsa = [Security.Cryptography.ECDsa]::Create()
$ecdsa.ImportFromPem($pem)
$pubText = Get-Content -Raw "apps\desktop\updates\public_key.blood"
$embedded = [byte[]]@([regex]::Matches($pubText, '0x([0-9a-fA-F]{2})u8') | ForEach-Object { [Convert]::ToByte($_.Groups[1].Value, 16) })
$parameters = $ecdsa.ExportParameters($false)
$embeddedX = [Convert]::ToHexString([byte[]]$embedded[1..32]).ToLowerInvariant()
$embeddedY = [Convert]::ToHexString([byte[]]$embedded[33..64]).ToLowerInvariant()
if ([Convert]::ToHexString($parameters.Q.X).ToLowerInvariant() -ne $embeddedX -or [Convert]::ToHexString($parameters.Q.Y).ToLowerInvariant() -ne $embeddedY) {
    throw "The signing key does not match apps\desktop\updates\public_key.blood"
}
$signature = $ecdsa.SignData($bytes, [Security.Cryptography.HashAlgorithmName]::SHA256, [Security.Cryptography.DSASignatureFormat]::IeeeP1363FixedFieldConcatenation)
$sigPath = Join-Path (Resolve-Path dist).Path "update.json.sig"
[IO.File]::WriteAllText($sigPath, [Convert]::ToBase64String($signature) + "`n", $utf8)
$ecdsa.Dispose()

gh release create "v$version" "dist\Bloodify-Setup-$version.exe" "dist\update.json" "dist\update.json.sig" --draft --title "Bloodify $version" --notes "Draft release for Bloodify $version. Review the installer, manifest and signature before publishing."
```

Don't reformat `update.json` after signing it, because the signature covers its exact bytes.

## Change the update key

The app trusts one public key, in `apps/desktop/updates/public_key.blood`. The private key never goes in the repository.

- **Before the first release:** create a P-256 pair, replace the public key in that file and the `UPDATE_SIGNING_KEY_PEM` secret, and delete the old private key.
- **After it:** installed copies only accept the old key. Build one release with the new public key inside and sign its `update.json` with the old private key. The workflow and the script above refuse that mix, so sign that release by hand without their key check. When people have updated, replace the secret and delete the old key.
