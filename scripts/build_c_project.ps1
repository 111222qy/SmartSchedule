[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$output = Join-Path $root 'cbuild'
$fallbackCompiler = Join-Path $root 'Experiment4_PiModule\.tools\tcc\tcc\tcc.exe'
$command = Get-Command tcc -ErrorAction SilentlyContinue
$compiler = if ($command) { $command.Source } else { $fallbackCompiler }

if (-not (Test-Path $compiler)) {
    throw 'Tiny C Compiler was not found. Install tcc or add it to PATH.'
}

New-Item -ItemType Directory -Force $output | Out-Null

& $compiler -std=c11 -Wall -I (Join-Path $root 'include') `
    (Join-Path $root 'csrc\schedule.c') `
    (Join-Path $root 'ctests\test_schedule.c') `
    -o (Join-Path $output 'schedule_tests.exe')
if ($LASTEXITCODE -ne 0) { throw 'C test compilation failed' }

& (Join-Path $output 'schedule_tests.exe')
if ($LASTEXITCODE -ne 0) { throw 'C tests failed' }

& $compiler -std=c11 -Wall -I (Join-Path $root 'include') `
    (Join-Path $root 'csrc\schedule.c') `
    (Join-Path $root 'csrc\main.c') `
    -o (Join-Path $output 'smart_schedule_demo.exe')
if ($LASTEXITCODE -ne 0) { throw 'C demo compilation failed' }

& (Join-Path $output 'smart_schedule_demo.exe')
if ($LASTEXITCODE -ne 0) { throw 'C demo failed' }

Write-Host "Build outputs: $output"
