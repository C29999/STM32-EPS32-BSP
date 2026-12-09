/* 测实际 BSP；替身只定义 HAL 边界和预装载语义，不证明物理波形。 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bsp_thruster.h"
#include "bsp_servo.h"
#include "tim.h"

TIM_TypeDef test_tim1, test_tim3, test_tim9;
TIM_HandleTypeDef htim1 = {TIM1}, htim3 = {TIM3}, htim9 = {TIM9};
static uint32_t tick, primask, pclk1 = 16000000U, pclk2 = 16000000U;
static RCC_ClkInitTypeDef clocks;
static unsigned starts, fail_start;
uint32_t HAL_GetTick(void) { return tick; }
uint32_t test_get_primask(void) { return primask; }
void test_disable_irq(void) { primask = 1U; }
void test_set_primask(uint32_t value) { primask = value; }
void test_dsb(void) {}
uint32_t HAL_RCC_GetPCLK1Freq(void) { return pclk1; }
uint32_t HAL_RCC_GetPCLK2Freq(void) { return pclk2; }
void HAL_RCC_GetClockConfig(RCC_ClkInitTypeDef *out, uint32_t *latency) { *out = clocks; *latency = 0U; }

static uint32_t *ccmr(TIM_TypeDef *timer, uint32_t ch) { return ch < 8U ? &timer->CCMR1 : &timer->CCMR2; }
static uint32_t preload_mask(uint32_t ch) { return 8U << ((ch % 8U) * 2U); }
void test_tim_preload(TIM_HandleTypeDef *timer, uint32_t ch, int enabled)
{
    assert(primask == 1U && ch <= TIM_CHANNEL_4);
    if (enabled) { *ccmr(timer->Instance, ch) |= preload_mask(ch); }
    else { *ccmr(timer->Instance, ch) &= ~preload_mask(ch); }
}
void test_tim_set_compare(TIM_HandleTypeDef *timer, uint32_t ch, uint32_t value)
{
    assert(primask == 1U && ch <= TIM_CHANNEL_4);
    timer->Instance->CCR[ch / 4U] = value;
    if ((*ccmr(timer->Instance, ch) & preload_mask(ch)) == 0U) {
        timer->Instance->active[ch / 4U] = value;
    }
}
HAL_StatusTypeDef HAL_TIM_PWM_Start(TIM_HandleTypeDef *timer, uint32_t ch)
{
    assert(primask == 1U);
    assert(timer->Instance->CCR[ch / 4U] == 0U && timer->Instance->active[ch / 4U] == 0U);
    ++starts;
    if (starts == fail_start) { return HAL_ERROR; }
    timer->Instance->CCER |= 1U << ch;
    timer->Instance->CR1 |= 1U;
    return HAL_OK;
}
static void update(TIM_TypeDef *timer)
{
    for (unsigned i = 0U; i < 4U; ++i) { timer->active[i] = timer->CCR[i]; }
}
static void initialize_registers(void)
{
    test_tim1 = (TIM_TypeDef){.PSC = 15U, .ARR = 19999U, .CCMR1 = 0x6868U, .CCMR2 = 0x6868U};
    test_tim3 = (TIM_TypeDef){.PSC = 15U, .ARR = 19999U, .CCMR1 = 0x6868U};
    test_tim9 = (TIM_TypeDef){.PSC = 15U, .ARR = 19999U, .CCMR1 = 0x68U};
}
static bsp_pwm_snapshot_t snapshot(bsp_pwm_channel_t ch)
{
    bsp_pwm_snapshot_t s;
    assert(bsp_pwm_get_snapshot(ch, &s) == BSP_PWM_OK);
    return s;
}
/* 数值仅为测试夹具，不能作为实际电调或舵机规格。 */
static bsp_pwm_config_t config(void)
{
    return (bsp_pwm_config_t){true, 20000U, 1000U, 2000U, 1500U, 500U, BSP_PWM_FAILSAFE_DISABLE};
}
static void test_parameters(void)
{
    bsp_pwm_config_t c = config();
    assert(bsp_thruster_configure((bsp_thruster_id_t)-1, &c) == BSP_PWM_BAD_ARGUMENT);
    assert(bsp_thruster_start(BSP_THRUSTER_COUNT) == BSP_PWM_BAD_ARGUMENT);
    assert(bsp_servo_start(BSP_SERVO_COUNT) == BSP_PWM_BAD_ARGUMENT);
    assert(bsp_servo_set_pulse_us((bsp_servo_id_t)-1, 1500U) == BSP_PWM_BAD_ARGUMENT);
    assert(bsp_pwm_get_snapshot(BSP_PWM_CHANNEL_COUNT, NULL) == BSP_PWM_BAD_ARGUMENT);
    assert(bsp_servo_configure(BSP_SERVO_1, NULL) == BSP_PWM_BAD_ARGUMENT);
    assert(bsp_pwm_start(BSP_PWM_THRUSTER_1) == BSP_PWM_BAD_STATE);
    c.device_confirmed = false;
    assert(bsp_thruster_configure(BSP_THRUSTER_1, &c) == BSP_PWM_NOT_CONFIRMED);
    c = config(); c.period_us = 2500U;
    assert(bsp_thruster_configure(BSP_THRUSTER_1, &c) == BSP_PWM_HW_CONFIG);
    c = config(); c.min_pulse_us = 0U;
    assert(bsp_thruster_configure(BSP_THRUSTER_1, &c) == BSP_PWM_OUT_OF_RANGE);
    c = config(); c.min_pulse_us = 2001U;
    assert(bsp_thruster_configure(BSP_THRUSTER_1, &c) == BSP_PWM_OUT_OF_RANGE);
    c = config(); c.max_pulse_us = 20000U;
    assert(bsp_thruster_configure(BSP_THRUSTER_1, &c) == BSP_PWM_OUT_OF_RANGE);
    c = config(); c.safe_pulse_us = 999U;
    assert(bsp_thruster_configure(BSP_THRUSTER_1, &c) == BSP_PWM_OUT_OF_RANGE);
    c = config(); c.safe_pulse_us = UINT32_MAX;
    assert(bsp_thruster_configure(BSP_THRUSTER_1, &c) == BSP_PWM_OUT_OF_RANGE);
    c = config(); c.command_timeout_ms = 0U;
    assert(bsp_thruster_configure(BSP_THRUSTER_1, &c) == BSP_PWM_OUT_OF_RANGE);
    c = config(); c.command_timeout_ms = 0x80000000U;
    assert(bsp_thruster_configure(BSP_THRUSTER_1, &c) == BSP_PWM_OUT_OF_RANGE);
    c = config(); c.failsafe = (bsp_pwm_failsafe_t)-1;
    assert(bsp_thruster_configure(BSP_THRUSTER_1, &c) == BSP_PWM_BAD_ARGUMENT);
    assert(snapshot(BSP_PWM_THRUSTER_1).state == BSP_PWM_UNCONFIGURED);
}
static void test_mapping_and_preload(void)
{
    const bsp_pwm_config_t c = config();
    for (unsigned i = 0U; i < BSP_THRUSTER_COUNT; ++i) {
        assert(bsp_thruster_configure((bsp_thruster_id_t)i, &c) == BSP_PWM_OK);
        assert(bsp_thruster_start((bsp_thruster_id_t)i) == BSP_PWM_OK);
        assert(bsp_thruster_set_pulse_us((bsp_thruster_id_t)i, 1000U + i * 100U) == BSP_PWM_OK);
    }
    for (unsigned i = 0U; i < BSP_SERVO_COUNT; ++i) {
        assert(bsp_servo_configure((bsp_servo_id_t)i, &c) == BSP_PWM_OK);
        assert(bsp_servo_start((bsp_servo_id_t)i) == BSP_PWM_OK);
        assert(bsp_servo_set_pulse_us((bsp_servo_id_t)i, 1900U + i * 100U) == BSP_PWM_OK);
    }
    for (unsigned i = 0U; i < 4U; ++i) {
        assert(test_tim1.CCR[i] == 1000U + i * 100U && test_tim1.active[i] == 0U);
    }
    assert(test_tim9.CCR[0] == 1400U && test_tim9.active[0] == 0U);
    assert(test_tim3.CCR[0] == 1900U && test_tim3.CCR[1] == 2000U && test_tim3.active[1] == 0U);
    update(TIM1); update(TIM3); update(TIM9);
    test_tim1.CNT = 1700U;
    assert(bsp_thruster_stop(BSP_THRUSTER_1) == BSP_PWM_OK);
    assert(test_tim1.active[0] == 1000U && test_tim1.CCR[0] == 0U && test_tim1.CNT == 1700U);
    assert(test_tim1.CCR[1] == 1100U && test_tim1.CCER == 0x1111U);
    update(TIM1);
    assert(test_tim1.active[0] == 0U && test_tim1.active[1] == 1100U);
    assert(bsp_thruster_start(BSP_THRUSTER_1) == BSP_PWM_OK);
    assert(test_tim1.active[0] == 0U && test_tim1.CCR[0] == 1500U);
    assert(test_tim1.CNT == 1700U); /* 中周期启动只写预装载，不重置共用计数器。 */
    update(TIM1);
    assert(test_tim1.active[0] == 1500U);
    assert(bsp_thruster_configure(BSP_THRUSTER_1, &c) == BSP_PWM_BAD_STATE);
    assert(bsp_thruster_start(BSP_THRUSTER_1) == BSP_PWM_BAD_STATE);
    assert(bsp_thruster_set_pulse_us(BSP_THRUSTER_1, 999U) == BSP_PWM_OUT_OF_RANGE);
    assert(bsp_thruster_set_pulse_us(BSP_THRUSTER_1, 2001U) == BSP_PWM_OUT_OF_RANGE);
    assert(test_tim1.CCR[0] == 1500U);
    assert(bsp_pwm_init() == BSP_PWM_OK && starts == 7U && test_tim1.CCR[0] == 1500U);
}
static void stop_all(void)
{
    for (unsigned i = 0U; i < BSP_PWM_CHANNEL_COUNT; ++i) {
        assert(bsp_pwm_stop((bsp_pwm_channel_t)i) == BSP_PWM_OK);
    }
}
static void test_timeout(void)
{
    stop_all();
    bsp_pwm_config_t c = config();
    tick = 100U;
    assert(bsp_thruster_configure(BSP_THRUSTER_1, &c) == BSP_PWM_OK);
    assert(bsp_thruster_start(BSP_THRUSTER_1) == BSP_PWM_OK);
    c.failsafe = BSP_PWM_FAILSAFE_PULSE;
    assert(bsp_servo_configure(BSP_SERVO_1, &c) == BSP_PWM_OK);
    assert(bsp_servo_start(BSP_SERVO_1) == BSP_PWM_OK);
    assert(bsp_servo_set_pulse_us(BSP_SERVO_1, 1900U) == BSP_PWM_OK);
    tick = 599U;
    bsp_pwm_process();
    assert(snapshot(BSP_PWM_THRUSTER_1).state == BSP_PWM_ACTIVE);
    assert(bsp_thruster_set_pulse_us(BSP_THRUSTER_1, 0U) == BSP_PWM_OUT_OF_RANGE);
    tick = 600U;
    bsp_pwm_process();
    assert(snapshot(BSP_PWM_THRUSTER_1).state == BSP_PWM_FAILSAFE && test_tim1.CCR[0] == 0U);
    assert(snapshot(BSP_PWM_SERVO_1).state == BSP_PWM_FAILSAFE && test_tim3.CCR[0] == 1500U);
    bsp_pwm_process();
    assert(snapshot(BSP_PWM_SERVO_1).timeout_count == 1U);
    assert(bsp_servo_set_pulse_us(BSP_SERVO_1, 1600U) == BSP_PWM_BAD_STATE);
    assert(bsp_servo_start(BSP_SERVO_1) == BSP_PWM_BAD_STATE);
    assert(bsp_servo_configure(BSP_SERVO_1, &c) == BSP_PWM_BAD_STATE);
    assert(bsp_servo_stop(BSP_SERVO_1) == BSP_PWM_OK);
    assert(bsp_servo_start(BSP_SERVO_1) == BSP_PWM_OK);
    tick = 1100U; /* 没有 process 的情况下，迟到命令也不能绕过期限。 */
    assert(bsp_servo_set_pulse_us(BSP_SERVO_1, 1600U) == BSP_PWM_TIMED_OUT);
    assert(snapshot(BSP_PWM_SERVO_1).timeout_count == 2U);
}
static void test_independent_refresh_and_wrap(void)
{
    stop_all();
    tick = UINT32_MAX - 200U;
    const bsp_pwm_config_t c = config();
    for (unsigned i = 0U; i < BSP_THRUSTER_COUNT; ++i) {
        assert(bsp_thruster_configure((bsp_thruster_id_t)i, &c) == BSP_PWM_OK);
        assert(bsp_thruster_start((bsp_thruster_id_t)i) == BSP_PWM_OK);
    }
    tick = 298U;
    bsp_pwm_process();
    assert(snapshot(BSP_PWM_THRUSTER_1).state == BSP_PWM_ACTIVE);
    assert(bsp_thruster_set_pulse_us(BSP_THRUSTER_2, 1800U) == BSP_PWM_OK);
    tick = 299U;
    bsp_pwm_process();
    assert(snapshot(BSP_PWM_THRUSTER_1).state == BSP_PWM_FAILSAFE);
    assert(snapshot(BSP_PWM_THRUSTER_2).state == BSP_PWM_ACTIVE);
    assert(test_tim1.CCR[0] == 0U && test_tim1.CCR[1] == 1800U && test_tim9.CCR[0] == 0U);
    tick = 797U;
    assert(bsp_thruster_set_pulse_us(BSP_THRUSTER_2, 1800U) == BSP_PWM_OK);
    tick = 1000000U;
    bsp_pwm_process();
    assert(snapshot(BSP_PWM_THRUSTER_2).state == BSP_PWM_FAILSAFE);
    tick = 0xF0000000U;
    bsp_pwm_process();
    assert(snapshot(BSP_PWM_THRUSTER_2).state == BSP_PWM_FAILSAFE);
}
static void test_emergency(void)
{
    stop_all();
    tick = 0U;
    assert(bsp_thruster_start(BSP_THRUSTER_1) == BSP_PWM_OK);
    assert(bsp_servo_start(BSP_SERVO_2) == BSP_PWM_OK);
    update(TIM1); update(TIM3);
    assert(test_tim1.active[0] > 0U && test_tim3.active[1] > 0U);
    primask = 1U;
    bsp_pwm_emergency_stop();
    assert(primask == 1U);
    assert(test_tim1.active[0] == 0U && test_tim3.active[1] == 0U);
    primask = 0U;
    bsp_pwm_emergency_stop();
    assert(primask == 0U);
    assert(bsp_thruster_start(BSP_THRUSTER_1) == BSP_PWM_FAULT);
    assert(bsp_servo_set_pulse_us(BSP_SERVO_2, 1500U) == BSP_PWM_FAULT);
    assert(bsp_thruster_stop(BSP_THRUSTER_1) == BSP_PWM_FAULT);
    assert(bsp_pwm_init() == BSP_PWM_FAULT && starts == 7U);
    bsp_pwm_snapshot_t s;
    assert(bsp_pwm_get_snapshot(BSP_PWM_SERVO_2, &s) == BSP_PWM_FAULT && s.state == BSP_PWM_FAULTED);
}
int main(int argc, char **argv)
{
    initialize_registers();
    if (argc > 1) {
        if (strcmp(argv[1], "early-emergency") == 0) {
            bsp_pwm_emergency_stop();
            assert(bsp_pwm_init() == BSP_PWM_FAULT && starts == 0U);
            puts("PASS: PWM emergency before timer init"); return 0;
        }
        if (strcmp(argv[1], "hal") == 0) {
            assert(argc == 3);
            fail_start = (unsigned)strtoul(argv[2], NULL, 10);
            assert(bsp_pwm_init() == BSP_PWM_HAL_ERROR && starts == fail_start && primask == 0U);
            bsp_pwm_snapshot_t s;
            assert(bsp_pwm_get_snapshot(BSP_PWM_THRUSTER_1, &s) == BSP_PWM_FAULT && s.pulse_us == 0U);
            assert(bsp_pwm_start(BSP_PWM_SERVO_1) == BSP_PWM_FAULT);
            printf("PASS: PWM HAL start failure at %u\n", fail_start); return 0;
        }
        if (strcmp(argv[1], "apb") == 0) {
            pclk1 = 8000000U; pclk2 = 8000000U;
            clocks.APB1CLKDivider = 4U; clocks.APB2CLKDivider = 4U;
            assert(bsp_pwm_init() == BSP_PWM_OK);
            puts("PASS: APB timer x2 clock"); return 0;
        }
        if (strcmp(argv[1], "clock") == 0) { ++pclk1; }
        else if (strcmp(argv[1], "period") == 0) { test_tim9.ARR = 65536U; }
        else if (strcmp(argv[1], "prescaler") == 0) { test_tim1.PSC = 16U; }
        else if (strcmp(argv[1], "polarity") == 0) { test_tim3.CCER |= 2U; }
        else if (strcmp(argv[1], "preload") == 0) { test_tim1.CCMR2 &= ~0x800U; }
        else if (strcmp(argv[1], "mode") == 0) { test_tim9.CCMR1 = 0x78U; }
        else if (strcmp(argv[1], "counter") == 0) { test_tim1.CR1 |= TIM_CR1_DIR; }
        else if (strcmp(argv[1], "slave") == 0) { test_tim9.SMCR = 1U; }
        else if (strcmp(argv[1], "repetition") == 0) { test_tim1.RCR = 1U; }
        else { assert(0); }
        assert(bsp_pwm_init() == BSP_PWM_HW_CONFIG && starts == 0U);
        assert(bsp_pwm_init() == BSP_PWM_HW_CONFIG);
        printf("PASS: reject incompatible timer %s\n", argv[1]); return 0;
    }
    assert(bsp_pwm_start(BSP_PWM_THRUSTER_1) == BSP_PWM_NOT_READY);
    bsp_pwm_process();
    assert(starts == 0U);
    primask = 1U;
    assert(bsp_pwm_init() == BSP_PWM_OK && primask == 1U && starts == 7U);
    primask = 0U;
    for (unsigned i = 0U; i < BSP_PWM_CHANNEL_COUNT; ++i) {
        assert(snapshot((bsp_pwm_channel_t)i).state == BSP_PWM_UNCONFIGURED);
    }
    test_parameters();
    test_mapping_and_preload();
    test_timeout();
    test_independent_refresh_and_wrap();
    test_emergency();
    puts("PASS: PWM 5+2 routing, disabled boot, limits, preload, independent timeout, recovery, wrap, emergency");
    return 0;
}
