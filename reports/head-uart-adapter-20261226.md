# 1.5.11 · 武装链 UART1 启动适配 + C 阶段实机诊断（2026-12-26 01:15 CST）

**结论先说**：UART1 启动适配已补上并真机验证「发得出、收得到」；但 C 阶段仍未武装成功——新的阻塞是**时序**（实机舵机上电到应答约 0.5 s，而武装链在 210 ms 就采样、且整套 finish 受 500 ms 窗口约束）。未做任何参数/常量擅改，等拍板。设备全程无动作。

## 1. 刷机（事务 7f37d587a09229f8c9155bb97dc85413）

- 全片读两遍核对 → 目标 ota_0、选择记录 0xd000、seq 19 → 写 5,177,344 B、回读一致；`complete.json`：selected_slot=ota_0、selected_seq=19。
- 顺带修 tool bug：`journal_state()` 对已完成事务误判 unfinished（selector-write-started.json 残留）→ 改为 complete 优先；19 项测试全过；仓库提交 fb62f5a（前一轮）。
- **bootloader 回退现象**：seq19 以 state NEW 写入，但 1.5.11 的 OTA 确认在开机 20 s 后（`hal.cpp::_confirm_ota_image_if_stable`，20000 ms），头部武装 4.4 s 过期进 fault 后走不到 20 s → 下次启动 bootloader 把该记录标 ABORTED、退回 ota_1（旧 805d6713）。第一次按 RST 后跑的是旧镜像（ELF 5d824ad8）。
- **修法**：把 0xd000 选择扇区重写为 seq 21、state VALID(2)（CRC 校验、esptool 回读）；之后每次启动直接进 ota_0（日志 `Loaded app from partition at offset 0x20000`、ELF b6b7c984…）。

## 2. 武装失败定位（/tmp 诊断构建，仅加 printf；已用 clean 构建覆盖回设备）

现象：T6 串口入口正常（`head-commission step` 被识别），但每次回 `[head-commission] step -> skipped:not_armed`。
诊断打印（head_enable_boot 各步 Step 枚举值 + rail 观测 + sample 读数）：

| 阶段 | 实测 |
|---|---|
| begin | `rail usable=1 rail=0`（off 合格）→ begin=5 warmup_pending（委托+VM_EN HIGH 成功）→ `rail usable=1 rail=1` |
| 首次 sampling（未配 UART1） | `Y valid=0 raw=-1` / `P valid=0 raw=-1`，`sample=0 reason=9`（reply_timeout，20 ms / 300 ms 都超时），`finish=7` arm_failed → not_armed |
| 补上 UART1 LL 配置后 | `uart1 cfg=1`，`baud=1000000 freq=80000000`；`raw=0x2082`（TXFIFO_EMPTY\|BRK_DET\|TX_BRK_IDLE），`rxlen=2`，reason=4 dirty（clean() 看到 BRK_DET + RX FIFO 2 字节） |
| 加 pre-frame flush 后 | `rxlen=0`、`raw=0x4002`（仅 TX_DONE），frame 已发出，仍 **reason=9 reply_timeout** |
| raw 探测（id 1 feedback，每 80 ms 一次） | k=0..3（t=30/108/188/268 ms）got=0；**k=4（t≈319 ms，即 VM_EN 拉高后约 0.53 s）got=21 字节，头 `ff ff 01 11`** → 舵机应答正常，只是上电后要 ~0.5 s 才起来 |
| 把暖机延到 1000 ms 试 | `finish=7` 且**未到 sampling**：`lease.powered()` 先失败（enable_timeout=500 ms 过期） |

## 3. 本轮改动（candidate `local-only/head-commission-uartfix-20261225.ce4d649b`，`uart-adapter.patch` 102 行）

1. `s3_port.hpp` 新增 `configure_servo_bus_uart()`：LL 级配置 UART1 —— 总线时钟/复位、sclk UART_SCLK_DEFAULT、1,000,000 8N1、无流控、tx_idle=0、FIFO 复位、GPIO 矩阵 TX=GPIO6 / RX=GPIO7（同原厂 `_scs_bus.begin(UART_NUM_1, 1000000, 6, 7)` 参数）；**不装 IDF 驱动、不开中断/DMA**（满足 `Executor::S3::clean()` 的 `!uart_is_driver_installed && int_ena==0`）。
2. `s3_port.hpp` 新增 `flush_servo_bus_uart()`：清 raw 中断位 + 复位 TX/RX FIFO。仅允许在「我是唯一总线拥有者且尚未发过任何帧」时调用。
3. `hal_servo.cpp`：`Hal::servo_init()` 里 `#if HE_HEAD_ENABLE_BOOT` 一次性调用配置（`static tried`）；`head_enable_boot()` 在 210 ms `vTaskDelay` 之后、`head_enable::finish()` 之前调一次 flush（上电沿会留 BRK_DET/RX 垃圾）。

构建：`stack-chan.bin` 0x3a3200（3,813,888 B）sha `92e120a5e153b9aa0f0da2e59697884d94a31f7e971a3ea9c94d64ea764cded9`；ELF sha `3f02f08a6e93854c97452d07cc2a8d388f4b008c40b49012c1ff8c4c1a43e8fe`。
已用 esptool 写入 ota_0 并启动（日志 `Loaded app from partition at offset 0x20000`、`ELF file SHA256: 3f02f08a6…`）。

## 4. 新阻塞（待决策，未改）

协议层时序（`activation.h`，均以 `issued_` = begin 时刻 t0 计）：
- `enable_timeout = 500 ms`：`enable_completed`（powered）必须在 t0+500 前完成；
- `heartbeat_deadline = 500 ms`：`last_contact_` 在 `request_power` 时设为 t0，之后非 heartbeat 不刷新 → `check_start`（3 帧采样）与 `begin_trajectory` 全部必须在 t0+500 前完成；
- `warmup_deadline = 1000 ms`（从 enabled_ 起算）、permit 4400 ms。
而实机舵机从 VM_EN 拉高到能应答 ≈ **0.53 s**（> 500 ms）。所以现行常量下：210 ms 采样太早、延时超过 ~500 ms 则 `tick` 先判过期。**不调整时序常量/流程，C 阶段不可能过。**

可选方案（需评审，涉及 trust 链常量/流程）：
- A. `head_enable_boot()` 在 `warmup_pending` 后提前 `lease.heartbeat(...)` 续 `last_contact_`，再等足够长（如 ~600–700 ms，仍在 `warmup_deadline=1000 ms` 与 permit 内）后采样；
- B. 调大 `enable_timeout` / `heartbeat_deadline`（协议常量）；
- C. 若认为 200 ms 暖机才是设计基准（vendor 文档）而 0.5 s 是这块实测——需确认是否可接受改常量。
未做任何一项：等指示。

## 5. 现场状态与回滚

- 设备：ota_0 运行 `head-commission-uartfix`（clean，无 printf；ELF `3f02f08a…`）；选择记录 seq 21 state VALID；ota_1 仍是 12-20 镜像 805d6713（完整，作为回滚目标）。
- NVS `head_enable` 记录完好（version=1, safety=0x0f, exclusive=1, passive_support=1；已 dump 核对）。
- 串口日志：`local-only/head-commission-step-build-20261225/serial-step.log`（含每轮 headdbg 行）；构建树 `/tmp/xmh-step-20261225`。
- 回滚：esptool 写选择扇区回 seq 22 → ota_1（或重写 0xd000 seq22 state2 & 按需要）；工具 `rollback` 的 journal 是基于旧基线的，本轮手改过选择记录，回滚走手动扇区重写即可。
