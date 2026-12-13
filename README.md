# StackChan 小棉花 —— 头部动作 / 跳舞固件（1.5.11 候选）

> **本仓库只含代码与文档，设备当前没有刷入。**
> 目标是先让多个模型交叉审核，确认无误后再由设备主人在合适时段刷机。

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
