param([string]$Compiler = 'gcc')
$ErrorActionPreference = 'Stop'
$oldPath = $env:PATH
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    $env:PATH = (Split-Path (Get-Command $Compiler).Source -Parent) + ';' + $oldPath
    $out = 'build/BATTERY_UART'
    New-Item -ItemType Directory -Path $out -Force | Out-Null
    $flags = @('-std=c11','-O2','-Wall','-Wextra','-Werror','-Itests/stubs','-IBSP/Inc','-ICore/Inc')
    & $Compiler @flags tests/test_battery.c BSP/Src/bsp_battery.c -o "$out/test_battery.exe"
    if ($LASTEXITCODE) { throw 'Battery test compilation failed' }
    & "$out/test_battery.exe"
    if ($LASTEXITCODE) { throw 'Battery tests failed' }
    & $Compiler @flags battery_uart/test_report.c battery_uart/report.c -o "$out/test_report.exe"
    if ($LASTEXITCODE) { throw 'UART report test compilation failed' }
    & "$out/test_report.exe"
    if ($LASTEXITCODE) { throw 'UART report tests failed' }
} finally {
    Pop-Location
    $env:PATH = $oldPath
}
