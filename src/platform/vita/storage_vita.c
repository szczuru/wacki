/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Mateusz Szuła / szczuru
 *
 * src/platform/vita/storage_vita.c — trwały zapis na kartę (ux0). */

#include "wacki.h"
#include "wacki/log.h"
#include "wacki/platform/storage.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>

/* Trwała lokalizacja na karcie — NIE katalog aplikacji (ux0:/app/...). */
#define VITA_SAVE_DIR  "ux0:/data/wacki"
#define VITA_SAVE_PATH VITA_SAVE_DIR "/Wacki.sav"
#define VITA_SAVE_TMP  VITA_SAVE_DIR "/Wacki.sav.tmp"

static void ensure_save_dir(void)
{
    struct stat st;
    if (stat(VITA_SAVE_DIR, &st) == 0 && S_ISDIR(st.st_mode))
        return;
    if (mkdir("ux0:/data", 0777) != 0 && errno != EEXIST)
        LOG_INFO("save", "mkdir ux0:/data: %s", strerror(errno));
    if (mkdir(VITA_SAVE_DIR, 0777) != 0 && errno != EEXIST)
        LOG_INFO("save", "mkdir %s: %s", VITA_SAVE_DIR, strerror(errno));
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
    ensure_save_dir();
    int n = read_file_into(VITA_SAVE_PATH, buf, size);
    if (n < 0) n = read_file_into(VITA_SAVE_PATH ".bak", buf, size);
    /* stary plik obok binarki / CWD */
    if (n < 0) n = read_file_into(WACKI_SAVE_FILE, buf, size);
    return n < 0 ? 0 : n;
}

int plat_save_write(const void *buf, int size)
{
    ensure_save_dir();
    return replace_save(buf, size, VITA_SAVE_PATH, VITA_SAVE_TMP,
                        VITA_SAVE_PATH ".bak", VITA_SAVE_PATH ".bad");
}
