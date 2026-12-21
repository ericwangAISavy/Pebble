# Builds Pebble with the installed MSVC Build Tools. Usage: .\build.ps1 [-Debug] [-Tests] [-Name <exe name>]
param([switch]$Debug, [switch]$Tests, [string]$Name = 'Pebble')
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'MSVC C++ build tools not found.' }
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null

$common = '/nologo /std:c++20 /EHsc /W4 /permissive- /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /MT'
# /Brepro: the same source gives the same bytes, so the file that was checked is the file released.
$opt = if ($Debug) { '/Od /Zi' } else { '/O2 /GL /Gy /Brepro' }
$lopt = if ($Debug) { '/DEBUG' } else { '/LTCG /OPT:REF /OPT:ICF /Brepro' }
$core = 'src\model\Time.cpp src\model\Tasks.cpp src\model\Format.cpp src\layout\Layout.cpp src\fixtures\Fixtures.cpp src\app\TextEdit.cpp src\store\Db.cpp src\voice\Audio.cpp src\voice\Json.cpp src\voice\Deepgram.cpp src\ai\Claude.cpp src\ui\Motion.cpp src\app\Startup.cpp src\ui\Ambient.cpp src\app\Update.cpp'
$ui = 'src\ui\Gfx.cpp src\ui\Icons.cpp src\ui\Views.cpp src\app\App.cpp src\app\SelfTest.cpp src\voice\Recorder.cpp src\app\Settings.cpp src\app\TaskEditor.cpp src\app\DarkUi.cpp src\main.cpp'
$libs = 'user32.lib gdi32.lib shell32.lib ole32.lib d2d1.lib dwrite.lib windowscodecs.lib shcore.lib imm32.lib dwmapi.lib winsqlite3.lib winhttp.lib advapi32.lib uxtheme.lib comctl32.lib'

if ($Tests) {
  $cmd = "cl $common $opt /Fo`"$out\\`" /Fe`"$out\pebble_tests.exe`" tests\tests.cpp $core /link $lopt /SUBSYSTEM:CONSOLE user32.lib shell32.lib ole32.lib winsqlite3.lib winhttp.lib advapi32.lib"
} else {
  # The bundled images go in as resources.
  $cmd = "rc /nologo /i assets /fo `"$out\assets.res`" assets\assets.rc && cl $common $opt /Fo`"$out\\`" /Fe`"$out\$Name.exe`" $core $ui /link $lopt /SUBSYSTEM:WINDOWS /MANIFEST:EMBED $libs `"$out\assets.res`""
}
$env:PATH = "$(Split-Path $vswhere);$env:PATH"
Push-Location $root
try {
  $ErrorActionPreference = 'Continue'
  cmd /c "`"$vcvars`" >nul 2>&1 && $cmd 2>&1"
  if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)" }
} finally { Pop-Location }
