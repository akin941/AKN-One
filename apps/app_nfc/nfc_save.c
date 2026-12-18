/*
 * nfc_save.c — the NFC app's dump to the card (TASKS.md AKN-0405,
 * docs/nfc-format.md §2): the NFC task reads the tag into s_dump, then the
 * app worker writes it as the next free captures/nfc_NNNN.nfc, atomically,
 * streaming the text through a small buffer. Inspection only: nothing reads
 * a dump back onto a tag (ADR-0020 §5).
 */
#include <stdatomic.h>
#include "esp_attr.h"
#include "nfcapp.h"
#include "akn_app.h"
#include "akn_log.h"
#include "akn_storage.h"

static EXT_RAM_BSS_ATTR nfc_dump_t s_dump; /* the NFC task fills it, then the worker reads it */
static atomic_bool s_busy; /* a dump or its save holds s_dump (UI task and worker) */

static bool scan(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    (void)nfc_dump_name_scan(ctx, name);
    return true;
}

static akn_err_t write_dump(char *name, size_t len)
{
    uint32_t highest = 0;
    AKN_CHECK_RET(akn_storage_list(AKN_DIR_CAPTURES, scan, &highest));
    AKN_CHECK_RET(nfc_dump_name_next(highest, name, len));
    akn_file_t *f = NULL;
    AKN_CHECK_RET(akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_WRITE_ATOMIC, &f));
    char chunk[256];
    size_t cursor = 0;
    size_t n;
    while ((n = nfc_dump_format(&s_dump, &cursor, chunk, sizeof chunk)) > 0) {
        akn_err_t err = akn_storage_write(f, chunk, n);
        if (err != AKN_OK) {
            akn_storage_discard(f);
            return err;
        }
    }
    return akn_storage_close(f);
}

static void save_worker(void *ctx)
{
    (void)ctx;
    char name[16];
    akn_err_t err = write_dump(name, sizeof name);
    if (err == AKN_OK) {
        AKN_LOGI("nfcapp", "saved %s", name);
    } else {
        AKN_LOGW("nfcapp", "save failed: %s", akn_err_str(err));
    }
    atomic_store(&s_busy, false);
}

void nfcsave_stop(void)
{
    atomic_store(&s_busy, false); /* the worker is joined before on_stop */
}

void nfcsave_request(void)
{
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        AKN_LOGI("nfcapp", "save refused: %s", akn_storage_state_str(state));
        return;
    }
    if (atomic_load(&s_busy)) {
        AKN_LOGI("nfcapp", "save refused: busy");
        return;
    }
    akn_err_t err = akn_nfc_request_dump(&s_dump);
    if (err != AKN_OK) {
        AKN_LOGW("nfcapp", "save refused: %s", akn_err_str(err));
        return;
    }
    atomic_store(&s_busy, true);
}

void nfcsave_event(const akn_event_t *e)
{
    if (e->type != AKN_EVT_SYSTEM || e->system.id != AKN_SYS_NFC || !atomic_load(&s_busy)) {
        return;
    }
    if (e->system.arg == AKN_NFC_EVT_DUMP_FAILED) {
        AKN_LOGW("nfcapp", "save failed: %s", akn_err_str(akn_nfc_dump_result()));
        atomic_store(&s_busy, false);
    } else if (e->system.arg == AKN_NFC_EVT_DUMP_DONE) {
        akn_err_t err = akn_app_worker_start(save_worker, NULL);
        if (err != AKN_OK) {
            AKN_LOGW("nfcapp", "save failed: %s", akn_err_str(err));
            atomic_store(&s_busy, false);
        }
    }
}
