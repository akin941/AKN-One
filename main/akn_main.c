/*
 * akn_main.c — application entry point
 */
#include "akn_log.h"
#include "akn_err.h"
#include "akn_board.h"
#include "akn_buzzer.h"
#include "akn_cli.h"
#include "akn_diag.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_fwupdate.h"
#include "akn_input.h"
#include "akn_module.h"
#include "akn_ir.h"
#include "akn_lab.h"
#include "akn_nfc.h"
#include "akn_subghz.h"
#include "akn_ble.h"
#include "akn_wifi.h"
#include "akn_settings.h"
#include "akn_storage.h"
#include "settings_apply.h"
#include "storage_ui.h"
#include "module_bridge.h"
#include "power_bridge.h"
#include "akn_power.h"
#include "selftest_target.h"
#include "akn_app.h"
#include "app_registry.h"
#include "akn_ui.h"
#include "akn_version.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_chip_info.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* akn_diag is L3 and cannot read the L4 counters itself: the composition
 * root adapts them (AKN-0109). Called on the esp_timer task; both sources
 * are safe to read from any task. */
static void diag_ui_source(akn_diag_ui_t *out)
{
    akn_ui_stats_t st;
    if (akn_ui_stats(&st) == AKN_OK) {
        out->frames = st.frames;
        out->overruns = st.overruns;
        out->render_errors = st.render_errors;
    }
    out->join_timeouts = akn_app_worker_join_timeouts();
}

void app_main(void)
{
    akn_log_init();

    /* Print boot banner */
    AKN_LOGI("boot", "akn-one %s idf=%s heap=%zu", AKN_FIRMWARE_VERSION,
               esp_get_idf_version(), heap_caps_get_free_size(MALLOC_CAP_8BIT));

    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);
    AKN_LOGI("boot", "build: %s chip: %s rev: %d", AKN_BUILD_TIMESTAMP, CONFIG_IDF_TARGET,
               chip_info.revision);

    /*
     * akn_board deliberately logs nothing itself (ARCHITECTURE.md L0/L1
     * boundary — see components/akn_board/board_devkitc1.c). main.c is
     * the composition root: it owns both the success line TASKS.md
     * AKN-0006 expects and the decision that a bad pin map is
     * boot-critical — akn_panic() logs it and reboots (ARCHITECTURE §5).
     */
    akn_err_t err = akn_board_init();
    if (err != AKN_OK) {
        akn_panic("board init", err);
    }

    AKN_LOGI("board", "%s pins ok spi2 ready", akn_board_name());

    /*
     * The heartbeat runs on the esp_timer task, independent of app_main. A
     * failure here is not fatal — the firmware keeps running, it just has no
     * visible sign of life, which is itself the diagnostic.
     */
    err = akn_board_heartbeat_start();
    if (err != AKN_OK) {
        AKN_LOGE("board", "led heartbeat failed: %s", akn_err_str(err));
    }

    err = akn_event_init();
    if (err != AKN_OK) {
        AKN_LOGE("boot", "event bus init failed: %s — no input", akn_err_str(err));
        return;
    }

    /* Never fails the boot: NVS trouble means defaults (AKN-0204). Early,
     * so the values are known before the services that use them start. */
    (void)akn_settings_init();

    /* Boot-critical: nothing else is meaningful without the panel
     * (ARCHITECTURE §7) — a failure is a logged panic, not a black screen. */
    err = akn_display_init();
    if (err != AKN_OK) {
        akn_panic("display init", err);
    }
    /* Not boot-critical: without it the UI is merely silent. */
    err = akn_buzzer_init();
    if (err != AKN_OK) {
        AKN_LOGE("boot", "buzzer init failed: %s", akn_err_str(err));
    }

    /* `key:` lines are DEBUG by contract (TESTING.md §4) and scenarios assert
     * on them, so the one tag is enabled in every build — the same on
     * hardware and in the simulator (ADR-0010). CONFIG_LOG_MAXIMUM_LEVEL_DEBUG in
     * sdkconfig.defaults keeps DEBUG compiled in; everything else stays INFO. */
    akn_log_set_level("key", ESP_LOG_DEBUG);
    err = akn_input_start();
    if (err != AKN_OK) {
        AKN_LOGE("boot", "input start failed: %s", akn_err_str(err));
    }
    /* Brightness, volume, key repeat and log level reach their services;
     * later changes follow via AKN_SYS_SETTING. The `key` tag rule above is
     * re-applied with the log level. */
    err = settings_apply_init();
    if (err != AKN_OK) {
        AKN_LOGE("boot", "settings apply failed: %s", akn_err_str(err));
    }

    /* The UI task is the event bus's one consumer from here on (ARCHITECTURE §7). */
    err = akn_ui_init();
    if (err == AKN_OK) {
        /* The registry is the composition root's (ADR-0016). */
        err = akn_app_init(akn_apps, akn_apps_count); /* logs it, pushes the launcher */
    }
    if (err != AKN_OK) {
        akn_panic("ui init", err);
    }
    /* Not boot-critical: without it the backlight simply stays at the brightness setting. The
     * UI's hooks are the power service's (ADR-0038): a dark screen's waking key is consumed. */
    if (akn_power_init() == AKN_OK) {
        akn_ui_set_hooks(akn_power_key_filter, akn_power_frame);
        if (power_bridge_init() != AKN_OK) {
            AKN_LOGE("boot", "power bridge init failed");
        }
    } else {
        AKN_LOGE("boot", "power init failed");
    }
    if (xTaskCreatePinnedToCore(akn_ui_task, "akn_ui", 6 * 1024, NULL, 5, NULL, 1) != pdPASS) {
        akn_panic("ui task", AKN_ERR_NO_MEM);
    }

    /* Scenarios assert that these lines appear, and in this order — never on
     * the numbers (ADR-0011; TESTING.md §1.1, §4). The heap figure is the
     * boot-time diagnostic AKN-0021 asks for; the scenario runners check
     * it against the >= 200 kB target. akn_diag (AKN-0109) then logs
     * the periodic `diag: heap=… fps=… drops=… overruns=…` line. */
    AKN_LOGI("boot", "ui_ready in %u ms", (unsigned)(esp_timer_get_time() / 1000));

    /* After the UI task runs: a freshly applied image that got this far confirms itself, and one
     * that did not is rolled back by the bootloader on the next reset (ADR-0041 §2). A failure is
     * logged and not fatal: the image keeps running, unconfirmed. */
    err = akn_fwupdate_init();
    if (err != AKN_OK) {
        AKN_LOGE("boot", "fwupdate init failed: %s", akn_err_str(err));
    }
    AKN_LOGI("diag", "heap=%u",
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));

    /* Not boot-critical: without it there is simply no diagnostics. */
    err = akn_diag_init(diag_ui_source);
    if (err != AKN_OK) {
        AKN_LOGE("boot", "diag init failed: %s", akn_err_str(err));
    } else {
        akn_diag_log_memory("boot");
        /* Not boot-critical: without it the Self-Test app has no checks (AKN-0707). The checks
         * read the other services only when they run, so the order of their init is free. */
        err = selftest_target_init();
        if (err != AKN_OK) {
            AKN_LOGE("boot", "selftest init failed: %s", akn_err_str(err));
        }
    }

    /* Last, and never boot-critical: the card is mounted in the background,
     * so a missing or slow one cannot hold up the UI (AKN-0201). The UI
     * bridge subscribes first so even the first state reaches the status bar
     * (AKN-0202). */
    err = storage_ui_init();
    if (err == AKN_OK) {
        err = akn_storage_init();
    }
    if (err != AKN_OK) {
        AKN_LOGE("boot", "storage init failed: %s", akn_err_str(err));
    }

    /* Not boot-critical; receive stays off until an app asks (AKN-0303,
     * SECURITY_SCOPE §4.1). */
    err = akn_ir_init();
    if (err != AKN_OK) {
        AKN_LOGE("boot", "ir init failed: %s", akn_err_str(err));
    }

    /* Not boot-critical: a missing module only disables NFC (AKN-0402);
     * the RF field stays off until an app polls (ADR-0020 §5). */
    err = akn_nfc_init();
    if (err != AKN_OK) {
        AKN_LOGE("boot", "nfc init failed: %s", akn_err_str(err));
    }

    /* Not boot-critical: an unknown or missing module never stops the device
     * (AKN-0502, ROADMAP V0.5 exit 2). The bridge subscribes first. */
    err = module_bridge_init();
    if (err == AKN_OK) {
        err = akn_module_init();
    }
    if (err != AKN_OK) {
        AKN_LOGE("boot", "module init failed: %s", akn_err_str(err));
    }
    module_bridge_start();

    /* Not boot-critical: the lab only offers pins; it drives none until an app asks and the
     * user confirms (AKN-0701, ADR-0023 §3). After the module table is settled, because a
     * slot's pins are on offer only while the slot reads empty. */
    err = akn_lab_init();
    if (err != AKN_OK) {
        AKN_LOGE("boot", "lab init failed: %s", akn_err_str(err));
    }

    /* Not boot-critical: without a radio module the task only says so once
     * (AKN-0601). After the module service, whose claims it needs. */
    err = akn_subghz_init();
    if (err != AKN_OK) {
        AKN_LOGE("boot", "subghz init failed: %s", akn_err_str(err));
    }

    /* Not boot-critical: the task is dormant until the analysis app brings the
     * radio up (AKN-1005, ADR-0028); it never touches the radio at boot. */
    err = akn_wifi_init();
    if (err != AKN_OK) {
        AKN_LOGE("boot", "wifi init failed: %s", akn_err_str(err));
    }

    /* Not boot-critical: the task is dormant until the analysis app brings the
     * controller up (AKN-1006, ADR-0028/0029); it never touches BLE at boot. */
    err = akn_ble_init();
    if (err != AKN_OK) {
        AKN_LOGE("boot", "ble init failed: %s", akn_err_str(err));
    }

    /* Not boot-critical: the Serial CLI is a passive, read-only text interface
     * on USB-Serial/JTAG (TASKS.md AKN-0039, ADR-0087). Last, so the services
     * it reports (diag, storage, selftest) are already started; it owns no
     * radio, starts no Wi-Fi/BLE and writes nothing. Console logs stay on
     * UART0. */
    err = akn_cli_start();
    if (err != AKN_OK) {
        AKN_LOGE("boot", "cli init failed: %s", akn_err_str(err));
    }
}
