[CmdletBinding()]
param([string]$BuildDirectory = '')

$ErrorActionPreference = 'Stop'
$repositoryRoot = Split-Path $PSScriptRoot -Parent
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $repositoryRoot 'build\mingw-release' }
$executable = Join-Path $BuildDirectory 'SmartScheduleApp.exe'
if (-not (Test-Path -LiteralPath $executable)) { throw "Missing application: $executable" }
$smokeDirectory = Join-Path $BuildDirectory ('smoke-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $smokeDirectory | Out-Null
$databasePath = Join-Path $smokeDirectory 'schedule.db'
$resultPath = Join-Path $smokeDirectory 'result.json'
$arguments = '--smoke-test --database "' + $databasePath + '" --result "' + $resultPath + '"'

# Deliberately exclude the compiler and CMake directories to verify runtime independence.
$previousTaskPath = $env:PATH
try {
    $env:PATH = $env:SystemRoot + '\System32;' + $env:SystemRoot
    $process = Start-Process -FilePath $executable -ArgumentList $arguments -WindowStyle Hidden -PassThru
    if (-not $process.WaitForExit(15000)) {
        $process.Kill()
        throw 'Desktop smoke test timed out'
    }
    $process.WaitForExit()
    if ($process.ExitCode -ne 0) { throw "Desktop exited with code $($process.ExitCode)" }
    $result = Get-Content -LiteralPath $resultPath -Raw | ConvertFrom-Json
    if (-not $result.frameRendered -or -not $result.backgroundLoaded -or $result.loadedEntries -ne 4 `
        -or -not $result.weekNavigationPassed -or -not $result.scrollPassed) {
        throw 'Desktop did not initialize the expected view and resource'
    }
    Write-Output ($result | ConvertTo-Json -Compress)
    Write-Output "PASS desktop initialization with system-only PATH; evidence: $smokeDirectory"
} finally {
    $env:PATH = $previousTaskPath
}
