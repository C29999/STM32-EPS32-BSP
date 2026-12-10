/*********************************************************************************************************************
 * 文件名称：bsp_pwm.h
 * 文件说明：五路推进器和两路舵机共用的 PWM 输出、参数检查与命令超时管理。
 *
 * 硬件资源：TIM1 CH1～4 / PE9、PE11、PE13、PE14；TIM9 CH1 / PE5；TIM3 CH1～2 / PA6、PA7。
 * 主要功能：微秒脉宽、逐路范围限制、显式启停、超时锁存和状态快照；不解释转速、推力或角度。
 * 依赖关系：STM32 HAL、CubeMX tim.c、board_pins.h、默认 1ms HAL tick；独占上述定时器及七个通道。
 * 初始化顺序：HAL/时钟/GPIO → MX_TIM1/3/9_Init → bsp_pwm_init（由 bsp_board_init 调用）。
 *   .ioc 当前为 1MHz 计数、20000us 周期的候选配置。初始化启用零比较值的定时器输出，保持低电平，
 *   七路均未配置、无控制脉冲。必须确认设备规格、configure 并 start 后才产生非零脉宽。
 * 调用方式：App 优先使用 bsp_thruster.h / bsp_servo.h；每轮调用 bsp_pwm_process，现已接入 App。
 *   普通命令写比较预装载，下一次该定时器更新事件生效，最长一个周期；不重置共享计数器。
 * 限制说明：超时表示没有新合法 set_pulse_us 命令，不直接绑定 CAN，也不要求电脑在线。
 *   超时后必须 stop 再 start；恢复通信不会自动重启。停止脉冲不代表电机已停或舵机已安全归位。
 *   process 超时保护依赖主循环和 tick，不能覆盖死循环、断电或调试暂停；紧急关闭另见接口。
 *   同一 TIM 共用频率，TIM1 与 TIM9 不保证相位同步；禁止其他模块修改计数器、CCR 或 HAL 通道状态。
 * 修改方式：周期/预分频/引脚/高有效 PWM1 模式在 .ioc 修改后重新生成，更新 board_pins 映射。
 *   本层只接受 1MHz、向上计数、PWM1 高有效且预装载开启的配置，避免时钟变化造成脉宽单位失真。
 *********************************************************************************************************************/
#ifndef BSP_PWM_H
#define BSP_PWM_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* 板级通道编号；App 使用推进器/舵机专用枚举，避免依赖内部排列。 */
typedef enum {
    BSP_PWM_THRUSTER_1 = 0, BSP_PWM_THRUSTER_2, BSP_PWM_THRUSTER_3,
    BSP_PWM_THRUSTER_4, BSP_PWM_THRUSTER_5, BSP_PWM_SERVO_1, BSP_PWM_SERVO_2,
    BSP_PWM_CHANNEL_COUNT
} bsp_pwm_channel_t;

/* 返回值描述软件检查和 HAL 调用，不表示输出波形或设备动作已经实测。 */
typedef enum {
    BSP_PWM_OK = 0,            /* 请求已接受，不代表物理波形已经生效。 */
    BSP_PWM_BAD_ARGUMENT,      /* 空指针、非法编号或策略枚举。 */
    BSP_PWM_NOT_READY,         /* 尚未完成 BSP 初始化。 */
    BSP_PWM_NOT_CONFIRMED,     /* 调用者尚未确认设备规格。 */
    BSP_PWM_OUT_OF_RANGE,      /* 脉宽或超时值不满足配置范围。 */
    BSP_PWM_BAD_STATE,         /* 当前状态不允许该操作，例如超时后直接启动。 */
    BSP_PWM_HW_CONFIG,         /* CubeMX 时基/模式不匹配，或配置周期与硬件不一致。 */
    BSP_PWM_HAL_ERROR,         /* 初始化的 HAL PWM_Start 失败。 */
    BSP_PWM_FAULT,             /* 紧急故障锁存，必须复位。 */
    BSP_PWM_TIMED_OUT          /* 本次 set 发现过期并执行失联策略；已锁存 FAILSAFE 时再 set 返回 BAD_STATE。 */
} bsp_pwm_status_t;

/* DISABLE 为零脉宽；PULSE 继续发送已确认的 safe_pulse_us。两者都需验证真实设备响应。 */
typedef enum { BSP_PWM_FAILSAFE_DISABLE = 0, BSP_PWM_FAILSAFE_PULSE } bsp_pwm_failsafe_t;
typedef enum {
    BSP_PWM_UNCONFIGURED = 0,  /* 尚无确认配置；零脉宽。 */
    BSP_PWM_STOPPED,           /* 配置有效，已请求停止。 */
    BSP_PWM_ACTIVE,            /* 正在接受有期限的控制命令。 */
    BSP_PWM_FAILSAFE,          /* 已执行配置的失联策略，需 stop 再 start。 */
    BSP_PWM_FAULTED            /* 初始化失败或紧急关闭。 */
} bsp_pwm_state_t;

typedef struct {
    bool device_confirmed;           /* 型号、频率、逻辑电平、脉宽范围和失联行为已经由调用者确认。 */
    uint32_t period_us;               /* 必须等于该路 .ioc 实际周期，不在运行中重配频率。 */
    uint32_t min_pulse_us;            /* 非零合法脉宽下限，含端点。 */
    uint32_t max_pulse_us;            /* 合法脉宽上限，含端点且小于周期；越界直接拒绝，不静默截断。 */
    uint32_t safe_pulse_us;           /* 启动脉宽及 PULSE 超时脉宽；不能默认视为任意电调的中位。 */
    uint32_t command_timeout_ms;      /* 1～0x7fffffff；start 开始计时，仅合法 set 命令刷新。 */
    bsp_pwm_failsafe_t failsafe;      /* 超时输出策略，由设备及应用需求确定。 */
} bsp_pwm_config_t;

typedef struct {
    bsp_pwm_state_t state;           /* 故障/超时锁存，读快照不会解除。 */
    uint32_t period_us;              /* 初始化确认的计数周期，单位 us。 */
    uint32_t pulse_us;               /* 已提交到 CCR 的目标脉宽；不保证本周期已生效，不是测量值。 */
    uint32_t last_command_ms;        /* start 或最近合法 set 的 tick；无符号回绕。 */
    uint32_t command_count;          /* 合法 set 次数；configure 清零，随后自然回绕。 */
    uint32_t timeout_count;          /* 超时锁存次数；configure 清零，随后自然回绕。 */
} bsp_pwm_snapshot_t;

/**
 * @brief 检查 CubeMX 定时器并启用零脉宽输出，初始化未配置状态。
 * @pre MX_TIM1/3/9_Init 完成；仅启动阶段主循环调用，不能并发或在 ISR 调用。
 * @return OK 或 HW_CONFIG/HAL_ERROR/FAULT；失败保持故障锁存，需排查后复位。
 * @note 无延时/无中断/DMA发送；重复成功调用直接返回，不清除现有配置或输出。
 */
bsp_pwm_status_t bsp_pwm_init(void);
/**
 * @brief 在未配置或停止状态保存设备参数。
 * @param channel BSP_PWM_THRUSTER_1..BSP_PWM_SERVO_2，不得传入 CHANNEL_COUNT。
 * @param config 完整配置，非空且 device_confirmed=true；成功复制后可复用调用方缓冲区。
 * @return OK、BAD_ARGUMENT、NOT_CONFIRMED、OUT_OF_RANGE、HW_CONFIG、BAD_STATE 或初始化/故障状态。
 * @pre init 成功；仅主循环调用，不允许并发。失败不修改已有配置；不产生脉冲。
 * @note 成功会清零该路命令/超时统计；UNCONFIGURED 和 STOPPED 均可配置。
 */
bsp_pwm_status_t bsp_pwm_configure(bsp_pwm_channel_t channel, const bsp_pwm_config_t *config);
/**
 * @brief 从 STOPPED 状态提交已确认的安全启动脉宽并开始超时计时。
 * @param channel 已 configure 且处于 STOPPED 的通道。
 * @return OK 或参数/初始化/状态错误；已经 ACTIVE 的通道重复 start 返回 BAD_STATE。
 * @pre 仅主循环；不会等待电调解锁或校准，不代表设备已经准备运行。
 */
bsp_pwm_status_t bsp_pwm_start(bsp_pwm_channel_t channel);
/**
 * @brief 提交合法脉宽并刷新该路命令时间，恒定目标也需定期提交。
 * @param channel ACTIVE 通道。
 * @param pulse_us 含端点的配置范围内微秒数，不是占空比百分比。
 * @return OK、OUT_OF_RANGE、TIMED_OUT 或参数/初始化/状态错误。
 * @pre 仅主循环；无等待。已到期限时先锁存超时，拒绝用迟到命令自动恢复。
 * @note 检查超时先于检查脉宽；即使本次脉宽越界，到期时仍会执行失联策略并返回 TIMED_OUT。
 *       其他参数/状态错误不刷新命令期限，不能用失败调用给输出续期。
 */
bsp_pwm_status_t bsp_pwm_set_pulse_us(bsp_pwm_channel_t channel, uint32_t pulse_us);
/**
 * @brief 提交零脉宽并进入 STOPPED，可解除普通超时锁存；下一次更新事件生效。
 * @param channel 通道；尚未配置的通道仍保持 UNCONFIGURED。
 * @return OK 或参数/初始化/故障错误；STOPPED 上重复调用仍保持零脉宽。
 * @pre 仅主循环；不改变其他通道。不能解除紧急故障锁存。
 */
bsp_pwm_status_t bsp_pwm_stop(bsp_pwm_channel_t channel);
/**
 * @brief 逐路检查命令超时，切到配置的失联输出并锁存 FAILSAFE。
 * @pre init 完成；仅主循环频繁调用；两次调用间隔小于 2^31ms，HAL tick 持续运行。
 * @return 无；无阻塞。响应延迟为主循环服务延迟再加至多一个 PWM 周期。
 */
void bsp_pwm_process(void);
/**
 * @brief 复制通道状态，失败时参数有效的快照仍可用于观察初始化/故障结果。
 * @param channel 合法的板级通道。
 * @param snapshot 非空输出；BAD_ARGUMENT 时不写入，其余状态均复制当前诊断快照。
 * @return OK 或 BAD_ARGUMENT/NOT_READY/初始化错误/FAULT。
 * @pre 仅主循环；短临界区复制，不进行时序服务，超时状态须由 process/set 更新。
 */
bsp_pwm_status_t bsp_pwm_get_snapshot(bsp_pwm_channel_t channel, bsp_pwm_snapshot_t *snapshot);
/**
 * @brief 紧急关闭全部七路比较输出并锁存故障，必须复位才能重新启用。
 * @pre 可在主循环、可屏蔽 ISR 或不返回的故障入口调用；初始化前仅锁存。
 *       不支持 NMI 调用后返回被打断的输出操作；常规接口用 PRIMASK 防止可屏蔽 ISR 交错。
 * @return 无；不等待 tick。已初始化时关闭比较预装载、立即写 CCR=0，可截短当前脉冲。
 * @note 使用 HAL 寄存器宏，避免故障中等待 HAL 锁或周期；诊断停机入口已调用。
 *       不替代独立急停电路；调试器暂停 CPU 不会自动调用本函数。
 */
void bsp_pwm_emergency_stop(void);
#ifdef __cplusplus
}
#endif
#endif /* BSP_PWM_H */
