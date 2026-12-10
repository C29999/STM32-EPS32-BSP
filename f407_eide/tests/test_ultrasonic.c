/* 实际 RS485 + 五路管理器集成测试；HAL 替身只注入收发事件，不证明真实串口/声学时序。 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "bsp_rs485.h"
#include "bsp_rs485_irq.h"
#include "bsp_ultrasonic.h"
#include "usart.h"

GPIO_TypeDef test_gpiod;
USART_TypeDef test_usart3;
UART_HandleTypeDef huart3 = {USART3, 0};
static uint32_t tick, primask;
static GPIO_PinState direction;
static uint8_t *rx_target;
static const uint8_t *tx_source;
static bool tx_pending;
static unsigned tx_count, rx_starts, aborts;
static uint8_t last_tx[16];
static uint16_t last_tx_size;
static HAL_StatusTypeDef rx_result, tx_result, abort_result, abort_rx_result;
static unsigned inject_after_unlock;
static void interrupt_after_snapshot(void);

uint32_t HAL_GetTick(void) { return tick; }
uint32_t test_get_primask(void) { return primask; }
void test_set_primask(uint32_t value)
{
    primask = value;
    if (value == 0 && inject_after_unlock != 0 && --inject_after_unlock == 0) {
        interrupt_after_snapshot();
    }
}
void test_disable_irq(void) { primask = 1U; }
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state)
{
    assert(port == GPIOD && pin == GPIO_PIN_10);
    direction = state;
}
void test_uart_clear_ore(UART_HandleTypeDef *uart)
{
    assert(uart == &huart3); uart->Instance->SR = 0;
}
HAL_StatusTypeDef HAL_UART_Abort(UART_HandleTypeDef *uart)
{
    assert(uart == &huart3); ++aborts;
    if (abort_result == HAL_OK) { rx_target = NULL; tx_pending = false; }
    return abort_result;
}
HAL_StatusTypeDef HAL_UART_AbortReceive(UART_HandleTypeDef *uart)
{
    assert(uart == &huart3);
    if (abort_rx_result == HAL_OK) { rx_target = NULL; }
    return abort_rx_result;
}
HAL_StatusTypeDef HAL_UART_Receive_IT(UART_HandleTypeDef *uart, uint8_t *data, uint16_t size)
{
    assert(uart == &huart3 && data != NULL && size == 1 && direction == GPIO_PIN_RESET);
    ++rx_starts;
    if (rx_result == HAL_OK) { assert(rx_target == NULL); rx_target = data; uart->ErrorCode = HAL_UART_ERROR_NONE; }
    return rx_result;
}
HAL_StatusTypeDef HAL_UART_Transmit_IT(UART_HandleTypeDef *uart, const uint8_t *data, uint16_t size)
{
    assert(uart == &huart3 && data != NULL && size > 0 && size <= sizeof(last_tx));
    assert(direction == GPIO_PIN_SET && rx_target == NULL && !tx_pending);
    if (tx_result == HAL_OK) {
        tx_pending = true; tx_source = data; ++tx_count;
        last_tx_size = size; memcpy(last_tx, data, size);
    }
    return tx_result;
}

static bsp_rs485_stats_t stats(void)
{
    bsp_rs485_stats_t value; bsp_rs485_get_stats(&value); return value;
}
static bsp_ultrasonic_sample_t sample(size_t channel)
{
    bsp_ultrasonic_sample_t value;
    assert(bsp_ultrasonic_get(channel, tick, &value)); return value;
}
static void poll(uint32_t now) { tick = now; bsp_ultrasonic_process(now); }
static void transport_poll(uint32_t now) { tick = now; bsp_rs485_process(now); }
static void rx_byte(uint8_t value, uint32_t now)
{
    assert(rx_target != NULL && direction == GPIO_PIN_RESET && primask == 0);
    tick = now; *rx_target = value; rx_target = NULL;
    bsp_rs485_on_rx_complete(&huart3);
}
static void tx_complete(uint32_t now)
{
    assert(tx_pending && direction == GPIO_PIN_SET && primask == 0);
    tick = now; tx_pending = false;
    bsp_rs485_on_tx_complete(&huart3);
    assert(direction == GPIO_PIN_RESET);
}
static void inject(const uint8_t *frame, size_t length, uint32_t first)
{
    for (size_t i = 0; i < length; ++i) { rx_byte(frame[i], first + (uint32_t)i); }
}
static void response(uint8_t address, uint16_t distance, uint32_t first)
{
    uint8_t frame[] = {address, 3, 2, (uint8_t)(distance >> 8), (uint8_t)distance, 0, 0};
    uint16_t crc = bsp_ultrasonic_crc16(frame, 5);
    frame[5] = (uint8_t)crc; frame[6] = (uint8_t)(crc >> 8);
    inject(frame, sizeof(frame), first);
}
/* 模拟主循环取得发送中快照后被中断抢占，TC与响应在下一次主循环机会前完成。 */
static void interrupt_after_snapshot(void)
{
    tx_complete(13); response(1, 55, 14);
}
static void reset(uint32_t now)
{
    rx_result = tx_result = abort_result = abort_rx_result = HAL_OK;
    primask = 0; tick = now;
    bsp_ultrasonic_stop();
    rx_target = NULL; tx_pending = false; test_usart3.SR = 0;
    tx_count = rx_starts = aborts = 0;
    assert(bsp_rs485_init() == BSP_RS485_OK);
    bsp_ultrasonic_init(now);
    assert(direction == GPIO_PIN_RESET && rx_target != NULL && tx_count == 0);
}
static bsp_ultrasonic_config_t configuration(unsigned devices)
{
    bsp_ultrasonic_config_t config;
    bsp_ultrasonic_candidate_config(&config);
    config.protocol_confirmed = true;
    config.response_timeout_ms = 30; config.request_interval_ms = 50; config.stale_after_ms = 200;
    for (unsigned i = 0; i < devices; ++i) { config.devices[i].enabled = true; }
    return config;
}
static void start(unsigned devices, uint32_t now)
{
    reset(now);
    bsp_ultrasonic_config_t config = configuration(devices);
    assert(bsp_ultrasonic_configure(&config, now) == BSP_ULTRASONIC_OK);
    assert(bsp_ultrasonic_start(now) == BSP_ULTRASONIC_OK);
}
static void request_at(uint32_t now, uint8_t address)
{
    unsigned before = tx_count;
    poll(now);
    assert(tx_count == before + 1 && tx_pending && last_tx_size == 8 && last_tx[0] == address);
    assert(((unsigned)last_tx[7] << 8 | last_tx[6]) == bsp_ultrasonic_crc16(last_tx, 6));
}

static void test_transport(void)
{
    uint8_t bytes[] = {1, 2, 3};
    USART_TypeDef other_instance = {0}; UART_HandleTypeDef other = {&other_instance, 1};
    bsp_rs485_on_rx_complete(NULL); bsp_rs485_on_error(&other); bsp_rs485_on_tx_complete(&huart3);
    assert(bsp_rs485_send(bytes, 3, 10) == BSP_RS485_NOT_READY);
    reset(0);
    assert(bsp_rs485_send(NULL, 3, 5) == BSP_RS485_ARGUMENT);
    assert(bsp_rs485_send(bytes, 0, 5) == BSP_RS485_ARGUMENT);
    assert(bsp_rs485_send(bytes, 17, 5) == BSP_RS485_ARGUMENT);
    assert(bsp_rs485_send(bytes, 3, 4) == BSP_RS485_BUSY);
    test_usart3.SR = UART_FLAG_RXNE;
    assert(bsp_rs485_send(bytes, 3, 5) == BSP_RS485_BUSY);
    test_usart3.SR = 0;
    assert(bsp_rs485_send(bytes, 3, 5) == BSP_RS485_OK);
    bytes[0] = 9; assert(tx_source[0] == 1); /* 驱动复制发送区，调用者可立即复用。 */
    transport_poll(10); assert(direction == GPIO_PIN_SET && stats().tx_complete_count == 0);
    bsp_rs485_on_tx_complete(&other); assert(direction == GPIO_PIN_SET);
    assert(bsp_rs485_send(bytes, 3, 10) == BSP_RS485_BUSY);
    tx_complete(11); assert(stats().tx_complete_count == 1 && rx_target != NULL);
    bsp_rs485_on_tx_complete(&huart3); assert(stats().tx_complete_count == 1);
    bsp_rs485_on_rx_complete(&other); bsp_rs485_on_error(NULL); bsp_rs485_on_error(&other);
    assert(stats().rx_bytes == 0 && stats().uart_errors == 0);
    rx_byte(0x42, 12);
    bsp_rs485_rx_byte_t byte;
    primask = 1; assert(bsp_rs485_receive(&byte) && primask == 1);
    assert(byte.data == 0x42 && byte.received_ms == 12);
    (void)stats(); assert(primask == 1); primask = 0;
    assert(!bsp_rs485_receive(&byte) && !bsp_rs485_receive(NULL));
    assert(bsp_rs485_send(bytes, 3, 11) == BSP_RS485_BUSY); /* ISR 时间戳比 now 晚一个 tick。 */
    /* 连续跨多轮环形下标后仍保持字节顺序。 */
    for (unsigned i = 0; i < 300; ++i) {
        rx_byte((uint8_t)i, 20 + i);
        assert(bsp_rs485_receive(&byte) && byte.data == (uint8_t)i);
    }
    for (unsigned i = 0; i < BSP_RS485_RX_CAPACITY; ++i) { rx_byte((uint8_t)i, 400 + i); }
    assert(stats().rx_overflows == 1 && stats().state == BSP_RS485_RECOVERING);
    transport_poll(530);
    assert(stats().state == BSP_RS485_RECEIVING && !bsp_rs485_receive(&byte));
    assert(bsp_rs485_send(bytes, 3, 535) == BSP_RS485_OK);
    transport_poll(634); assert(direction == GPIO_PIN_SET);
    transport_poll(635);
    assert(stats().tx_timeouts == 1 && stats().state == BSP_RS485_RECEIVING && !tx_pending);
    /* 接收重启失败/Abort失败只有限重试，不堵塞主循环。 */
    huart3.ErrorCode = 8; rx_result = HAL_ERROR; bsp_rs485_on_error(&huart3);
    transport_poll(640); assert(stats().state == BSP_RS485_RECOVERING);
    unsigned calls = rx_starts;
    transport_poll(644); assert(rx_starts == calls);
    rx_result = HAL_OK; transport_poll(645);
    assert(stats().state == BSP_RS485_RECEIVING && stats().last_uart_error == 8);
    abort_result = HAL_ERROR; bsp_rs485_on_error(&huart3); transport_poll(650);
    assert(stats().state == BSP_RS485_RECOVERING);
    abort_result = HAL_OK; transport_poll(655); assert(stats().state == BSP_RS485_RECEIVING);
    abort_rx_result = HAL_ERROR;
    assert(bsp_rs485_send(bytes, 3, 660) == BSP_RS485_NOT_READY);
    abort_rx_result = HAL_OK; transport_poll(661);
    tx_result = HAL_ERROR;
    assert(bsp_rs485_send(bytes, 3, 666) == BSP_RS485_NOT_READY && direction == GPIO_PIN_RESET);
    tx_result = HAL_OK; transport_poll(667);
    rx_result = HAL_ERROR; rx_byte(1, 668); assert(stats().state == BSP_RS485_RECOVERING);
    rx_result = HAL_OK; transport_poll(669); assert(rx_target != NULL);
    rx_result = HAL_ERROR; assert(bsp_rs485_init() == BSP_RS485_NOT_READY);
    rx_result = HAL_OK; transport_poll(674); assert(stats().state == BSP_RS485_RECEIVING);
    assert(bsp_rs485_send(bytes, 3, 679) == BSP_RS485_OK);
    rx_result = HAL_ERROR; tx_complete(682); assert(stats().state == BSP_RS485_RECOVERING);
    rx_result = HAL_OK; transport_poll(683); assert(stats().state == BSP_RS485_RECEIVING);
    /* 与 HAL IRQ 一致，带错误的 RXNE 先进入完成回调，随后进入错误回调。 */
    huart3.ErrorCode = 0x0CU;
    unsigned before_fault = stats().fault_count;
    rx_byte(0xAA, 684);
    assert(rx_target == NULL && !bsp_rs485_receive(&byte));
    bsp_rs485_on_error(&huart3);
    assert(stats().last_uart_error == 0x0CU && stats().fault_count == before_fault + 1U);
    transport_poll(684);
    rx_byte(0x42, 685);
    assert(bsp_rs485_receive(&byte) && byte.data == 0x42);
}

static void test_gates(void)
{
    reset(0);
    for (uint32_t now = 0; now < 10000; now += 100) { poll(now); }
    assert(tx_count == 0 && bsp_ultrasonic_start(tick) == BSP_ULTRASONIC_UNCONFIRMED);
    for (size_t i = 0; i < 5; ++i) { assert(!sample(i).enabled && !sample(i).valid); }
    bsp_ultrasonic_config_t config = configuration(0);
    assert(bsp_ultrasonic_configure(&config, tick) == BSP_ULTRASONIC_OK);
    assert(bsp_ultrasonic_start(tick) == BSP_ULTRASONIC_NO_DEVICE);
    config.devices[0].enabled = config.devices[1].enabled = true;
    config.devices[1].address = 1;
    assert(bsp_ultrasonic_configure(&config, tick) == BSP_ULTRASONIC_ARGUMENT);
    config.devices[1].address = 248;
    assert(bsp_ultrasonic_configure(&config, tick) == BSP_ULTRASONIC_ARGUMENT);
    config = configuration(1); config.response_timeout_ms = 0;
    assert(bsp_ultrasonic_configure(&config, tick) == BSP_ULTRASONIC_ARGUMENT);
    config = configuration(1); config.stale_after_ms = UINT32_MAX;
    assert(bsp_ultrasonic_configure(&config, tick) == BSP_ULTRASONIC_ARGUMENT);
    config = configuration(1); config.request_interval_ms = 0;
    assert(bsp_ultrasonic_configure(&config, tick) == BSP_ULTRASONIC_ARGUMENT);
    config = configuration(1); config.protocol_confirmed = false;
    assert(bsp_ultrasonic_configure(&config, tick) == BSP_ULTRASONIC_OK);
    assert(bsp_ultrasonic_start(tick) == BSP_ULTRASONIC_UNCONFIRMED);
    assert(tx_count == 0);
    config.protocol_confirmed = true;
    assert(bsp_ultrasonic_configure(&config, tick) == BSP_ULTRASONIC_OK);
    assert(bsp_ultrasonic_start(tick) == BSP_ULTRASONIC_OK);
    assert(bsp_ultrasonic_configure(&config, tick) == BSP_ULTRASONIC_BUSY);
    assert(bsp_ultrasonic_start(tick) == BSP_ULTRASONIC_BUSY);
    assert(tx_count == 0 && !bsp_ultrasonic_get(5, tick, &(bsp_ultrasonic_sample_t){0}));
    assert(!bsp_ultrasonic_get(0, tick, NULL));
    /* 逻辑槽可跳过，地址无需等于槽号；寄存器来自配置。 */
    bsp_ultrasonic_stop();
    config = configuration(0); config.devices[4].enabled = true;
    config.devices[4].address = 17; config.distance_register = 0x1234;
    assert(bsp_ultrasonic_configure(&config, tick) == BSP_ULTRASONIC_OK);
    assert(bsp_ultrasonic_start(tick) == BSP_ULTRASONIC_OK);
    request_at(tick + 5U, 17); assert(last_tx[2] == 0x12 && last_tx[3] == 0x34);
    tx_complete(tick + 8U); response(17, 17, tick + 1U); poll(tick);
    assert(sample(4).valid && sample(4).distance_raw == 17 && !sample(0).has_sample);
}

static void test_five_channels(void)
{
    start(5, 0);
    for (unsigned channel = 0; channel < 5; ++channel) {
        uint32_t begin = 5 + channel * 50;
        request_at(begin, (uint8_t)(channel + 1));
        poll(begin + 7); assert(tx_count == channel + 1 && sample(channel).last_result == BSP_ULTRASONIC_PENDING);
        tx_complete(begin + 8);
        if (channel == 1) {
            poll(begin + 37); assert(sample(1).timeout_count == 0);
            poll(begin + 38); assert(sample(1).timeout_count == 1 && !sample(1).valid);
        } else {
            response((uint8_t)(channel + 1), (uint16_t)(100 + channel), begin + 10);
            poll(begin + 16);
            assert(sample(channel).valid && sample(channel).distance_raw == 100 + channel);
        }
    }
    assert(sample(0).has_sample && sample(0).stale && !sample(0).valid);
    /* 故障一路仍推进其他设备，下轮重新接通后恢复有效。 */
    request_at(255, 1); tx_complete(263); response(1, 250, 265); poll(271);
    assert(sample(0).valid && !sample(0).stale && sample(0).success_count == 2);
    request_at(305, 2); tx_complete(313); response(2, 222, 315); poll(321);
    assert(sample(1).valid && sample(1).timeout_count == 1 && sample(1).distance_raw == 222);
    assert(sample(2).success_count == 1 && sample(3).success_count == 1 && sample(4).success_count == 1);
    bsp_ultrasonic_stop(); assert(!sample(0).valid && sample(0).distance_raw == 250);
    poll(1000); assert(tx_count == 7 && sample(1).stale);
}

static void test_frames_and_history(void)
{
    start(1, 0); request_at(5, 1); tx_complete(13);
    response(2, 20, 14); poll(20); /* 合法错地址不能更新本路。 */
    assert(!sample(0).has_sample && sample(0).last_protocol_error == BSP_US_PROTO_ADDRESS);
    const uint8_t bad[] = {1, 3, 2, 0, 20, 0xB8, 0x4A};
    inject(bad, 7, 21); poll(27); assert(sample(0).protocol_errors == 2);
    response(1, 20, 28); poll(34);
    assert(sample(0).valid && sample(0).updated_ms == 34);
    request_at(55, 1); assert(!sample(0).valid && sample(0).has_sample && sample(0).distance_raw == 20);
    tx_complete(63);
    const uint8_t exception[] = {1, 0x83, 2, 0xC0, 0xF1};
    inject(exception, 5, 64); poll(68);
    assert(sample(0).last_result == BSP_ULTRASONIC_EXCEPTION && sample(0).exception_code == 2);
    assert(!sample(0).valid && sample(0).updated_ms == 34 && sample(0).distance_raw == 20);
    request_at(105, 1); tx_complete(113); poll(143);
    assert(sample(0).timeout_count == 1 && sample(0).has_sample && sample(0).distance_raw == 20);
    request_at(155, 1); tx_complete(163); response(1, 42, 164); poll(170);
    assert(sample(0).valid && sample(0).distance_raw == 42 && sample(0).exception_code == 0);
    bsp_ultrasonic_sample_t value;
    assert(bsp_ultrasonic_get(0, 369, &value) && !value.stale && value.age_ms == 199);
    assert(bsp_ultrasonic_get(0, 370, &value) && value.stale && !value.valid && value.age_ms == 200);
}

static void test_arrival_times(void)
{
    start(1, 0); request_at(5, 1); tx_complete(13);
    const uint8_t frame[] = {1, 3, 2, 0, 20, 0xB8, 0x4B};
    inject(frame, 3, 15); poll(17);
    inject(frame + 3, 4, 22); poll(25); /* 字节间隔达到5ms，半帧失效。 */
    assert(!sample(0).has_sample);
    response(1, 20, 36); /* 末字节42，截止43之前到达；消费可晚于截止。 */
    poll(50); assert(sample(0).valid && sample(0).updated_ms == 42 && sample(0).age_ms == 8);
    request_at(55, 1); tx_complete(63);
    response(1, 21, 87); poll(93); /* 末字节恰好截止，只能记超时并保留历史。 */
    assert(sample(0).timeout_count == 1 && sample(0).distance_raw == 20 && !sample(0).valid);
    request_at(105, 1); tx_complete(113); response(1, 22, 114);
    tick = 120; bsp_ultrasonic_process(119); /* 读取now之后ISR跨了1ms，不能误判过期或超时。 */
    assert(sample(0).valid && sample(0).distance_raw == 22);
    bsp_ultrasonic_stop(); assert(bsp_ultrasonic_start(120) == BSP_ULTRASONIC_OK);
    request_at(125, 1); tx_complete(133); response(1, 23, 134); poll(140);
    assert(sample(0).valid && sample(0).distance_raw == 23);
}

static void test_faults_and_wrap(void)
{
    start(2, 0); request_at(5, 1);
    poll(105); /* 发送未完成：RS485超时终止，下一路继续。 */
    assert(stats().tx_timeouts == 1 && sample(0).communication_errors == 1);
    request_at(110, 2); tx_complete(118);
    huart3.ErrorCode = 4; bsp_rs485_on_error(&huart3); poll(120);
    assert(sample(1).communication_errors == 1 && sample(1).last_result == BSP_ULTRASONIC_COMM_ERROR);
    request_at(160, 1); tx_complete(168); response(1, 10, 169); poll(175);
    assert(sample(0).valid);
    bsp_ultrasonic_stop(); assert(rx_target != NULL && !tx_pending);
    /* 停止时的噪声只被清理，重新启动后不能成为响应。 */
    response(1, 99, 180); poll(186); assert(sample(0).distance_raw == 10 && !sample(0).valid);
    const uint32_t base = UINT32_MAX - 20U;
    start(2, base); request_at(base + 5U, 1); tx_complete(base + 13U);
    response(1, 123, base + 14U); poll(base + 20U);
    assert(sample(0).valid && sample(0).updated_ms == UINT32_MAX);
    request_at(base + 55U, 2); tx_complete(base + 63U); poll(base + 93U);
    assert(sample(1).timeout_count == 1 && sample(0).age_ms == 73U);
    request_at(base + 105U, 1); tx_complete(base + 113U); response(1, 124, base + 114U); poll(base + 120U);
    assert(sample(0).valid && sample(0).distance_raw == 124);
    bsp_ultrasonic_stop(); poll(base + 320U); assert(sample(0).stale);
}

/* 长时间静默和运行不能因历史起点进入 tick 的有符号半周期而永久停轮询。 */
static void test_long_uptime(void)
{
    reset(0);
    poll(5); poll(0x40000000U); poll(0x80000000U);
    bsp_ultrasonic_config_t config = configuration(1);
    assert(bsp_ultrasonic_configure(&config, tick) == BSP_ULTRASONIC_OK);
    assert(bsp_ultrasonic_start(tick) == BSP_ULTRASONIC_OK);
    request_at(0x80000005U, 1); tx_complete(0x8000000DU);
    response(1, 20, 0x8000000EU); poll(0x80000014U);
    assert(sample(0).valid);
    start(1, 0); request_at(5, 1); tx_complete(13); response(1, 20, 14); poll(20);
    request_at(0x40000000U, 1); tx_complete(0x40000008U);
    response(1, 20, 0x4000000AU); poll(0x40000010U);
    request_at(0x80000000U, 1); tx_complete(0x80000008U);
    response(1, 21, 0x8000000AU); poll(0x80000010U); assert(sample(0).valid);
}

static void test_tc_snapshot_race(void)
{
    start(1, 0); request_at(5, 1);
    inject_after_unlock = 2; /* process临界区退出，然后get_stats快照临界区退出。 */
    poll(13);
    assert(inject_after_unlock == 0 && stats().tx_complete_count == 1);
    poll(21);
    assert(sample(0).valid && sample(0).distance_raw == 55 && sample(0).updated_ms == 20);
}

int main(void)
{
    test_transport(); test_gates(); test_five_channels(); test_frames_and_history();
    test_arrival_times(); test_faults_and_wrap(); test_long_uptime(); test_tc_snapshot_race();
    puts("PASS: RS485 TC/direction, queue/overflow, HAL recovery, gate, five devices, timeout/stale/reconnect/wrap");
    return 0;
}
