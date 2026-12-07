/* 编译实际 bsp_battery.c；模拟 HAL 边界，验证换算、时序门控和错误清理，不模拟模拟电路。 */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include "bsp_battery.h"
#include "adc.h"

ADC_HandleTypeDef hadc1;
static uint32_t tick;
static uint32_t values[BSP_BATTERY_AVERAGE_COUNT];
static unsigned starts, polls, value_reads, stops;
static unsigned poll_fail_at;
static int active;
static HAL_StatusTypeDef start_result, poll_result, stop_result;

uint32_t HAL_GetTick(void) { return tick; }

/* 检查启动对象及转换生命周期。 */
HAL_StatusTypeDef HAL_ADC_Start(ADC_HandleTypeDef *adc)
{
    assert(adc == &hadc1 && !active);
    ++starts;
    if (start_result == HAL_OK) { active = 1; }
    return start_result;
}

/* 定点故障注入，用于模拟整组平均中途转换失败。 */
HAL_StatusTypeDef HAL_ADC_PollForConversion(ADC_HandleTypeDef *adc, uint32_t timeout_ms)
{
    assert(adc == &hadc1 && active && timeout_ms == BSP_BATTERY_ADC_TIMEOUT_MS);
    return polls++ == poll_fail_at ? poll_result : HAL_OK;
}

/* 仅允许在已启动转换时取值，不允许越过固定样本数。 */
uint32_t HAL_ADC_GetValue(ADC_HandleTypeDef *adc)
{
    assert(adc == &hadc1 && active && value_reads < BSP_BATTERY_AVERAGE_COUNT);
    return values[value_reads++];
}

/* 记录停止动作；失败时模拟硬件仍处于活动状态。 */
HAL_StatusTypeDef HAL_ADC_Stop(ADC_HandleTypeDef *adc)
{
    assert(adc == &hadc1 && active);
    ++stops;
    if (stop_result == HAL_OK) { active = 0; }
    return stop_result;
}

/* 清除 HAL 替身状态；不替代被测 BSP 的初始化。 */
static void reset_fake(void)
{
    tick = 0U;
    starts = polls = value_reads = stops = 0U;
    active = 0;
    poll_fail_at = UINT_MAX;
    start_result = poll_result = stop_result = HAL_OK;
    for (unsigned i = 0U; i < BSP_BATTERY_AVERAGE_COUNT; ++i) { values[i] = 1800U; }
}

/* 建立已过上电等待窗口的独立场景。 */
static void ready_fake(void)
{
    reset_fake();
    bsp_battery_init();
    tick = BSP_BATTERY_STARTUP_WAIT_MS;
}

/* 失败时四个输出字段都必须保持原值。 */
static void unchanged(const bsp_battery_sample_t *sample)
{
    assert(sample->raw == 123U && sample->adc_mv == 456U);
    assert(sample->bus_mv == 789U && sample->reference_mv == 3210U);
}

/* 首次未初始化、等待边界、tick 回绕、就绪锁存和重新初始化。 */
static void test_startup(void)
{
    uint16_t raw = 99U;
    reset_fake();
    assert(bsp_battery_read_raw(NULL) == BSP_BATTERY_INVALID_ARGUMENT);
    assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_NOT_INITIALIZED);
    assert(starts == 0U && raw == 99U);
    tick = UINT32_MAX - 500U;
    bsp_battery_init();
    tick = 498U;
    assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_NOT_READY && starts == 0U);
    tick = 499U;
    assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_OK && raw == 1800U);
    assert(starts == 1U && polls == 1U && value_reads == 1U && stops == 1U && !active);
    /* 模拟下一个 tick 周期回到起点：已经就绪后不能再次产生等待窗口。 */
    tick = UINT32_MAX - 500U;
    assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_OK);
    bsp_battery_init();
    assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_NOT_READY && starts == 2U);
}

/* 以独立的标称传递系数计算参考结果，并检查全量程单调性与 VDDA 变化。 */
static void test_conversion(void)
{
    const uint32_t references[] = {1800U, 3000U, 3300U, 3600U};
    bsp_battery_sample_t sample = {123U, 456U, 789U, 3210U};
    assert(bsp_battery_convert_raw(1U, 3300U, NULL) == BSP_BATTERY_INVALID_ARGUMENT);
    assert(bsp_battery_convert_raw(4096U, 3300U, &sample) == BSP_BATTERY_INVALID_ARGUMENT);
    assert(bsp_battery_convert_raw(UINT16_MAX, 3300U, &sample) == BSP_BATTERY_INVALID_ARGUMENT);
    assert(bsp_battery_convert_raw(4095U, 3300U, &sample) == BSP_BATTERY_SATURATED);
    assert(bsp_battery_convert_raw(1U, 1799U, &sample) == BSP_BATTERY_INVALID_ARGUMENT);
    assert(bsp_battery_convert_raw(1U, 3601U, &sample) == BSP_BATTERY_INVALID_ARGUMENT);
    assert(bsp_battery_convert_raw(1U, UINT32_MAX, &sample) == BSP_BATTERY_INVALID_ARGUMENT);
    unchanged(&sample);
    for (unsigned ref = 0U; ref < sizeof(references) / sizeof(references[0]); ++ref) {
        uint32_t previous = 0U;
        for (uint16_t raw = 0U; raw < 4095U; ++raw) {
            const long double pin_mv = (long double)raw * references[ref] / 4095.0L;
            const uint32_t expected = (uint32_t)(pin_mv * 16.1282L + 0.5L);
            assert(bsp_battery_convert_raw(raw, references[ref], &sample) == BSP_BATTERY_OK);
            assert(sample.raw == raw && sample.reference_mv == references[ref]);
            assert(sample.adc_mv == (uint32_t)(pin_mv + 0.5L));
            assert(sample.bus_mv == expected && sample.bus_mv >= previous);
            previous = sample.bus_mv;
        }
    }
    assert(bsp_battery_convert_raw(1800U, 3300U, &sample) == BSP_BATTERY_OK);
    assert(sample.bus_mv == 23395U && sample.adc_mv == 1451U);
}

/* 启动失败不停止其他占用者；已启动的超时、异常取值及停止失败都不得发布样本。 */
static void test_failures(void)
{
    uint16_t raw = 99U;
    ready_fake();
    start_result = HAL_BUSY;
    assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_BUSY);
    assert(polls == 0U && stops == 0U && raw == 99U);
    start_result = HAL_ERROR;
    assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_ADC_ERROR && stops == 0U);
    start_result = HAL_TIMEOUT;
    assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_TIMEOUT && stops == 0U);

    const HAL_StatusTypeDef failures[] = {HAL_TIMEOUT, HAL_ERROR, HAL_BUSY};
    const bsp_battery_status_t statuses[] = {BSP_BATTERY_TIMEOUT, BSP_BATTERY_ADC_ERROR, BSP_BATTERY_BUSY};
    for (unsigned i = 0U; i < 3U; ++i) {
        ready_fake();
        poll_fail_at = 0U;
        poll_result = failures[i];
        assert(bsp_battery_read_raw(&raw) == statuses[i]);
        assert(stops == 1U && value_reads == 0U && !active && raw == 99U);
        /* 清理成功后下一次应能恢复采样，不需要重新开始 1000ms 等待。 */
        assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_OK && raw == 1800U);
        raw = 99U;
    }
    ready_fake();
    stop_result = HAL_ERROR;
    assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_ADC_ERROR && raw == 99U && active);
    ready_fake();
    poll_fail_at = 0U;
    poll_result = HAL_TIMEOUT;
    stop_result = HAL_ERROR;
    assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_ADC_ERROR && stops == 1U && raw == 99U);
    ready_fake();
    values[0] = 4095U;
    assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_SATURATED && raw == 99U && !active);
    ready_fake();
    values[0] = 65536U;
    assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_ADC_ERROR && raw == 99U && !active);
    ready_fake();
    values[0] = 0U;
    assert(bsp_battery_read_raw(&raw) == BSP_BATTERY_OK && raw == 0U);
}

/* 平均与舍入；中途故障或单个饱和值必须废弃整组，不能被均值掩盖。 */
static void test_average(void)
{
    bsp_battery_sample_t sample = {123U, 456U, 789U, 3210U};
    ready_fake();
    assert(bsp_battery_read(3300U, NULL) == BSP_BATTERY_INVALID_ARGUMENT);
    assert(bsp_battery_read(0U, &sample) == BSP_BATTERY_INVALID_ARGUMENT && starts == 0U);
    unchanged(&sample);
    for (unsigned i = 0U; i < BSP_BATTERY_AVERAGE_COUNT; ++i) { values[i] = 1000U + i; }
    assert(bsp_battery_read(3000U, &sample) == BSP_BATTERY_OK);
    assert(sample.raw == 1008U && sample.reference_mv == 3000U);
    assert(starts == 16U && polls == 16U && value_reads == 16U && stops == 16U && !active);

    sample = (bsp_battery_sample_t){123U, 456U, 789U, 3210U};
    ready_fake();
    poll_fail_at = 7U;
    poll_result = HAL_TIMEOUT;
    assert(bsp_battery_read(3300U, &sample) == BSP_BATTERY_TIMEOUT);
    assert(starts == 8U && value_reads == 7U && stops == 8U && !active);
    unchanged(&sample);
    ready_fake();
    values[7] = 4095U;
    assert(bsp_battery_read(3300U, &sample) == BSP_BATTERY_SATURATED);
    assert(starts == 8U && value_reads == 8U && stops == 8U && !active);
    unchanged(&sample);
    ready_fake();
    for (unsigned i = 0U; i < BSP_BATTERY_AVERAGE_COUNT; ++i) { values[i] = 4094U; }
    assert(bsp_battery_read(3600U, &sample) == BSP_BATTERY_OK && sample.raw == 4094U);
}

int main(void)
{
    test_startup();
    test_conversion();
    test_failures();
    test_average();
    puts("PASS: battery startup/wrap, 16380 conversion points, averaging, HAL errors/cleanup, saturation, output preservation");
    return 0;
}
