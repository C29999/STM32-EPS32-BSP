<#
.SYNOPSIS
用主机 GCC 编译实际 App/BSP 源码，通过 HAL 替身验证逻辑边界。
.PARAMETER Compiler
Windows 主机 GCC 的命令名或绝对路径，不能使用 arm-none-eabi-gcc。
#>
param([string]$Compiler = 'gcc')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$output = Join-Path $root 'build/host-tests'
New-Item -ItemType Directory -Path $output -Force | Out-Null
$exe = Join-Path $output 'test_bringup.exe'
$compilerPath = (Get-Command $Compiler -ErrorAction Stop).Source
$previousPath = $env:PATH
try {
    # MinGW 的编译子进程/运行库可能依赖同目录 DLL，仅对本次进程修改 PATH。
    $env:PATH = (Split-Path $compilerPath -Parent) + ';' + $previousPath
    & $compilerPath -std=c11 -Wall -Wextra -Werror -O2 `
        "-I$PSScriptRoot/stubs" "-I$root/App/Inc" "-I$root/BSP/Inc" "-I$root/Core/Inc" "-I$root/../common" `
        "$PSScriptRoot/test_bringup.c" "$root/App/Src/app_bringup.c" `
        "$root/BSP/Src/bsp_board.c" "$root/BSP/Src/bsp_led.c" `
        "$root/BSP/Src/bsp_diagnostics.c" -o $exe
    if ($LASTEXITCODE -ne 0) { throw '主机测试编译失败。' }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw '主机测试失败。' }
    $batteryExe = Join-Path $output 'test_battery.exe'
    & $compilerPath -std=c11 -Wall -Wextra -Werror -O2 `
        "-I$PSScriptRoot/stubs" "-I$root/BSP/Inc" "-I$root/Core/Inc" `
        "$PSScriptRoot/test_battery.c" "$root/BSP/Src/bsp_battery.c" -o $batteryExe
    if ($LASTEXITCODE -ne 0) { throw '电池 BSP 主机测试编译失败。' }
    & $batteryExe
    if ($LASTEXITCODE -ne 0) { throw '电池 BSP 主机测试失败。' }
    $canExe = Join-Path $output 'test_can.exe'
    & $compilerPath -std=c11 -Wall -Wextra -Werror -O2 `
        "-I$PSScriptRoot/stubs" "-I$root/BSP/Inc" "-I$root/Core/Inc" `
        "$PSScriptRoot/test_can.c" "$root/BSP/Src/bsp_can.c" -o $canExe
    if ($LASTEXITCODE -ne 0) { throw 'CAN BSP 主机测试编译失败。' }
    & $canExe
    if ($LASTEXITCODE -ne 0) { throw 'CAN BSP 主机测试失败。' }
    foreach ($stage in @('filter', 'start', 'notify')) {
        & $canExe $stage
        if ($LASTEXITCODE -ne 0) { throw "CAN 初始化失败路径测试失败：$stage" }
    }
    $appCanExe = Join-Path $output 'test_app_can.exe'
    & $compilerPath -std=c11 -Wall -Wextra -Werror -O2 `
        "-I$root/App/Inc" "-I$root/BSP/Inc" "-I$root/../common" `
        "$PSScriptRoot/test_app_can.c" "$root/App/Src/app_can_comm.c" `
        "$root/../common/can_protocol.c" "$root/../common/can_link.c" -o $appCanExe
    if ($LASTEXITCODE -ne 0) { throw 'CAN App 主机测试编译失败。' }
    & $appCanExe
    if ($LASTEXITCODE -ne 0) { throw 'CAN App 主机测试失败。' }
    $networkExe = Join-Path $output 'test_can_network.exe'
    & $compilerPath -std=c11 -Wall -Wextra -Werror -O2 "-I$root/../common" `
        "$PSScriptRoot/test_can_network.c" "$root/../common/can_protocol.c" "$root/../common/can_link.c" -o $networkExe
    if ($LASTEXITCODE -ne 0) { throw 'CAN三节点主机测试编译失败。' }
    & $networkExe
    if ($LASTEXITCODE -ne 0) { throw 'CAN三节点主机测试失败。' }
    $protocolExe = Join-Path $output 'test_ultrasonic_protocol.exe'
    & $compilerPath -std=c11 -Wall -Wextra -Werror -O2 "-I$root/BSP/Inc" `
        "$PSScriptRoot/test_ultrasonic_protocol.c" "$root/BSP/Src/bsp_ultrasonic_protocol.c" -o $protocolExe
    if ($LASTEXITCODE -ne 0) { throw '超声波协议测试编译失败。' }
    & $protocolExe
    if ($LASTEXITCODE -ne 0) { throw '超声波协议测试失败。' }
    $ultrasonicExe = Join-Path $output 'test_ultrasonic.exe'
    & $compilerPath -std=c11 -Wall -Wextra -Werror -O2 `
        "-I$PSScriptRoot/stubs" "-I$root/BSP/Inc" "-I$root/Core/Inc" `
        "$PSScriptRoot/test_ultrasonic.c" "$root/BSP/Src/bsp_rs485.c" `
        "$root/BSP/Src/bsp_ultrasonic.c" "$root/BSP/Src/bsp_ultrasonic_protocol.c" -o $ultrasonicExe
    if ($LASTEXITCODE -ne 0) { throw 'RS485/五路管理测试编译失败。' }
    & $ultrasonicExe
    if ($LASTEXITCODE -ne 0) { throw 'RS485/五路管理测试失败。' }
    $pwmExe = Join-Path $output 'test_pwm.exe'
    & $compilerPath -std=c11 -Wall -Wextra -Werror -O2 `
        "-I$PSScriptRoot/stubs" "-I$root/BSP/Inc" "-I$root/Core/Inc" `
        "$PSScriptRoot/test_pwm.c" "$root/BSP/Src/bsp_pwm.c" `
        "$root/BSP/Src/bsp_thruster.c" "$root/BSP/Src/bsp_servo.c" -o $pwmExe
    if ($LASTEXITCODE -ne 0) { throw 'PWM 主机测试编译失败。' }
    & $pwmExe
    if ($LASTEXITCODE -ne 0) { throw 'PWM 主机测试失败。' }
    foreach ($scenario in @('clock', 'prescaler', 'period', 'polarity', 'preload', 'mode', 'counter', 'slave', 'repetition', 'apb', 'early-emergency')) {
        & $pwmExe $scenario
        if ($LASTEXITCODE -ne 0) { throw "PWM 场景失败：$scenario" }
    }
    foreach ($channel in 1..7) {
        & $pwmExe hal $channel
        if ($LASTEXITCODE -ne 0) { throw "PWM 第 $channel 路 HAL 启动失败路径未通过" }
    }
} finally {
    $env:PATH = $previousPath
}
