// Unpacks mod archives (.zip, .7z, .rar, .tar.*) with libarchive into a
// folder. Untrusted input: every entry's path is checked (no absolute paths,
// no "..", no links), and sizes and counts are limited.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define ARCHIVE_MAX_FILES 60000
#define ARCHIVE_MAX_BYTES (16LL * 1024 * 1024 * 1024)

// Called as bytes are written. Returns false to cancel.
typedef bool (*ArchiveProgress)(const char *entry, long long done, void *user);

typedef struct {
    int files;
    long long bytes;
    int skipped;  // Links, devices and unsafe names that were left out.
} ArchiveStats;

bool archiveIsArchiveName(const char *name);
bool archiveExtract(const char *archive_path, const char *dest_dir, ArchiveProgress progress, void *user,
                    ArchiveStats *stats, char *msg, size_t msg_size);
