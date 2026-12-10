/* 编译实际 App/BSP 源文件，仅用替身隔离 HAL 与 Cortex-M 寄存器。 */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "app_bringup.h"
#include "bsp_board.h"
#include "bsp_diagnostics.h"
#include "bsp_led.h"
#include "bsp_ultrasonic.h"
#include "stm32f4xx_hal.h"

GPIO_TypeDef test_gpioe;
RCC_TypeDef test_rcc;
SCB_Type test_scb;
uint32_t SystemCoreClock;
static uint32_t tick;
static unsigned toggles;
static unsigned clock_updates;
static unsigned irq_disables;
static unsigned barriers;
static GPIO_PinState led;
static jmp_buf fault_exit;
static unsigned battery_inits;
static unsigned battery_reads;
static bsp_battery_status_t battery_result = BSP_BATTERY_OK;
static unsigned can_inits;
static unsigned pwm_inits, pwm_polls, pwm_emergencies;

static unsigned rs485_inits, ultrasonic_inits, ultrasonic_polls, can_polls;
bsp_pwm_status_t bsp_pwm_init(void) { ++pwm_inits; return BSP_PWM_OK; }
void bsp_pwm_process(void) { assert(pwm_polls == can_polls); ++pwm_polls; }
void bsp_pwm_emergency_stop(void) { ++pwm_emergencies; }
/* 此套只检查板级/主循环接入；实际 RS485 与管理器另有集成测试。未提供 start 替身，意外调用会链接失败。 */
bsp_rs485_status_t bsp_rs485_init(void) { ++rs485_inits; return BSP_RS485_OK; }
void bsp_ultrasonic_init(uint32_t now) { assert(now == tick); ++ultrasonic_inits; }
void bsp_ultrasonic_process(uint32_t now)
{
    assert(now == tick && can_polls == ultrasonic_polls + 1U);
    ++ultrasonic_polls;
}
/* 此套验证主App接入，CAN驱动和联调协议各有独立实际源码测试。 */
bsp_can_status_t bsp_can_init(void) { ++can_inits; return BSP_CAN_OK; }
void app_can_comm_init(void) {}
void app_can_comm_process(void) { ++can_polls; }

/* App 调度测试隔离电池采集，实际电池 BSP 在 test_battery.c 中单独通过 HAL 替身测试。 */
void bsp_battery_init(void) { ++battery_inits; }
bsp_battery_status_t bsp_battery_read_raw(uint16_t *raw)
{
    ++battery_reads;
    *raw = 1800U + (battery_reads % 2U);
    return battery_result;
}
bsp_battery_status_t bsp_battery_convert_raw(uint16_t raw, uint32_t reference_mv, bsp_battery_sample_t *sample)
{
    assert(raw == 1801U && reference_mv == BSP_BATTERY_DEFAULT_REFERENCE_MV);
    *sample = (bsp_battery_sample_t){raw, 1451U, 23395U, reference_mv};
    return BSP_BATTERY_OK;
}

/* 检查实际 BSP 使用已确认的 PE3，并记录输出状态。 */
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state)
{
    assert(port == GPIOE && pin == GPIO_PIN_3);
    led = state;
}

/* 统计实际 BSP 发出的翻转请求。 */
void HAL_GPIO_TogglePin(GPIO_TypeDef *port, uint16_t pin)
{
    assert(port == GPIOE && pin == GPIO_PIN_3);
    led = led == GPIO_PIN_SET ? GPIO_PIN_RESET : GPIO_PIN_SET;
    ++toggles;
}

/* 提供确定的配置频率；不代表测量物理时钟。 */
void SystemCoreClockUpdate(void) { SystemCoreClock = 16000000U; ++clock_updates; }
/* 返回测试场景设置的毫秒数。 */
uint32_t HAL_GetTick(void) { return tick; }
/* 模拟清标志，用于检查 BSP 是否先保存再清除。 */
void test_clear_reset_flags(void) { test_rcc.CSR = 0U; }
/* 记录关中断请求。 */
void test_disable_irq(void) { ++irq_disables; }
/* 模拟 HardFault 异常号。 */
uint32_t test_get_ipsr(void) { return 3U; }
/* 记录故障快照写入后的屏障。 */
void test_dsb(void) { ++barriers; }
/* 从故障停机循环返回测试框架；只存在于主机测试。 */
void test_fault_nop(void) { longjmp(fault_exit, 1); }

/* 每个场景从独立的逻辑状态开始。 */
static void begin_at(uint32_t now)
{
    tick = now;
    toggles = 0U;
    app_bringup_init();
    assert(led == GPIO_PIN_RESET && g_heartbeat_count == 0U);
}

/* 验证板级初始化、毫秒接口和高有效 LED。 */
static void test_board_and_led(void)
{
    led = GPIO_PIN_SET;
    bsp_board_init();
    assert(clock_updates == 1U && g_board_clock_hz == 16000000U);
    assert(battery_inits == 1U);
    assert(pwm_inits == 1U && g_pwm_init_status == BSP_PWM_OK);
    assert(can_inits == 1U && g_can_init_status == BSP_CAN_OK);
    assert(rs485_inits == 1U && g_rs485_init_status == BSP_RS485_OK && ultrasonic_inits == 1U);
    assert(led == GPIO_PIN_RESET);
    bsp_led_set(true);
    assert(led == GPIO_PIN_SET);
    bsp_led_set(false);
    assert(led == GPIO_PIN_RESET);
    tick = 1234U;
    assert(bsp_board_millis() == 1234U);
}

/* 验证 499/500 ms 边界、同一毫秒重复轮询与完整周期。 */
static void test_deadline(void)
{
    begin_at(100U);
    tick = 599U;
    app_bringup_process();
    assert(toggles == 0U);
    tick = 600U;
    app_bringup_process();
    app_bringup_process();
    assert(toggles == 1U && g_heartbeat_count == 1U && led == GPIO_PIN_SET);
    tick = 1100U;
    app_bringup_process();
    assert(toggles == 2U && led == GPIO_PIN_RESET);
}

/* 延迟多个周期只执行一次，并从本次执行时刻重新计时。 */
static void test_delayed_poll(void)
{
    begin_at(0U);
    tick = 2300U;
    app_bringup_process();
    assert(toggles == 1U);
    tick = 2799U;
    app_bringup_process();
    assert(toggles == 1U);
    tick = 2800U;
    app_bringup_process();
    assert(toggles == 2U);
}

/* tick 跨 UINT32_MAX 后仍须遵守 500 ms 间隔。 */
static void test_tick_wrap(void)
{
    begin_at(UINT32_MAX - 200U);
    tick = 298U;
    app_bringup_process();
    assert(toggles == 0U);
    tick = 299U;
    app_bringup_process();
    assert(toggles == 1U);
    g_heartbeat_count = UINT32_MAX;
    tick = 799U;
    app_bringup_process();
    assert(g_heartbeat_count == 0U);
}

/* 重新初始化应关闭 LED、清计数并重新建立 500 ms 起点。 */
static void test_restart(void)
{
    begin_at(0U);
    tick = 500U;
    app_bringup_process();
    assert(led == GPIO_PIN_SET);
    tick = 800U;
    app_bringup_init();
    assert(led == GPIO_PIN_RESET && g_heartbeat_count == 0U);
    tick = 1299U;
    app_bringup_process();
    assert(g_heartbeat_count == 0U);
    tick = 1300U;
    app_bringup_process();
    assert(g_heartbeat_count == 1U);
}

/* 验证复位原因、最后启动阶段、故障寄存器和断言位置被完整记录。 */
static void test_diagnostics(void)
{
    test_rcc.CSR = 0xA2000000U;
    bsp_diagnostics_boot_begin();
    assert(g_bsp_diagnostics.reset_csr == 0xA2000000U && test_rcc.CSR == 0U);
    assert(g_bsp_diagnostics.boot_stage == BSP_BOOT_RESET);
    bsp_diagnostics_set_stage(BSP_BOOT_CLOCK_READY);
    test_scb = (SCB_Type){ 0x8080U, 2U, 3U, 4U, 0x20001000U, 0x20002000U };
    if (setjmp(fault_exit) == 0) {
        bsp_fault_stop(BSP_FAULT_HARD);
        assert(0 && "fault handler returned");
    }
    assert(irq_disables == 1U && barriers == 1U && pwm_emergencies == 1U);
    assert(g_bsp_diagnostics.fault_code == BSP_FAULT_HARD);
    assert(g_bsp_diagnostics.boot_stage == BSP_BOOT_CLOCK_READY);
    assert(g_bsp_diagnostics.exception_number == 3U);
    assert(g_bsp_diagnostics.cfsr == test_scb.CFSR);
    assert(g_bsp_diagnostics.hfsr == test_scb.HFSR);
    assert(g_bsp_diagnostics.dfsr == test_scb.DFSR);
    assert(g_bsp_diagnostics.afsr == test_scb.AFSR);
    assert(g_bsp_diagnostics.mmfar == test_scb.MMFAR);
    assert(g_bsp_diagnostics.bfar == test_scb.BFAR);
    if (setjmp(fault_exit) == 0) {
        bsp_assert_failed("example.c", 42U);
        assert(0 && "assert handler returned");
    }
    assert(g_bsp_diagnostics.fault_code == BSP_FAULT_ASSERT);
    assert(strcmp(g_bsp_diagnostics.assert_file, "example.c") == 0);
    assert(g_bsp_diagnostics.assert_line == 42U);
}

/* 电池调度独立于心跳；失败保留旧数据/时间/计数，状态反映本次失败。 */
static void test_battery_schedule(void)
{
    begin_at(0U);
    battery_reads = 0U;
    battery_result = BSP_BATTERY_OK;
    tick = 999U;
    app_bringup_process();
    assert(battery_reads == 0U && g_battery_sample_count == 0U);
    tick = 1000U;
    app_bringup_process();
    assert(battery_reads == 1U && g_battery_sample_count == 0U);
    for (unsigned i = 1U; i < BSP_BATTERY_AVERAGE_COUNT; ++i) {
        assert(battery_reads == i && g_battery_sample_count == 0U);
        app_bringup_process();
    }
    assert(battery_reads == BSP_BATTERY_AVERAGE_COUNT && g_battery_sample_count == 1U);
    assert(g_battery_status == BSP_BATTERY_OK && g_battery_sample.bus_mv == 23395U);
    assert(g_battery_sample_ms == 1000U);
    app_bringup_process();
    assert(battery_reads == BSP_BATTERY_AVERAGE_COUNT);
    tick = 2000U;
    app_bringup_process();
    battery_result = BSP_BATTERY_TIMEOUT;
    app_bringup_process();
    assert(g_battery_status == BSP_BATTERY_TIMEOUT && g_battery_sample_count == 1U);
    assert(g_battery_sample_ms == 1000U && g_battery_sample.bus_mv == 23395U);
    battery_result = BSP_BATTERY_OK;
    tick = 3000U;
    for (unsigned i = 1U; i < BSP_BATTERY_AVERAGE_COUNT; ++i) {
        app_bringup_process();
        assert(g_battery_sample_count == 1U);
    }
    app_bringup_process();
    assert(g_battery_sample_count == 2U && g_battery_status == BSP_BATTERY_OK);
    begin_at(UINT32_MAX - 500U);
    battery_reads = 0U;
    tick = 498U;
    app_bringup_process();
    assert(battery_reads == 0U);
    tick = 499U;
    app_bringup_process();
    assert(battery_reads == 1U);
    g_battery_sample_count = UINT32_MAX;
    tick = 500U;
    for (unsigned i = 1U; i < BSP_BATTERY_AVERAGE_COUNT; ++i) {
        app_bringup_process();
    }
    assert(g_battery_sample_ms == 500U);
    tick = 1499U;
    app_bringup_process();
    assert(battery_reads == BSP_BATTERY_AVERAGE_COUNT + 1U);
    assert(g_battery_sample_count == 0U);
    app_bringup_init();
    assert(g_battery_status == BSP_BATTERY_NOT_READY && g_battery_sample.raw == 0U);
    assert(g_battery_sample_count == 0U && g_battery_sample_ms == 0U);
}

/* 执行所有场景，断言失败时返回非零退出码。 */
int main(void)
{
    test_board_and_led();
    test_deadline();
    test_delayed_poll();
    test_tick_wrap();
    test_restart();
    test_diagnostics();
    test_battery_schedule();
    assert(ultrasonic_inits == 1U && ultrasonic_polls > 0U && ultrasonic_polls == can_polls);
    assert(pwm_polls == can_polls && pwm_emergencies == 2U);
    puts("PASS: board/PWM integration, emergency hook, LED, heartbeat, tick/count wrap, restart, diagnostics, battery scheduling/stale data");
    return 0;
}
