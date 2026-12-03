# Collects everything the installer ships into installer\payload\.
#
#   -ThumbDir    folder with stepthumb.dll and stepthumb-render.exe
#   -PreviewDir  folder with step-preview-2.dll, step-mesh.exe and preview-test.exe
#
# Both default to build-msvc (scripts\windows\build-all.cmd builds all of them).
# build.sh can still build the two thumbnail files with MinGW; pass -ThumbDir build-win.
#
# The Microsoft Visual C++ x64 runtime that the two converters need is copied from the
# Visual Studio Build Tools redistributable folder (found with vswhere).
param(
    [string]$ThumbDir   = (Join-Path $PSScriptRoot '..\build-msvc'),
    [string]$PreviewDir = (Join-Path $PSScriptRoot '..\build-msvc')
)
$ErrorActionPreference = 'Stop'
$root    = Resolve-Path (Join-Path $PSScriptRoot '..')
$payload = Join-Path $PSScriptRoot 'payload'

# Start from an empty payload so nothing stale ends up in the installer.
if (Test-Path $payload) { Remove-Item $payload -Recurse -Force }
New-Item -ItemType Directory -Path (Join-Path $payload 'licenses') -Force | Out-Null

function Copy-Required([string]$dir, [string[]]$names) {
    foreach ($n in $names) {
        $src = Join-Path $dir $n
        if (!(Test-Path -LiteralPath $src)) { throw "Missing $src - build it first." }
        Copy-Item -LiteralPath $src $payload
    }
}

# 1. Thumbnails (A3D STEP Thumbnails)
Copy-Required $ThumbDir   @('stepthumb.dll', 'stepthumb-render.exe')
# 2. Interactive 3D preview
Copy-Required $PreviewDir @('step-preview-2.dll', 'step-mesh.exe', 'preview-test.exe')

# 3. Visual C++ runtime for the converters (app-local, next to the EXEs)
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$crt = Get-ChildItem "$vs\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" -Directory |
       Sort-Object FullName -Descending | Select-Object -First 1
if (!$crt) { throw 'Visual C++ redistributable folder not found.' }
Copy-Item "$($crt.FullName)\*.dll" $payload

# 4. Readme, icon, sample part and licenses
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'ПРОЧИТАЙ.txt') $payload
Copy-Item (Join-Path $root 'assets\stepthumb.ico') $payload
Copy-Item (Join-Path $root 'tests\local-test.step') (Join-Path $payload 'sample.step')
Copy-Item (Join-Path $root 'LICENSE') (Join-Path $payload 'licenses')
Copy-Item (Join-Path $root 'licenses\*') (Join-Path $payload 'licenses')

Get-ChildItem $payload -Recurse -File | Select-Object Name, Length | Format-Table -AutoSize
