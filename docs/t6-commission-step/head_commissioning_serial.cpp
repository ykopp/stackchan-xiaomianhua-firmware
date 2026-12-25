// T5: the single operator entry that may write the head commissioning record
// (D2, signed 2026-12-20; see docs/head-enable-commissioning.md and
// reports/d2-commissioning-signoff-2026-12-20.md).
// T6: same entry may issue ONE minimal operator step inside the 4.4 s arming
// window (network cannot reach the device before the window closes).
//
// Rules fixed by D2:
//  - only in HE_HEAD_ENABLE_BOOT=1 builds, never voice / MCP / boot path;
//  - at most ONE command per boot (after any recognised command the entry
//    closes for the rest of the boot; only a reboot reopens it);
//  - the arguments are hard-coded: sign == save(0xF, true, true), revoke == clear(),
//    step == yaw +0.7 deg (2 raw) through the existing dance_step path;
//    no bit mask or flags can be passed in, so anything the loader would reject
//    cannot be written;
//  - open for the first 60 s after boot only, then the task exits (CR or LF ends a line);
//  - every outcome prints a single line; nothing else is logged.
#include "head_commissioning.h"
#include <cstdio>
#include <cstring>
#include <string>

#ifndef HE_HEAD_ENABLE_BOOT
#define HE_HEAD_ENABLE_BOOT 0
#endif

#if HE_HEAD_ENABLE_BOOT
#include "cJSON.h"
#include "dance_step.h"
#include <driver/usb_serial_jtag.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace {
constexpr char kSign[]           = "head-commission sign";
constexpr char kRevoke[]         = "head-commission revoke";
constexpr char kStep[]           = "head-commission step";
constexpr int64_t kWindowUs      = 60LL * 1000 * 1000;
constexpr size_t kLineMax        = sizeof(kSign) > sizeof(kStep) ? sizeof(kSign) : sizeof(kStep);

// T6 fixed arguments: yaw +0.7 deg = 7 tenths; raw_delta = 7 * 16 / 50 = 2 raw.
// begin_move refuses |target - raw| < 2, so 2 raw is the smallest legal target.
constexpr char kStepAxis[]       = "yaw";
constexpr int kStepDelta         = 7;

bool sUsed = false;

const char* json_string(const cJSON* object, const char* key)
{
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(item) && item->valuestring ? item->valuestring : "";
}

int json_int(const cJSON* object, const char* key, int fallback)
{
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsNumber(item) ? item->valueint : fallback;
}

// One operator step via the same validated path a host request uses:
// dance_status() yields boot id / snapshot / generation / raw pair, then
// dance_step() goes through submit() -> owner_step() (snapshot freshness,
// stationary check, limits, arming window). This function adds no validation
// bypass of its own: without an armed worker every call is refused.
void commission_step()
{
    const std::string status = dance_status();
    cJSON* st = cJSON_Parse(status.c_str());
    if (!st || !cJSON_IsString(cJSON_GetObjectItemCaseSensitive(st, "boot_id"))) {
        cJSON_Delete(st);
        printf("[head-commission] step -> skipped:not_armed\n");
        return;
    }
    const std::string owner = json_string(st, "owner");
    const std::string snap  = json_string(st, "snapshot_id");
    if (owner != "idle" || snap.empty()) {
        printf("[head-commission] step -> skipped:owner=%s\n", owner.empty() ? "unknown" : owner.c_str());
        cJSON_Delete(st);
        return;
    }
    const std::string boot = json_string(st, "boot_id");
    const int gen   = json_int(st, "generation", 0);
    const int yraw  = json_int(cJSON_GetObjectItemCaseSensitive(st, "yaw"), "raw", -1);
    const int praw  = json_int(cJSON_GetObjectItemCaseSensitive(st, "pitch"), "raw", -1);
    cJSON_Delete(st);
    if (yraw < 0 || praw < 0) {
        printf("[head-commission] step -> skipped:no_raw\n");
        return;
    }
    printf("[head-commission] step-pre yaw=%d pitch=%d\n", yraw, praw);
    const std::string result = dance_step(boot, snap, gen, yraw, praw, kStepAxis, kStepDelta);
    printf("[head-commission] step -> %s\n", result.c_str());
    // Wait for the worker's own completion (release + 3 stable frames) or a fault.
    for (int i = 0; i < 16; ++i) {
        vTaskDelay(pdMS_TO_TICKS(200));
        const std::string after = dance_status();
        cJSON* parsed = cJSON_Parse(after.c_str());
        if (!parsed) continue;
        const std::string state = json_string(parsed, "owner");
        if (state == "idle" || state == "fault") {
            const int y = json_int(cJSON_GetObjectItemCaseSensitive(parsed, "yaw"), "raw", -1);
            const int p = json_int(cJSON_GetObjectItemCaseSensitive(parsed, "pitch"), "raw", -1);
            printf("[head-commission] step-final owner=%s yaw=%d pitch=%d\n", state.c_str(), y, p);
            cJSON_Delete(parsed);
            return;
        }
        cJSON_Delete(parsed);
    }
    printf("[head-commission] step-final timeout\n");
}

void head_commission_serial_task(void*)
{
    usb_serial_jtag_driver_config_t cfg = {};
    cfg.rx_buffer_size                  = 256;
    cfg.tx_buffer_size                  = 256;
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) {
        printf("[head-commission] serial unavailable; entry closed\n");
        vTaskDelete(nullptr);
        return;
    }
    const int64_t deadline = esp_timer_get_time() + kWindowUs;
    char line[kLineMax + 8];
    size_t n = 0;
    bool overlong = false;
    while (!sUsed && esp_timer_get_time() < deadline) {
        char c = 0;
        if (usb_serial_jtag_read_bytes(&c, 1, pdMS_TO_TICKS(200)) != 1) continue;
        if (c != '\r' && c != '\n') {
            // Overlong lines are voided as a whole until the next terminator (review P1-1):
            // a suffix of a long line must never be matched as a command.
            if (n + 1 < sizeof(line)) line[n++] = c;
            else overlong = true;
            continue;
        }
        line[n] = 0;
        if (overlong) {
            printf("[head-commission] line too long; ignored\n");
        } else if (n == 0) {
            // blank line (e.g. the LF of a CRLF pair): nothing to do, no message
        } else if (strcmp(line, kSign) == 0) {
            sUsed       = true;
            const bool ok = head_commissioning_save(0xF, true, true);
            printf("[head-commission] sign -> %s\n", ok ? "stored_and_readback_ok" : "refused");
        } else if (strcmp(line, kRevoke) == 0) {
            sUsed       = true;
            const bool ok = head_commissioning_clear();
            printf("[head-commission] revoke -> %s\n", ok ? "cleared" : "failed");
        } else if (strcmp(line, kStep) == 0) {
            sUsed = true;
            commission_step();
        } else {
            printf("[head-commission] unknown line; nothing written\n");
        }
        n        = 0;
        overlong = false;
    }
    usb_serial_jtag_driver_uninstall();
    vTaskDelete(nullptr);
}
}  // namespace

void head_commissioning_serial_start()
{
    if (sUsed) return;
    if (xTaskCreate(head_commission_serial_task, "head_comm_serial", 8192, nullptr, 3, nullptr) != pdPASS)
        printf("[head-commission] task start failed; entry closed\n");
}

#else  // HE_HEAD_ENABLE_BOOT == 0

void head_commissioning_serial_start() {}

#endif
