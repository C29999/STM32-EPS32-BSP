# P4C5 Wi-Fi + TCP 联调工程

ESP32-P4 自身没有射频，联网由板载 ESP32-C5 通过内部 SDIO 承担，C5 上运行的必须是 ESP-Hosted 从机固件（参考板使用 `ESP-Hosted 2.12.9`）。P4 端用 `esp_hosted` + `esp_wifi_remote` 把 `esp_wifi` 和 lwIP 接到这颗协处理器上，所以应用里写的就是标准 Wi-Fi / socket 代码。

## 内部连接（核心板已固定，无需飞线）

| ESP32-C5 | ESP32-P4 |
|---|---|
| GPIO8 / GPIO7 / GPIO14 / GPIO13 | SDIO D0 / D1 / D2 / D3 = GPIO14–17 |
| GPIO9 / GPIO10 | SDIO CLK / CMD = GPIO18 / 19 |
| C5CHIP_PU | GPIO54（复位，SW705 影响该脚） |

## 在本机配置与构建

使用 ESP-IDF 6.1.1 终端，从仓库根目录运行。首次构建需要下载 `dependencies.lock` 锁定的组件。目标由 `sdkconfig.defaults` 设为 `esp32p4`。

```powershell
Set-Location p4c5_wifi_tcp
idf.py menuconfig
idf.py build
```

在 `P4C5 Wi-Fi demo` 设置自己的 SSID 和密码，保存在本机的 `sdkconfig`。默认 SSID 是占位符 `myssid`，密码为空。请勿提交个人配置、日志或含网络凭据的应用镜像。

先阅读[交接说明与上电限制](../docs/app-handoff.md)。确认板卡可安全上电、Flash 为 16 MB 并备份原固件后，选 P4 的 **U27**，C5 使用的是 U28。将示例端口换成实际串口。

```powershell
idf.py -p COM21 flash monitor
```

成功联网后可在串口看到 `got address`、`listening on port 3333` 和 `ROV discovery listening on UDP 3336`。

## 第二阶段三节点 CAN 测试

先让电脑通过 USB-CAN 与 STM32F407 完成双向测试，再让 P4 运行本工程。电脑用 USB-CAN 连接 U10，串口 U27 用于看 P4 日志。三端使用 500 kbit/s 经典 CAN，11 位标准数据帧，USB-CAN 选正常模式。接线和终端配置见 [F407 CAN 联调说明](../docs/f407-can.md)。

CAN 任务在 Wi-Fi 联网前启动，经 GPIO20 发送、GPIO21 接收，使用 U17 收发器。P4 启动日志应有 `CAN node 2 ready`，收到 F407 有效消息时会打印 `F407 online`，失联约 3 秒后打印 `F407 offline`。P4 和 F407 各自每秒广播一次心跳，ID 分别为 `0x620`、`0x610`。双向测试还需核对相应的 PING 与 PONG。

| 测试路径 | PING | PONG |
|---|---|---|
| 电脑到 F407 | `0x231` | `0x313` |
| 电脑到 P4 | `0x232` | `0x323` |
| F407 自动探测 P4 | `0x212` | `0x321` |

每次探测使用 DLC 6，数据依次为版本号 `01`、序号和四字节令牌，例如 `01 2A 78 56 34 12`。收到的 PONG 应与对应 PING 的六字节逐一相同。实际测试应更新序号和令牌以区分旧回复。

本工程直接引用 `../common` 和 `../p4_espidf/components/bsp`，移动工程时可在构建参数中指定 `-DDUAL_MCU_DIR=<BSP 仓库根目录>`。合并固件沿用当前 16 MB Flash 配置和两个 4 MiB 应用槽。请先用 ROM 读出的 Flash 容量和实板分区表确认兼容性。旧版每槽 960 KiB 的分区不能直接 OTA 到超过该槽容量的应用。串口更新使用本工程完整的 `build/flash_args`，不要混用独立 CAN 工程的地址和镜像。

## P4 双摄联调

本版本面向实测 16 MB Flash 的 ESP32-P4。双摄镜像超过旧版 960 KiB 应用槽容量，首次升级用串口选择 `build/flash_args`，一起更新引导程序、分区表、OTA 初始数据和应用。初始启动槽为 `ota_0`，旧的 OTA 槽选择会被重置。P4 接 U27，SW705 置 RUN，按住 SW1 并点按 U15，松开 SW1 后读取芯片并烧录。烧录成功后点按 U15 启动。

1. 断电连接 JCSI 上的 OV2710 和 U25 上的 USB UVC 摄像头。需要单独测试 USB 时可留空 JCSI，等焊好后断电安装排线并重新上电。
2. 在串口日志中核对 `ov2710: PID 0x2710`、`csi_preview: camera connected`、`uvc_preview: camera connected` 和 `p4c5: got address`。在相同局域网运行[新版春之雪工具库](https://github.com/C29999/github-desk)，打开「图像检测」，选择「双摄预览」。地址使用本次 P4 获得的 IP。
3. 先点「检测摄像头」确认两路状态，再点「播放双摄」。两路独立连接、采集、显示、截图和重连。左右两边持续收到不同帧号的 JPEG，且两边帧率持续更新，才确认双摄出图。两路同时启动，未做曝光同步。
4. USB 端口 3334 支持原有宽度选项。CSI 端口 3335 使用固定 1280×720，客户端发送 `STREAM 0`。两路均支持下方的 STATUS、STREAM 和兼容 FRAME 协议，命令以换行结束。控制台保持 3333。

CSI 通过 P4 GPIO22 / GPIO23 控制 I²C。U802（0x20）的 P0 经 Q880 控制复位，P1 使能 U882。U803（0x70）选择通道 0。Y880 提供 24 MHz 时钟。OV2710（0x36）采用乐鑫单通道 D0、800 Mbps、RAW10 BGGR 25 fps 的寄存器设置，经过 P4 ISP、RGB565 双缓冲与硬件 JPEG 编码后传输。实际预览帧率取决于采集、编码和 Wi-Fi 吞吐。

CSI 缺件显示 `not_found`，按串口提示检查 U802、U803、OV2710 和供电。检测到 PID 后出现 `stale`，检查 JCSI 排线、MCLK 和 D0。出现 `error` 或 `no_memory` 时查看 P4 串口中的具体错误。插拔 CSI 排线前先断电。

## P4 USB 摄像头测试

UVC 摄像头接 U25 USB-A，使用 P4 高速 USB Host。GPIO3 使能板上 U26 的 VBUS，GPIO2 为低有效过流输入。过流会关闭 VBUS 并锁定，断电排查后再复位。不要给 USB 口反向供电。图像缓冲使用 PSRAM，未检测到 PSRAM 时图像页提示内存不足。

工程使用 ESP-IDF 6.1.1 和 `espressif/usb_host_uvc` 2.6.1，编译命令为 `idf.py build`。串口安装选择 `build/flash_args`。烧录前核对目标型号和 Flash 容量，二进制含热点配置，请妥善保管。

开机后确认 `uvc_preview: UVC preview listening on port 3334` 和 `p4c5: got address`。电脑与主板接入同一可信局域网，在春之雪工具库的「图像检测」填写主板 IP 和端口 3334，点击「检测摄像头」。只需更新 P4 应用，C5 沿用原来的 ESP-Hosted 从机固件。

单独检测时，工具库用 TCP 短连接发送 `STATUS\n`。P4 回复一行 `STATUS <状态>\n` 后关闭连接。查询只读 USB 枚举结果和故障信息，不启动采集，也不改变分辨率。端口 3334 同时只处理一个客户端，播放时请使用视频流内的状态和图像，避免另开查询连接。

| 状态 | 含义和检查方法 |
|---|---|
| `not_found` | 本次启动后尚未检测到 UVC 摄像头。可先空载启动进行验证。 |
| `connected` | U25 上的 UVC 摄像头已完成枚举。点击「播放视频」可进一步验证 MJPEG 出图。 |
| `disconnected` | 此前检测到的摄像头已拔出。重新接入后应恢复为 `connected`，播放时会重新尝试采集。 |
| `overcurrent` | 过流保护已切断 USB 电源。断电检查线材和负载，排除故障后再上电。 |
| `no_memory`、`error` | 缓冲区分配或初始化失败，检查 PSRAM 和启动日志。 |

串口在启动和状态变化时输出 `uvc_preview: camera <状态>`。播放时，`streaming` 表示开始出图，`stale` 表示超过两秒没有更新，`unsupported` 表示缺少所选 MJPEG 模式，`error` 也可能表示采集失败。停止播放后仍连接的摄像头会回到 `connected`。网络超时只说明本次未获有效回复，不能据此判断摄像头已拔出。

收到首帧后串口打印实际分辨率。自动模式尝试最接近 640×480 的 MJPEG 档，手动可选 640×480、1280×720、1920×1080。仅支持设备报告的 MJPEG 模式，单帧最大 512 KiB。测试时移动画面、遮挡镜头再恢复，检查帧率、亮度和截图。

预览端口 3334 与原有控制端口 3333 分开。单客户端请求 `STREAM 0\n` 会收到 `STREAM 1\n`，随后连续收到 `JPEG <序号> <字节数>\n` 紧接原始 JPEG 或一行 `STATUS <状态>\n`。0 表示自动，也可指定宽度 640、1280、1920。发送频率上限约 30 帧/秒，实际取决于摄像头和 Wi-Fi。慢客户端只收到最新帧，切换宽度时断开并重新连接。无图像时状态消息作为心跳。断开连接或发送超时后停止采集。兼容旧客户端的 `FRAME 0\n` 命令仍为一次请求一条回复。图像与 OTA 服务没有认证，仅用于隔离的测试网络。

## 局域网自动发现

仅需更新 P4 应用。电脑和主板连接允许客户端互访的同一可信 IPv4 局域网。串口出现 `ROV discovery listening on UDP 3336` 后，上位机可按设备 ID 找回换过地址的同一块板。广播被热点或防火墙拦截时，仍可填写串口日志里的 IP。

上位机向 UDP 3336 发送一行 ASCII 请求，板子单播回复给发送方的 IP 和端口。以下两行均以单个 LF 结尾。

```text
ROV_DISCOVER 1 0123456789abcdef
ROV_HERE 1 0123456789abcdef 001122AABBCC 3333 3334 3335 -58
```

请求标识为 16 个小写十六进制字符。回复依次带回请求标识、P4 出厂基准 MAC 对应的 12 位大写设备 ID、控制台和 USB、CSI 两路视频的 TCP 端口、Wi-Fi 信号强度（dBm，未知时为 0）。上位机以回复源地址连接。端口表示服务配置，摄像头实际状态仍需查询 `STATUS`。每板最多每 100 毫秒回复一次。设备 ID 和请求标识无法认证设备身份，原 TCP 服务仍只应在可信局域网使用。

## 和电脑做 TCP 互联

电脑和板子连同一个热点后，先在板子日志里看它拿到的 IP，然后在电脑上连接 3333 端口。

PowerShell：

```powershell
$client = [Net.Sockets.TcpClient]::new("192.168.x.y", 3333)
$stream = $client.GetStream()
$reader = [IO.StreamReader]::new($stream)
$writer = [IO.StreamWriter]::new($stream)
$writer.AutoFlush = $true
$reader.ReadLine()
$writer.WriteLine("hello p4")
$reader.ReadLine()
```

Python：

```powershell
python -c "import socket;s=socket.create_connection(('192.168.x.y',3333));print(s.recv(200));s.sendall(b'hello p4\n');print(s.recv(200))"
```

板子会把收到的整行回送，同时在串口打印 `rx N bytes: ...`。

## Wi-Fi 升级（OTA）

分区表使用两个 app 槽（`partitions.csv`，各 4 MiB），所以更新时新固件写进空闲槽，跑着的固件不受影响，写完自动切换并重启。首次启用 OTA 或变更分区时要把新的分区表用串口烧一次，之后就不用再接线了。

仅限隔离测试网络。请在电脑上单独准备一个只含目标应用镜像的临时目录，从工程目录运行以下命令。测试完成后按 Ctrl+C 关闭服务器。

```powershell
$otaDir = New-Item -ItemType Directory -Path (Join-Path $env:TEMP ([guid]::NewGuid().ToString()))
Copy-Item -LiteralPath build/p4c5_wifi_tcp.bin -Destination $otaDir.FullName
python -m http.server 8000 --directory $otaDir.FullName
```

然后通过 3333 端口给板子发一条命令，URL 里的 IP 换成电脑在热点里的地址：

```powershell
python -c "import socket;s=socket.create_connection(('192.168.x.y',3333));s.recv(300);s.sendall(b'ota http://192.168.x.z:8000/p4c5_wifi_tcp.bin\n');print(s.recv(200))"
```

板子回 `OTA start`，串口会打印下载进度，成功后自动重启并切到新槽。开机日志里的 `running from partition "ota_0"` / `"ota_1"` 可以看出当前跑在哪个槽。

正式使用 HTTPS 升级前需要为 `esp_https_ota` 配置服务器证书验证。
