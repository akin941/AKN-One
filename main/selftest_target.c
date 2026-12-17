/*
 * selftest_target.c — binds the self-test checks and the report export to the real services
 * (selftest_target.h). Target-only.
 *
 * NOTE: the flash is read here and nowhere written or erased: scripts/check.sh (selftest-flash-
 * readonly) fails the build if a selftest file names a flash or partition write.
 */
#include "selftest_target.h"
#include <stdio.h>
#include <string.h>
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "selftest_checks.h"
#include "selftest_env.h"
#include "selftest_export.h"
#include "akn_board.h"
#include "akn_diag.h"
#include "akn_fwupdate.h"
#include "akn_hal_esp.h"
#include "akn_log.h"
#include "akn_module.h"
#include "akn_module_transport.h"
#include "akn_settings.h"
#include "akn_storage.h"
#include "akn_version.h"

#define HEAP_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)

static size_t heap_free(void)
{
    return heap_caps_get_free_size(HEAP_CAPS);
}

static size_t heap_largest(void)
{
    return heap_caps_get_largest_free_block(HEAP_CAPS);
}

static void *ram_alloc(size_t n)
{
    return heap_caps_malloc(n, HEAP_CAPS);
}

static void ram_free(void *p)
{
    heap_caps_free(p);
}

static akn_err_t flash_chip_size(uint32_t *bytes)
{
    return akn_err_from_esp(esp_flash_get_size(NULL, bytes));
}

static akn_err_t flash_app(uint32_t *offset, uint32_t *size)
{
    return akn_fwupdate_running_slot(offset, size); /* the OTA adapter's (AKN-1503 AC 3) */
}

static akn_err_t flash_read(uint32_t offset, void *buf, size_t n)
{
    return akn_err_from_esp(esp_flash_read(NULL, buf, offset, n));
}

static akn_err_t eeprom_addr(uint8_t slot, uint8_t *addr)
{
    if (slot >= AKN_BOARD_MODULE_SLOTS) {
        return AKN_ERR_NOT_FOUND;
    }
    *addr = akn_board_pins()->module[slot].eeprom_addr;
    return *addr != 0u ? AKN_OK : AKN_ERR_NOT_FOUND;
}

static akn_err_t i2c_probe(uint8_t addr)
{
    return akn_module_transport_probe(addr, SELFTEST_PROBE_TIMEOUT_MS);
}

/* One text line per module-table entry: where it is, its state, its name and its descriptor. */
static size_t module_lines(char (*lines)[SELFTEST_MODULE_LINE], size_t max)
{
    static const char *const k_kind[] = {"onboard", "bus", "slot"};
    static const char *const k_state[] = {"absent", "known", "generic", "conflict"};
    akn_module_entry_t entries[AKN_MODULE_ENTRIES];
    size_t n = akn_module_list(entries, AKN_MODULE_ENTRIES);
    if (n > max) {
        n = max;
    }
    for (size_t i = 0; i < n; i++) {
        const akn_module_entry_t *e = &entries[i];
        (void)snprintf(lines[i], SELFTEST_MODULE_LINE, "%s %u %s %s id=0x%04x rev=%u caps=0x%08lx",
                       k_kind[e->kind], (unsigned)e->slot, k_state[e->state], e->name,
                       (unsigned)e->id, (unsigned)e->rev, (unsigned long)e->confirmed);
    }
    return n;
}

static akn_err_t do_export(char *name, size_t cap, size_t *bytes);

static selftest_env_t s_env = {
    .heap_free = heap_free,
    .heap_largest = heap_largest,
    .ram_alloc = ram_alloc,
    .ram_free = ram_free,
    .flash_chip_size = flash_chip_size,
    .flash_app = flash_app,
    .flash_read = flash_read,
    .setting_get = akn_settings_get,
    .setting_desc = akn_settings_desc,
    .settings_source = akn_settings_source,
    .storage_state = akn_storage_state,
    .storage_state_text = akn_storage_state_str,
    .storage_open = akn_storage_open,
    .storage_read = akn_storage_read,
    .storage_write = akn_storage_write,
    .storage_close = akn_storage_close,
    .storage_discard = akn_storage_discard,
    .storage_remove = akn_storage_remove,
    .storage_list = akn_storage_list,
    .module_list = akn_module_list,
    .eeprom_addr = eeprom_addr,
    .i2c_probe = i2c_probe,
    .diag_snapshot = akn_diag_snapshot,
    .diag_tasks = akn_diag_tasks,
    .version = AKN_FIRMWARE_VERSION,
    .build = AKN_BUILD_TIMESTAMP,
    .module_lines = module_lines,
    .log_tail = akn_log_ring_tail,
    .results = akn_selftest_results,
};

static akn_err_t do_export(char *name, size_t cap, size_t *bytes)
{
    return selftest_export_run(&s_env, name, cap, bytes);
}

akn_err_t selftest_target_init(void)
{
    s_env.board = akn_board_name();
    selftest_checks_bind(&s_env);
    size_t n = 0;
    const akn_selftest_check_t *table = selftest_checks_table(&n);
    akn_err_t err = akn_selftest_register(table, n);
    if (err == AKN_OK) {
        akn_selftest_set_export(do_export);
    }
    return err;
}
