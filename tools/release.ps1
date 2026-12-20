# Publishes the version in src\app\Version.h as a GitHub release that installed copies of Pebble
# update themselves to. Run it where the GitHub CLI is signed in: .\tools\release.ps1 [-NotesFile <md>]
param([string]$NotesFile)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
Push-Location $root
try {
  $version = [regex]::Match((Get-Content src\app\Version.h -Raw), 'PEBBLE_VERSION L"([0-9.]+)"').Groups[1].Value
  if (-not $version) { throw 'No PEBBLE_VERSION in src\app\Version.h' }
  $tag = "v$version"
  if (git status --porcelain --untracked-files=no) { throw 'Commit your changes first: the release is built from the last commit.' }
  if (git tag --list $tag) { throw "$tag already exists. Bump PEBBLE_VERSION in src\app\Version.h first." }
  .\build.ps1
  git tag -a $tag -m "Pebble $version"
  git push origin HEAD $tag
  $notes = if ($NotesFile) { @('--notes-file', $NotesFile) } else { @('--generate-notes') }
  gh release create $tag build\Pebble.exe --repo ericwangAISavy/Pebble --title "Pebble $version" @notes
  Write-Host "Released $tag. Installed copies pick it up within about 6 hours (or a minute after they start)."
} finally { Pop-Location }
