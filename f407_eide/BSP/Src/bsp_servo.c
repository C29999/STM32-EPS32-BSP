/*
 * 文件说明：将两路舵机编号映射到共用 PWM 表的末两项，参数约定见 bsp_servo.h。
 * 舵机枚举从 0 开始，通过 BSP_PWM_SERVO_1 偏移定位；先检查编号，防止越界访问或误控推进器。
 * 本层不做角度换算；脉宽范围、启动值和超时策略沿用已确认的逐路设备配置。
 */
#include "bsp_servo.h"

/** 保存该路舵机参数；非法编号直接返回，其他参数和状态检查交给 PWM 层。 */
bsp_pwm_status_t bsp_servo_configure(bsp_servo_id_t id, const bsp_pwm_config_t *config)
{
    if ((unsigned)id >= BSP_SERVO_COUNT) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    return bsp_pwm_configure((bsp_pwm_channel_t)(BSP_PWM_SERVO_1 + (unsigned)id), config);
}

/** 从停止状态提交 safe_pulse_us；该值由设备配置给出，不固定解释为机械中位。 */
bsp_pwm_status_t bsp_servo_start(bsp_servo_id_t id)
{
    if ((unsigned)id >= BSP_SERVO_COUNT) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    return bsp_pwm_start((bsp_pwm_channel_t)(BSP_PWM_SERVO_1 + (unsigned)id));
}

/** 传递微秒脉宽，成功时由 PWM 层刷新命令期限；调用方负责机械行程与角度标定。 */
bsp_pwm_status_t bsp_servo_set_pulse_us(bsp_servo_id_t id, uint32_t pulse_us)
{
    if ((unsigned)id >= BSP_SERVO_COUNT) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    return bsp_pwm_set_pulse_us((bsp_pwm_channel_t)(BSP_PWM_SERVO_1 + (unsigned)id), pulse_us);
}

/** 归零本路目标脉宽并解除普通超时锁存；不控制舵机电源或主动归位。 */
bsp_pwm_status_t bsp_servo_stop(bsp_servo_id_t id)
{
    if ((unsigned)id >= BSP_SERVO_COUNT) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    return bsp_pwm_stop((bsp_pwm_channel_t)(BSP_PWM_SERVO_1 + (unsigned)id));
}

/** 读取提交脉宽与运行统计；快照没有舵机角度或到位反馈。 */
bsp_pwm_status_t bsp_servo_get_snapshot(bsp_servo_id_t id, bsp_pwm_snapshot_t *snapshot)
{
    if ((unsigned)id >= BSP_SERVO_COUNT) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    return bsp_pwm_get_snapshot((bsp_pwm_channel_t)(BSP_PWM_SERVO_1 + (unsigned)id), snapshot);
}

