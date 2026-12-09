/*
 * 文件说明：保存本次启动阶段及故障现场，供调试器在 RAM 中读取。
 * 错误路径不使用串口、延时或动态内存，故障停机前先调用 PWM 紧急关闭接口。
 * 接入位置：main 的启动检查点、Error_Handler、内核异常和 HAL 断言回调。
 */
#include "bsp_diagnostics.h"
#include "bsp_pwm.h"
#include "stm32f4xx_hal.h"

/* volatile 保留实际读写以便调试观察；不是跨复位存储，也不保证整个结构原子更新。 */
volatile bsp_diagnostics_t g_bsp_diagnostics;

/** 启动阶段调用一次；清除 RCC 标志后只能从快照读取原始复位原因。 */
void bsp_diagnostics_boot_begin(void)
{
    /* 必须先保存，再清标志；后续代码读取 g_bsp_diagnostics.reset_csr。 */
    g_bsp_diagnostics.reset_csr = RCC->CSR;
    __HAL_RCC_CLEAR_RESET_FLAGS();
    g_bsp_diagnostics.boot_stage = BSP_BOOT_RESET;
}

/** 写入最后完成的阶段；某步骤内部失败时，快照仍停留在它之前的检查点。 */
void bsp_diagnostics_set_stage(bsp_boot_stage_t stage)
{
    g_bsp_diagnostics.boot_stage = stage;
}

/** 故障终点，不返回；保留原启动阶段和断言位置，仅补充故障寄存器。 */
void bsp_fault_stop(bsp_fault_code_t code)
{
    __disable_irq();
    /* 定时器可在 CPU 停机时继续计数；故障入口主动将七路 PWM 比较值归零。 */
    bsp_pwm_emergency_stop();
    g_bsp_diagnostics.fault_code = code;
    /* IPSR 为 0 表示线程上下文；异常入口则保留当前异常编号，供调试时区分来源。 */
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

/** 仅保存文件名指针，故调用方须传入静态字符串；随后复用统一故障停机路径。 */
void bsp_assert_failed(const char *file, uint32_t line)
{
    g_bsp_diagnostics.assert_file = file;
    g_bsp_diagnostics.assert_line = line;
    bsp_fault_stop(BSP_FAULT_ASSERT);
}
