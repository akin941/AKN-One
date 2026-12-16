/*
 * stark_main.c — application entry point
 */
#include "stark_log.h"
#include "stark_err.h"
#include "stark_board.h"
#include "stark_buzzer.h"
#include "stark_diag.h"
#include "stark_display.h"
#include "stark_event.h"
#include "stark_fwupdate.h"
#include "stark_input.h"
#include "stark_module.h"
#include "stark_ir.h"
#include "stark_lab.h"
#include "stark_nfc.h"
#include "stark_subghz.h"
#include "stark_ble.h"
#include "stark_wifi.h"
#include "stark_settings.h"
#include "stark_storage.h"
#include "settings_apply.h"
#include "storage_ui.h"
#include "module_bridge.h"
#include "power_bridge.h"
#include "stark_power.h"
#include "selftest_target.h"
#include "stark_app.h"
#include "app_registry.h"
#include "stark_ui.h"
#include "stark_version.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_chip_info.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* stark_diag is L3 and cannot read the L4 counters itself: the composition
 * root adapts them (STARK-0109). Called on the esp_timer task; both sources
 * are safe to read from any task. */
static void diag_ui_source(stark_diag_ui_t *out)
{
    stark_ui_stats_t st;
    if (stark_ui_stats(&st) == STARK_OK) {
        out->frames = st.frames;
        out->overruns = st.overruns;
        out->render_errors = st.render_errors;
    }
    out->join_timeouts = stark_app_worker_join_timeouts();
}

void app_main(void)
{
    stark_log_init();

    /* Print boot banner */
    STARK_LOGI("boot", "stark-one %s idf=%s heap=%zu", STARK_FIRMWARE_VERSION,
               esp_get_idf_version(), heap_caps_get_free_size(MALLOC_CAP_8BIT));

    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);
    STARK_LOGI("boot", "build: %s chip: %s rev: %d", STARK_BUILD_TIMESTAMP, CONFIG_IDF_TARGET,
               chip_info.revision);

    /*
     * stark_board deliberately logs nothing itself (ARCHITECTURE.md L0/L1
     * boundary — see components/stark_board/board_devkitc1.c). main.c is
     * the composition root: it owns both the success line TASKS.md
     * STARK-0006 expects and the decision that a bad pin map is
     * boot-critical — stark_panic() logs it and reboots (ARCHITECTURE §5).
     */
    stark_err_t err = stark_board_init();
    if (err != STARK_OK) {
        stark_panic("board init", err);
    }

    STARK_LOGI("board", "%s pins ok spi2 ready", stark_board_name());

    /*
     * The heartbeat runs on the esp_timer task, independent of app_main. A
     * failure here is not fatal — the firmware keeps running, it just has no
     * visible sign of life, which is itself the diagnostic.
     */
    err = stark_board_heartbeat_start();
    if (err != STARK_OK) {
        STARK_LOGE("board", "led heartbeat failed: %s", stark_err_str(err));
    }

    err = stark_event_init();
    if (err != STARK_OK) {
        STARK_LOGE("boot", "event bus init failed: %s — no input", stark_err_str(err));
        return;
    }

    /* Never fails the boot: NVS trouble means defaults (STARK-0204). Early,
     * so the values are known before the services that use them start. */
    (void)stark_settings_init();

    /* Boot-critical: nothing else is meaningful without the panel
     * (ARCHITECTURE §7) — a failure is a logged panic, not a black screen. */
    err = stark_display_init();
    if (err != STARK_OK) {
        stark_panic("display init", err);
    }
    /* Not boot-critical: without it the UI is merely silent. */
    err = stark_buzzer_init();
    if (err != STARK_OK) {
        STARK_LOGE("boot", "buzzer init failed: %s", stark_err_str(err));
    }

    /* `key:` lines are DEBUG by contract (TESTING.md §4) and scenarios assert
     * on them, so the one tag is enabled in every build — the same on
     * hardware and in the simulator (ADR-0010). CONFIG_LOG_MAXIMUM_LEVEL_DEBUG in
     * sdkconfig.defaults keeps DEBUG compiled in; everything else stays INFO. */
    stark_log_set_level("key", ESP_LOG_DEBUG);
    err = stark_input_start();
    if (err != STARK_OK) {
        STARK_LOGE("boot", "input start failed: %s", stark_err_str(err));
    }
    /* Brightness, volume, key repeat and log level reach their services;
     * later changes follow via STARK_SYS_SETTING. The `key` tag rule above is
     * re-applied with the log level. */
    err = settings_apply_init();
    if (err != STARK_OK) {
        STARK_LOGE("boot", "settings apply failed: %s", stark_err_str(err));
    }

    /* The UI task is the event bus's one consumer from here on (ARCHITECTURE §7). */
    err = stark_ui_init();
    if (err == STARK_OK) {
        /* The registry is the composition root's (ADR-0016). */
        err = stark_app_init(stark_apps, stark_apps_count); /* logs it, pushes the launcher */
    }
    if (err != STARK_OK) {
        stark_panic("ui init", err);
    }
    /* Not boot-critical: without it the backlight simply stays at the brightness setting. The
     * UI's hooks are the power service's (ADR-0038): a dark screen's waking key is consumed. */
    if (stark_power_init() == STARK_OK) {
        stark_ui_set_hooks(stark_power_key_filter, stark_power_frame);
        if (power_bridge_init() != STARK_OK) {
            STARK_LOGE("boot", "power bridge init failed");
        }
    } else {
        STARK_LOGE("boot", "power init failed");
    }
    if (xTaskCreatePinnedToCore(stark_ui_task, "stark_ui", 6 * 1024, NULL, 5, NULL, 1) != pdPASS) {
        stark_panic("ui task", STARK_ERR_NO_MEM);
    }

    /* Scenarios assert that these lines appear, and in this order — never on
     * the numbers (ADR-0011; TESTING.md §1.1, §4). The heap figure is the
     * boot-time diagnostic STARK-0021 asks for; the scenario runners check
     * it against the >= 200 kB target. stark_diag (STARK-0109) then logs
     * the periodic `diag: heap=… fps=… drops=… overruns=…` line. */
    STARK_LOGI("boot", "ui_ready in %u ms", (unsigned)(esp_timer_get_time() / 1000));

    /* After the UI task runs: a freshly applied image that got this far confirms itself, and one
     * that did not is rolled back by the bootloader on the next reset (ADR-0041 §2). A failure is
     * logged and not fatal: the image keeps running, unconfirmed. */
    err = stark_fwupdate_init();
    if (err != STARK_OK) {
        STARK_LOGE("boot", "fwupdate init failed: %s", stark_err_str(err));
    }
    STARK_LOGI("diag", "heap=%u",
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));

    /* Not boot-critical: without it there is simply no diagnostics. */
    err = stark_diag_init(diag_ui_source);
    if (err != STARK_OK) {
        STARK_LOGE("boot", "diag init failed: %s", stark_err_str(err));
    } else {
        stark_diag_log_memory("boot");
        /* Not boot-critical: without it the Self-Test app has no checks (STARK-0707). The checks
         * read the other services only when they run, so the order of their init is free. */
        err = selftest_target_init();
        if (err != STARK_OK) {
            STARK_LOGE("boot", "selftest init failed: %s", stark_err_str(err));
        }
    }

    /* Last, and never boot-critical: the card is mounted in the background,
     * so a missing or slow one cannot hold up the UI (STARK-0201). The UI
     * bridge subscribes first so even the first state reaches the status bar
     * (STARK-0202). */
    err = storage_ui_init();
    if (err == STARK_OK) {
        err = stark_storage_init();
    }
    if (err != STARK_OK) {
        STARK_LOGE("boot", "storage init failed: %s", stark_err_str(err));
    }

    /* Not boot-critical; receive stays off until an app asks (STARK-0303,
     * SECURITY_SCOPE §4.1). */
    err = stark_ir_init();
    if (err != STARK_OK) {
        STARK_LOGE("boot", "ir init failed: %s", stark_err_str(err));
    }

    /* Not boot-critical: a missing module only disables NFC (STARK-0402);
     * the RF field stays off until an app polls (ADR-0020 §5). */
    err = stark_nfc_init();
    if (err != STARK_OK) {
        STARK_LOGE("boot", "nfc init failed: %s", stark_err_str(err));
    }

    /* Not boot-critical: an unknown or missing module never stops the device
     * (STARK-0502, ROADMAP V0.5 exit 2). The bridge subscribes first. */
    err = module_bridge_init();
    if (err == STARK_OK) {
        err = stark_module_init();
    }
    if (err != STARK_OK) {
        STARK_LOGE("boot", "module init failed: %s", stark_err_str(err));
    }
    module_bridge_start();

    /* Not boot-critical: the lab only offers pins; it drives none until an app asks and the
     * user confirms (STARK-0701, ADR-0023 §3). After the module table is settled, because a
     * slot's pins are on offer only while the slot reads empty. */
    err = stark_lab_init();
    if (err != STARK_OK) {
        STARK_LOGE("boot", "lab init failed: %s", stark_err_str(err));
    }

    /* Not boot-critical: without a radio module the task only says so once
     * (STARK-0601). After the module service, whose claims it needs. */
    err = stark_subghz_init();
    if (err != STARK_OK) {
        STARK_LOGE("boot", "subghz init failed: %s", stark_err_str(err));
    }

    /* Not boot-critical: the task is dormant until the analysis app brings the
     * radio up (STARK-1005, ADR-0028); it never touches the radio at boot. */
    err = stark_wifi_init();
    if (err != STARK_OK) {
        STARK_LOGE("boot", "wifi init failed: %s", stark_err_str(err));
    }

    /* Not boot-critical: the task is dormant until the analysis app brings the
     * controller up (STARK-1006, ADR-0028/0029); it never touches BLE at boot. */
    err = stark_ble_init();
    if (err != STARK_OK) {
        STARK_LOGE("boot", "ble init failed: %s", stark_err_str(err));
    }
}
