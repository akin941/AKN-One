/*
 * storage_file.c — the file helpers (storage_file.h, akn_storage.h).
 *
 * Each public call takes the lock for that call only, never across calls,
 * so probes, eject and other writers interleave with long streams. A handle
 * belongs to one mount generation: once the volume goes away its descriptor
 * is closed (storage_files_invalidate) and every later call on it is
 * AKN_ERR_IO without touching the file system.
 */
#include "storage_file.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include "akn_storage.h"
#include "storage_path.h"

struct akn_file {
    bool used;
    bool stale;
    int fd;
    uint32_t generation;
    akn_file_mode_t mode;
    char path[STORAGE_PATH_MAX]; /* the final name */
    char tmp[STORAGE_PATH_MAX];  /* WRITE_ATOMIC: where the bytes go until close */
};

static storage_env_t s_env;
static struct akn_file s_files[STORAGE_FILE_SLOTS];

void storage_files_init(const storage_env_t *env)
{
    s_env = *env;
    memset(s_files, 0, sizeof s_files);
}

/* ---- helpers (caller holds the lock) --------------------------------- */

/* Maps a failed call's errno; an I/O error is reported to the service. */
static akn_err_t fail(void)
{
    akn_err_t err = storage_map_errno(errno);
    if (err == AKN_ERR_IO && s_env.io_error != NULL) {
        s_env.io_error(s_env.ctx);
    }
    return err;
}

static bool mounted(uint32_t *gen)
{
    return s_env.mounted(s_env.ctx, gen);
}

/* Error for a call with no volume mounted: AKN_ERR_BUSY tells the caller the
 * USB export owns the volume (ADR-0051), AKN_ERR_STATE that it is just gone. */
static akn_err_t not_mounted(void)
{
    return s_env.exported != NULL && s_env.exported(s_env.ctx) ? AKN_ERR_BUSY : AKN_ERR_STATE;
}

/* OK when f is an open handle of the current mount. */
static akn_err_t usable(const akn_file_t *f)
{
    if (f == NULL || f < s_files || f >= s_files + STORAGE_FILE_SLOTS || !f->used) {
        return AKN_ERR_INVALID_ARG;
    }
    uint32_t gen = 0;
    if (f->stale || !mounted(&gen) || gen != f->generation) {
        return AKN_ERR_IO; /* the card went away under this handle */
    }
    return AKN_OK;
}

static void release(akn_file_t *f)
{
    memset(f, 0, sizeof *f);
}

typedef struct {
    const char *dir;
    uint32_t count;
} sweep_ctx_t;

/* Deletes "<dir>/<name>" when name is a temp file: an atomic write that a
 * removal or power loss interrupted. */
static bool sweep_one(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    sweep_ctx_t *sc = ctx;
    size_t d = strlen(sc->dir);
    size_t n = strlen(name);
    char path[STORAGE_PATH_MAX + STORAGE_NAME_MAX];
    if (n < 4 || strcmp(name + n - 4, ".tmp") != 0 || d + 1 + n >= sizeof path) {
        return true;
    }
    memcpy(path, sc->dir, d);
    path[d] = '/';
    memcpy(path + d + 1, name, n + 1);
    if (s_env.io->unlink(path) == 0) {
        sc->count++;
    }
    return true;
}

static akn_err_t make_dir(const char *path)
{
    /* NOTE: some directory-less VFS backends (SPIFFS, ADR-0050's earlier
     * choice) return ENOTSUP from mkdir; the folders exist implicitly in
     * object paths, so ENOTSUP is success. FAT and the host POSIX tests
     * create real directories. */
    return s_env.io->mkdir(path) == 0 || errno == EEXIST || errno == ENOTSUP ? AKN_OK
                                                                            : fail();
}

akn_err_t storage_files_prepare(uint32_t *swept)
{
    char path[STORAGE_PATH_MAX];
    sweep_ctx_t sc = {path, 0};
    /* "<root>/akn" first, then each directory below it. */
    AKN_CHECK_RET(storage_dir_path(s_env.root, AKN_DIR_CAPTURES, path, sizeof path));
    *strrchr(path, '/') = '\0';
    AKN_CHECK_RET(make_dir(path));
    for (int d = AKN_DIR_CAPTURES; d <= AKN_DIR_SCRIPTS; d++) {
        AKN_CHECK_RET(storage_dir_path(s_env.root, (akn_dir_t)d, path, sizeof path));
        AKN_CHECK_RET(make_dir(path));
        if (s_env.io->list(path, sweep_one, &sc) != 0) {
            return fail();
        }
    }
    if (swept != NULL) {
        *swept = sc.count;
    }
    return AKN_OK;
}

void storage_files_invalidate(void)
{
    for (int i = 0; i < STORAGE_FILE_SLOTS; i++) {
        if (s_files[i].used && !s_files[i].stale) {
            (void)s_env.io->close(s_files[i].fd); /* fails on a pulled card: still released */
            s_files[i].stale = true;
        }
    }
}

uint32_t storage_files_open_count(void)
{
    uint32_t n = 0;
    for (int i = 0; i < STORAGE_FILE_SLOTS; i++) {
        n += s_files[i].used ? 1u : 0u;
    }
    return n;
}

/* ---- public API ------------------------------------------------------- */

akn_err_t akn_storage_open(akn_dir_t dir, const char *name, akn_file_mode_t mode,
                               akn_file_t **out)
{
    if (out == NULL || (unsigned)mode > AKN_FILE_APPEND) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = NULL;
    akn_file_t f = {.used = true, .mode = mode};
    AKN_CHECK_RET(storage_path_build(s_env.root, dir, name, false, f.path, sizeof f.path));
    AKN_CHECK_RET(storage_path_build(s_env.root, dir, name, true, f.tmp, sizeof f.tmp));

    s_env.lock(s_env.ctx);
    akn_err_t err = AKN_OK;
    akn_file_t *slot = NULL;
    for (int i = 0; i < STORAGE_FILE_SLOTS && slot == NULL; i++) {
        slot = s_files[i].used ? NULL : &s_files[i];
    }
    if (!mounted(&f.generation)) {
        err = not_mounted();
    } else if (slot == NULL) {
        err = AKN_ERR_BUSY;
    } else {
        static const int flags[] = {
            [AKN_FILE_READ] = O_RDONLY,
            [AKN_FILE_WRITE_ATOMIC] = O_WRONLY | O_CREAT | O_TRUNC,
            [AKN_FILE_APPEND] = O_WRONLY | O_CREAT | O_APPEND,
        };
        f.fd = s_env.io->open(mode == AKN_FILE_WRITE_ATOMIC ? f.tmp : f.path, flags[mode]);
        if (f.fd < 0) {
            err = fail();
        } else {
            *slot = f;
            *out = slot;
        }
    }
    s_env.unlock(s_env.ctx);
    return err;
}

akn_err_t akn_storage_read(akn_file_t *f, void *buf, size_t len, size_t *got)
{
    if (buf == NULL || got == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    *got = 0;
    s_env.lock(s_env.ctx);
    akn_err_t err = usable(f);
    if (err == AKN_OK && f->mode != AKN_FILE_READ) {
        err = AKN_ERR_STATE;
    }
    if (err == AKN_OK) {
        ssize_t n = s_env.io->read(f->fd, buf, len);
        if (n < 0) {
            err = fail();
        } else {
            *got = (size_t)n;
        }
    }
    s_env.unlock(s_env.ctx);
    return err;
}

akn_err_t akn_storage_write(akn_file_t *f, const void *buf, size_t len)
{
    if (buf == NULL && len > 0) {
        return AKN_ERR_INVALID_ARG;
    }
    s_env.lock(s_env.ctx);
    akn_err_t err = usable(f);
    if (err == AKN_OK && f->mode == AKN_FILE_READ) {
        err = AKN_ERR_STATE;
    }
    const uint8_t *p = buf;
    while (err == AKN_OK && len > 0) {
        ssize_t n = s_env.io->write(f->fd, p, len);
        if (n < 0) {
            err = fail();
        } else if (n == 0) {
            err = AKN_ERR_NO_SPACE; /* FAT reports a full volume as a 0-byte write */
        } else {
            p += n;
            len -= (size_t)n;
        }
    }
    s_env.unlock(s_env.ctx);
    return err;
}

akn_err_t akn_storage_close(akn_file_t *f)
{
    s_env.lock(s_env.ctx);
    akn_err_t err = usable(f);
    if (err == AKN_ERR_INVALID_ARG) {
        s_env.unlock(s_env.ctx);
        return err;
    }
    if (err == AKN_OK) {
        bool atomic = f->mode == AKN_FILE_WRITE_ATOMIC;
        if (f->mode != AKN_FILE_READ && s_env.io->fsync(f->fd) != 0) {
            err = fail();
        }
        if (s_env.io->close(f->fd) != 0 && err == AKN_OK) {
            err = fail();
        }
        /* FAT cannot rename over a file: the old one goes first (ADR-0007 —
         * the window between the two is not power-loss safe; a temp file
         * left behind is swept at the next mount). */
        if (atomic && err == AKN_OK && s_env.io->unlink(f->path) != 0 && errno != ENOENT) {
            err = fail();
        }
        if (atomic && err == AKN_OK && s_env.io->rename(f->tmp, f->path) != 0) {
            err = fail();
        }
        if (atomic && err != AKN_OK && err != AKN_ERR_IO) {
            (void)s_env.io->unlink(f->tmp); /* e.g. no space: drop the partial copy */
        }
    }
    release(f); /* a stale handle's descriptor was closed at invalidation */
    s_env.unlock(s_env.ctx);
    return err;
}

void akn_storage_discard(akn_file_t *f)
{
    s_env.lock(s_env.ctx);
    akn_err_t err = usable(f);
    if (err == AKN_OK) {
        (void)s_env.io->close(f->fd);
        if (f->mode == AKN_FILE_WRITE_ATOMIC) {
            (void)s_env.io->unlink(f->tmp);
        }
    }
    if (err != AKN_ERR_INVALID_ARG) {
        release(f);
    }
    s_env.unlock(s_env.ctx);
}

akn_err_t akn_storage_remove(akn_dir_t dir, const char *name)
{
    char path[STORAGE_PATH_MAX];
    AKN_CHECK_RET(storage_path_build(s_env.root, dir, name, false, path, sizeof path));
    s_env.lock(s_env.ctx);
    uint32_t gen = 0;
    akn_err_t err = AKN_OK;
    if (!mounted(&gen)) {
        err = not_mounted();
    } else if (s_env.io->unlink(path) != 0) {
        err = fail();
    }
    s_env.unlock(s_env.ctx);
    return err;
}

akn_err_t akn_storage_rename(akn_dir_t dir, const char *from, const char *to)
{
    return storage_files_rename(dir, from, to);
}

akn_err_t storage_files_rename(akn_dir_t dir, const char *from, const char *to)
{
    char a[STORAGE_PATH_MAX];
    char b[STORAGE_PATH_MAX];
    AKN_CHECK_RET(storage_path_build(s_env.root, dir, from, false, a, sizeof a));
    AKN_CHECK_RET(storage_path_build(s_env.root, dir, to, false, b, sizeof b));
    s_env.lock(s_env.ctx);
    uint32_t gen = 0;
    akn_err_t err = AKN_OK;
    if (!mounted(&gen)) {
        err = not_mounted();
    } else if (s_env.io->rename(a, b) != 0) {
        err = fail();
    }
    s_env.unlock(s_env.ctx);
    return err;
}

typedef struct {
    const char *name;
    uint32_t size;
    bool found;
} size_ctx_t;

static bool size_one(const char *name, uint32_t size, void *ctx)
{
    size_ctx_t *sc = ctx;
    if (strcmp(name, sc->name) == 0) {
        sc->size = size;
        sc->found = true;
        return false;
    }
    return true;
}

akn_err_t storage_files_size(akn_dir_t dir, const char *name, uint32_t *size)
{
    size_ctx_t sc = {name, 0, false};
    AKN_CHECK_RET(akn_storage_list(dir, size_one, &sc));
    if (!sc.found) {
        return AKN_ERR_NOT_FOUND;
    }
    *size = sc.size;
    return AKN_OK;
}

typedef struct {
    akn_storage_list_fn fn;
    void *ctx;
} list_ctx_t;

/* Hides in-progress temp files from listings. */
static bool list_one(const char *name, uint32_t size, void *ctx)
{
    const list_ctx_t *lc = ctx;
    return storage_name_valid(name) ? lc->fn(name, size, lc->ctx) : true;
}

akn_err_t akn_storage_list(akn_dir_t dir, akn_storage_list_fn fn, void *ctx)
{
    char path[STORAGE_PATH_MAX];
    if (fn == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    AKN_CHECK_RET(storage_dir_path(s_env.root, dir, path, sizeof path));
    s_env.lock(s_env.ctx);
    uint32_t gen = 0;
    akn_err_t err = AKN_OK;
    list_ctx_t lc = {fn, ctx};
    if (!mounted(&gen)) {
        err = not_mounted();
    } else if (s_env.io->list(path, list_one, &lc) != 0) {
        err = fail();
    }
    s_env.unlock(s_env.ctx);
    return err;
}
