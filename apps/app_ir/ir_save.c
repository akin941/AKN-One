/*
 * ir_save.c — the IR app's card I/O (TASKS.md AKN-0305/0306): a capture
 * is written as the next free captures/ir_NNNN.ir in the `.ir` text format
 * (docs/ir-format.md), atomically, and a saved file is read back and parsed
 * for Browse — both on the app worker; the card is never touched from the
 * UI task.
 */
#include "esp_attr.h"
#include "ir_names.h"
#include "ir_raw.h"
#include "irapp.h"
#include "akn_app.h"
#include "akn_log.h"
#include "akn_storage.h"

EXT_RAM_BSS_ATTR irapp_work_t irapp_work; /* the UI task fills .signal before the worker starts */

static bool scan(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    (void)ir_names_scan(ctx, name);
    return true;
}

static akn_err_t write_one(char *name, size_t len)
{
    ir_names_t names;
    ir_names_init(&names);
    AKN_CHECK_RET(akn_storage_list(AKN_DIR_CAPTURES, scan, &names));
    AKN_CHECK_RET(ir_names_next(&names, name, len));
    size_t n = ir_raw_format(&irapp_work.signal, irapp_work.text, sizeof irapp_work.text);
    if (n == 0) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_file_t *f = NULL;
    AKN_CHECK_RET(akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_WRITE_ATOMIC, &f));
    akn_err_t err = akn_storage_write(f, irapp_work.text, n);
    if (err != AKN_OK) {
        akn_storage_discard(f);
        return err;
    }
    return akn_storage_close(f);
}

static void save_worker(void *ctx)
{
    (void)ctx;
    char name[16];
    akn_err_t err = write_one(name, sizeof name);
    if (err == AKN_OK) {
        AKN_LOGI("irapp", "saved %s", name);
    } else {
        AKN_LOGW("irapp", "save failed: %s", akn_err_str(err));
    }
}

void irapp_save(const ir_signal_t *s)
{
    if (s == NULL) {
        AKN_LOGI("irapp", "save refused: nothing captured");
        return;
    }
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        AKN_LOGI("irapp", "save refused: %s",
                 state == AKN_STORAGE_EXPORTED ? "storage busy: exported over USB"
                                               : akn_storage_state_str(state));
        return;
    }
    if (irbrowse_busy()) {
        AKN_LOGI("irapp", "save refused: busy"); /* the list worker holds irapp_work */
        return;
    }
    irapp_work.signal = *s;
    akn_err_t err = akn_app_worker_start(save_worker, NULL);
    if (err != AKN_OK) {
        AKN_LOGW("irapp", "save refused: %s", akn_err_str(err));
    }
}

/* On the worker: reads and parses captures/<name> (irapp.h). */
akn_err_t irapp_load(const char *name, ir_signal_t *out)
{
    akn_file_t *f = NULL;
    size_t got = 0;
    AKN_CHECK_RET(akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_READ, &f));
    akn_err_t err = akn_storage_read(f, irapp_work.text, sizeof irapp_work.text, &got);
    akn_err_t cerr = akn_storage_close(f);
    AKN_CHECK_RET(err);
    AKN_CHECK_RET(cerr);
    return ir_raw_parse(irapp_work.text, got, out);
}
