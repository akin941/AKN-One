/*
 * storage_file.h — private to akn_storage: the file helpers' engine
 * (TASKS.md AKN-0203). It implements the public akn_storage_open/
 * read/write/close/discard/remove/list over an injected environment, so the
 * same code runs on the target (FreeRTOS mutex, POSIX over VFS/FATFS) and on
 * the host (a fake lock, POSIX over a temp directory, or a fault-injecting
 * I/O table). Host-tested.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "akn_err.h"
#include "akn_storage.h"
#include "storage_io.h"

#define STORAGE_FILE_SLOTS 4 /* files open at once through the helpers */

typedef struct {
    const storage_io_t *io;
    const char *root; /* AKN_STORAGE_ROOT on the target */
    void (*lock)(void *ctx);
    void (*unlock)(void *ctx);
    /* Under the lock: is a volume mounted, and which mount generation? */
    bool (*mounted)(void *ctx, uint32_t *generation);
    /* Under the lock: an operation failed with an I/O error (report once). */
    void (*io_error)(void *ctx);
    /* Under the lock: is the volume exported over USB? A call while it is not
     * mounted then fails AKN_ERR_BUSY instead of AKN_ERR_STATE (AKN-0003). */
    bool (*exported)(void *ctx);
    void *ctx;
} storage_env_t;

/* Installs the environment and frees every slot (nothing is closed). */
void storage_files_init(const storage_env_t *env);

/* Caller holds the lock. After a mount: creates the four directories and
 * deletes stale "*.tmp" files in them; *swept = how many. */
akn_err_t storage_files_prepare(uint32_t *swept);

/* Caller holds the lock, before the volume goes away (removal, eject):
 * closes every open descriptor and marks its handle stale — later calls on
 * it return AKN_ERR_IO, close frees the slot. */
void storage_files_invalidate(void);

/* Renames dir/from to dir/to (both valid names); takes the lock itself.
 * For the log writer's rotation (AKN-0206). */
akn_err_t storage_files_rename(akn_dir_t dir, const char *from, const char *to);

/* Size of dir/name in bytes, or AKN_ERR_NOT_FOUND; takes the lock itself. */
akn_err_t storage_files_size(akn_dir_t dir, const char *name, uint32_t *size);

/* Caller holds the lock. Handles currently open. */
uint32_t storage_files_open_count(void);
