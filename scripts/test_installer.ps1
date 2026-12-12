[CmdletBinding()]
param([string]$Installer = '')
$ErrorActionPreference = 'Stop'
$repositoryRoot = Split-Path $PSScriptRoot -Parent
if (-not $Installer) { $Installer = Join-Path $repositoryRoot 'dist\SmartSchedule-0.2.0-setup.exe' }
$testRoot = Join-Path $repositoryRoot ('tmp\installer-test-' + [guid]::NewGuid().ToString('N'))
$installRoot = Join-Path $testRoot 'app'
New-Item -ItemType Directory -Force -Path $testRoot | Out-Null
# TESTMODE skips desktop/start-menu shortcuts and uninstall registration, so
# this isolated check cannot overwrite a user's existing installation records.
$process = Start-Process -FilePath $Installer -ArgumentList ('/S /TESTMODE /D=' + $installRoot) -WindowStyle Hidden -PassThru
if (-not $process.WaitForExit(30000)) { throw 'Installer timed out' }
$process.WaitForExit()
if ($process.ExitCode -ne 0) { throw "Installer exit $($process.ExitCode)" }
powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'test_desktop_baseline.ps1') -BuildDirectory $installRoot
if ($LASTEXITCODE -ne 0) { throw 'Installed application check failed' }
$uninstaller = Join-Path $installRoot 'Uninstall.exe'
$database = (Get-ChildItem -LiteralPath $installRoot -Directory -Filter 'smoke-*' | Select-Object -First 1).FullName
$database = Join-Path $database 'schedule.db'
$before = (Get-FileHash -LiteralPath $database -Algorithm SHA256).Hash
# _?= runs the uninstaller in place, making the process wait deterministic.
$process = Start-Process -FilePath $uninstaller -ArgumentList ('/S /TESTMODE _?=' + $installRoot) -WindowStyle Hidden -PassThru
if (-not $process.WaitForExit(30000)) { throw 'Uninstaller timed out' }
$process.WaitForExit()
if ($process.ExitCode -ne 0) { throw "Uninstaller exit $($process.ExitCode)" }
if (Test-Path -LiteralPath (Join-Path $installRoot 'SmartScheduleApp.exe')) { throw 'Uninstaller left the app executable' }
if ((Get-FileHash -LiteralPath $database -Algorithm SHA256).Hash -ne $before) { throw 'Uninstaller changed user data' }
Write-Output "PASS isolated install, installed application scheduling smoke, uninstall and data preservation: $testRoot"
