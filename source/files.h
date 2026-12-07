// The Files tab's file work: listing a folder, and copying, moving, renaming
// and deleting safely. Platform-free (tests/test_files runs it on the PC).
//
// Safe means: a copy is written under a temporary name, checked byte for byte,
// then renamed, so a failed or cancelled copy leaves nothing half-written; a
// move deletes the original only after its copy checked out; free space is
// checked before writing; and the console's own files (Nintendo/, kaiHEN's
// settings, hbmenu, KaiMods itself) can't be deleted, renamed or written into.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "util.h"

#define FILES_NAME_MAX 256
#define FILES_LIST_MAX 4000
#define FILES_PART ".kmpart"  // A copy still being written.

typedef enum { FILE_FOLDER, FILE_PICTURE, FILE_TEXT, FILE_ARCHIVE, FILE_VIDEO, FILE_OTHER } FileKind;

typedef struct {
    char name[FILES_NAME_MAX];
    long long size;  // -1 for folders.
    FileKind kind;
} FileEntry;

typedef struct {
    FileEntry *items;
    int count;
    bool more;  // There were more than FILES_LIST_MAX.
} FileList;

FileKind filesKind(const char *name, bool folder);

// Lists dir: folders first, then files, each A to Z (case ignored). Leaves
// out "Nintendo" at the SD card's top (the console's own data).
bool filesList(const char *dir, FileList *out);
void filesListFree(FileList *l);

// Why path can't be deleted, renamed, moved or written into ("the console's
// own data"), or NULL if it can.
const char *filesProtected(const char *path);
// The running app's file, kept from deletion too.
void filesSetSelf(const char *path);
// Once KaiMods no longer holds its own file open (its romfs copied out to the
// SD card), a PC may replace that file over the cable: true for that path.
// Files on the console still never deletes it.
void filesSetSelfFree(bool free);
bool filesSelfReplaceable(const char *path);
// Copies the file or folder from to to: only files whose bytes differ are
// written, and what to has that from doesn't is removed.
bool filesMirror(const char *from, const char *to);
// The largest file a drive can hold, if it has a limit (FAT32: 4 GiB - 1).
// Set by places.c; NULL or 0 means no limit.
void filesSetLimitHook(long long (*limit)(const char *path));

// A name a file can be given: not empty, not "." or "..", no / \ : * ? " < > |
// or control characters, and plain ASCII (the console's SD card hides other
// names from listings, so they couldn't be deleted again).
bool filesNameOk(const char *name);

// Free bytes on the drive path is on (-1 if unknown).
long long filesFreeSpace(const char *path);
// Bytes and files in a file or a folder (and everything in it).
long long filesTreeSize(const char *path, int *files);
// True if path is dir itself or inside it.
bool filesInside(const char *path, const char *dir);

typedef struct {
    long long done, total;  // Bytes.
    const char *name;       // The file being copied now.
} FilesProgress;
typedef bool (*FilesProgressFn)(const FilesProgress *p, void *user);  // False cancels.

// Copies a file or a folder into dir under a free name ("name (2)" when name
// is taken: nothing is overwritten). out (may be NULL) gets the copy's path.
bool filesCopy(const char *from, const char *dir, char *out, size_t out_size, FilesProgressFn fn, void *user,
               char *error, size_t error_size);
// Moves a file or folder into dir: a rename on the same drive, else a checked
// copy and then the original is deleted.
bool filesMove(const char *from, const char *dir, char *out, size_t out_size, FilesProgressFn fn, void *user,
               char *error, size_t error_size);
bool filesDelete(const char *path, char *error, size_t error_size);
bool filesRename(const char *path, const char *name, char *error, size_t error_size);
bool filesMakeFolder(const char *dir, const char *name, char *error, size_t error_size);
