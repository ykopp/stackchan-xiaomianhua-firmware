# 小棉花头部动作 / 跳舞固件 —— 需求、现状与方案（2026-12-13）

> 本文是给「多模型交叉审核」用的档案：记录**今天已经落地的桥侧成果**、**头部动作只能转一点点的根因**、
> **新固件（1.5.11）改了什么**、以及**审核时要盯哪些点**。
> 设备当前**没有刷任何新固件**，本文件描述的 1.5.11 只存在于代码与 GitHub，等审核通过后再决定是否刷。

---

## 一、用户需求（原话复述）

1. **现在不刷固件**，只把固件写好。
2. 要能**跳舞**、**摇头点头**，「这样才好玩」。
3. 写完放在**本机**和 **GitHub**，把链接给用户。
4. 用户会**让其他模型来审核代码**，多轮审核评估后才刷。
5. 硬要求：**稳定可靠，不影响其他工作**（语音、拍照、灯、家居控制、唤醒词、WiFi 绑定都不能被破坏）。
6. 先把**今天已完成的功能保存和同步**，形成一份「新固件 + 现有状态」的报告用于记录和修改。

---

## 二、今天已经落地的成果（桥侧，已生效，未刷机）

| 问题 | 处理 | 状态 |
|---|---|---|
| 语音全哑、只播兜底话术 | 日用会话工具集指纹冲突（`acp_mcp_policy_conflict`）→ 重新绑定 editor | ✅ 已验证 |
| 说一句就被打断 / 打太极 / 自己退出对话 | 拆掉续听白名单闸门，默认全部送模型 | ✅ 实测连续 10 轮 `sent` |
| 问「后天天气」答「查不到」 | `read_shenzhen_weather(days="三天")` + 三天解析 | ✅ 实答「后天多云，15到23度」 |
| 头部读数报「固件未提供工具」 | 语音链路 `DailyCameraMCP` 发现后只留相机 → 改为保留相机+头部只读/写+灯 | ✅ 读到总线真值 |
| 底灯不能控制 | 打开 `DAILY_DEVICE_CALLS` + `/robot/api` 入口黑名单 | ✅ 青色→自动 两次 `device_ack` |
| 转头工具不存在 | 12/12 自编舞步固件删掉了 `set_head_angles` → OTA 换回 12/6 的 1.5.10 | ✅ 工具回归，`missing: []` |
| 转头超时 | `Robot.execute` 外层 `asyncio.timeout(15)` 对分步动作太短 → 动作类给 45 秒 | ✅ 小角度能走 |
| 所有头部动作被锁 | 12/12 的 `gesture-commission-...-nod.json`（`state=pending`）fail-closed → SHA-256 归档解锁 | ✅ |

**备份目录**（`~/花半里/小棉花/backups/`）：
`rearm-fix-20261213-095550`、`open-followup-20261213-101118`、`mcp-flag-20261213-102155`、
`enable-head-20261213-103803`、`ota-1510-20261213-115026`

**改动文件**：`services/bailian_stackchan.py`、`services/stackchan_daily_weather.py`、
`services/stackchan_daily_home.py`、`bridge.py`、`robot_control.py`、`config.json`

---

## 三、当前设备状态（实测，非配置推断）

| 项 | 值 |
|---|---|
| 固件 | `1.5.10`，`idf v5.5.4`，`built Dec 6 2026 22:45:37` |
| MCP 上报工具数 | 19（`reported_tool_count`） |
| 桥放行工具 | 5：`camera.take_photo`、`get_head_angles`、`get_head_status`、`set_head_angles`、`set_led_color` |
| `missing_required_tools` | `[]` |
| 头部读数 | yaw `-2.8°`（raw 434，零点 443）、pitch `36.5°`（raw 705，零点 589） |
| 反馈质量 | 两轴 `valid: true` / `source: bus` / `stalled: false` |
| 扭矩 | 静止时 `torque: false`（自动释放，属设计） |
| config 动作范围 | yaw `-25..25`、pitch `0..45`、`verified: true` |
| 语音链路 | `bailian_realtime` / `qwen3.8-omni-flash-realtime` / 半双工 |
| 相机 | ✅ 可用；底部灯 ✅ 可用；舞步 ❌ 未放行 |

---

## 四、根因：「为什么只能转一点点」

### 实测数据

| 指令 | 应走 | 实际 | 结果 |
|---|---|---|---|
| `move_head(yaw=0)`，位移 2.8° | +9 raw | **+1 raw** | 回 `ok`（`angle_readback`，固件动画值，非到位证据） |
| `move_head(yaw=10)`，3 步 | +34 raw | **+6 raw** | 先超时（15 秒墙），后正常断连 |

### 代码级根因

`main/stackchan/motion/servo.cpp` → `Servo::update()`（每 20 ms 一次 tick）：

```cpp
if (!_angle_anim.done()) {
    _angle_anim.updateWithDelta(dt);
    set_angle_impl(static_cast<int>(_angle_anim.directValue()));   // ← 每 tick 下发一次
}
```

`main/hal/hal_servo.cpp` → `set_angle_impl()`：

```cpp
_scs_bus.WritePos(_config.id, mapped_angle, 1500, 0);   // Time = 1500 ms
```

`Time` 参数的含义是「**用多长时间走到目标**」。每个新目标都会把舵机的运动曲线**从当前位置重新计时**。
于是 **每秒 50 次的写入把 1.5 秒的行程稀释成了大约 1/75 的速度**——舵机永远在「1.5 秒内到达」的起点上，
每次只前进零点几度。这与实测「发 5° 只走 0.6–1.9°」完全吻合。

> 这也是为什么历史上的结论反复摇摆：`Time=20` 时「只走 3°」、`Time=0/Speed` 时「brownout 复位」、
> `Time=1500` 时「能精确走 +5°/+16 raw」——**后者的精确到位只发生在「单次下发」的路径上**，
> 而 AI 模式下的动画 tick 一直在污染它。

### 第二层约束（不是根因，但决定上限）

- 这台机器的舵机与大电流共用电源轨：单次位移 **5–6° 稳、8° brownout、11° 临界、19° 必复位**（历史实测）。
- 所以即使修好「走不动」，大角度也必须**分步**，而且必须在设备连接窗口内完成。
- 设备说完话即回待机断连（日志 `vad_speech_ms=0` + `connection_end`），窗口常只有几秒。

---

## 五、新固件 1.5.11 设计

### 基线

| 组成 | 来源 | 说明 |
|---|---|---|
| 应用主体 | `m5stack/StackChan` @ `8743e2b`（M5 patch，IDF 5.5.4） | 与设备当前运行的 1.5.10 同源 |
| 已包含的历史修复 | 工作区未提交改动 | 真实 dt、扭矩使能、AI 模式 `update()` tick、`Time=1500` 电流预算、pitch 堵转保护关闭 |
| 舞步引擎 | `firmware_candidates/dance_step/dance_step.patch`（343 行） | 新增 `dance_step.h`，给总线加 `DanceBusGuard` 互斥 + `_dance_host_owned` 主机独占，暴露 `dance_step/dance_stop/dance_status/get_first_dance_fault/get_dance_trace_page` |
| **本次新改动** | `servo.cpp` `Servo::update()` | **动画插值期间不再每 tick 写总线**，只在动画结束 `snap` 时下发一次最终目标 |
| 版本号 | `CMakeLists.txt` → `1.5.11` | 避免 OTA 无限重复升级 |

### 改动内容（唯一的新逻辑）

```cpp
// 改前
if (!_angle_anim.done()) {
    _angle_anim.updateWithDelta(dt);
    set_angle_impl(static_cast<int>(_angle_anim.directValue()));   // 每 20ms 重写
}

// 改后
if (!_angle_anim.done()) {
    _angle_anim.updateWithDelta(dt);
    // 不下发：每次 WritePos(pos, 1500, 0) 都会重启舵机的 1.5 秒行程
}
else if (_snap_to_target_on_rest) {
    _snap_to_target_on_rest = false;
    set_angle_impl(_angle_anim.end);      // 动画结束，下发一次最终目标
}
```

### 为什么这样改是安全的

1. **不新增总线写频率**，反而把 20 ms 一次降到「每个动作一次」，电流预算只会更宽松。
2. `isMoving()` 仍为 `_angle_anim.done() == false || is_moving_impl()`，动画期间扭矩不会提前释放。
3. `_auto_torque_release` 仍是 2000 ms，且 `is_moving_impl()` 读总线 `ReadMove`，真在走时不断电。
4. 该路径正是 1.5.10 上**实测能精确 +5°/+16 raw** 的路径（单次下发），所以是「回到已知可用行为」而非新发明。
5. 没有动 `Time=1500` 这个电流预算，也没有开速度模式（历史上两者都会 brownout）。

### 已知局限（审核时请重点看这里）

- 单次动作仍需 ~1.5 秒（电流预算决定，不能更快）。
- `get_head_angles` 在动画期间返回插值（固件动画值），**不是**位置证据；判到位必须用 `head_status` 的
  `raw/deg_x10`（`source: bus`）。
- 摇摆/跳舞若用连续多次 `set_head_angles`，每步仍受「5–8° 单次上限」约束；舞步引擎走的是独立通道
  （`dance_step`），其电流预算需要现场验收，**代码层面无法离线证明不会 brownout**。
- 这次没有改动 `dance_step.patch` 提供的任何逻辑，只在动画 tick 上做减法。

---

## 六、审核清单（给其他模型）

### 必须确认「不破坏现有功能」

1. `self.robot.set_head_angles` / `get_head_angles` / `get_head_status` / `set_led_color` 仍注册且 schema 不变。
2. `self.camera.take_photo` 仍注册（拍照链路不受影响）。
3. 唤醒词（MultiNet `xiao mian hua`）、OTA 地址（NVS `wifi/ota_url`）、WiFi 凭据**均未触碰**。
4. `app_ai_agent.cpp` 的 `GetStackChan().update()` tick 仍在 `onRunning()` 内。
5. `Servo::update()` 的 20 ms 限流、真实 `dt` 计算保持原样。
6. `hal_servo.cpp` 的 `WritePos(..., 1500, 0)` 未被修改。
7. `pitch` 的 `enableStallProtection` 仍为 `false`（历史误判会永久收窄行程）。

### 必须确认「改动正确」

8. 动画期间完全没有 `set_angle_impl()` 调用 → 不会与 `dance_step` 的 `DanceBusGuard` 抢总线。
9. 动画结束时**恰好一次**下发最终目标（`_snap_to_target_on_rest` 单次复位）。
10. `stop_motion_at_angle()` 路径（`_snap_to_target_on_rest = false`）不依赖被删掉的那次写入。
11. 连续两次 `move()` 快速调用时，不会出现「第一次动画未结束就被第二次重置、导致一次都不下发」的情况
    —— **这是本方案最需要攻击的边界**：`update_angle_anim_target()` 每次都 `teleport(getCurrentAngle())`
    并重置 `_snap_to_target_on_rest = true`，若动画被频繁重置，理论上可能长时间不下发任何 WritePos。

### 必须确认「可回滚」

12. 固件整片备份在 `~/esp/backups/*-full16mb.bin`。
13. 回退 = OTA 推回 1.5.10（`~/esp/stackchan/firmware/build/stack-chan.bin` 会被重编覆盖，回退前需另存）。
14. 桥侧改动全部有 `backups/` 快照，回滚不需要重新编译。

---

## 七、刷机前必须先满足的条件（用户设定）

1. 至少两轮独立模型审核，无未解决的高危问题。
2. 用户明确说「可以刷」。
3. 刷机时段选家里没人依赖机器人时（语音、家居控制会中断 3–5 分钟）。
4. 刷后验收顺序：工具列表 → 头部读数 → 单次 5° 转头（看总线 raw）→ 灯 → 语音一轮 → 家居一次。

---

## 八、今天的已知遗留问题

| 项 | 说明 |
|---|---|
| ASR 偶发空转写 | 日志 `speech_unclear` / `vad_speech_ms` 偏低，属拾音层，未处理 |
| 语音点头/摇头 | `DAILY_GESTURES_ENABLED = False`，本次未开 |
| 舞步 | 桥侧 `dance_step` 未放行（固件 1.5.10 也没有该工具，需 1.5.11） |
| 大角度转头 | 受连接窗口 + 电流预算限制，语音场景下只能小步 |
