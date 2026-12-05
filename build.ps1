$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$buildDir = Join-Path $root 'build'

if (!(Test-Path (Join-Path $buildDir 'build.ninja'))) {
    cmake -S $root -B $buildDir -G Ninja -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

cmake --build $buildDir --target dope dope-msg-host dope_tests -j 8
exit $LASTEXITCODE
