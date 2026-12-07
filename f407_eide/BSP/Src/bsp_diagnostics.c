#include "bsp_diagnostics.h"
#include "stm32f4xx_hal.h"

volatile bsp_diagnostics_t g_bsp_diagnostics;

void bsp_diagnostics_boot_begin(void)
{
    /* 必须先保存，再清标志；后续代码读取 g_bsp_diagnostics.reset_csr。 */
    g_bsp_diagnostics.reset_csr = RCC->CSR;
    __HAL_RCC_CLEAR_RESET_FLAGS();
    g_bsp_diagnostics.boot_stage = BSP_BOOT_RESET;
}

void bsp_diagnostics_set_stage(bsp_boot_stage_t stage)
{
    g_bsp_diagnostics.boot_stage = stage;
}

void bsp_fault_stop(bsp_fault_code_t code)
{
    __disable_irq();
    g_bsp_diagnostics.fault_code = code;
    g_bsp_diagnostics.exception_number = __get_IPSR();
    g_bsp_diagnostics.cfsr = SCB->CFSR;
    g_bsp_diagnostics.hfsr = SCB->HFSR;
    g_bsp_diagnostics.dfsr = SCB->DFSR;
    g_bsp_diagnostics.afsr = SCB->AFSR;
    g_bsp_diagnostics.mmfar = SCB->MMFAR;
    g_bsp_diagnostics.bfar = SCB->BFAR;
    /* 确保写入完成；不插入 BKPT，避免无调试器时触发另一次异常。 */
    __DSB();
    for (;;) {
        __NOP();
    }
}

void bsp_assert_failed(const char *file, uint32_t line)
{
    g_bsp_diagnostics.assert_file = file;
    g_bsp_diagnostics.assert_line = line;
    bsp_fault_stop(BSP_FAULT_ASSERT);
}
