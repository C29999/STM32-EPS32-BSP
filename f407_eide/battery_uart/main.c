/* Standalone battery monitor. Only PC0, PA9 (J301.1) and PE3 are configured. */
#include "adc.h"
#include "report.h"

#define REPORT_INTERVAL_MS 250U

static UART_HandleTypeDef uart;
static volatile uint8_t led_ticks;

/* All debugger fields are 32-bit words, including status and averaged raw. */
volatile struct {
    uint32_t stage, fault, seq, ms, status, raw, adc_mv, bus_mv, sent, tx_errors;
} g_battery_uart;

void SysTick_Handler(void)
{
    HAL_IncTick();
    if (led_ticks && --led_ticks == 0U) {
        HAL_GPIO_WritePin(LED_HEARTBEAT_GPIO_Port, LED_HEARTBEAT_Pin, GPIO_PIN_RESET);
    }
}

void Error_Handler(void)
{
    __disable_irq();
    g_battery_uart.fault = 0x100U | __get_IPSR();
    for (;;) __NOP();
}

void HardFault_Handler(void) { Error_Handler(); }
void NMI_Handler(void) { Error_Handler(); }

static void configure_clock(void)
{
    RCC_ClkInitTypeDef clocks = {
        .ClockType = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK |
                     RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2,
        .SYSCLKSource = RCC_SYSCLKSOURCE_HSI,
        .AHBCLKDivider = RCC_SYSCLK_DIV1,
        .APB1CLKDivider = RCC_HCLK_DIV1,
        .APB2CLKDivider = RCC_HCLK_DIV1
    };
    if (!__HAL_RCC_GET_FLAG(RCC_FLAG_HSIRDY) ||
        HAL_RCC_ClockConfig(&clocks, FLASH_LATENCY_0) != HAL_OK ||
        HAL_RCC_GetPCLK2Freq() != 16000000U) Error_Handler();
}

static void init_outputs(void)
{
    __HAL_RCC_GPIOE_CLK_ENABLE();
    HAL_GPIO_WritePin(LED_HEARTBEAT_GPIO_Port, LED_HEARTBEAT_Pin, GPIO_PIN_RESET);
    GPIO_InitTypeDef led = {
        .Pin = LED_HEARTBEAT_Pin, .Mode = GPIO_MODE_OUTPUT_PP,
        .Pull = GPIO_NOPULL, .Speed = GPIO_SPEED_FREQ_LOW
    };
    HAL_GPIO_Init(LED_HEARTBEAT_GPIO_Port, &led);

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();
    GPIO_InitTypeDef tx = {
        .Pin = GPIO_PIN_9, .Mode = GPIO_MODE_AF_PP, .Pull = GPIO_PULLUP,
        .Speed = GPIO_SPEED_FREQ_LOW, .Alternate = GPIO_AF7_USART1
    };
    HAL_GPIO_Init(GPIOA, &tx);
    uart.Instance = USART1;
    uart.Init = (UART_InitTypeDef){
        .BaudRate = 115200U, .WordLength = UART_WORDLENGTH_8B,
        .StopBits = UART_STOPBITS_1, .Parity = UART_PARITY_NONE,
        .Mode = UART_MODE_TX, .HwFlowCtl = UART_HWCONTROL_NONE,
        .OverSampling = UART_OVERSAMPLING_16
    };
    if (HAL_UART_Init(&uart) != HAL_OK) Error_Handler();
}

static void sample_and_send(uint32_t seq, uint32_t ms)
{
    bsp_battery_sample_t sample = {0};
    bsp_battery_status_t status = bsp_battery_read(BSP_BATTERY_DEFAULT_REFERENCE_MV, &sample);
    if (status != BSP_BATTERY_NOT_READY) {
        HAL_GPIO_WritePin(LED_HEARTBEAT_GPIO_Port, LED_HEARTBEAT_Pin, GPIO_PIN_SET);
        led_ticks = 30U;
    }
    g_battery_uart.seq = seq;
    g_battery_uart.ms = ms;
    g_battery_uart.status = status;
    g_battery_uart.raw = sample.raw;
    g_battery_uart.adc_mv = sample.adc_mv;
    g_battery_uart.bus_mv = sample.bus_mv;

    char line[BATTERY_LINE_SIZE];
    size_t n = battery_report(line, sizeof(line), seq, ms, status, &sample);
    if (n && HAL_UART_Transmit(&uart, (uint8_t *)line, (uint16_t)n, 25U) == HAL_OK) {
        ++g_battery_uart.sent;
    } else {
        ++g_battery_uart.tx_errors;
    }
}

int main(void)
{
    if (HAL_Init() != HAL_OK) Error_Handler();
    g_battery_uart.stage = 1U;
    configure_clock();
    g_battery_uart.stage = 2U;
    init_outputs();
    g_battery_uart.stage = 3U;
    MX_ADC1_Init();
    bsp_battery_init();
    g_battery_uart.stage = 4U;
    uint32_t seq = 0U;
    uint32_t last = HAL_GetTick() - REPORT_INTERVAL_MS;
    for (;;) {
        uint32_t now = HAL_GetTick();
        if ((uint32_t)(now - last) >= REPORT_INTERVAL_MS) {
            last = now;
            sample_and_send(seq++, now);
        }
        __WFI();
    }
}
