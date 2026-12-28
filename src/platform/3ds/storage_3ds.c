/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Mateusz Szuła
 *
 * src/platform/3ds/storage_3ds.c — save-image storage HAL, 3DS.
 *
 * 3DS requires FSUSER_ControlArchive with ARCHIVE_ACTION_COMMIT_SAVE_DATA
 * to flush buffered writes to physical SD card. Without it, saves work
 * in-session but vanish on reboot. */

#include "wacki.h"
#include "wacki/log.h"
#include "wacki/platform/storage.h"
#include <3ds.h>
#include <stdio.h>
#include <stdint.h>

/* Commit buffered SDMC writes to the physical card. FS_Archive is a
 * plain `typedef u64` handle (see libctru's fs.h) — NOT a struct — so
 * it must be opened via FSUSER_OpenArchive before any control call,
 * and closed afterwards. */
static int commit_sd_card(void)
{
    FS_Archive sdmc = 0;
    FS_Path    root = fsMakePath(PATH_EMPTY, "");

    Result rc = FSUSER_OpenArchive(&sdmc, ARCHIVE_SDMC, root);
    if (R_FAILED(rc)) {
        LOG_INFO("save", "FSUSER_OpenArchive(SDMC) failed: 0x%08lX", (unsigned long)rc);
        return -1;
    }

    rc = FSUSER_ControlArchive(sdmc, ARCHIVE_ACTION_COMMIT_SAVE_DATA, NULL, 0, NULL, 0);
    FSUSER_CloseArchive(sdmc);
    if (R_FAILED(rc)) {
        LOG_INFO("save", "FSUSER_ControlArchive(COMMIT) failed: 0x%08lX", (unsigned long)rc);
        return -1;
    }
    return 0;
}

/* Zapis odporny na brak miejsca i przerwanie: najpierw cały plik .tmp,
 * potem zamiana nazw. Poprzedni zapis zostaje jako .bak. */
static int write_checked(const char *path, const void *buf, int size)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return 0;
    int ok = fwrite(buf, 1, (size_t)size, fp) == (size_t)size
          && fflush(fp) == 0;
    if (fclose(fp) != 0) ok = 0;
    return ok;
}

/* Uszkodzony zapis (zły nagłówek lub za krótki) odkładamy jako .bad. */
static int save_is_damaged(const char *path, int size)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    uint32_t magic = 0;
    size_t got = fread(&magic, 1, sizeof magic, fp);
    fseek(fp, 0, SEEK_END);
    long len = ftell(fp);
    fclose(fp);
    if (len == 0) return 0;
    return got != sizeof magic || magic != WACKI_SAVE_MAGIC || len < size;
}

static int replace_save(const void *buf, int size, const char *path,
                        const char *tmp, const char *bak, const char *bad)
{
    if (!write_checked(tmp, buf, size)) {
        LOG_INFO("save", "write %s failed - keeping previous save", tmp);
        remove(tmp);
        return 0;
    }
    const char *aside = save_is_damaged(path, size) ? bad : bak;
    FILE *old = fopen(path, "rb");
    int had_old = old != NULL;
    if (old) fclose(old);
    if (had_old) {
        remove(aside);
        if (rename(path, aside) != 0) { remove(tmp); return 0; }
    }
    if (rename(tmp, path) != 0) {
        if (had_old) rename(aside, path);
        remove(tmp);
        return 0;
    }
    return 1;
}

static int read_file_into(const char *path, void *buf, int size)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    size_t n = fread(buf, 1, (size_t)size, fp);
    fclose(fp);
    return (int)n;
}

int plat_save_read(void *buf, int size)
{
    int n = read_file_into(WACKI_SAVE_FILE, buf, size);
    if (n < 0) n = read_file_into(WACKI_SAVE_FILE ".bak", buf, size);
    return n < 0 ? 0 : n;
}

int plat_save_write(const void *buf, int size)
{
    if (!replace_save(buf, size, WACKI_SAVE_FILE, WACKI_SAVE_FILE ".tmp",
                      WACKI_SAVE_FILE ".bak", WACKI_SAVE_FILE ".bad"))
        return 0;
    if (commit_sd_card() != 0)
        LOG_INFO("save", "SD commit failed - save may not persist");
    return 1;
}
