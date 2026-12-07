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
        "-I$PSScriptRoot/stubs" "-I$root/App/Inc" "-I$root/BSP/Inc" "-I$root/Core/Inc" `
        "$PSScriptRoot/test_bringup.c" "$root/App/Src/app_bringup.c" `
        "$root/BSP/Src/bsp_board.c" "$root/BSP/Src/bsp_led.c" `
        "$root/BSP/Src/bsp_diagnostics.c" -o $exe
    if ($LASTEXITCODE -ne 0) { throw '主机测试编译失败。' }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw '主机测试失败。' }
} finally {
    $env:PATH = $previousPath
}
