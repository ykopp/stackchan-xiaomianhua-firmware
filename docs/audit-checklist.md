# 审核清单 —— StackChan 1.5.11 候选固件

用法：逐条确认，回答 **PASS / FAIL / 无法判定**，并给出依据（文件:行号）。
有 FAIL 时请在 PR/issue 里写清复现条件。

## A. 不破坏现有功能

| # | 检查点 | 判据 |
|---|---|---|
| A1 | `self.robot.set_head_angles` 仍注册 | `strings build/stack-chan.bin \| grep self.robot` 应含该名 |
| A2 | `get_head_angles` / `get_head_status` / `set_led_color` 仍注册 | 同上 |
| A3 | `self.camera.take_photo` 仍注册 | 同上（拍照链路） |
| A4 | 唤醒词未受影响 | `generated_assets.bin` 内容与 assets 分区校验和不变；`multinet_model.commands` 仍含 `xiao mian hua` |
| A5 | OTA 地址与 Wi-Fi 凭据未受影响 | 本补丁不触碰 NVS 读写代码；无 `nvs_set` 新增调用 |
| A6 | AI 模式动画 tick 仍在 | `app_ai_agent.cpp` `onRunning()` 内含 `GetStackChan().update();` |
| A7 | 20 ms tick 限流仍在 | `servo.cpp` `if (now - _last_tick < 20) return;` |
| A8 | 真实 dt 仍在 | `servo.cpp` `float dt = (now - _last_tick) / 1000.0f;` |
| A9 | 电流预算参数未改 | `hal_servo.cpp` 两处 `WritePos(..., 1500, 0)` 保持 |
| A10 | pitch 堵转保护仍关闭 | `hal_servo.cpp` `pitch_servo_config.enableStallProtection = false` |

## B. 改动正确性

| # | 检查点 | 判据 |
|---|---|---|
| B1 | 动画路径不再写总线 | `Servo::update()` 的 `if (!_angle_anim.done())` 分支内**没有** `set_angle_impl` |
| B2 | 动画结束恰好下发一次 | `_snap_to_target_on_rest` 在 snap 分支被置 false |
| B3 | 快速连发不丢指令 | `update_angle_anim_target()` 开头的补发分支存在且条件为 `_snap_to_target_on_rest && !_angle_anim.done()` |
| B4 | `stop_motion_at_angle()` 仍可用 | 该函数把 `_snap_to_target_on_rest` 置 false，不依赖被删的写入；`dance_step` 的 `danceFreeze` 走这条 |
| B5 | 扭矩不会提前释放 | `isMoving()` 仍为 `_angle_anim.done() == false \|\| is_moving_impl()` |
| B6 | 自动释放阈值仍 2000 ms | `servo.cpp` `> 2000` |
| B7 | 与舞步引擎不抢总线 | 舞步用 `DanceBusGuard` + `_dance_host_owned`；`set_angle_impl` 在 host 独占时直接 return |
| B8 | 无新增全局状态竞态 | 检查 `_snap_to_target_on_rest` 是否只被动画 tick 与目标设置两处访问（均在 Motion 的 20 ms task 或互斥保护下） |

## C. 需要真机才能定的（离线请答"无法判定"）

| # | 检查点 |
|---|---|
| C1 | 单次 `yaw=5°` 是否走满 ≈16 raw 且不掉线 |
| C2 | 连续 3 次 `+5°` 是否累积到目标 |
| C3 | `dance_step` 单个舞步是否 brownout |
| C4 | 补发逻辑在 200 ms 内连发 5 条目标时是否全部下发 |

## D. 构建与体积

| # | 检查点 | 期望 |
|---|---|---|
| D1 | 编译无 error | `idf.py build` 成功 |
| D2 | app 体积 | 3,802,256 B（槽 0x4f0000，余量充足） |
| D3 | 版本串 | `strings build/stack-chan.bin \| grep -E '^1\.5\.[0-9]+$'` → `1.5.11` |
| D4 | 工具数量 | 22 个 `self.*` 工具（含 3 个 dance_*） |
