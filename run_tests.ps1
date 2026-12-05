$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$buildDir = Join-Path $root 'build'
$testBin = Join-Path $buildDir 'tests\dope_tests.exe'
if (!(Test-Path $testBin)) {
    $testBin = Join-Path $buildDir 'tests\dope_tests'
}

$python = Get-Command python -ErrorAction SilentlyContinue
if (!$python) { $python = Get-Command python3 -ErrorAction SilentlyContinue }
if (!$python) {
    Write-Error 'Python 3 is required to run the local HTTP loopback test fixture.'
    exit 1
}

$serverScript = Join-Path $root 'tests\http_test_server.py'
$serverProc = Start-Process -FilePath $python.Source -ArgumentList "`"$serverScript`"" -PassThru -NoNewWindow
Start-Sleep -Milliseconds 800

try {
    & $testBin
    $exitCode = $LASTEXITCODE
} finally {
    if ($serverProc -and !$serverProc.HasExited) {
        Stop-Process -Id $serverProc.Id -Force -ErrorAction SilentlyContinue
    }
}

exit $exitCode
