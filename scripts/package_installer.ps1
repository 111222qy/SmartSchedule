[CmdletBinding()]
param(
    [string]$BuildDirectory = '',
    [string]$ToolsRoot = 'E:\SmartScheduleTools'
)
$ErrorActionPreference = 'Stop'
$repositoryRoot = Split-Path $PSScriptRoot -Parent
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $repositoryRoot 'build\integrated-release' }
$cmake = Join-Path $ToolsRoot 'cmake-4.5.1-windows-x86_64\bin\cmake.exe'
$makensis = Join-Path $ToolsRoot 'w64devkit\bin\makensis.exe'
$stage = Join-Path $BuildDirectory 'installer-stage'
$output = Join-Path $repositoryRoot 'dist\SmartSchedule-0.2.0-setup.exe'
New-Item -ItemType Directory -Force -Path (Split-Path $output -Parent) | Out-Null
& $cmake --install $BuildDirectory --prefix $stage
if ($LASTEXITCODE -ne 0) { throw 'Installer staging failed' }
& $makensis "/DSS_STAGE=$stage" "/DSS_OUTPUT=$output" (Join-Path $repositoryRoot 'resources\installer.nsi')
if ($LASTEXITCODE -ne 0) { throw 'Installer compilation failed' }
Get-FileHash -LiteralPath $output -Algorithm SHA256 | Format-List
Write-Output "Installer: $output"
