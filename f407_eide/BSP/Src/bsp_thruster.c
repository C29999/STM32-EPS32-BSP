/*
 * 文件说明：五路推进器编号到共用 PWM 通道的薄封装，参数约定见 bsp_thruster.h。
 * BSP_THRUSTER_1 的枚举值为 0；映射依赖五路 PWM 枚举连续排列，不能直接传接口尾号 1..5。
 * 各入口先检查编号，再交给 bsp_pwm 校验状态和参数；不在这里推算转速、推力或电调中位。
 */
#include "bsp_thruster.h"

/** 保存设备参数；转换为 unsigned 后比较也能拒绝强制转换得到的负编号。 */
bsp_pwm_status_t bsp_thruster_configure(bsp_thruster_id_t id, const bsp_pwm_config_t *config)
{
    if ((unsigned)id >= BSP_THRUSTER_COUNT) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    return bsp_pwm_configure((bsp_pwm_channel_t)(BSP_PWM_THRUSTER_1 + (unsigned)id), config);
}

/** 启动行为由 PWM 层统一实现：提交已配置的 safe_pulse_us，并开始命令超时计时。 */
bsp_pwm_status_t bsp_thruster_start(bsp_thruster_id_t id)
{
    if ((unsigned)id >= BSP_THRUSTER_COUNT) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    return bsp_pwm_start((bsp_pwm_channel_t)(BSP_PWM_THRUSTER_1 + (unsigned)id));
}

/** 原样传递微秒脉宽；范围检查、迟到拒绝与命令续期由 PWM 层完成。 */
bsp_pwm_status_t bsp_thruster_set_pulse_us(bsp_thruster_id_t id, uint32_t pulse_us)
{
    if ((unsigned)id >= BSP_THRUSTER_COUNT) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    return bsp_pwm_set_pulse_us((bsp_pwm_channel_t)(BSP_PWM_THRUSTER_1 + (unsigned)id), pulse_us);
}

/** 停止该路控制脉冲；不关闭其他共享定时器通道，也不代表推进器已机械停转。 */
bsp_pwm_status_t bsp_thruster_stop(bsp_thruster_id_t id)
{
    if ((unsigned)id >= BSP_THRUSTER_COUNT) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    return bsp_pwm_stop((bsp_pwm_channel_t)(BSP_PWM_THRUSTER_1 + (unsigned)id));
}

/** 返回共用 PWM 层的快照和状态码，保留故障及超时诊断信息。 */
bsp_pwm_status_t bsp_thruster_get_snapshot(bsp_thruster_id_t id, bsp_pwm_snapshot_t *snapshot)
{
    if ((unsigned)id >= BSP_THRUSTER_COUNT) {
        return BSP_PWM_BAD_ARGUMENT;
    }
    return bsp_pwm_get_snapshot((bsp_pwm_channel_t)(BSP_PWM_THRUSTER_1 + (unsigned)id), snapshot);
}

