/*
 * akn_storage.h — L3 storage service (TASKS.md AKN-0201, ADR-0018).
 *
 * Mounts the storage volume at AKN_STORAGE_ROOT in the background, tracks
 * its state and publishes every change as AKN_EVT_SYSTEM / AKN_SYS_STORAGE
 * (system.arg = the new akn_storage_state_t). The medium itself (microSD
 * over SPI2 first, internal-flash FAT "storage" partition when no card
 * answers; ADR-0050/0051) is the akn_storage_medium port.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "akn_storage_medium.h"

#define AKN_STORAGE_ROOT "/sd"

/* AKN_EVT_SYSTEM system.id (ARCHITECTURE §6.3 keeps the id table). */
#define AKN_SYS_STORAGE  2u

/* Values are stable: they travel in event payloads. */
typedef enum {
    AKN_STORAGE_NOT_FITTED = 0, /* no card slot and no internal-flash backend */
    AKN_STORAGE_ABSENT,         /* no medium answers */
    AKN_STORAGE_MOUNTED,        /* a volume is mounted at AKN_STORAGE_ROOT */
    AKN_STORAGE_UNUSABLE,       /* a card answers but holds no usable FAT volume */
    AKN_STORAGE_REMOVED,        /* the mounted card went away */
    AKN_STORAGE_EJECTED,        /* unmounted on request (AKN-0202) */
    AKN_STORAGE_EXPORTED,       /* internal-flash volume handed to a PC as USB MSC (AKN-0003) */
} akn_storage_state_t;

/*
 * Starts the storage task and returns at once: the first mount attempt runs
 * in that task, so a missing or slow card never delays the boot. Only when
 * neither a card slot nor the internal-flash backend exists (AKN-0002) it
 * logs `storage: not fitted` and starts nothing.
 * Needs akn_board_init() (SPI2) and akn_event_init(). AKN_ERR_STATE if
 * already started, AKN_ERR_NO_MEM if the task cannot be created.
 */
akn_err_t akn_storage_init(void);

/*
 * Requests, safe from any task (the UI task included): both return at once
 * and the storage task acts on them; the outcome arrives as a
 * AKN_SYS_STORAGE event. Eject unmounts a mounted card (`storage: ejected`)
 * unless a file is open — then it is refused (`storage: eject refused: <n>
 * open`) and the unchanged state is published again so the UI can say so.
 * An ejected card is never remounted by itself: pulling it out moves the
 * state to ABSENT, so the next insertion mounts again. Mount tries a mount
 * now instead of at the next retry. AKN_ERR_STATE before init or with no
 * medium at all. (AKN-0202)
 */
akn_err_t akn_storage_request_eject(void);
akn_err_t akn_storage_request_mount(void);

/*
 * USB export (AKN-0003, ADR-0051): hands the internal-flash storage
 * partition to a PC as one removable USB drive. Only the internal-flash
 * medium can be exported (the SD card is refused with AKN_ERR_NOT_SUPPORTED)
 * and only while MOUNTED with no file open (AKN_ERR_STATE / AKN_ERR_BUSY):
 * a refused request is logged (`storage: export refused: <reason>`), the
 * outcome is in akn_storage_export_result() and the unchanged state is
 * published again so the UI can say so.
 * While EXPORTED every app file call fails at once: open/remove/list/rename
 * with AKN_ERR_BUSY ("busy: exported over USB"), handles opened before the
 * export are stale (AKN_ERR_IO), nothing is queued.
 * Stop is always accepted while exported: it releases the USB volume and
 * remounts the storage volume (state MOUNTED, logged `storage: mounted ...`).
 * Both calls return at once; the storage task acts on them. AKN_ERR_STATE
 * before init or with no medium at all.
 */
akn_err_t akn_storage_request_export(void);
akn_err_t akn_storage_request_export_stop(void);

/* Outcome of the last export request: AKN_OK when it was admitted and
 * exported over USB, or the refusal/failure (AKN_ERR_STATE, NOT_SUPPORTED,
 * BUSY, IO...). Reset to AKN_OK when a new export request is queued. */
akn_err_t akn_storage_export_result(void);

/* Current state; any task. AKN_STORAGE_NOT_FITTED before init. */
akn_storage_state_t akn_storage_state(void);

/* Capacity of the mounted volume as the storage task last read it (at
 * mount): never touches the card, so any task may call it, the UI task
 * included. AKN_ERR_INVALID_ARG for NULL, AKN_ERR_STATE unless mounted. */
akn_err_t akn_storage_space(akn_medium_space_t *out);

/* Stable lower-case name of a state ("no card", "mounted", ...), for logs. */
const char *akn_storage_state_str(akn_storage_state_t state);

/* ---- paths and files (AKN-0203) --------------------------------------
 *
 * Files live in five directories, created at every mount:
 * AKN_STORAGE_ROOT "/akn/{captures,logs,apps,config,scripts}" (scripts: the user's own
 * USB-HID scripts, ADR-0036 §5). A name is 1-32
 * characters of [A-Za-z0-9._-], not starting with '.' and not ending in
 * ".tmp" (reserved): anything else is AKN_ERR_INVALID_ARG, so no path can
 * leave those directories.
 *
 * These calls block on the medium: call them from an app worker or the storage
 * task, never from a UI-task callback. Each one holds the storage lock for
 * its own duration only. Errors: AKN_ERR_STATE when nothing is mounted,
 * AKN_ERR_BUSY when all handles are in use or the volume is exported over
 * USB (AKN-0003), AKN_ERR_NO_SPACE when the volume is full, AKN_ERR_NOT_FOUND
 * for a missing file, AKN_ERR_IO for anything else — including every call on
 * a handle whose card was removed or ejected, or whose volume was exported,
 * since it was opened (close it to free the slot).
 */
typedef enum {
    AKN_DIR_CAPTURES,
    AKN_DIR_LOGS,
    AKN_DIR_APPS,
    AKN_DIR_CONFIG,
    AKN_DIR_SCRIPTS, /* AKN-1206: the user's own `akn-hid v1` scripts */
} akn_dir_t;

typedef enum {
    AKN_FILE_READ,         /* existing file, from the start */
    AKN_FILE_WRITE_ATOMIC, /* new content; the old file stays until close succeeds */
    AKN_FILE_APPEND,       /* created if missing */
} akn_file_mode_t;

typedef struct akn_file akn_file_t;

akn_err_t akn_storage_open(akn_dir_t dir, const char *name, akn_file_mode_t mode,
                               akn_file_t **out);
/* *got = bytes read; 0 with AKN_OK at the end of the file. */
akn_err_t akn_storage_read(akn_file_t *f, void *buf, size_t len, size_t *got);
/* Writes all len bytes or fails. */
akn_err_t akn_storage_write(akn_file_t *f, const void *buf, size_t len);
/* Flushes and frees the handle; WRITE_ATOMIC then replaces the old file
 * with the new one (FAT has no atomic rename: the old file is removed
 * first, ADR-0007). The handle is freed even when this fails. */
akn_err_t akn_storage_close(akn_file_t *f);
/* Frees the handle without committing: a WRITE_ATOMIC file is dropped. */
void akn_storage_discard(akn_file_t *f);
akn_err_t akn_storage_remove(akn_dir_t dir, const char *name);
/* Renames dir/from to dir/to (both valid names); the source must exist
 * (AKN_ERR_NOT_FOUND otherwise). Errors as the other file calls: BUSY while
 * the volume is exported over USB, STATE with nothing mounted. */
akn_err_t akn_storage_rename(akn_dir_t dir, const char *from, const char *to);

/* Calls fn(name, size) for each file in dir (temp files hidden) until it
 * returns false. */
typedef bool (*akn_storage_list_fn)(const char *name, uint32_t size, void *ctx);
akn_err_t akn_storage_list(akn_dir_t dir, akn_storage_list_fn fn, void *ctx);
