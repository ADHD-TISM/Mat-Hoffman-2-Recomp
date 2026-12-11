/* Memory card: the IOP side of MCSERV (sid 0x80000400), high-level, over a
 * folder of host files. The game's own EE libmc (SCE 2200, old v1 protocol)
 * runs unchanged; MCMAN/MCSERV/SIO2MAN are not run.
 *
 * Card 1 (port 0) is memcard\mc0\ in the current folder (the disc folder for
 * build\mh2.exe, game\ for the launcher's build): every card directory and
 * file is a host directory and file of the same name. Port 1 reads as empty.
 *
 * Request layouts, from the game's libmc (0x1e5cd0..0x1e7338):
 *   path calls (1044 bytes): [0] port [4] slot [8] flags/mode [12] max entries
 *     [16] EE pointer (GetDir table, SetFileInfo info) [20..] path
 *   handle calls (48 bytes): [0] fd [12] size [16] seek offset [20] origin /
 *     write head count [24] EE buffer [28] EE result area [32..47] write head
 *   GetInfo (48): [4] port [8] slot [12] want format [16] want free [20] want
 *     type [28] EE result area: +0 type, +4 free clusters, +0x90 format
 *   Read's result area: +0 head count +4 tail count (both 0 here: the data is
 *     written straight into the EE buffer)
 * Return value: 4 bytes at the start of the reply.
 * Saves are written aside first, and the card is backed up ("safe saves" below).
 * fn: 1 GetInfo 2 Open 3 Close 4 Seek 5 Read 6 Write 10 Flush 12 ChDir
 *     13 GetDir 14 SetFileInfo 15 Delete 16 Format 17 Unformat, 254 version. */
#include "rt.h"
#include <windows.h>
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#include <time.h>

#define MC_ROOT "memcard"
#define MC_CURDIR_BUF 0x00301d40u       /* the game's libmc copies ChDir's old directory from here */
enum { OK = 0, CHANGED = -1, NOFORMAT = -2, FULL = -3, NOENTRY = -4, DENIED = -5, NOTEMPTY = -6, UPLIMIT = -7 };

int g_log_mc;
static FILE *fds[32];
static char cwd[2][1024] = { "/", "/" };
static int seen[2];

static inline u32 rd(const u8 *b, u32 o) { u32 v; memcpy(&v, b + o, 4); return v; }
static inline void wr(u8 *b, u32 o, u32 v) { memcpy(b + o, &v, 4); }

/* card path (absolute or relative to the card's current directory) -> host path */
static void host_path(int port, const char *p, char *out, size_t n) {
    char full[2048];
    if (p[0] == '/' || p[0] == '\\') snprintf(full, sizeof full, "%s", p);
    else snprintf(full, sizeof full, "%s/%s", cwd[port & 1], p);
    /* resolve . and .. */
    char parts[64][64]; int np = 0;
    for (char *s = full; *s; ) {
        while (*s == '/' || *s == '\\') s++;
        if (!*s) break;
        char *e = s; while (*e && *e != '/' && *e != '\\') e++;
        size_t l = (size_t)(e - s);
        if (l == 1 && s[0] == '.') {}
        else if (l == 2 && s[0] == '.' && s[1] == '.') { if (np) np--; }
        else if (np < 64) { if (l > 63) l = 63; memcpy(parts[np], s, l); parts[np][l] = 0; np++; }
        s = e;
    }
    int k = snprintf(out, n, MC_ROOT "\\mc%d", port & 1);
    for (int i = 0; i < np && k >= 0 && (size_t)k < n; i++) k += snprintf(out + k, n - k, "\\%s", parts[i]);   /* stop once truncated */
}

static void ensure_root(int port) {
    char p[64]; _mkdir(MC_ROOT); snprintf(p, sizeof p, MC_ROOT "\\mc%d", port & 1); _mkdir(p);
}

/* ---- safe saves -----------------------------------------------------------------------
 * The game saves a file by deleting it and writing it again, so a crash in between would
 * lose it. Three things prevent that:
 *   - A file opened to be written is written to memcard\stageN.tmp and takes its card name
 *     at Close, once all of it is on disk. Until then the card keeps the old file.
 *   - A deleted file moves to memcard\undo. It goes for good when the new file of that name
 *     is complete, or 3,600 frames later (a minute). If neither happens (a failed write, or the next
 *     start finds it), it goes back, unless the card has a file of that name again.
 *   - Before the first change of a run the whole card is copied to memcard\backup1 (the
 *     newest of 3). To go back to one, copy what is in it into memcard\mc0.
 * All of these are outside mc0, so the game never sees them. */
#define UNDO_DIR MC_ROOT "\\undo"
#define UNDO_FRAMES 3600
static char fd_path[32][2048];    /* host path of an fd open for writing; "" = read only */
static u8 fd_new[32];             /* that file is not on the card yet */
static u8 fd_dirty[32];           /* a Write put something */
static u8 fd_bad[32];             /* a Write or Flush failed: Close must not keep the new file */
static u8 fd_times[32][16], fd_tflags[32];   /* SetFileInfo's 16 date bytes (flags 1 created, 2 modified), set after Close */
static struct { char path[2048]; u64 at; } undo[64];   /* deleted files that can still come back */

static int mc_locked;             /* mc_lock, below */
static void set_times(const char *hp, const u8 *dt, int create, int modify);
static void stage_path(int k, char *out, size_t n) { snprintf(out, n, MC_ROOT "\\stage%d.tmp", k); }

/* memcard\mc0\DIR\NAME <-> memcard\undo\mc0!DIR!NAME; 0 = a name that cannot be kept that way */
static int undo_path(const char *hp, char *out, size_t n) {
    if (strncmp(hp, MC_ROOT "\\", sizeof MC_ROOT) || strchr(hp, '!')) return 0;
    int k = snprintf(out, n, UNDO_DIR "\\%s", hp + sizeof MC_ROOT);
    if (k < 0 || (size_t)k >= n) return 0;
    for (char *c = out + sizeof UNDO_DIR; *c; c++) if (*c == '\\') *c = '!';
    return 1;
}
static void undo_drop(int i) {    /* the delete stands */
    char u[2100]; if (undo_path(undo[i].path, u, sizeof u)) remove(u);
    undo[i].path[0] = 0;
}
static int undo_find(const char *hp) {
    for (int i = 0; i < 64; i++) if (undo[i].path[0] && !_stricmp(undo[i].path, hp)) return i;
    return -1;
}
/* the file comes back, unless one of that name is on the card again */
static void undo_restore(const char *u, const char *hp) {
    if (MoveFileExA(u, hp, MOVEFILE_WRITE_THROUGH)) LOG("mc: %s was not saved again: the old one is back\n", hp);
    else if (GetFileAttributesA(hp) != INVALID_FILE_ATTRIBUTES && !(GetFileAttributesA(hp) & FILE_ATTRIBUTE_DIRECTORY)) remove(u);
    else LOG("mc: could not put %s back (it is %s)\n", hp, u);
}
static void undo_expire(void) {
    for (int i = 0; i < 64; i++) {
        if (!undo[i].path[0] || g_frame - undo[i].at < UNDO_FRAMES) continue;
        int busy = 0; for (int k = 0; k < 32; k++) if (fds[k] && !_stricmp(fd_path[k], undo[i].path)) busy = 1;
        if (!busy) undo_drop(i);
    }
}
/* Delete of a file: 0, or DENIED */
static int safe_delete(const char *hp) {
    char u[2100]; int i = undo_find(hp);
    if (i >= 0) undo_drop(i);     /* deleted before, and there again: only the newest is kept */
    for (i = 0; i < 64 && undo[i].path[0]; i++) {}
    if (i == 64 || !undo_path(hp, u, sizeof u)) return remove(hp) ? DENIED : OK;
    _mkdir(UNDO_DIR);
    if (!MoveFileExA(hp, u, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return DENIED;
    snprintf(undo[i].path, sizeof undo[i].path, "%s", hp); undo[i].at = g_frame;
    return OK;
}

/* A folder scan with the wide API: _findfirst/_findnext keep a name in 260 bytes, and a host file whose name is longer
 * in the code page (UTF-8 under utf8.manifest: 90 kanji) ended the game (0xc0000409). Names are given in the code page
 * the narrow calls use; one that does not fit, or cannot be written in it exactly (it would name another file), is
 * left out and counted: no PS2 save has one. From WRC. The card's backups do not need a name at all: copy_tree, below. */
typedef struct { HANDLE h; WIN32_FIND_DATAW w; char name[1024]; int dir, skipped; u64 size; } dscan;
static int scan_name(dscan *s) {
    int n; BOOL lossy = FALSE;
    if (GetACP() == CP_UTF8) n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s->w.cFileName, -1, s->name, sizeof s->name, NULL, NULL);
    else n = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, s->w.cFileName, -1, s->name, sizeof s->name, NULL, &lossy);
    s->dir = (s->w.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    s->size = ((u64)s->w.nFileSizeHigh << 32) | s->w.nFileSizeLow;
    if (n > 0 && !lossy) return 1;
    s->skipped++;
    return 0;
}
static int scan_next(dscan *s) {  /* the next entry with a usable name, or 0 at the end */
    while (FindNextFileW(s->h, &s->w)) if (scan_name(s)) return 1;
    return 0;
}
/* The first entry, or 0 for none. Call scan_close either way. */
static int scan_first(dscan *s, const char *dir) {
    char q[2100]; wchar_t wq[2100];
    s->h = INVALID_HANDLE_VALUE; s->skipped = 0;
    if (snprintf(q, sizeof q, "%s\\*", dir) >= (int)sizeof q || !MultiByteToWideChar(CP_ACP, 0, q, -1, wq, 2100)) return 0;
    s->h = FindFirstFileW(wq, &s->w);
    if (s->h == INVALID_HANDLE_VALUE) return 0;
    return scan_name(s) || scan_next(s);
}
static void scan_close(dscan *s) { if (s->h != INVALID_HANDLE_VALUE) FindClose(s->h); }
/* dir\name; 0 = too long */
static int join(char *out, size_t n, const char *dir, const char *name) { int k = snprintf(out, n, "%s\\%s", dir, name); return k >= 0 && (size_t)k < n; }

static int dots(const char *s) { return !strcmp(s, ".") || !strcmp(s, ".."); }
static int there(const char *p) { return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES; }
/* The backups copy and remove whole folders with the wide API only, so every file is taken along whatever its name. */
static int wdots(const wchar_t *s) { return !wcscmp(s, L".") || !wcscmp(s, L".."); }
static int wjoin(wchar_t *out, size_t n, const wchar_t *dir, const wchar_t *name) { return swprintf(out, n, L"%ls\\%ls", dir, name) >= 0; }   /* 0 = too long */
static int real_dir(const WIN32_FIND_DATAW *w) {   /* a folder, and not a link to one */
    return (w->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(w->dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
}
static void remove_tree(const wchar_t *dir) {
    DWORD at = GetFileAttributesW(dir);
    if (at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_REPARSE_POINT)) { RemoveDirectoryW(dir); return; }   /* a link: only the link goes */
    wchar_t p[1100]; WIN32_FIND_DATAW w;
    HANDLE h = wjoin(p, 1100, dir, L"*") ? FindFirstFileW(p, &w) : INVALID_HANDLE_VALUE;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wdots(w.cFileName) || !wjoin(p, 1100, dir, w.cFileName)) continue;
            if (real_dir(&w)) remove_tree(p); else DeleteFileW(p);
        } while (FindNextFileW(h, &w));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}
/* 1 = all of it is copied (links are left out) */
static int copy_tree(const wchar_t *from, const wchar_t *to, int *files) {
    wchar_t a[1100], b[1100]; WIN32_FIND_DATAW w;
    if (!CreateDirectoryW(to, NULL) || !wjoin(a, 1100, from, L"*")) return 0;
    HANDLE h = FindFirstFileW(a, &w);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int ok = 1, more;
    do {
        if (!wdots(w.cFileName)) {
            if (!wjoin(a, 1100, from, w.cFileName) || !wjoin(b, 1100, to, w.cFileName)) ok = 0;
            else if (real_dir(&w)) ok = copy_tree(a, b, files);
            else if (!(w.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { ok = CopyFileW(a, b, TRUE) != 0; ++*files; }
        }
        more = ok && FindNextFileW(h, &w);
    } while (more);
    if (ok && GetLastError() != ERROR_NO_MORE_FILES) ok = 0;   /* the folder could not be read to its end */
    FindClose(h);
    return ok;
}
static void backup_card(void) {   /* before a change to the card: once a run */
    static int done; if (done) return; done = 1;
    int files = 0;
    remove_tree(L"" MC_ROOT "\\backup.new");
    int ok = copy_tree(L"" MC_ROOT "\\mc0", L"" MC_ROOT "\\backup.new", &files);
    if (!ok || !files) {          /* an empty card needs no backup */
        remove_tree(L"" MC_ROOT "\\backup.new");
        if (!ok) LOG("mc: the card could not be backed up (the older backups are kept)\n");
        return;
    }
    /* one step at a time: a step that fails (a file in use) stops it, and the next run tries again */
    static const char *const b[] = { MC_ROOT "\\backup.new", MC_ROOT "\\backup1", MC_ROOT "\\backup2", MC_ROOT "\\backup3" };
    if (there(b[2])) remove_tree(L"" MC_ROOT "\\backup3");   /* a gap (an earlier stop) needs no room made */
    for (int i = 2; i >= 0 && ok; i--) if (there(b[i])) ok = !there(b[i + 1]) && !rename(b[i], b[i + 1]);
    if (!ok) LOG("mc: the card backups could not be moved up (a file in use?): the newest is %s until the next run\n", there(b[0]) ? b[0] : b[1]);
    else LOG("mc: the card is backed up in " MC_ROOT "\\backup1 (%d files)\n", files);
}
/* The card belongs to one running copy of the game: two would mix their stage files up.
 * 0 = another one has it. The lock goes when the process ends, however it ends. */
int mc_claim(void) {
    ensure_root(0);
    HANDLE h = CreateFileA(MC_ROOT "\\lock", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    return h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_SHARING_VIOLATION;   /* h stays open */
}
/* first card call of the run: files a run left in undo go back, left-over stages go */
static void safe_start(void) {
    static int done; if (done) return; done = 1;
    dscan f;
    if (scan_first(&f, UNDO_DIR)) {
        do {
            char u[2100], hp[2100];
            if (f.dir || !strchr(f.name, '!') || !join(u, sizeof u, UNDO_DIR, f.name) || !join(hp, sizeof hp, MC_ROOT, f.name)) continue;
            for (char *c = hp + sizeof MC_ROOT; *c; c++) if (*c == '!') *c = '\\';
            for (char *c = hp + sizeof MC_ROOT; (c = strchr(c, '\\')); c++) { *c = 0; _mkdir(hp); *c = '\\'; }   /* its folder may be gone too */
            undo_restore(u, hp);
        } while (scan_next(&f));
    }
    scan_close(&f);
    if (f.skipped) LOG("mc: %d item(s) in " UNDO_DIR " have a name this Windows cannot use: they stay there\n", f.skipped);
    for (int k = 0; k < 32; k++) { char t[64]; stage_path(k, t, sizeof t); remove(t); }
}

/* Close. 0, or FULL when the data did not reach the disk (the card then keeps what it had) */
static int mc_close(int k) {
    FILE *f = fds[k]; fds[k] = 0;
    if (!fd_path[k][0]) { fclose(f); return OK; }
    char hp[2048], tmp[64]; memcpy(hp, fd_path[k], sizeof hp); fd_path[k][0] = 0; stage_path(k, tmp, sizeof tmp);
    int ok = !fd_bad[k] && !mc_locked && fflush(f) == 0 && !ferror(f), change = fd_new[k] || fd_dirty[k];
    if (ok && change) ok = FlushFileBuffers((HANDLE)_get_osfhandle(_fileno(f))) != 0;
    ok = fclose(f) == 0 && ok;
    int u = undo_find(hp);
    if (ok && !change) { remove(tmp); return OK; }
    if (ok) ok = MoveFileExA(tmp, hp, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (ok) {
        if (u >= 0) undo_drop(u);
        if (fd_tflags[k]) set_times(hp, fd_times[k], fd_tflags[k] & 1, (fd_tflags[k] & 2) && !fd_dirty[k]);   /* written: Close's time stays, as mcman does */
        return OK;
    }
    remove(tmp);
    LOG("mc: %s could not be written (host disk full?), reported as card full\n", hp);
    if (u >= 0) { char up[2100]; if (undo_path(hp, up, sizeof up)) undo_restore(up, hp); undo[u].path[0] = 0; }
    return mc_locked ? DENIED : FULL;
}

static int wild(const char *pat, const char *s) {
    if (!*pat) return !*s;
    if (*pat == '*') return wild(pat + 1, s) || (*s && wild(pat, s + 1));
    if (*s && (*pat == '?' || toupper((u8)*pat) == toupper((u8)*s))) return wild(pat + 1, s + 1);
    return 0;
}

/* one 64-byte sceMcTblGetDir entry, built in a host buffer */
static void put_dt(u8 *a, time_t t) {
    struct tm *g = localtime(&t);
    u8 d[8] = { 0, (u8)g->tm_sec, (u8)g->tm_min, (u8)g->tm_hour, (u8)g->tm_mday, (u8)(g->tm_mon + 1), 0, 0 };
    u16 y = (u16)(g->tm_year + 1900); memcpy(d + 6, &y, 2);
    memcpy(a, d, 8);
}
static void put_entry(u8 *a, const char *name, const struct _stat64 *st, int dir) {
    memset(a, 0, 64);
    put_dt(a, st ? st->st_ctime : time(NULL));
    put_dt(a + 8, st ? st->st_mtime : time(NULL));
    u32 size = dir ? 0 : (u32)(st ? st->st_size : 0); memcpy(a + 16, &size, 4);
    u16 attr = dir ? 0x8427 : 0x8497; memcpy(a + 20, &attr, 2);   /* exists | readable/writable/executable | dir or file */
    for (int i = 0; i < 31 && name[i]; i++) a[32 + i] = (u8)name[i];
}

/* up to maxent entries of a listing into out (maxent * 64 bytes); returns the count */
static int list_dir(int port, const char *path, int maxent, u8 *out) {
    char dirpart[1024], pat[256];
    const char *sl = strrchr(path, '/');
    if (sl) { size_t l = (size_t)(sl - path); memcpy(dirpart, path, l); dirpart[l] = 0; if (!l) strcpy(dirpart, "/"); snprintf(pat, sizeof pat, "%s", sl + 1); }
    else { strcpy(dirpart, cwd[port & 1]); snprintf(pat, sizeof pat, "%s", path); }
    char hd[2048]; host_path(port, dirpart, hd, sizeof hd);
    int n = 0, root = !strcmp(dirpart, "/") || !dirpart[0];
    if (!strpbrk(pat, "*?")) {                    /* a name: the entry itself */
        char hp[2048]; struct _stat64 st;
        snprintf(hp, sizeof hp, "%s\\%s", hd, pat);
        if (_stat64(hp, &st)) return 0;
        if (maxent > 0) put_entry(out, pat, &st, (st.st_mode & _S_IFDIR) != 0);
        return 1;
    }
    if (!root && maxent > n && wild(pat, ".")) put_entry(out + 64 * n++, ".", NULL, 1);
    if (!root && maxent > n && wild(pat, "..")) put_entry(out + 64 * n++, "..", NULL, 1);
    dscan f;
    if (scan_first(&f, hd)) {
        do {
            if (dots(f.name) || !wild(pat, f.name)) continue;
            if (n >= maxent) break;
            char hp[2100]; struct _stat64 st;
            if (!join(hp, sizeof hp, hd, f.name) || _stat64(hp, &st)) continue;
            put_entry(out + 64 * n++, f.name, &st, (st.st_mode & _S_IFDIR) != 0);
        } while (scan_next(&f));
    }
    scan_close(&f);
    return n;
}

/* GetDir. flags != 0 is sceMcGetDir's "next" call: it continues the previous
 * listing of the same path instead of starting again (the old code listed from
 * the start each time, so a game reading a long directory in steps got the
 * first entries again and again). */
static int get_dir(int port, const char *path, int maxent, u32 table, int cont) {
    static char last[1024]; static int done;
    if (!cont || strcmp(last, path)) { snprintf(last, sizeof last, "%s", path); done = 0; }
    if (maxent <= 0) return 0;
    int want = done + maxent;
    u8 *buf = malloc((size_t)want * 64);
    if (!buf) return 0;
    int got = list_dir(port, path, want, buf);
    int n = got > done ? got - done : 0;
    for (int i = 0; i < n * 64; i++) mw8(table + (u32)i, buf[(size_t)done * 64 + (size_t)i]);
    free(buf);
    done += n;
    return n;
}

/* free 1 KB clusters as on a formatted 8 MB card: 8000 when empty, less each
 * file's clusters and each directory's entry clusters (512-byte entries) */
#define MC_CLUSTERS 8000
static int used_clusters(const char *hd, int root) {
    dscan f;
    int n = 0, used = 0;
    if (scan_first(&f, hd)) {
        do {
            if (dots(f.name)) continue;
            n++;
            if (f.dir) { char d[2100]; if (join(d, sizeof d, hd, f.name)) used += used_clusters(d, 0); }
            else { u64 c = (f.size + 1023) / 1024; used += c > MC_CLUSTERS ? MC_CLUSTERS : (int)c; }
            if (used > MC_CLUSTERS) used = MC_CLUSTERS;   /* huge host files: no int overflow */
        } while (scan_next(&f));
    }
    scan_close(&f);
    used += (n + 2 + 1) / 2;                      /* this directory's entries, with . and .. */
    if (root) used -= 1;                          /* the empty root's cluster is part of the 8000 */
    return used;
}
static int free_clusters(int port) {
    char hd[64]; snprintf(hd, sizeof hd, MC_ROOT "\\mc%d", port & 1);
    int f = MC_CLUSTERS - used_clusters(hd, 1);
    return f < 0 ? 0 : f;
}

/* a 64-byte table entry's date (8 bytes: 0, sec, min, hour, day, month, year16) -> FILETIME */
static int get_dt(const u8 *d, FILETIME *ft) {
    SYSTEMTIME t = { 0 }; u16 y; memcpy(&y, d + 6, 2);
    t.wYear = y; t.wMonth = d[5]; t.wDay = d[4]; t.wHour = d[3]; t.wMinute = d[2]; t.wSecond = d[1];
    if (!t.wYear || !t.wMonth || !t.wDay) return 0;
    FILETIME local; if (!SystemTimeToFileTime(&t, &local)) return 0;
    return LocalFileTimeToFileTime(&local, ft);   /* put_dt writes local time */
}
/* dt: a table entry's 16 date bytes (created, then modified) */
static void set_times(const char *hp, const u8 *dt, int create, int modify) {
    FILETIME c, m; int hc = create && get_dt(dt, &c), hm = modify && get_dt(dt + 8, &m);
    if (!hc && !hm) return;
    HANDLE h = CreateFileA(hp, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    SetFileTime(h, hc ? &c : NULL, NULL, hm ? &m : NULL);
    CloseHandle(h);
}

static int mc_open(int port, const char *path, u32 mode) {
    if (port & 1) return NOENTRY;
    char hp[2048]; host_path(port, path, hp, sizeof hp);
    if (mode & 0x40) {                            /* sceMcFileCreateDir */
        struct _stat64 st;
        if (!_stat64(hp, &st)) return NOENTRY;    /* already there: -4, as mcman answers */
        return _mkdir(hp) ? DENIED : OK;
    }
    int k; for (k = 0; k < 32 && fds[k]; k++) {}
    if (k == 32) return UPLIMIT;
    struct _stat64 st; int exists = !_stat64(hp, &st);
    if (exists && (st.st_mode & _S_IFDIR)) return DENIED;
    const char *m;
    if (!exists && !(mode & 0x200)) return NOENTRY;
    if ((mode & 3) == 1) m = "rb";
    else if (mode & 0x400 || !exists) m = (mode & 3) == 3 ? "w+b" : "wb";
    else m = "r+b";
    int wr_mode = (mode & 3) != 1; char tmp[64]; stage_path(k, tmp, sizeof tmp);
    if (wr_mode) {
        for (int j = 0; j < 32; j++) if (fds[j] && !_stricmp(fd_path[j], hp)) return DENIED;   /* mcman refuses a second writer */
        char dir[2048]; struct _stat64 ds; snprintf(dir, sizeof dir, "%s", hp); char *s = strrchr(dir, '\\'); if (s) *s = 0;
        if (_stat64(dir, &ds) || !(ds.st_mode & _S_IFDIR)) return NOENTRY;   /* no such folder: Close could not put the file there */
        if (m[0] == 'r' && !CopyFileA(hp, tmp, FALSE)) return GetLastError() == ERROR_DISK_FULL ? FULL : DENIED;
    }
    FILE *f = fopen(wr_mode ? tmp : hp, m);
    if (!f) {
        int i = wr_mode ? undo_find(hp) : -1; char up[2100];   /* deleted to be saved again, and that cannot start: it comes back */
        if (i >= 0) { if (undo_path(hp, up, sizeof up)) undo_restore(up, hp); undo[i].path[0] = 0; }
        return exists ? DENIED : NOENTRY;
    }
    fds[k] = f;
    snprintf(fd_path[k], sizeof fd_path[k], "%s", wr_mode ? hp : "");
    fd_new[k] = wr_mode && m[0] == 'w'; fd_dirty[k] = fd_bad[k] = fd_tflags[k] = 0;
    return k;
}

static void log_call(u32 fn, const u8 *b, int r) {
    if (!g_log_mc) return;
    if (fn == 2 || (fn >= 12 && fn <= 15)) LOG("mc: fn %u port %u mode %x '%s' -> %d\n", fn, rd(b, 0), rd(b, 8), (const char *)b + 20, r);
    else LOG("mc: fn %u %08x %08x %08x %08x -> %d\n", fn, rd(b, 0), rd(b, 12), rd(b, 16), rd(b, 20), r);
}

/* A save may be going on: the card was being changed in the last 2 seconds of game time. */
static u64 changed_at;
int mc_saving(void) {
    return changed_at && g_frame - changed_at < 120;
}

/* Write protection for the rest of the run (main.c: the MH2_UNLOCK picker loaded a
 * level past the game's eight Session slots, so its result tables may be wrong).
 * Every call that would change the card answers "access denied"; reads still work. */
void mc_lock(const char *why) {
    if (!mc_locked) LOG("mc: card write-protected until the game is closed (%s)\n", why);
    mc_locked = 1;
}

void mc_rpc(u32 fn, u8 *b) {
    int r = 0;
    if (mc_locked && ((fn == 2 && ((rd(b, 8) & 3) != 1 || (rd(b, 8) & 0x640))) || fn == 6 || fn == 14 || fn == 15 || fn == 16 || fn == 17)) {
        static int told;
        if (!told++) LOG("mc: a write to the card was refused (write-protected)\n");
        r = DENIED;
        log_call(fn, b, r);
        wr(b, 0, (u32)r);
        return;
    }
    if (!mc_locked) {
        safe_start(); undo_expire();
        if ((fn == 2 && ((rd(b, 8) & 3) != 1 || (rd(b, 8) & 0x640))) || (fn == 14 && (rd(b, 8) & 0x10)) || fn == 15 || fn == 6) { if (fn != 6) backup_card(); changed_at = g_frame; }
    }
    switch (fn) {
    case 254: wr(b, 0, 0); wr(b, 4, 0x20a); wr(b, 8, 0x20e); return;           /* versions: mcserv 2.10, mcman 2.14 */
    case 1: {                                                                  /* GetInfo */
        int port = (int)rd(b, 4) & 1; u32 res = rd(b, 28);
        if (port == 0) {
            ensure_root(0);
            if (rd(b, 20)) mw32(res, 2);                                       /* PS2 card */
            if (rd(b, 16)) { int fc = free_clusters(0); mw32(res + 4, (u32)fc); if (g_log_mc) LOG("mc: card 1 has %d free clusters\n", fc); }   /* free 1 KB clusters */
            if (rd(b, 12)) mw32(res + 0x90, 1);                                /* formatted */
            r = seen[0] ? OK : CHANGED; seen[0] = 1;
        } else {
            if (rd(b, 20)) mw32(res, 0);
            if (rd(b, 16)) mw32(res + 4, 0);
            if (rd(b, 12)) mw32(res + 0x90, 0);
            r = -10;                                                           /* no card */
        }
        break; }
    case 2: r = mc_open((int)rd(b, 0), (const char *)b + 20, rd(b, 8)); break;
    /* Host write errors (disk full, file locked) are reported as a full card (-3)
       instead of success, so the game shows its save error rather than a
       "successful" save that left a truncated file. */
    case 3: { u32 k = rd(b, 0); r = 0;
        if (k < 32 && fds[k]) { if (fd_path[k][0]) changed_at = g_frame; r = mc_close((int)k); }
        break; }
    case 4: { u32 k = rd(b, 0); if (k >= 32 || !fds[k]) { r = -4; break; }     /* Seek */
        int org = (int)rd(b, 20);
        _fseeki64(fds[k], (s32)rd(b, 16), org == 1 ? SEEK_CUR : org == 2 ? SEEK_END : SEEK_SET);
        r = (int)_ftelli64(fds[k]); break; }
    case 5: { u32 k = rd(b, 0), n = rd(b, 12), dst = rd(b, 24), res = rd(b, 28);   /* Read */
        if (res) { mw32(res, 0); mw32(res + 4, 0); }
        if (k >= 32 || !fds[k]) { r = -4; break; }
        u8 *tmp = malloc(n ? n : 1); size_t got = fread(tmp, 1, n, fds[k]);
        for (size_t i = 0; i < got; i++) mw8(dst + (u32)i, tmp[i]);
        free(tmp); r = (int)got; break; }
    case 6: { u32 k = rd(b, 0), head = rd(b, 20), body = rd(b, 12), src = rd(b, 24);   /* Write */
        if (k >= 32 || !fds[k]) { r = -4; break; }
        if (head > 16) head = 16;
        if (head || (body && src)) fd_dirty[k] = 1;
        size_t put = fwrite(b + 32, 1, head, fds[k]);
        if (body && src) {
            u8 *tmp = malloc(body); for (u32 i = 0; i < body; i++) tmp[i] = mr8(src + i);
            put += fwrite(tmp, 1, body, fds[k]); free(tmp);
        }
        /* flush now: buffered data that cannot be written only fails later, at close */
        if (put < (size_t)head + (src ? body : 0) || fflush(fds[k])) { r = FULL; fd_bad[k] = 1; LOG("mc: write failed (host disk full?), reported as card full\n"); break; }
        r = (int)put; break; }
    case 10: { u32 k = rd(b, 0); r = 0;                                        /* Flush */
        if (k < 32 && fds[k] && fflush(fds[k])) { r = FULL; fd_bad[k] = 1; LOG("mc: flush failed, reported as card full\n"); }
        break; }
    case 12: {                                                                 /* ChDir(port, slot, new, old*) */
        int port = (int)rd(b, 0) & 1; const char *p = (const char *)b + 20;
        if (rd(b, 16)) { const char *c = cwd[port]; u32 i = 0; for (; c[i] && i < 1023; i++) mw8(MC_CURDIR_BUF + i, (u8)c[i]); mw8(MC_CURDIR_BUF + i, 0); }
        if (!p[0]) { r = 0; break; }
        char hp[2048]; struct _stat64 st; host_path(port, p, hp, sizeof hp);
        if (_stat64(hp, &st) || !(st.st_mode & _S_IFDIR)) { r = NOENTRY; break; }
        if (p[0] == '/') snprintf(cwd[port], sizeof cwd[port], "%s", p);
        else { char t[1024]; snprintf(t, sizeof t, "%s/%s", strcmp(cwd[port], "/") ? cwd[port] : "", p); snprintf(cwd[port], sizeof cwd[port], "%s", t); }
        r = 0; break; }
    case 13: r = (rd(b, 0) & 1) ? NOENTRY : get_dir(0, (const char *)b + 20, (int)rd(b, 12), rd(b, 16), rd(b, 8) != 0); break;   /* GetDir; [8] flags: 0 first, 1 next */
    case 14: {   /* SetFileInfo: flags 1 created, 2 modified (host file times), 4 attributes (not kept), 0x10 name */
        int port = (int)rd(b, 0) & 1; u32 flags = rd(b, 8), info = rd(b, 16);
        if ((flags & 3) && info) { char hp[2048]; host_path(port, (const char *)b + 20, hp, sizeof hp);
            u8 dt[16]; for (u32 i = 0; i < 16; i++) dt[i] = mr8(info + i);
            set_times(hp, dt, flags & 1, flags & 2);
            for (int k = 0; k < 32; k++) if (fds[k] && !_stricmp(fd_path[k], hp)) {   /* open for writing: again after its Close */
                if (flags & 1) memcpy(fd_times[k], dt, 8);
                if (flags & 2) memcpy(fd_times[k] + 8, dt + 8, 8);
                fd_tflags[k] |= (u8)(flags & 3);
            }
        }
        if (flags & 0x10 && info) {
            char nn[33]; for (int i = 0; i < 32; i++) nn[i] = (char)mr8(info + 32 + i); nn[32] = 0;
            if (!nn[0] || strpbrk(nn, "/\\:") || !strcmp(nn, ".") || !strcmp(nn, "..")) { r = NOENTRY; break; }   /* the new name must stay a plain file name */
            char from[2048], to[2048]; host_path(port, (const char *)b + 20, from, sizeof from);
            snprintf(to, sizeof to, "%s", from); char *s = strrchr(to, '\\'); if (s) snprintf(s + 1, sizeof to - (size_t)(s + 1 - to), "%s", nn);
            r = rename(from, to) ? NOENTRY : 0;
        } else r = 0;
        break; }
    case 15: {                                                                 /* Delete */
        char hp[2048]; struct _stat64 st; host_path((int)rd(b, 0), (const char *)b + 20, hp, sizeof hp);
        if (_stat64(hp, &st)) r = NOENTRY;
        else if (st.st_mode & _S_IFDIR) r = _rmdir(hp) ? NOTEMPTY : 0;
        else r = safe_delete(hp);
        break; }
    case 16: case 17: r = 0; break;                                            /* Format / Unformat: nothing to do */
    default: LOG("mc: unknown fn %u\n", fn); r = -1; break;
    }
    log_call(fn, b, r);
    wr(b, 0, (u32)r);
}
