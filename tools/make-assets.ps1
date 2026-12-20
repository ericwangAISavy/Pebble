# Rebuilds the engine logos in assets\ from a reference image: .\tools\make-assets.ps1 <image>
param([Parameter(Mandatory)][string]$Source)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$exe = Join-Path $root 'build\cutout.exe'
$env:PATH = "$(Split-Path $vswhere);$env:PATH"
Push-Location $root
try {
  cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul 2>&1 && cl /nologo /std:c++20 /EHsc /O2 /DUNICODE /Fobuild\ /Fe`"$exe`" tools\cutout.cpp ole32.lib windowscodecs.lib"
  if ($LASTEXITCODE -ne 0) { throw 'cutout build failed' }
  & $exe $Source assets\engine-claude.png 830 110 1090 350 60 170
  & $exe $Source assets\engine-codex.png 830 390 1080 630
  & $exe $Source assets\engine-pebble.png 830 680 1080 880
} finally { Pop-Location }
