# Збирає і запускає ПК-симулятор nilka.
#   powershell -File sim/run.ps1 [knob|lilka|lilka_enc|tdeck|both] [-Zoom 2] [-NoRun]
param(
    [ValidateSet('knob', 'lilka', 'lilka_enc', 'tdeck', 'both')] [string]$Board = 'knob',
    [int]$Zoom = 2,
    [switch]$NoRun
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build\sim'

# cmake з Visual Studio (C++ workload), якщо його немає в PATH
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'Не знайдено Visual Studio з C++ workload (Desktop development with C++).' }
    $cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    if (-not (Test-Path $cmake)) { throw "Немає cmake у VS: $cmake (компонент 'C++ CMake tools for Windows')." }
}

$targets = if ($Board -eq 'both') { @('knob', 'lilka') } else { @($Board) }

# /rom у симуляторі — сама папка rom/: документація для man копіюється туди з docs/ (як у збірці ESP)
$py = (Get-Command python -ErrorAction SilentlyContinue).Source
if ($py) { & $py (Join-Path $root 'tools\romfs.py') | Out-Host }

& $cmake -S (Join-Path $root 'sim') -B $build | Out-Host
if ($LASTEXITCODE) { exit $LASTEXITCODE }
$names = $targets | ForEach-Object { "nilka_sim_$_" }
& $cmake --build $build --config Release --parallel 2 --target $names | Out-Host
if ($LASTEXITCODE) { exit $LASTEXITCODE }

# data/ -> nilka_fs/flash (аналог uploadfs; існуючі файли перезаписуються, зайві не видаляються)
$flash = Join-Path $root 'nilka_fs\flash'
New-Item -ItemType Directory -Force $flash | Out-Null
Copy-Item -Path (Join-Path $root 'data\*') -Destination $flash -Recurse -Force

if ($NoRun) { exit 0 }
foreach ($t in $targets) {
    $exe = Join-Path $build "Release\nilka_sim_$t.exe"
    # Робоча папка — корінь репозиторію: там nilka_fs/ і nilka_prefs.txt
    Start-Process -FilePath $exe -ArgumentList '--zoom', $Zoom -WorkingDirectory $root
}
