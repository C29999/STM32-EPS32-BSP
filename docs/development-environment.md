# VS Code / EIDE / MCP 环境

## 已验证的本机状态（2026-12-04）

- VS Code：1.146.0。
- EIDE：3.27.2；真实项目配置位于 `f407_eide/.eide/eide.yml`。
- GCC：10.3-2021.10 / 10.3.1，Cortex-M4、FPv4-SP-D16、hard-float、Thumb、C11、`-Og`。
- ST 官方启动文件、CMSIS、HAL 已放入工程，见 [依赖记录](dependencies.md)。
- STM32CubeProgrammer CLI 已存在，EIDE 下载器配置为 STLink / SWD / 1000 kHz。
- Cortex-Debug 仅列入扩展推荐；GDB server 和实板调试尚未设置、验收。

## MCP 连接

这里连接的是 **VS Code 内 EIDE 扩展自带的 MCP 服务**，提供工程构建、下载和参数管理，
不代表可以操作 VS Code 的所有菜单。握手实际返回 19 个工具。

工作区设置：

```json
{
  "EIDE.MCP.Server.Enable": true,
  "EIDE.MCP.Server.Port": 8940
}
```

服务地址：`http://127.0.0.1:8940/mcp`。
健康检查：`http://127.0.0.1:8940/health`。
实际返回的服务版本为 `3.27.2`。

已执行以下命令将服务登记到本机 Codex 配置，名称为 `eide`：

```powershell
codex mcp add eide --url http://127.0.0.1:8940/mcp
codex mcp get eide
```

本次通过标准 MCP 客户端实际调用了 `eide_get_targets`、`eide_get_builder_opts`、
`eide_set_builder_opts`、`eide_reload`、`eide_build`、`eide_rebuild`。
已验证服务端的真实编译响应；登记配置不等同于当前对话的工具列表已动态刷新。

使用 MCP 时保持对应 VS Code 工程打开。项目 UID 为：

```text
5aa7e7b6d8e64137b8f935a876baf793
```

首次启用 EIDE MCP 后应重新打开 VS Code 工作区，让扩展加载设置。
如果连接失败，先检查 `/health`，再检查是否打开了正确的 EIDE 工作区。
工程路径或构建选项通过 EIDE 界面或 MCP 接口修改，再核对生效配置并编译。
2026-12-07 已通过 MCP 把 `App/Src`、`App/Inc` 加入项目；VS Code 正在打开工程时，
直接编辑 YAML 再重载曾被 EIDE 的旧内存配置覆盖，应避免这种修改顺序。
仅修改源码或用 CubeMX 更新 Core 时，可直接执行完整重编译；避免多个构建同时写同一个输出目录。

## 阶段一编写范围

最初版本只初始化HSI、HAL毫秒计时和PE3 LED；目前仍为裸机，后续扩展见下文。
2026-12-07 已拆为 `Core → BSP → App`：Core 负责生成的初始化，BSP 包装板级接口，
App 编排非阻塞心跳；另外保存复位原因、启动阶段和故障寄存器快照。
从 `main.c` 的初始化顺序和 `app_bringup_process → bsp_led_toggle → HAL_GPIO_TogglePin`
调用路径开始阅读，再结合链接脚本理解启动路径。
2026-12-07 随后新增 PC0 / ADC1_IN10 电池采样，App 每秒采集一组并保存状态和最近成功数据，
见 [电池采样说明](f407-battery.md)。后续按实际外设需求逐项扩展，再决定 RTOS 适配。

同日接入CAN1和USB-CAN联调协议，切换到设计中的HSE8MHz晶体，经PLL及AHB分频保持内核/PCLK16MHz。
后续改为三节点协议，五套主机测试与CubeMX再生成通过，EIDE完整重编译32 C + 1汇编，零错误、零警告。
详见 [CAN联调](f407-can.md) 和 [三节点构建记录](build-can-network-2026-12-07.txt)；实板验证待板卡到货。

CubeMX 6.12.1 的 CLI 重新生成和 USER CODE 保留已验证，具体使用方法见
[CubeMX 工作流](cubemx-workflow.md)。本次构建与测试见 [2026-12-07 记录](build-2026-12-07.txt)。

共用协议位于`common/`，EIDE通过MCP加入`../common`源目录及包含路径，不复制到F407工程。
ESP32目录仍未建立可编译固件，当前提供共用纯C代码、预备组件入口与端口契约。
