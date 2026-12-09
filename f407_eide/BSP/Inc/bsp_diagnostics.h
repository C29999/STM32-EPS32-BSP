/*********************************************************************************************************************
 * 文件名称：bsp_diagnostics.h
 * 文件说明：BSP 启动诊断与故障停机接口，用于板卡 bring-up 时定位复位原因、启动阶段和异常位置。
 * 适用工程：STM32F407 HAL 工程，通过 CubeMX 生成文件中的 USER CODE 区域接入启动及异常处理流程。
 *
 * 功能说明：
 *   1. 定义启动阶段、故障分类和诊断快照结构，并通过 g_bsp_diagnostics 向调试器提供观察数据。
 *   2. bsp_diagnostics_boot_begin 保存 RCC 复位状态后清除硬件复位标志，记录启动初始阶段。
 *   3. bsp_diagnostics_set_stage 记录最后完成的初始化步骤，帮助定位启动过程中停止的位置。
 *   4. bsp_fault_stop 保存故障类别、异常编号及 SCB 故障寄存器，关闭可屏蔽中断并停机等待调试。
 *      停机前调用 bsp_pwm_emergency_stop，将已经就绪的七路 PWM 立即归零并锁存。
 *   5. bsp_assert_failed 记录 HAL 参数断言的文件名和行号，再进入故障停机。
 *
 * 依赖关系：
 *   接口实现在 bsp_diagnostics.c 中，依赖 STM32 HAL 的 RCC 定义及 CMSIS 的内核寄存器接口。
 *   依赖 bsp_pwm 的无等待故障入口；PWM 初始化前不访问定时器寄存器。
 *   诊断快照位于 RAM，要求 C 运行时已完成 BSS 清零；故障记录不依赖 GPIO、HAL tick 或串口。
 *
 * 使用方法：
 *   1. 在 main 的 HAL_Init 之前调用一次 bsp_diagnostics_boot_begin，保留本次启动的复位状态。
 *   2. 在各初始化步骤返回后调用 bsp_diagnostics_set_stage，阶段更新由启动主线程负责。
 *   3. 将 Error_Handler 和内核异常处理入口接入 bsp_fault_stop，并传入对应的故障类别。
 *   4. 启用 HAL 完整参数断言后，由 assert_failed 回调调用 bsp_assert_failed。
 *   5. 停机后用调试器观察 g_bsp_diagnostics，结合 boot_stage、fault_code 和寄存器值定位问题。
 *
 * 注意事项：
 *   快照不是掉电或复位保留日志，复位后会由 C 运行时清零；故障停机接口不会返回或自动恢复。
 *   复位标志可能多位同时置位；MMFAR / BFAR 仅在 CFSR 中对应的有效标志置位时有效。
 *   严重的栈、RAM、总线损坏或 NMI 嵌套可能使记录不完整，应同时检查调试器中的寄存器状态。
 *   断言文件名只保存指针，调用时应传入生命周期足够长的字符串，例如 __FILE__。
 *
 * 修改说明：
 *   新增启动步骤或故障类型时同步维护枚举与调用位置；生成文件中的接入代码保留在 USER CODE 区域。
 *********************************************************************************************************************/

#ifndef BSP_DIAGNOSTICS_H
#define BSP_DIAGNOSTICS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 最后已完成的启动步骤；HAL_READY 不代表时基已经过实测。 */
typedef enum {
    BSP_BOOT_RESET = 0,
    BSP_BOOT_HAL_READY,
    BSP_BOOT_CLOCK_READY,
    BSP_BOOT_BOARD_READY,
    BSP_BOOT_RUNNING
} bsp_boot_stage_t;

/** 首轮 bring-up 的软件故障分类；详细原因结合 SCB 寄存器判断。 */
typedef enum {
    BSP_FAULT_NONE = 0,
    BSP_FAULT_HAL_INIT,
    BSP_FAULT_NMI,
    BSP_FAULT_HARD,
    BSP_FAULT_MEMORY,
    BSP_FAULT_BUS,
    BSP_FAULT_USAGE,
    BSP_FAULT_ASSERT
} bsp_fault_code_t;

/**
 * RAM 调试快照。复位后由 C 运行时清零，不是掉电/复位保留日志。
 * mmfar/bfar 仅在 CFSR 的 MMARVALID/BFARVALID 置位时有效。
 * 严重的栈、RAM 或总线损坏可能阻止快照完成，需同时检查调试器寄存器。
 */
typedef struct {
    bsp_boot_stage_t boot_stage; /* 最后完成的启动检查点，停机时保留。 */
    bsp_fault_code_t fault_code; /* 进入统一停机入口时传入的故障类别。 */
    uint32_t reset_csr;          /* 启动时、清复位标志之前的 RCC->CSR。 */
    uint32_t exception_number;   /* 故障入口读取的 IPSR；0 表示线程上下文。 */
    uint32_t cfsr;               /* 可配置故障状态：存储器管理、总线和用法故障。 */
    uint32_t hfsr;               /* HardFault 状态，配合 cfsr 判断升级的故障。 */
    uint32_t dfsr;               /* 调试故障状态快照。 */
    uint32_t afsr;               /* 辅助故障状态快照。 */
    uint32_t mmfar;              /* 存储器管理故障地址，须同时检查 cfsr 有效位。 */
    uint32_t bfar;               /* 总线故障地址，须同时检查 cfsr 有效位。 */
    const char *assert_file;     /* 断言文件名指针；未记录断言时为 NULL。 */
    uint32_t assert_line;        /* 与 assert_file 对应的源文件行号。 */
} bsp_diagnostics_t;

extern volatile bsp_diagnostics_t g_bsp_diagnostics;

/**
 * @brief 捕获本次启动的 RCC 复位状态，再清除硬件复位标志。
 * @pre C 运行时已清零 BSS。在 main 中、HAL_Init 前仅调用一次。
 * @return 无。复位标志可有多位同时置位，需结合参考手册解读。
 */
void bsp_diagnostics_boot_begin(void);

/**
 * @brief 记录最后完成的启动步骤。
 * @param stage 已完成的阶段；在对应初始化函数返回后更新。
 * @return 无。仅启动主线程调用。
 */
void bsp_diagnostics_set_stage(bsp_boot_stage_t stage);

/**
 * @brief 关闭可屏蔽中断、紧急关闭已就绪 PWM，保存故障寄存器并停机，等待调试器。
 * @param code 故障类别。
 * @return 不返回；保留 boot_stage，便于定位初始化中断点。
 * @note 可从错误入口或异常入口调用，不依赖 GPIO、HAL tick 或串口。
 *       不保证在 NMI 嵌套或栈/RAM 损坏时完整记录；不是系统恢复机制。
 */
void bsp_fault_stop(bsp_fault_code_t code);

/**
 * @brief 记录 HAL 参数断言位置，再进入故障停机。
 * @param file 文件名静态字符串（通常为 __FILE__）；不复制字符串。
 * @param line 发生断言的源文件行号。
 * @return 不返回。由 CubeMX 的 assert_failed 回调接入。
 */
void bsp_assert_failed(const char *file, uint32_t line);

#ifdef __cplusplus
}
#endif

#endif /* BSP_DIAGNOSTICS_H */
