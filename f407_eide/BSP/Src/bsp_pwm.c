/*
 * 文件说明：七路 PWM 共用的配置校验、脉宽提交、命令超时和紧急停机实现。
 * 状态路径：UNCONFIGURED --configure--> STOPPED --start--> ACTIVE；
 *           ACTIVE --超时--> FAILSAFE --stop--> STOPPED；紧急停机使全部通道进入 FAULTED。
 * 普通写入使用 CCR 预装载，不重置共享定时器；紧急停机单独处理，避免等待周期边界。
 */
#include "bsp_pwm.h"
#include "board_pins.h"
#include "tim.h"
#include <stddef.h>

/* 每一路的硬件映射只来自 board_pins；运行中保持定时器连续计数、CCR 预装载更新。 */
typedef struct {
    TIM_HandleTypeDef *timer; /* CubeMX 创建的句柄；同一定时器的多个输出共享计数器。 */
    uint32_t channel;        /* HAL 的 TIM_CHANNEL_x 常量，不是从 1 开始的通道序号。 */
} pwm_route_t;
/* 顺序必须与 bsp_pwm_channel_t 一致：五路推进器在前，两路舵机在后。 */
static const pwm_route_t s_routes[BSP_PWM_CHANNEL_COUNT] = {
    {BOARD_PWM1_TIMER, BOARD_PWM1_CHANNEL}, {BOARD_PWM2_TIMER, BOARD_PWM2_CHANNEL},
    {BOARD_PWM3_TIMER, BOARD_PWM3_CHANNEL}, {BOARD_PWM4_TIMER, BOARD_PWM4_CHANNEL},
    {BOARD_PWM5_TIMER, BOARD_PWM5_CHANNEL}, {BOARD_SERVO1_TIMER, BOARD_SERVO1_CHANNEL},
    {BOARD_SERVO2_TIMER, BOARD_SERVO2_CHANNEL}
};
static bsp_pwm_config_t s_config[BSP_PWM_CHANNEL_COUNT]; /* configure 成功后保存的逐路设备参数。 */
static bsp_pwm_snapshot_t s_snapshot[BSP_PWM_CHANNEL_COUNT]; /* 软件状态及最近提交值，不是波形反馈。 */
static bsp_pwm_status_t s_init_status = BSP_PWM_NOT_READY;
static bool s_init_attempted; /* 初始化仅尝试一次，重复调用不覆盖正在运行的状态。 */
static volatile bool s_hardware_ready; /* 全部寄存器校验通过后置位，允许急停路径访问定时器。 */
static volatile bool s_fault; /* 全局故障锁存；普通 stop/configure/init 均不能解除。 */

/* 短临界区保护命令与紧急 ISR 的交错，恢复调用前 PRIMASK，不无条件开中断。 */
static uint32_t pwm_lock(void)
{
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    return primask;
}

/* HAL 对 APB 分频的报告决定 x1/x2；校验等式避免除法截断掩盖非整数微秒时基。 */
static bool pwm_timer_valid(const pwm_route_t *route, const RCC_ClkInitTypeDef *clocks)
{
    const TIM_TypeDef *tim = route->timer->Instance;
    uint32_t timer_hz;
    uint32_t divider;
    if (tim == TIM3) {
        timer_hz = HAL_RCC_GetPCLK1Freq();
        divider = clocks->APB1CLKDivider;
    } else if (tim == TIM1 || tim == TIM9) {
        timer_hz = HAL_RCC_GetPCLK2Freq();
        divider = clocks->APB2CLKDivider;
    } else {
        return false;
    }
    if (divider != RCC_HCLK_DIV1) {
        timer_hz *= 2U;
    }
    /* 仅接受连续、内部时钟驱动的向上计数；1MHz 时一个 CCR 计数才等于 1us。
     * TIM1 的重复计数必须为零，避免比较值更新被额外延后多个周期。 */
    if (tim->PSC > 65535U || tim->ARR == 0U || tim->ARR > 65535U ||
        (uint64_t)timer_hz != ((uint64_t)tim->PSC + 1U) * 1000000U ||
        (tim->CR1 & (TIM_CR1_DIR | TIM_CR1_CMS | TIM_CR1_OPM)) != 0U ||
        (tim->SMCR & (TIM_SMCR_SMS | TIM_SMCR_ECE)) != 0U ||
        (tim == TIM1 && tim->RCR != 0U)) {
        return false;
    }
    /* 各通道 CCMR 占 8 位；HAL 的通道编号为 0/4/8/12。 */
    const uint32_t shift = (route->channel & 4U) * 2U;
    const uint32_t mode = ((route->channel < TIM_CHANNEL_3 ? tim->CCMR1 : tim->CCMR2) >> shift);
    if ((mode & (TIM_CCMR1_CC1S | TIM_CCMR1_OC1M | TIM_CCMR1_OC1PE)) !=
        (TIM_OCMODE_PWM1 | TIM_CCMR1_OC1PE)) {
        return false;
    }
    /* 主通道高有效；不允许同时使用互补输出。 */
    return (tim->CCER & ((TIM_CCER_CC1P | TIM_CCER_CC1NE | TIM_CCER_CC1NP) << route->channel)) == 0U;
}

/* 紧急故障优先于初始化结果：即使先前 init 成功，锁存后也不能接受新命令。 */
static bsp_pwm_status_t pwm_ready(void)
{
    if (s_fault) {
        return BSP_PWM_FAULT;
    }
    return s_init_status;
}

/* 仅写预装载，保持其他通道的计数相位和当前脉冲完整；调用方持短临界区。 */
static void pwm_submit(unsigned index, uint32_t pulse_us)
{
    __HAL_TIM_SET_COMPARE(s_routes[index].timer, s_routes[index].channel, pulse_us);
    s_snapshot[index].pulse_us = pulse_us;
}

/* 无符号差覆盖 tick 回绕。FAILSAFE 不自动回到 ACTIVE，防止迟到命令恢复输出。 */
static bool pwm_expire(unsigned index, uint32_t now)
{
    if (s_snapshot[index].state == BSP_PWM_ACTIVE &&
        (uint32_t)(now - s_snapshot[index].last_command_ms) >= s_config[index].command_timeout_ms) {
        pwm_submit(index, s_config[index].failsafe == BSP_PWM_FAILSAFE_PULSE
                              ? s_config[index].safe_pulse_us : 0U);
        s_snapshot[index].state = BSP_PWM_FAILSAFE;
        ++s_snapshot[index].timeout_count;
        return true;
    }
    return false;
}

/** 先验证全部通道，再以零脉宽启用；避免配置校验中途失败时留下部分启动的输出。 */
bsp_pwm_status_t bsp_pwm_init(void)
{
    RCC_ClkInitTypeDef clocks = {0};
    uint32_t latency = 0U;
    const uint32_t primask = pwm_lock();
    if (s_init_attempted || s_fault) {
        const bsp_pwm_status_t result = pwm_ready();
        __set_PRIMASK(primask);
        return result;
    }
    s_init_attempted = true;
    HAL_RCC_GetClockConfig(&clocks, &latency);
    for (unsigned i = 0U; i < BSP_PWM_CHANNEL_COUNT; ++i) {
        if (!pwm_timer_valid(&s_routes[i], &clocks)) {
            s_init_status = BSP_PWM_HW_CONFIG;
            for (unsigned j = 0U; j < BSP_PWM_CHANNEL_COUNT; ++j) {
                s_snapshot[j].state = BSP_PWM_FAULTED;
            }
            __set_PRIMASK(primask);
            return s_init_status;
        }
    }
    s_hardware_ready = true;
    /* 初次启用前把活动比较值和预装载值都归零；此时尚无非零脉冲。 */
    for (unsigned i = 0U; i < BSP_PWM_CHANNEL_COUNT; ++i) {
        __HAL_TIM_DISABLE_OCxPRELOAD(s_routes[i].timer, s_routes[i].channel);
        __HAL_TIM_SET_COMPARE(s_routes[i].timer, s_routes[i].channel, 0U);
        __HAL_TIM_ENABLE_OCxPRELOAD(s_routes[i].timer, s_routes[i].channel);
        __HAL_TIM_SET_COMPARE(s_routes[i].timer, s_routes[i].channel, 0U);
        /* 向上计数包含 0 和 ARR；通过 1MHz 校验后，ARR+1 就是微秒周期。 */
        s_snapshot[i].period_us = s_routes[i].timer->Instance->ARR + 1U;
    }
    for (unsigned i = 0U; i < BSP_PWM_CHANNEL_COUNT; ++i) {
        if (HAL_TIM_PWM_Start(s_routes[i].timer, s_routes[i].channel) != HAL_OK) {
            /* 某路失败时所有比较值立即归零，避免留下部分可用的输出组。 */
            bsp_pwm_emergency_stop();
            s_init_status = BSP_PWM_HAL_ERROR;
            __set_PRIMASK(primask);
            return s_init_status;
        }
    }
    s_init_status = BSP_PWM_OK;
    __set_PRIMASK(primask);
    return BSP_PWM_OK;
}

/** 所有检查通过后才替换参数和快照；调用失败时保留该路原配置。 */
bsp_pwm_status_t bsp_pwm_configure(bsp_pwm_channel_t channel, const bsp_pwm_config_t *config)
{
    if ((unsigned)channel >= BSP_PWM_CHANNEL_COUNT || config == NULL) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    const uint32_t primask = pwm_lock();
    bsp_pwm_status_t result = pwm_ready();
    if (result == BSP_PWM_OK) {
        if (!config->device_confirmed) {
            result = BSP_PWM_NOT_CONFIRMED;
        } else if (s_snapshot[channel].state != BSP_PWM_UNCONFIGURED &&
                   s_snapshot[channel].state != BSP_PWM_STOPPED) {
            result = BSP_PWM_BAD_STATE;
        } else if (config->failsafe != BSP_PWM_FAILSAFE_DISABLE && config->failsafe != BSP_PWM_FAILSAFE_PULSE) {
            result = BSP_PWM_BAD_ARGUMENT;
        } else if (config->period_us != s_snapshot[channel].period_us) {
            result = BSP_PWM_HW_CONFIG;
        } else if (config->min_pulse_us == 0U || config->min_pulse_us > config->max_pulse_us ||
                   config->max_pulse_us >= config->period_us ||
                   config->safe_pulse_us < config->min_pulse_us || config->safe_pulse_us > config->max_pulse_us ||
                   config->command_timeout_ms == 0U || config->command_timeout_ms > 0x7fffffffU) {
            result = BSP_PWM_OUT_OF_RANGE;
        } else {
            /* 重新配置开启一组新的统计；保持零脉宽，仍须显式 start 才输出启动脉冲。 */
            s_config[channel] = *config;
            s_snapshot[channel] = (bsp_pwm_snapshot_t){.state = BSP_PWM_STOPPED, .period_us = config->period_us};
            pwm_submit((unsigned)channel, 0U);
        }
    }
    __set_PRIMASK(primask);
    return result;
}

/** 从 STOPPED 提交 safe_pulse_us；启动即开始计时，应用随后须定期发送合法脉宽。 */
bsp_pwm_status_t bsp_pwm_start(bsp_pwm_channel_t channel)
{
    if ((unsigned)channel >= BSP_PWM_CHANNEL_COUNT) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    const uint32_t primask = pwm_lock();
    bsp_pwm_status_t result = pwm_ready();
    if (result == BSP_PWM_OK) {
        if (s_snapshot[channel].state != BSP_PWM_STOPPED) {
            result = BSP_PWM_BAD_STATE;
        } else {
            pwm_submit((unsigned)channel, s_config[channel].safe_pulse_us);
            s_snapshot[channel].last_command_ms = HAL_GetTick();
            s_snapshot[channel].state = BSP_PWM_ACTIVE;
        }
    }
    __set_PRIMASK(primask);
    return result;
}

/** 更新目标并刷新期限；非法脉宽不续期，迟到的合法命令也不能解除已经到期的保护。 */
bsp_pwm_status_t bsp_pwm_set_pulse_us(bsp_pwm_channel_t channel, uint32_t pulse_us)
{
    if ((unsigned)channel >= BSP_PWM_CHANNEL_COUNT) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    const uint32_t primask = pwm_lock();
    bsp_pwm_status_t result = pwm_ready();
    if (result == BSP_PWM_OK) {
        const uint32_t now = HAL_GetTick();
        /* 即使主循环尚未来得及 process，也先按旧命令时间检查超时。 */
        if (pwm_expire((unsigned)channel, now)) {
            result = BSP_PWM_TIMED_OUT;
        } else if (s_snapshot[channel].state != BSP_PWM_ACTIVE) {
            result = BSP_PWM_BAD_STATE;
        } else if (pulse_us < s_config[channel].min_pulse_us || pulse_us > s_config[channel].max_pulse_us) {
            result = BSP_PWM_OUT_OF_RANGE;
        } else {
            pwm_submit((unsigned)channel, pulse_us);
            s_snapshot[channel].last_command_ms = now;
            ++s_snapshot[channel].command_count;
        }
    }
    __set_PRIMASK(primask);
    return result;
}

/** 归零目标并解除普通 FAILSAFE；未配置通道仍保持 UNCONFIGURED，不能借 stop 绕过配置。 */
bsp_pwm_status_t bsp_pwm_stop(bsp_pwm_channel_t channel)
{
    if ((unsigned)channel >= BSP_PWM_CHANNEL_COUNT) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    const uint32_t primask = pwm_lock();
    const bsp_pwm_status_t result = pwm_ready();
    if (result == BSP_PWM_OK) {
        pwm_submit((unsigned)channel, 0U);
        if (s_snapshot[channel].state != BSP_PWM_UNCONFIGURED) {
            s_snapshot[channel].state = BSP_PWM_STOPPED;
        }
    }
    __set_PRIMASK(primask);
    return result;
}

/** 用同一 tick 检查七路独立期限；仅 ACTIVE 会超时，锁存后不重复累计 timeout_count。 */
void bsp_pwm_process(void)
{
    const uint32_t primask = pwm_lock();
    if (pwm_ready() == BSP_PWM_OK) {
        const uint32_t now = HAL_GetTick();
        for (unsigned i = 0U; i < BSP_PWM_CHANNEL_COUNT; ++i) {
            (void)pwm_expire(i, now);
        }
    }
    __set_PRIMASK(primask);
}

/** 先复制快照再返回就绪状态，使初始化失败或紧急故障后的通道状态仍可被观察。 */
bsp_pwm_status_t bsp_pwm_get_snapshot(bsp_pwm_channel_t channel, bsp_pwm_snapshot_t *snapshot)
{
    if ((unsigned)channel >= BSP_PWM_CHANNEL_COUNT || snapshot == NULL) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    const uint32_t primask = pwm_lock();
    *snapshot = s_snapshot[channel];
    const bsp_pwm_status_t result = pwm_ready();
    __set_PRIMASK(primask);
    return result;
}

/** 全局锁存并立即归零已就绪输出；允许早于定时器初始化调用，此时只更新软件状态。 */
void bsp_pwm_emergency_stop(void)
{
    const uint32_t primask = pwm_lock();
    s_fault = true;
    for (unsigned i = 0U; i < BSP_PWM_CHANNEL_COUNT; ++i) {
        if (s_hardware_ready) {
            /* 不停在一个高电平、不等待下一周期；关闭预装载后 PWM1 的 CCR=0 立即无有效脉冲。 */
            __HAL_TIM_DISABLE_OCxPRELOAD(s_routes[i].timer, s_routes[i].channel);
            __HAL_TIM_SET_COMPARE(s_routes[i].timer, s_routes[i].channel, 0U);
        }
        s_snapshot[i].pulse_us = 0U;
        s_snapshot[i].state = BSP_PWM_FAULTED;
    }
    /* 寄存器写入完成后再恢复原中断屏蔽状态，避免仅排队写入就进入后续停机路径。 */
    __DSB();
    __set_PRIMASK(primask);
}
