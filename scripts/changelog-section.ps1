#Requires -Version 5.1
# Prints what CHANGELOG.md says about one version. The app shows it as "What's new" and the release
# page uses it as its notes. It stops when the version has no section or the text is too long for the
# app, which refuses notes over 4000 bytes (MAX_NOTES_BYTES in apps\desktop\updates\model.blood).

param([Parameter(Mandatory = $true)][string]$Version)

$ErrorActionPreference = "Stop"
$path = Join-Path (Split-Path -Parent $PSScriptRoot) "CHANGELOG.md"
$text = [IO.File]::ReadAllText($path).Replace("`r`n", "`n")
$section = [regex]::Match($text, '(?ms)^## \[' + [regex]::Escape($Version) + '\][^\n]*\n(.*?)(?=^## |\z)')
if (-not $section.Success) { throw "CHANGELOG.md has no section for $Version" }
$notes = $section.Groups[1].Value.Trim()
$size = [Text.Encoding]::UTF8.GetByteCount($notes)
if ($size -eq 0) { throw "the section for $Version in CHANGELOG.md is empty" }
if ($size -gt 4000) { throw "the section for $Version in CHANGELOG.md takes $size bytes and the limit is 4000" }
$notes
