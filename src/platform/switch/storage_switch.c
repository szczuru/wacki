/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Mateusz Szuła
 *
 * src/platform/switch/storage_switch.c — save-image storage HAL, Switch.
 *
 * libnx buforuje zapisy w kernelu i NIE flushuje ich na fizyczną kartę SD
 * przy fclose(). fsdevCommitDevice("sdmc") jest jedynym wywołaniem, które
 * to robi — bez niego zapis "działa" w sesji, ale znika po restarcie. */

#include "wacki.h"
#include "wacki/log.h"
#include "wacki/platform/storage.h"

#include <switch.h>
#include <stdio.h>
#include <stdint.h>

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
    Result rc = fsdevCommitDevice("sdmc");
    if (R_FAILED(rc)) {
        LOG_INFO("save", "fsdevCommitDevice(sdmc) failed (0x%x)", rc);
        return 0;
    }
    return 1;
}
