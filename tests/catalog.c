// Checks GameBanana files for KaiMods' catalog with the app's own converter:
// which of them install for the user's game version with kaiHEN, and why the
// others don't. Runs on the PC (tools/catalog/README.md has the whole chain).
//
//   catalog <jobs folder> <cache folder> <out.tsv> <game folder> <version> <build id>
//   (scratch files in $KMCAT_WORK, or /tmp/kmcat)
//
// <jobs>/index.tsv comes from prepare.py. Each file is unpacked from its
// downloaded copy when there is one (always for code patches), or else laid
// out as empty files from the list of paths GameBanana gives: the converter
// decides from names and folders, except for code patches, whose build ID is
// inside them.
//
// A file is in the catalog only if all of these hold:
//   * the converter finds something kaiHEN can load (romfs files, or code
//     patches for the game's build) and builds a mod from it;
//   * it brings no replacement game code (exefs NSOs, subsdk): kaiHEN ignores
//     main.npdm, so those can't be relied on;
//   * code patches it has include one for the game's build ID (so none get in
//     for a version whose build ID isn't known);
//   * data files are shown to be for this version: one of its folders names
//     it, or it ships the version's own size table, or the file's description
//     names it as the game's version (not the mod's own: "(OLD) v1.0.0" or a
//     lone "v1.0.0" of a mod at version 1.0 don't count) or says "all
//     versions", or the mod's description says in so many words that it works
//     on it ("compatible with all versions", "works on 1.0.0", "1.0.0 -
//     1.2.1"), with no "not" or "except" near the version. Files that would
//     have to be renamed from another version don't count.
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "convert.h"
#include "db.h"
#include "log.h"
#include "mods.h"
#include "unpack.h"
#include "util.h"

// Its scratch folder: KMCAT_WORK, or /tmp/kmcat. Give each run its own to check
// several versions at once.
static char g_work[512] = "/tmp/kmcat";

static bool matchI(const char *text, const char *pattern)
{
    regex_t re;
    if (regcomp(&re, pattern, REG_EXTENDED | REG_ICASE | REG_NOSUB) != 0) {
        fprintf(stderr, "bad pattern: %s\n", pattern);
        exit(1);
    }
    bool m = regexec(&re, text, 0, NULL, 0) == 0;
    regfree(&re);
    return m;
}

// The mod's description says in so many words that it works on this version
// (v is the version with its dots escaped: "1\.0\.0").
static bool textSaysWorks(const char *text, const char *v)
{
    char p[600];
    snprintf(p, sizeof(p), "v?%s[^.!?]{0,60}(not|n't|won't|incompatible|unsupported|broken|crash)", v);
    if (matchI(text, p))
        return false;
    snprintf(p, sizeof(p),
             "(not|n't|won't|incompatible|unsupported|except|but|besides|excluding|other than)[^.!?]{0,60}v?%s", v);
    if (matchI(text, p))
        return false;
    static const char *const all[] = {
        "(compatible|works?|working|support(s|ed)?|tested|made|for)( on| with| for| in)? (all|every|any) "
        "(game |update |game update )?versions?",
        "(all|every|any) (game |update |game update )?versions?( of (the game|totk))? (are |is )?"
        "(supported|compatible|work)",
        "version[- ]independent",
    };
    // "all versions from 1.1.0 to 1.4.3": not this one.
    bool later = matchI(text, "(all|every|any) (game |update )?versions?[^.!?]{0,30}(from|since|after|starting( at| from)?) "
                              "v?1[.][1-9]");
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]) && !later; i++)
        if (matchI(text, all[i]))
            return true;
    snprintf(p, sizeof(p),
             "(compatible( with)?|works?( on| with)?|working( on)?|support(s|ed)?|tested( on)?|made for|for)"
             "( totk| the game| game)?( version| ver\\.?)? v?%s",
             v);
    if (matchI(text, p))
        return true;
    snprintf(p, sizeof(p), "v?%s ?(-|to|through|thru|~|\xE2\x80\x93) ?v?1\\.[0-9]\\.[0-9]", v);
    if (matchI(text, p))
        return true;
    snprintf(p, sizeof(p), "(supported|compatible) (game )?versions?:?[^.!?]{0,40}v?%s", v);
    return matchI(text, p);
}

// A file's description names this version as the game's.
static bool fileNamesVersion(const char *desc, const char *mod_version, bool game_versions)
{
    if (matchI(desc, "(^|[^a-z])old([^a-z]|$)"))
        return false;  // "(OLD) v1.0.0": an old version of the mod.
    if (game_versions || matchI(desc, "(game|update|totk)"))
        return true;
    return !matchI(mod_version, "^v?1(\\.0){1,2}$");  // A mod at 1.0: its own version.
}

static int split(char *line, char **fields, int max)
{
    int n = 0;
    char *p = line;
    while (n < max) {
        fields[n++] = p;
        char *tab = strchr(p, '\t');
        if (!tab)
            break;
        *tab = '\0';
        p = tab + 1;
    }
    return n;
}

static bool layOut(const char *paths_file, const char *root, int *count)
{
    FILE *f = fopen(paths_file, "r");
    if (!f)
        return false;
    char line[2048];
    *count = 0;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        size_t n = strlen(line);
        if (!n || line[n - 1] == '/' || !pathIsSafeRelative(line))
            continue;
        char full[KM_PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", root, line) >= (int)sizeof(full))
            continue;
        if (!mkdirsFor(full))
            continue;
        FILE *out = fopen(full, "wb");
        if (out) {
            fclose(out);
            (*count)++;
        }
    }
    fclose(f);
    return true;
}

typedef struct {
    int romfs, ips, product_mine;
    int packs;  // romfs/Pack/...: actor and other packs, which changed between versions.
    const char *product_tag;
} Count;

static bool countOne(const char *full, const char *rel, long long size, void *user)
{
    (void)full, (void)size;
    Count *c = user;
    if (!strncmp(rel, "romfs/", 6)) {
        c->romfs++;
        if (!strncmp(rel, "romfs/Pack/", 11))
            c->packs++;
        if (strstr(rel, c->product_tag))
            c->product_mine++;
    } else if (!strncmp(rel, "exefs_patches/", 14)) {
        c->ips++;
    }
    return true;
}

static void clean(char *s)
{
    for (; *s; s++)
        if (*s == '\t' || *s == '\n' || *s == '\r')
            *s = ' ';
}

int main(int argc, char **argv)
{
    if (argc < 7) {
        fprintf(stderr, "usage: catalog <jobs> <cache> <out.tsv> <game folder> <version> <build id>\n");
        return 2;
    }
    const char *jobs = argv[1], *cache = argv[2];
    ConvGame game;
    memset(&game, 0, sizeof(game));
    strCopy(game.folder, sizeof(game.folder), argv[4]);
    strCopy(game.version, sizeof(game.version), argv[5]);
    strCopy(game.build_id, sizeof(game.build_id), argv[6]);
    int game_v = convVersionNumber(game.version);
    char product_tag[32], version_re[64];
    snprintf(product_tag, sizeof(product_tag), ".Product.%d.", game_v);
    snprintf(version_re, sizeof(version_re), "%d\\.%d\\.%d", game_v / 100, game_v / 10 % 10, game_v % 10);

    if (getenv("KMCAT_WORK") && getenv("KMCAT_WORK")[0])
        strCopy(g_work, sizeof(g_work), getenv("KMCAT_WORK"));
    char cmd[1200], sd[600];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s' && mkdir -p '%s/sd'", g_work, g_work);
    if (strchr(g_work, '\'') || system(cmd) != 0)
        return 1;
    snprintf(sd, sizeof(sd), "%s/sd", g_work);
    kmSetSdRoot(sd);
    logOpen();
    char index_path[KM_PATH_MAX];
    snprintf(index_path, sizeof(index_path), "%s/index.tsv", jobs);
    FILE *index = fopen(index_path, "r");
    FILE *out = fopen(argv[3], "w");
    if (!index || !out) {
        fprintf(stderr, "can't open %s or %s\n", index_path, argv[3]);
        return 1;
    }
    char *line = NULL;
    size_t cap = 0;
    int total = 0, yes = 0;
    static ConvPlan plan;
    while (getline(&line, &cap, index) > 0) {
        line[strcspn(line, "\r\n")] = '\0';
        char *f[11];
        if (split(line, f, 11) < 11)
            continue;
        const char *file_id = f[1], *archive = f[2], *paths = f[3], *name = f[4], *desc = f[5], *text = f[6];
        const char *parts = strcmp(f[7], "-") ? f[7] : NULL, *skip = strcmp(f[8], "-") ? f[8] : NULL;
        const char *mod_version = f[9];
        bool game_versions = !strcmp(f[10], "1");
        total++;
        char root[KM_PATH_MAX], reason[300] = "", notes[CONV_NOTES_MAX] = "", chosen[600] = "";
        snprintf(root, sizeof(root), "%s/work/%s", g_work, file_id);
        removeTree(root);
        mkdirs(root);
        bool unpacked = false;
        int laid = 0;
        if (strcmp(archive, "-") != 0) {
            char path[KM_PATH_MAX], msg[300];
            snprintf(path, sizeof(path), "%s/%s", cache, archive);
            ArchiveStats stats;
            unpacked = archiveExtract(path, root, NULL, NULL, &stats, msg, sizeof(msg));
            if (!unpacked)
                removeTree(root), mkdirs(root);
        }
        if (!unpacked) {
            char path[KM_PATH_MAX];
            snprintf(path, sizeof(path), "%s/%s", jobs, paths);
            layOut(path, root, &laid);
        }
        char made_for[16] = "";
        Fit fit = dbFit(desc, name, game.version, made_for, sizeof(made_for));
        bool file_says = fit == FIT_ALL || (fit == FIT_EXACT && fileNamesVersion(desc, mod_version, game_versions));
        bool text_says = textSaysWorks(text, version_re);
        Count count = {0, 0, 0, 0, product_tag};
        int options = 0, code_options = 0, exefs_options = 0;
        bool matched = false, built = false, has_code = false;
        if (fit == FIT_NEVER) {
            snprintf(reason, sizeof(reason), "a TotK Mod Manager package");
        } else if (!convAnalyze(root, &game, &plan)) {
            snprintf(reason, sizeof(reason), "couldn't be read");
        } else {
            convPickParts(&plan, parts);
            options = plan.option_count;
            for (int i = 0; i < plan.option_count; i++) {
                const ConvOption *o = &plan.options[i];
                if (!o->selected)
                    continue;
                size_t at = strlen(chosen);
                snprintf(chosen + at, sizeof(chosen) - at, "%s%s", at ? ";" : "", o->name);
                matched |= o->matches_version;
                if (o->kinds & MOD_KIND_EXEFS)
                    exefs_options++;
                if (o->kinds & MOD_KIND_IPS)
                    code_options++;
            }
            has_code = code_options > 0;
            if (!plan.option_count) {
                snprintf(reason, sizeof(reason), "nothing kaiHEN can load%s", plan.skipped_pc ? " (PC files)" : "");
            } else if (!chosen[0]) {
                snprintf(reason, sizeof(reason), "no part fits");
            } else if (exefs_options) {
                snprintf(reason, sizeof(reason), "replaces game code files (exefs), which kaiHEN can't load reliably");
            } else if (has_code && !unpacked) {
                snprintf(reason, sizeof(reason), "code patches not checked (download too big)");
            } else if (has_code && !game.build_id[0]) {
                snprintf(reason, sizeof(reason), "code patches not checked (this version's build isn't known)");
            } else {
                ConvInfo info = {"check", "", "", "", "catalog", made_for, skip, NULL};
                char slug[MOD_SLUG_MAX], msg[300];
                built = convBuild(root, &plan, &game, &info, slug, sizeof(slug), notes, sizeof(notes), msg,
                                  sizeof(msg));
                if (!built) {
                    snprintf(reason, sizeof(reason), "%s", msg);
                } else {
                    char lib[KM_PATH_MAX], base[KM_PATH_MAX];
                    modsLibraryDir(game.folder, lib, sizeof(lib));
                    pathJoin(base, sizeof(base), lib, slug);
                    walkFiles(base, countOne, &count);
                    removeTree(base);
                }
            }
            convPlanFree(&plan);
        }
        bool ok = false;
        if (built) {
            bool proven = file_says || matched || count.product_mine || text_says;
            if (!count.romfs && !count.ips)
                snprintf(reason, sizeof(reason), "nothing kaiHEN can load");
            else if (has_code && !count.ips)
                snprintf(reason, sizeof(reason), "its code patches are for other game versions");
            else if (strstr(notes, "renamed from"))
                snprintf(reason, sizeof(reason), "made for another version (its data would need renaming)");
            else if (count.romfs && fit == FIT_OTHER && !matched && !count.product_mine)
                snprintf(reason, sizeof(reason), "made for %s", made_for);
            else if (count.romfs && !proven)
                snprintf(reason, sizeof(reason), "doesn't say it works on %s", game.version);
            else if (count.packs && !file_says && !matched && !count.product_mine)
                // The author says "all versions", but packs changed after 1.0.0 (mods that do
                // work on it, like Zonai Devices Last Longer, have a file of their own for it).
                snprintf(reason, sizeof(reason), "its packs aren't shown to be for %s (only \"all versions\")",
                         game.version);
            else {
                ok = true;
                snprintf(reason, sizeof(reason), "%s",
                         count.ips && !count.romfs ? "code patch for your build"
                         : matched                 ? "has a part for your version"
                         : count.product_mine      ? "has your version's size table"
                         : fit == FIT_ALL          ? "every version"
                         : file_says               ? "made for your version"
                                                   : "the mod says it works on your version");
            }
        }
        yes += ok;
        clean(reason);
        clean(notes);
        clean(chosen);
        fprintf(out, "%s\t%s\t%s\t%d\t%d\t%s\t%d\t%s\t%s\t%s\n", file_id, ok ? "yes" : "no", reason, count.romfs,
                count.ips, chosen[0] ? chosen : "-", options, made_for[0] ? made_for : "-",
                unpacked ? "unpacked" : laid ? "paths" : "empty", notes[0] ? notes : "-");
        removeTree(root);
        if (total % 50 == 0)
            fprintf(stderr, "%d files checked, %d fit\n", total, yes);
    }
    free(line);
    fclose(index);
    fclose(out);
    logClose();
    printf("%d files checked, %d fit %s %s\n", total, yes, game.folder, game.version);
    return 0;
}
