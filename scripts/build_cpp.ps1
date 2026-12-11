[CmdletBinding()]
param(
    [string]$ToolsRoot = 'E:\SmartScheduleTools',
    [ValidateSet('Debug','Release')][string]$Configuration = 'Debug',
    [string]$BuildDirectory = '',
    [switch]$Package,
    [switch]$SkipTests
)

$ErrorActionPreference = 'Stop'
$repositoryRoot = Split-Path $PSScriptRoot -Parent
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $repositoryRoot ('build\mingw-' + $Configuration.ToLower()) }
$cmakeBin = Join-Path $ToolsRoot 'cmake-4.5.1-windows-x86_64\bin'
$compilerBin = Join-Path $ToolsRoot 'w64devkit\bin'
foreach ($required in @((Join-Path $cmakeBin 'cmake.exe'), (Join-Path $compilerBin 'g++.exe'), (Join-Path $compilerBin 'mingw32-make.exe'))) {
    if (-not (Test-Path -LiteralPath $required)) { throw "Missing tool: $required. See docs/cpp-environment.md." }
}
$previousTaskPath = $env:PATH
try {
    $env:PATH = $cmakeBin + ';' + $compilerBin + ';' + $previousTaskPath
    & (Join-Path $cmakeBin 'cmake.exe') -S $repositoryRoot -B $BuildDirectory -G 'MinGW Makefiles' `
        "-DCMAKE_BUILD_TYPE=$Configuration" "-DCMAKE_C_COMPILER=$compilerBin\gcc.exe" `
        "-DCMAKE_CXX_COMPILER=$compilerBin\g++.exe" "-DCMAKE_MAKE_PROGRAM=$compilerBin\mingw32-make.exe"
    if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed' }
    & (Join-Path $cmakeBin 'cmake.exe') --build $BuildDirectory --parallel 4
    if ($LASTEXITCODE -ne 0) { throw 'C++ build failed' }
    if (-not $SkipTests) {
        & (Join-Path $cmakeBin 'ctest.exe') --test-dir $BuildDirectory --output-on-failure
        if ($LASTEXITCODE -ne 0) { throw 'Tests failed' }
    }
    if ($Package) {
        $packageDirectory = Join-Path $repositoryRoot 'dist'
        New-Item -ItemType Directory -Force -Path $packageDirectory | Out-Null
        & (Join-Path $cmakeBin 'cpack.exe') --config (Join-Path $BuildDirectory 'CPackConfig.cmake') -B $packageDirectory
        if ($LASTEXITCODE -ne 0) { throw 'Baseline package failed' }
    }
} finally {
    $env:PATH = $previousTaskPath
}
Write-Host "C++ baseline: $BuildDirectory"
