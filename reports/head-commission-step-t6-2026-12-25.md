# 1.5.11 T6：串口一次性最小动作命令（C 阶段触发准备，未刷机）

用户问「C 阶段用哪种方式触发」。实测（12-21 首启日志 `/tmp/boot5.log`）：`HAL-Servo init`（武装）≈开机后 2.6 s，permit 到 ≈7.0 s 过期；Wi-Fi 拿到 IP 在 6.85 s、`activating→idle` 在 7.16 s。设备开机不连桥（唤醒才建 WebSocket），任何网络路径都进不了 4.4 s 窗口；串口在 `HAL-Servo init` 后 0.5 s 送达（12-25 B 阶段 sign 实测）。故按方案一：给 T5 串口入口加第三条一次性命令。

## 改动（候选 `local-only/head-commission-step-20261225.ce4d649a`）

基于 `head-rail-evidence-20261220.9a7f1706`，`commission-step.patch` 146 行 / 2 文件：

- `fw/main/hal/head_commissioning_serial.cpp`
  - 新增 `head-commission step`，与 sign/revoke 同规则：开机 60 s 窗口内、每次开机只收一条、识别后 `sUsed` 自锁。
  - `commission_step()`：`dance_status()` → 校验 `owner=="idle"` 且 `snapshot_id` 非空 → 取 `boot_id / generation / yaw.raw / pitch.raw` → `dance_step(boot, snap, gen, y, p, "yaw", 7)`。全部走原有 `submit()`→`owner_step()` 校验（snapshot 500 ms 新鲜、静止、限位、武装窗口），无旁路；未武装时 `submit()` 回 denied。
  - 参数写死：`axis=yaw`、`delta=+7`（0.1° 单位）→ `raw_delta=7*16/50=2 raw`（≈0.625°）；`begin_move` 要求 `|target-raw|>=2`，2 raw 是最小可接受目标（delta≤6 → raw_delta≤1 → `limit_or_mode`）。
  - 输出：`step-pre yaw=.. pitch=..`、`step -> {响应 JSON}`、轮询 16×200 ms 至 `owner` 回 `idle`/`fault` 打 `step-final owner=.. yaw=.. pitch=..`（否则 `step-final timeout`）。
  - 串口任务栈 4096 → 8192（新增 cJSON/std::string 调用）。
- `fw/main/hal/head_commissioning.h`：命令注释补 step 一行。

## 构建（已编，未刷）

workdir `/tmp/xmh-step-20261225` = base `head-voice-safe-first-boot-20261216…/fw` + 候选 17 文件（touch）+ 宏 `HE_HEAD_ENABLE_BOOT 0→1`（仅 workdir，同 12-20 release 做法）。ESP-IDF v5.5.4 `build.sh`，2498 步通过；`stack-chan.bin` 0x3a2f00（3,813,120 B）`5949b30b…`，`stack-chan.elf` 72,070,144 B `b6b7c984…`；余量 0x14d100 (26%)。符号：`head_commissioning_serial_start`、head_commission_serial_task、`dance_step` 在 ELF，`strings` 有 step/sign/revoke。产物与重建说明 `local-only/head-commission-step-build-20261225/`（manifest.json / README.md / boot1-build.log）。

测试：`test.py` rc=0、`power_test.py` rc=0、`compile_target.py` rc=0（4 TU S3 编译）、`freeze.py` 17 文件正反向一致（SHA256SUMS `4c72e4c9…`）。

## 未做 / 待办

- **未刷机**；等外部审核 `commission-step.patch` + 用户说刷。
- ~~`tools/stackchan_head_install.py` 候选常量没改~~ → **已改（12-25 晚）**：候选=`5949b30b…` 3,813,120 B / elf `b6b7c984…`；基线改为设备现状（live_slot=`ota_1`、live app `805d6713…`、live elf `5d824ad8…`、快照 `device-state-postboot-20261225.bin` sha `cebc922f…`，由 12-21 journal flash-before + 12-20 镜像 + seq18 VALID 还原）；release 目录 `local-only/head-commission-step-release-20261225/`。`check` 输出 target=ota_0 / ota_offset=0xd000 / ota_seq=19 / app_offset=0x20000；`tests/test_stackchan_head_install.py` 19 项 OK。**写入 ota_0 会覆盖旧 1.5.10 基线**；本包安装后的 rollback 目标是回到 ota_1 的 805d6713。
- 主机触发脚本已备：`local-only/head-commission-step-build-20261225/trigger_step.py`（打开串口复位→看到 `HAL-Servo` 后每 150 ms 发 step，收响应后再录 `step-final`），未运行。
- 审核关注点：cJSON 解析空指针、栈 8192、`sUsed` 单次语义、`commission_step` 阻塞最长约 3.2 s 期间窗口到期行为（permit 4.4 s 到期会 fault→vm_stop，`step-final` 可能打 `owner=fault`）。
