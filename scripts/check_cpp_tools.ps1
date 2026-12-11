[CmdletBinding()]
param([string]$ToolsRoot = 'E:\SmartScheduleTools')

$ErrorActionPreference = 'Stop'
$compiler = Join-Path $ToolsRoot 'w64devkit\bin\g++.exe'
$cmake = Join-Path $ToolsRoot 'cmake-4.5.1-windows-x86_64\bin\cmake.exe'
foreach ($tool in @($compiler, $cmake)) {
    if (-not (Test-Path -LiteralPath $tool)) {
        throw "Required tool not found: $tool. See docs/cpp-environment.md."
    }
}
& $compiler --version
if ($LASTEXITCODE -ne 0) { throw 'Compiler could not start' }
& $cmake --version
if ($LASTEXITCODE -ne 0) { throw 'CMake could not start' }
Write-Host "Portable tools ready: $ToolsRoot (system PATH unchanged)"
