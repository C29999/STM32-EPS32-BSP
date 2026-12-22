param([string]$Bin = "$HOME/.eide/tools/gcc_arm_10.3_2021.10/bin")
$ErrorActionPreference = "Stop"
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    $out = "build/BATTERY_UART"
    New-Item -ItemType Directory -Path $out -Force | Out-Null
    $target = "$out/f407_battery_uart"
    $driver = "Drivers/STM32F4xx_HAL_Driver"
    $files = @(
        "battery_uart/main.c", "battery_uart/report.c", "Startup/startup_stm32f407xx.s",
        "Core/Src/system_stm32f4xx.c", "Core/Src/adc.c", "Core/Src/stm32f4xx_hal_msp.c",
        "BSP/Src/bsp_battery.c", "$driver/Src/stm32f4xx_hal.c", "$driver/Src/stm32f4xx_hal_rcc.c",
        "$driver/Src/stm32f4xx_hal_cortex.c", "$driver/Src/stm32f4xx_hal_gpio.c",
        "$driver/Src/stm32f4xx_hal_uart.c", "$driver/Src/stm32f4xx_hal_adc.c"
    )
    $flags = @(
        "-ICore/Inc", "-IBSP/Inc", "-I$driver/Inc",
        "-IDrivers/CMSIS/Include", "-IDrivers/CMSIS/Device/ST/STM32F4xx/Include",
        "-DSTM32F407xx", "-DUSE_HAL_DRIVER", "-mcpu=cortex-m4", "-mfpu=fpv4-sp-d16",
        "-mfloat-abi=hard", "-mthumb", "-std=c11", "-Og", "-Wall", "-Werror", "-g",
        "-ffunction-sections", "-fdata-sections", "-funsigned-char",
        "--specs=nano.specs", "--specs=nosys.specs", "-TLinker/STM32F407VE_FLASH.ld",
        "-Wl,--gc-sections,--print-memory-usage,-Map=$target.map"
    )
    & "$Bin/arm-none-eabi-gcc.exe" @flags @files -o "$target.elf"
    if ($LASTEXITCODE) { throw "Build failed" }
    & "$Bin/arm-none-eabi-objcopy.exe" -O ihex "$target.elf" "$target.hex"
    if ($LASTEXITCODE) { throw "HEX generation failed" }
    & "$Bin/arm-none-eabi-objcopy.exe" -O binary "$target.elf" "$target.bin"
    if ($LASTEXITCODE) { throw "BIN generation failed" }
    & "$Bin/arm-none-eabi-objcopy.exe" -I ihex -O binary "$target.hex" "$target.check.bin"
    if ($LASTEXITCODE -or (Get-FileHash "$target.bin").Hash -ne (Get-FileHash "$target.check.bin").Hash) {
        throw "HEX verification failed"
    }
    $symbols = & "$Bin/arm-none-eabi-nm.exe" -n "$target.elf"
    if ($LASTEXITCODE -or ($symbols -match ' (HAL_CAN_|HAL_TIM_|bsp_pwm_|HAL_RCC_OscConfig)')) {
        throw "Unexpected firmware symbols or invalid ELF"
    }
    $symbols | Select-String ' g_battery_uart$| uwTick$| hadc1$| uart$'
    Get-FileHash "$target.hex"
} finally {
    Pop-Location
}
