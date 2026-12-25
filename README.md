# StackChan 小棉花 —— 头部动作 / 跳舞固件（1.5.11 候选）

> **状态（2026-12-26）**：T6 串口最小动作候选已由设备主人放行刷入 `ota_0` 并启动；实测武装链因**舵机总线上电 ~0.5 s 才应答**（与 500 ms lease 窗口冲突）尚未武装成功，头部零动作。
> 下一步是时序设计决策（见 `reports/head-uart-adapter-20261226.md` §4），未改任何协议常量，等拍板后再动。

## 最新（2026-12-26）：T6 已刷入 ota_0；武装链 UART1 启动适配 + 时序阻塞

- 刷写：事务 `7f37d587a09229f8c9155bb97dc85413`（全片两遍）→ `ota_0`（T6 bin `5949b30b…` 3,813,120 B）+ 选择扇区 `0xd000` seq 19 → 回读一致。
  注意：seq19 NEW 因 permit 4.4 s 过期走不到 20 s 的 OTA confirm → 下次启动被 bootloader 判 ABORTED 退 `ota_1`；选择扇区改 seq 21 state VALID(2) 后才稳定从 `ota_0` 启动。
- 诊断：`head-commission step` 始终回 `skipped:not_armed`。根因一：原厂 `_scs_bus.begin(UART_NUM_1,1000000,6,7)` 在 12-20 改写后没了 → 总线 UART1 从未配置（无波特率/引脚/FIFO）。根因二：上电沿会在 UART1 留 BRK_DET 中断位 + 2 字节 RX 垃圾，`Executor::clean()` 判 dirty。
  根因三（当前阻塞）：舵机从 VM_EN 拉高到能应答 ≈ **0.53 s**（raw 探测：30/108/188/268 ms 零字节，约 319 ms 后收到 21 字节 `ff ff 01 11`）；而 `activation.h` 的 `enable_timeout=500ms`、`heartbeat_deadline=500ms` 要求整个 finish < 500 ms → 210 ms 采样太早、延时 >500 ms 又过期。**未改任何常量。**
- 修复补丁：`patches/t6b-uart-adapter.patch`（102 行 / 2 文件，相对 T6 候选 `head-commission-step-20261225.ce4d649a`）：
  `s3_port.hpp` 增 `configure_servo_bus_uart()`（LL 级 UART1 配置：1 Mbps 8N1、TX GPIO6 / RX GPIO7、无驱动无中断 DMA）+ `flush_servo_bus_uart()`（清 raw 中断 + 复位 FIFO）；
  `hal_servo.cpp` 在 `servo_init()` 调一次配置、`head_enable_boot()` 暖机 210 ms 后调一次 flush。
- 构建：clean bin `92e120a5e153b9aa0f0da2e59697884d94a31f7e971a3ea9c94d64ea764cded9`（0x3a3200）/ ELF `3f02f08a6e93854c97452d07cc2a8d388f4b008c40b49012c1ff8c4c1a43e8fe`，已写入 `ota_0` 运行（无 printf）。
- 现场状态：选择记录 seq 21 VALID；`ota_1`=805d6713（回滚目标）；NVS `head_enable` 校准记录完好；全程头部零动作。
- 待拍板（§4）：A 用 `lease.heartbeat()` 续期后等到 ~600–700 ms 采样；B 调大 `enable_timeout`/`heartbeat_deadline`；C 先查硬件为何 0.5 s。
- 详情：`reports/head-uart-adapter-20261226.md`。

## 最新（2026-12-25）：T6 串口一次性最小动作（C 阶段触发候选，未刷）

- `patches/t6-serial-commission-step.patch`（146 行 / 2 文件，基于 12-20 本地候选 `head-rail-evidence-20261220.9a7f1706`）：
  在 T5 串口入口（`head_commissioning_serial.cpp`，仅 `HE_HEAD_ENABLE_BOOT=1` 镜像）新增 `head-commission step`
  一次性命令——`dance_status()` → `dance_step("yaw", +7)`（2 raw ≈0.625°，`begin_move` 要求 ≥2 raw），
  与 `sign`/`revoke` 同规则（开机 60 s 内、每次开机一条），全部走原有 `submit()/owner_step()` 校验。
- 完整改动后文件：`docs/t6-commission-step/head_commissioning_serial.cpp`；背景与实测时序：`reports/head-commission-step-t6-2026-12-25.md`；
  构建清单：`docs/t6-commission-step/manifest.json`；镜像见 Release `v1.5.11-t6-commission-step`（未刷，已过 `scripts/verify_release_image.py`）。
- 为什么走串口：武装窗口 = 开机 2.6→7.0 s，Wi-Fi 拿到 IP 已 6.85 s、回到 idle 7.16 s，网络路径进不了 4.4 s 窗口。

## 这是什么

M5Stack StackChan（CoreS3）家庭语音机器人「小棉花」的固件候选版本 **1.5.11**。
它解决两个问题：

1. **头部动作「发 5° 只走 0.6–1.9°」** —— 看起来像舵机坏了或只能转一点点，实际是动画层每 20 ms
   重写一次带 1500 ms 行程参数的舵机指令，把运动曲线反复重置、速度稀释约 75 倍。
2. **缺少跳舞能力** —— 合入 `dance_step` 舞步引擎（`dance_step` / `dance_stop` / `dance_status`），
   同时保留原有的 `set_head_angles` / `get_head_angles` / `get_head_status` / `set_led_color`。

## 基线

| 项 | 值 |
|---|---|
| 上游 | `m5stack/StackChan` @ `8743e2b`（`add ili9342e display support`） |
| 框架 | ESP-IDF **v5.5.4**，target `esp32s3` |
| 版本号 | `CMakeLists.txt` → `1.5.11` |
| 分区 | app 槽 `0x4f0000`（本次镜像 3,802,256 B），assets 独立 4 MB @`0xA00000` |

## 目录

```
patches/
  full-firmware-1.5.11.patch      # 相对上游 8743e2b 的完整改动（838 行 / 10 个文件）
  0001-dance-step-engine.patch    # 舞步引擎单列补丁（供单独审阅）
reports/
  head-motion-dance-2026-12-13.md # 需求、现状、根因分析、审核清单、回滚方案
docs/
  audit-checklist.md              # 给审核模型的最小检查表
```

## 构建

```bash
git clone https://github.com/m5stack/StackChan.git
cd StackChan && git checkout 8743e2b
git apply /path/to/patches/full-firmware-1.5.11.patch
cd firmware
. $IDF_PATH/export.sh
idf.py build
# 产物: build/stack-chan.bin  （期望 3,802,256 B，版本串 1.5.11）
```

**不要**执行 `idf.py flash` 除非你明确要刷这台设备。本仓库的用途是审核。

## 本次唯一的逻辑改动

`main/stackchan/motion/servo.cpp` → `Servo::update()`：动画插值期间不再每 tick 写总线。

```cpp
// 改前：每 20 ms 一次 WritePos(pos, Time=1500) → 运动曲线被反复重置
if (!_angle_anim.done()) {
    _angle_anim.updateWithDelta(dt);
    set_angle_impl(static_cast<int>(_angle_anim.directValue()));
}

// 改后：动画期间只推进内部插值；动画结束下发一次最终目标
if (!_angle_anim.done()) {
    _angle_anim.updateWithDelta(dt);
}
else if (_snap_to_target_on_rest) {
    _snap_to_target_on_rest = false;
    set_angle_impl(_angle_anim.end);
}
```

配套防止「新目标抢先到达导致指令丢失」：

```cpp
// update_angle_anim_target() 开头：若上一轮动画还没下发就补发
if (_snap_to_target_on_rest && !_angle_anim.done()) {
    set_angle_impl(_angle_anim.end);
}
```

## 这份固件里另外包含的历史修复（非本次新增，但审核需知）

- `app_ai_agent.cpp` `onRunning()` 补 `GetStackChan().update();`（否则 AI 模式下动画 tick 从不运行）
- `servo.cpp` 用**真实 dt** 而非固定 `0.02f`
- `servo.cpp` 每次动作前 `setTorqueEnabled(true)`（SCS0009 扭矩未使能时只存目标不出力）
- `motion.cpp` 独立 20 ms FreeRTOS task + 互斥（避免 app loop 频率过低喂不饱动画）
- `hal_servo.cpp` `WritePos(..., 1500, 0)`：1500 ms 是**电流预算**不是速度偏好
  （`Time=20` 只走 3°；`Time=0 + Speed` 会让 ESP32 brownout 复位）
- `hal_servo.cpp` `pitch` 的 `enableStallProtection = false`（阈值不适配，误判会永久收窄行程）
- `hal_mcp.cpp` 新增 `self.robot.get_head_status` 只读诊断工具

## 已知局限（请重点审）

1. 单次动作仍需 ~1.5 秒，这是电流预算决定的，不能更快。
2. 单次位移上限 5–8°；≥8° 会拉垮电源轨导致 ESP32 复位（历史实测：19° 必复位）。
3. `get_head_angles` 在动画期间返回固件插值，**不是**位置证据；判到位必须看
   `get_head_status` 的 `raw` / `deg_x10` 且 `source == "bus"`。
4. `dance_step` 舞步引擎的电流预算**无法离线证明**，必须现场验收。
5. 未验证项：连续快速 `move_head` 时，补发逻辑能否严格保证每条指令都下发（需真机压测）。

## 发布安全（2026-12-13 事故与流程）

**事故**：首版公开候选镜像里能直接 `strings` 出

```
http://192.168.31.103:8768/xiaozhi/ota/<53 字符 bootstrap>/
```

来源是 `firmware/sdkconfig` 的 `CONFIG_OTA_URL`——编译期默认值会整串烧进二进制。该 bootstrap 可换出设备的
websocket token，等于设备凭据 + 家庭内网地址一起公开。**镜像已撤下，`CONFIG_OTA_URL` 已置空，并加了发布自检。**

发布流程（每次都要走完）：

```bash
grep -n '^CONFIG_OTA_URL' firmware/sdkconfig      # 必须是 CONFIG_OTA_URL=""
idf.py build
python3 scripts/verify_release_image.py firmware/build/stack-chan.bin   # 必须 PASS
```

`scripts/verify_release_image.py` 会把 `config.json` 里的 `bootstrap` / `token` / `public_host` 逐个拿到镜像里搜，
再扫 RFC1918 地址与 `/xiaozhi/ota/<token>/` 形态；只要命中就 exit 1，拒绝发布。

**仍未完成的**：凭据轮换有待设备侧配合。bootstrap 同时存在于设备 NVS 的 OTA URL 里，
单方面改桥配置会让设备查 OTA 时 401（语音、家居不受影响，但无法再升级）。可行路径是桥同时接受新旧两个
bootstrap 一段时间，等设备重新配网后再撤旧值——这一步需要设备主人在场。

## 绝不包含的改动

- 未触碰唤醒词资源（MultiNet `xiao mian hua` 在 `generated_assets.bin`）
- 未触碰 NVS（Wi-Fi 凭据、OTA 地址）
- 未触碰分区表
- 未新增任何网络出口、遥测或凭据

## 回滚

1. 设备整片 16 MB 备份：`~/esp/backups/*-full16mb.bin`（设备主人本机）
2. OTA 回退：把桥配置里的 `firmware` 段指回 1.5.10 镜像即可（app 只有两个槽，OTA 写另一个槽）
3. 本仓库不改动桥侧代码；桥侧改动有独立快照，回滚不需要重编译固件

## 授权与状态

- 状态：**候选，未刷机**
- 待办：至少两轮独立审核 → 设备主人确认 → 选择家中无人依赖机器人的时段刷入 → 按
  `reports/head-motion-dance-2026-12-13.md` 的验收顺序验证
