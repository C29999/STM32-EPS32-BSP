/*********************************************************************************************************************
 * 文件名称：bsp_battery.h
 * 文件说明：BSP 电池母线电压采样接口，封装 ADC 单次读取、多次平均和分压换算。
 * 适用工程：STM32F407 HAL + CubeMX；PC0 / ADC1_IN10，12 位右对齐、软件触发、480 周期采样。
 *
 * 功能说明：
 *   1. bsp_battery_init 建立上电等待起点；等待期间读取立即返回 NOT_READY，不阻塞启动。
 *   2. bsp_battery_read_raw 获取一次原始值；bsp_battery_read 采集 16 次并返回平均值及毫伏数。
 *   3. bsp_battery_convert_raw 可独立换算原始值，便于离线测试和使用实测参考电压校准。
 *   4. 通过状态码区分未初始化、等待、参数错误、ADC 忙、超时、硬件错误和满量程。
 *
 * 硬件连接：
 *   BAT_SENSE_PROTECTED 经 R11/R10 各 68.1k 分压，R9=10k 接地、C18=100nF 滤波。
 *   U3/TMUX1511 后串 R12=1k、R13=0 欧到 PC0，PC0 另有 R14=100k 下拉。
 *   BAT_SENSE_EN 由 U4/TLV809EA29DBZR 控制，未接 MCU；本模块不配置使能 GPIO。
 *   实际测量点是输入保护器件之后的母线，不能据此直接声称得到电池端电压或剩余电量百分比。
 *
 * 依赖与使用方法：
 *   1. 在 .ioc 中配置 ADC1 通道 10，先完成 HAL、时钟、GPIO 和 MX_ADC1_Init，再调用 bsp_board_init。
 *      bsp_board_init 内调用 bsp_battery_init；单独使用模块时也可直接调用后者。
 *   2. 在主循环调用 bsp_battery_read(BSP_BATTERY_DEFAULT_REFERENCE_MV, &sample)，只在 OK 时使用结果。
 *   3. 板子回来后测量 VREF+/VDDA，把实测毫伏数传给 read 或 convert_raw，默认 3300 仅为标称值。
 *   4. 分压参数集中在 board_pins.h，标称系数为 16.1282，已计入串联电阻和 100k 下拉负载。
 *
 * 注意事项：
 *   本模块独占 ADC1，仅主循环调用；禁止与 ISR、DMA、其他任务或其他通道共享该 ADC。
 *   读取为有限超时的阻塞操作，每次转换最多等待约 5ms 加一个 tick；16 次平均最坏约 96ms 加开销。
 *   HAL tick 必须持续运行；关闭中断或暂停时基时不能依赖超时退出。正常转换耗时需实板验证。
 *   初始化后的 1000ms 仅是软件等待窗口，不能检测 BAT_SENSE_EN 或运行中的电源跌落。
 *   任意一次采样达到 4095 返回 SATURATED；所有失败均保持输出参数原值，调用方须检查状态防止误用旧值。
 *   电压模型忽略模拟开关导通电阻、漏电和 ADC 误差；毫伏整数格式不代表 1mV 的实测精度。
 *
 * 修改说明：
 *   引脚、ADC 通道、分辨率与时序通过 CubeMX 修改；同步调整板级参数并进行软件测试和实板标定。
 *********************************************************************************************************************/

#ifndef BSP_BATTERY_H
#define BSP_BATTERY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BSP_BATTERY_ADC_MAX_COUNT        4095U /* 12 位 ADC 的最大编码，命中时按饱和处理。 */
#define BSP_BATTERY_DEFAULT_REFERENCE_MV 3300U /* VREF+/VDDA 标称值，实板应测量后替换。 */
#define BSP_BATTERY_REFERENCE_MIN_MV     1800U /* 当前接口接受的参考电压下限。 */
#define BSP_BATTERY_REFERENCE_MAX_MV     3600U /* 当前接口接受的参考电压上限。 */
#define BSP_BATTERY_AVERAGE_COUNT          16U /* 每次电压读取的采样次数。 */
#define BSP_BATTERY_STARTUP_WAIT_MS      1000U /* 电源监控释放与模拟前端稳定的保守等待时间。 */
#define BSP_BATTERY_ADC_TIMEOUT_MS          5U /* 每次 HAL ADC 转换轮询的超时参数。 */

/** 调用结果；OK 才表示本次输出参数已更新。 */
typedef enum {
    BSP_BATTERY_OK = 0,             /* 成功取得或换算一组数据。 */
    BSP_BATTERY_NOT_INITIALIZED,    /* 尚未调用 bsp_battery_init。 */
    BSP_BATTERY_NOT_READY,          /* 初始化后的软件等待窗口尚未结束。 */
    BSP_BATTERY_INVALID_ARGUMENT,   /* 空指针、超出 12 位范围或参考电压不在约定范围。 */
    BSP_BATTERY_BUSY,               /* HAL 报告 ADC 忙，检查是否被其他代码占用。 */
    BSP_BATTERY_TIMEOUT,            /* 本次 ADC 转换超时。 */
    BSP_BATTERY_ADC_ERROR,          /* HAL 操作或 ADC 返回值异常。 */
    BSP_BATTERY_SATURATED           /* 至少一个原始值达到最大编码，电压不再可信。 */
} bsp_battery_status_t;

/** 一组成功的采样结果；raw 是四舍五入后的 16 次平均编码（纯换算接口则为传入编码）。 */
typedef struct {
    uint16_t raw;           /* ADC 原始编码。 */
    uint32_t adc_mv;        /* PC0 引脚电压，单位 mV。 */
    uint32_t bus_mv;        /* BAT_SENSE_PROTECTED 节点电压，单位 mV。 */
    uint32_t reference_mv;  /* 本次换算采用的 VREF+/VDDA，单位 mV。 */
} bsp_battery_sample_t;

/**
 * @brief 初始化软件采样状态，重新开始 1000ms 等待窗口，不执行延时。
 * @pre HAL、系统时钟、GPIO、MX_ADC1_Init 已完成，HAL tick 正常运行。
 * @note 不重复初始化 ADC/GPIO；仅主循环调用，重复调用会重新计时。
 * @return 无。
 */
void bsp_battery_init(void);

/**
 * @brief 同步读取一次 ADC 原始值。
 * @param raw 成功时接收 0..4094；失败时保持原值，不得为空。
 * @pre 已完成 bsp_battery_init；仅主循环调用且独占 ADC1。
 * @return OK、NOT_INITIALIZED、NOT_READY、INVALID_ARGUMENT、BUSY、TIMEOUT、ADC_ERROR 或 SATURATED。
 * @note 等待窗口内立即返回；开始转换后按 BSP_BATTERY_ADC_TIMEOUT_MS 有限轮询并停止 ADC。
 */
bsp_battery_status_t bsp_battery_read_raw(uint16_t *raw);

/**
 * @brief 同步采集 16 次、平均并换算电压；任意一次失败即终止整组读取。
 * @param reference_mv VREF+/VDDA 的毫伏值，范围 1800..3600；未标定时可传入默认宏。
 * @param sample 成功时接收整组结果；失败时保持原值，不得为空。
 * @pre 与 bsp_battery_read_raw 相同；没有内部周期调度，由应用层决定读取频率。
 * @return 与 read_raw 相同；失败后不发布部分平均结果。
 */
bsp_battery_status_t bsp_battery_read(uint32_t reference_mv, bsp_battery_sample_t *sample);

/**
 * @brief 根据原始编码、参考电压和板级分压参数换算电压，不访问硬件、不依赖初始化。
 * @param raw 12 位 ADC 编码；4095 返回 SATURATED，大于 4095 返回 INVALID_ARGUMENT。
 * @param reference_mv VREF+/VDDA 的毫伏值，范围 1800..3600。
 * @param sample 成功时写入结果，失败时保持原值，不得为空。
 * @return OK、INVALID_ARGUMENT 或 SATURATED。
 * @note 使用 64 位整数一次计算后舍入，避免先舍入引脚电压放大误差。
 */
bsp_battery_status_t bsp_battery_convert_raw(uint16_t raw, uint32_t reference_mv,
                                           bsp_battery_sample_t *sample);

#ifdef __cplusplus
}
#endif

#endif /* BSP_BATTERY_H */
