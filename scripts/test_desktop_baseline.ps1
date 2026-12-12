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
# --seed-demo fills a temporary database through the real services so the smoke
# test exercises SQLite reads, conflict-checked writes and CSV export.
$arguments = '--smoke-test --seed-demo --database "' + $databasePath + '" --result "' + $resultPath + '"'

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
        -or -not $result.weekNavigationPassed -or -not $result.scrollPassed `
        -or -not $result.exportPassed -or $result.groups -lt 2 -or -not $result.groupSwitchPassed `
        -or -not $result.planningPreviewPopulated -or -not $result.generationPreservedSchedule `
        -or -not $result.confirmationSaved -or $result.schemaVersion -ne 1) {
        throw 'Desktop did not initialize the expected view, database or export'
    }
    $csvPath = Join-Path $smokeDirectory 'smoke-export.csv'
    if (-not (Test-Path -LiteralPath $csvPath)) { throw 'Desktop did not export the week CSV' }
    Write-Output ($result | ConvertTo-Json -Compress)
    Write-Output "PASS desktop initialization with system-only PATH; evidence: $smokeDirectory"
} finally {
    $env:PATH = $previousTaskPath
}
