/*********************************************************************************************************************
 * 文件名称：bsp_battery.c
 * 文件说明：实现电池采样的软件等待、HAL 单次转换、平均与加载分压模型；公开接口说明见 bsp_battery.h。
 * 调用约束：由主循环独占 ADC1，CubeMX 负责 ADC/GPIO 初始化；此文件不配置引脚或控制 BAT_SENSE_EN。
 *********************************************************************************************************************/

#include "bsp_battery.h"
#include "board_pins.h"
#include "adc.h"
#include <stdbool.h>
#include <stddef.h>

static bool s_initialized; /* 区分从未初始化与初始化后尚在等待的情况。 */
static bool s_settled;     /* 软件等待完成后锁存；不表示硬件使能信号已经被检测。 */
static uint32_t s_init_ms; /* 最近一次 init 的 HAL tick，重复初始化会重新开始等待。 */

/** 校验参考电压参数；返回 true 表示处于本接口接受的毫伏范围。 */
static bool battery_reference_valid(uint32_t reference_mv)
{
    return reference_mv >= BSP_BATTERY_REFERENCE_MIN_MV &&
           reference_mv <= BSP_BATTERY_REFERENCE_MAX_MV;
}

/** 将 HAL 返回值映射为 BSP 状态；不访问硬件。 */
static bsp_battery_status_t battery_hal_status(HAL_StatusTypeDef status)
{
    switch (status) {
    case HAL_OK:      return BSP_BATTERY_OK;
    case HAL_BUSY:    return BSP_BATTERY_BUSY;
    case HAL_TIMEOUT: return BSP_BATTERY_TIMEOUT;
    default:         return BSP_BATTERY_ADC_ERROR;
    }
}

/** 检查软件等待是否结束；完成后锁存就绪，避免 tick 再次回绕时重新进入等待。 */
static bsp_battery_status_t battery_check_ready(void)
{
    if (!s_initialized) {
        return BSP_BATTERY_NOT_INITIALIZED;
    }
    if (!s_settled) {
        if ((uint32_t)(HAL_GetTick() - s_init_ms) < BSP_BATTERY_STARTUP_WAIT_MS) {
            return BSP_BATTERY_NOT_READY;
        }
        s_settled = true;
    }
    return BSP_BATTERY_OK;
}

/** 记录 HAL tick 并清除就绪标记；具体前提见头文件。 */
void bsp_battery_init(void)
{
    s_init_ms = HAL_GetTick();
    s_settled = false;
    s_initialized = true;
}

/** 读取一次；只有拿到合法结果且停止 ADC 成功后才更新调用方的 raw。 */
bsp_battery_status_t bsp_battery_read_raw(uint16_t *raw)
{
    bsp_battery_status_t status;
    HAL_StatusTypeDef hal_status;
    HAL_StatusTypeDef stop_status;
    uint32_t value;

    if (raw == NULL) {
        return BSP_BATTERY_INVALID_ARGUMENT;
    }
    status = battery_check_ready();
    if (status != BSP_BATTERY_OK) {
        return status;
    }
    hal_status = HAL_ADC_Start(&hadc1);
    if (hal_status != HAL_OK) {
        /* 未取得 ADC 时不调用 Stop，尤其不能停止另一个占用者的转换。 */
        return battery_hal_status(hal_status);
    }
    /* Start 成功后本次读取负责 Stop；轮询依赖 HAL tick，不能在关中断时调用。 */
    hal_status = HAL_ADC_PollForConversion(&hadc1, BSP_BATTERY_ADC_TIMEOUT_MS);
    if (hal_status != HAL_OK) {
        stop_status = HAL_ADC_Stop(&hadc1);
        /* 清理失败优先报告，提示 ADC 可能没有恢复到可用状态。 */
        return battery_hal_status(stop_status == HAL_OK ? hal_status : stop_status);
    }
    value = HAL_ADC_GetValue(&hadc1);
    stop_status = HAL_ADC_Stop(&hadc1);
    if (stop_status != HAL_OK) {
        return battery_hal_status(stop_status);
    }
    if (value > BSP_BATTERY_ADC_MAX_COUNT) {
        return BSP_BATTERY_ADC_ERROR;
    }
    if (value == BSP_BATTERY_ADC_MAX_COUNT) {
        /* 满量程无法区分刚好到顶和输入过高，统一拒绝生成看似有效的电压值。 */
        return BSP_BATTERY_SATURATED;
    }
    *raw = (uint16_t)value;
    return BSP_BATTERY_OK;
}

/** 将一个编码换算为引脚电压及保护后母线电压，保留完整乘积到最后一步才舍入。 */
bsp_battery_status_t bsp_battery_convert_raw(uint16_t raw, uint32_t reference_mv,
                                           bsp_battery_sample_t *sample)
{
    /* ADC 端下拉通过串联电阻加载分压节点，不能只用 (Rtop + Rbottom) / Rbottom。
     * K = Vbus / Vadc
     *   = ((Rtop + Rbottom) * (Rseries + Rload) + Rtop * Rbottom) / (Rbottom * Rload)。
     * 电阻乘积和 raw * reference_mv * gain_num 使用 64 位，避免中间结果溢出。 */
    const uint64_t top = BOARD_BATTERY_R_TOP_OHM;
    const uint64_t bottom = BOARD_BATTERY_R_BOTTOM_OHM;
    const uint64_t series = BOARD_BATTERY_R_SERIES_OHM;
    const uint64_t load = BOARD_BATTERY_R_LOAD_OHM;
    const uint64_t gain_num = (top + bottom) * (series + load) + top * bottom;
    const uint64_t gain_den = bottom * load;
    const uint64_t divisor = BSP_BATTERY_ADC_MAX_COUNT * gain_den;
    bsp_battery_sample_t result = {0};

    if (sample == NULL || !battery_reference_valid(reference_mv) || raw > BSP_BATTERY_ADC_MAX_COUNT) {
        return BSP_BATTERY_INVALID_ARGUMENT;
    }
    if (raw == BSP_BATTERY_ADC_MAX_COUNT) {
        return BSP_BATTERY_SATURATED;
    }
    result.raw = raw;
    result.reference_mv = reference_mv;
    result.adc_mv = ((uint32_t)raw * reference_mv + BSP_BATTERY_ADC_MAX_COUNT / 2U) /
                    BSP_BATTERY_ADC_MAX_COUNT;
    /* 母线电压直接由原始编码计算，避免把 adc_mv 的整数舍入误差再放大 K 倍。 */
    result.bus_mv = (uint32_t)(((uint64_t)raw * reference_mv * gain_num + divisor / 2U) / divisor);
    *sample = result;
    return BSP_BATTERY_OK;
}

/** 采集完整的 16 个样本后再发布结果，失败不会把部分数据作为成功样本返回。 */
bsp_battery_status_t bsp_battery_read(uint32_t reference_mv, bsp_battery_sample_t *sample)
{
    uint32_t sum = 0U;
    uint16_t raw;

    if (sample == NULL || !battery_reference_valid(reference_mv)) {
        return BSP_BATTERY_INVALID_ARGUMENT;
    }
    for (uint32_t i = 0U; i < BSP_BATTERY_AVERAGE_COUNT; ++i) {
        const bsp_battery_status_t status = bsp_battery_read_raw(&raw);
        if (status != BSP_BATTERY_OK) {
            return status;
        }
        sum += raw;
    }
    /* 加半个除数实现正数四舍五入；任一单点失败已提前返回，不发布部分平均值。 */
    raw = (uint16_t)((sum + BSP_BATTERY_AVERAGE_COUNT / 2U) / BSP_BATTERY_AVERAGE_COUNT);
    return bsp_battery_convert_raw(raw, reference_mv, sample);
}
