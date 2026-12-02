# Downloads Open CASCADE 7.7.2 sources into deps\ and checks the archive hash,
# so every build uses exactly the version the binaries were made with.
$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..\..')
$deps = Join-Path $root 'deps'
New-Item -ItemType Directory -Path $deps -Force | Out-Null
$zip = Join-Path $deps 'occt-7_7_2.zip'
if (!(Test-Path -LiteralPath $zip)) {
    Invoke-WebRequest -Uri 'https://codeload.github.com/Open-Cascade-SAS/OCCT/zip/refs/tags/V7_7_2' -OutFile $zip
}
$expected = '3AF2050A14FAE005BA8EB6F218B0D3DB3EC03B2E2A9567B6279D456AE93FDC02'
if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ne $expected) {
    throw 'OCCT archive differs from the version used for this build.'
}
if (!(Test-Path -LiteralPath (Join-Path $deps 'OCCT-7_7_2\CMakeLists.txt'))) {
    Expand-Archive -LiteralPath $zip -DestinationPath $deps
}
