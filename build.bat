@echo off
rem Build SmartSchedule with MSVC. Double-click to produce SmartSchedule.exe.
setlocal enabledelayedexpansion

set "VCVARS="
for %%D in (18 17 16) do (
    if not defined VCVARS (
        if exist "%ProgramFiles%\Microsoft Visual Studio\%%D\Community\VC\Auxiliary\Build\vcvars64.bat" (
            set "VCVARS=%ProgramFiles%\Microsoft Visual Studio\%%D\Community\VC\Auxiliary\Build\vcvars64.bat"
        )
    )
)

if not defined VCVARS (
    echo [ERROR] vcvars64.bat not found. Install Visual Studio C++ desktop workload first.
    exit /b 1
)

call "%VCVARS%" >nul
if errorlevel 1 exit /b 1

cl /nologo /std:c++17 /utf-8 /EHsc /O2 /W4 /Fe:SmartSchedule.exe main.cpp models.cpp scheduler.cpp
if errorlevel 1 (
    echo [FAILED] compile error.
    exit /b 1
)

echo [OK] SmartSchedule.exe generated.
endlocal
