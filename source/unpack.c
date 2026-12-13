#include "unpack.h"

#include <archive.h>
#include <archive_entry.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"
#include "util.h"

#define BLOCK (256 * 1024)

bool archiveIsArchiveName(const char *name)
{
    static const char *const exts[] = {".zip", ".7z", ".rar", ".tar", ".tar.gz", ".tgz", ".tar.xz", ".tar.bz2", ".bnp"};
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++)
        if (strEndsWithCase(name, exts[i]))
            return true;
    return false;
}

// "a\\b/./c" -> "a/b/c"; false for unsafe names.
static bool cleanName(const char *in, char *out, size_t size)
{
    char tmp[KM_PATH_MAX];
    strCopy(tmp, sizeof(tmp), in);
    for (char *c = tmp; *c; c++)
        if (*c == '\\')
            *c = '/';
    size_t at = 0;
    out[0] = '\0';
    char *save = NULL;
    for (char *part = strtok_r(tmp, "/", &save); part; part = strtok_r(NULL, "/", &save)) {
        if (!strcmp(part, "."))
            continue;
        if (!strcmp(part, "..") || strchr(part, ':'))
            return false;
        int n = snprintf(out + at, size - at, "%s%s", at ? "/" : "", part);
        if (n < 0 || (size_t)n >= size - at)
            return false;
        at += (size_t)n;
    }
    return at > 0 && pathIsSafeRelative(out);
}

bool archiveExtract(const char *archive_path, const char *dest_dir, ArchiveProgress progress, void *user,
                    ArchiveStats *stats, char *msg, size_t msg_size)
{
    memset(stats, 0, sizeof(*stats));
    msg[0] = '\0';
    struct archive *a = archive_read_new();
    if (!a) {
        snprintf(msg, msg_size, "Out of memory");
        return false;
    }
    archive_read_support_format_all(a);
    archive_read_support_filter_all(a);
    if (archive_read_open_filename(a, archive_path, BLOCK) != ARCHIVE_OK) {
        snprintf(msg, msg_size, "Not an archive KaiMods can open (%s)", archive_error_string(a));
        archive_read_free(a);
        return false;
    }
    unsigned char *buffer = malloc(BLOCK);
    bool ok = buffer != NULL;
    if (!ok)
        snprintf(msg, msg_size, "Out of memory");
    struct archive_entry *entry;
    while (ok) {
        int r = archive_read_next_header(a, &entry);
        if (r == ARCHIVE_EOF)
            break;
        if (r < ARCHIVE_WARN) {
            snprintf(msg, msg_size, "The archive is damaged (%s)", archive_error_string(a));
            ok = false;
            break;
        }
        const char *name = archive_entry_pathname_utf8(entry);
        if (!name)
            name = archive_entry_pathname(entry);
        mode_t type = archive_entry_filetype(entry);
        if (type == AE_IFDIR)
            continue;
        char clean[KM_PATH_MAX];
        if (type != AE_IFREG || archive_entry_hardlink(entry) || !name || !cleanName(name, clean, sizeof(clean))) {
            stats->skipped++;
            logLine("archive: left out %s", name ? name : "(no name)");
            continue;
        }
        if (archive_entry_is_encrypted(entry)) {
            snprintf(msg, msg_size, "The archive is password-protected");
            ok = false;
            break;
        }
        if (stats->files >= ARCHIVE_MAX_FILES) {
            snprintf(msg, msg_size, "The archive has more than %d files", ARCHIVE_MAX_FILES);
            ok = false;
            break;
        }
        char out_path[KM_PATH_MAX];
        if (!pathJoin(out_path, sizeof(out_path), dest_dir, clean) || !mkdirsFor(out_path)) {
            snprintf(msg, msg_size, "Can't create a folder for %s", clean);
            ok = false;
            break;
        }
        FILE *out = fopen(out_path, "wb");
        if (!out) {
            snprintf(msg, msg_size, "Can't create %s", pathName(clean));
            ok = false;
            break;
        }
        for (;;) {
            la_ssize_t got = archive_read_data(a, buffer, BLOCK);
            if (got == 0)
                break;
            if (got < 0) {
                snprintf(msg, msg_size, "Unpacking %s failed (%s)", pathName(clean), archive_error_string(a));
                ok = false;
                break;
            }
            if (fwrite(buffer, 1, (size_t)got, out) != (size_t)got) {
                snprintf(msg, msg_size, "Writing %s failed (is the SD card full?)", pathName(clean));
                ok = false;
                break;
            }
            stats->bytes += got;
            if (stats->bytes > ARCHIVE_MAX_BYTES) {
                snprintf(msg, msg_size, "The archive unpacks to more than 16 GB");
                ok = false;
                break;
            }
            if (progress && !progress(clean, stats->bytes, user)) {
                snprintf(msg, msg_size, "Cancelled");
                ok = false;
                break;
            }
        }
        if (fclose(out) != 0 && ok) {
            snprintf(msg, msg_size, "Writing %s failed (is the SD card full?)", pathName(clean));
            ok = false;
        }
        if (ok)
            stats->files++;
    }
    free(buffer);
    archive_read_free(a);
    logLine("archive: %s: %d files, %lld bytes, %d left out%s%s", pathName(archive_path), stats->files, stats->bytes,
            stats->skipped, ok ? "" : ": ", ok ? "" : msg);
    return ok;
}
