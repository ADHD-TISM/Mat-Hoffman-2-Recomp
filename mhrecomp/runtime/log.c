/* The log. Every LOG line goes to stderr (the launchers keep it as mh2.log in the game folder) and to this
 * run's own file, %LOCALAPPDATA%\MatHoffman2Recomp\logs\mh2-<date>-<time>-<pid>.log (MH2_LOG_DIR=<folder>
 * for tests). The newest 10 runs are kept; a crash puts its minidump and a copy of mh2.ini next to the run's
 * log (main.c crash_filter). The user's profile folder is written as %USERPROFILE% in both, so a log can be
 * shared without the user's name. */
#include "rt.h"
#include <windows.h>
#include <stdarg.h>
#include <stdlib.h>

static HANDLE sess = INVALID_HANDLE_VALUE;
static char dir[3 * MAX_PATH], stem[96], shown[3 * MAX_PATH];   /* UTF-8 (utf8.manifest) */
static char prof[3 * MAX_PATH]; static size_t plen;
static SRWLOCK lk = SRWLOCK_INIT;   /* both writes of a line together: mh2.log and the run's file keep one order */

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* keep the newest 9 earlier runs (this one makes 10): their .log, -crash.dmp and -mh2.ini */
static void prune(void) {
    char pat[3 * MAX_PATH + 16]; snprintf(pat, sizeof pat, "%s\\mh2-*.log", dir);
    WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    char *names[512]; int n = 0;
    do {
        size_t l = strlen(fd.cFileName);
        if (n < 512 && l > 4 && !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && (names[n] = _strdup(fd.cFileName))) n++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    qsort(names, (size_t)n, sizeof names[0], by_name);   /* the names start with the date: oldest first */
    for (int i = 0; i < n; i++) {
        if (n - i > 9) {
            char p[3 * MAX_PATH + 128], s[128];
            snprintf(s, sizeof s, "%.*s", (int)(strlen(names[i]) - 4), names[i]);
            snprintf(p, sizeof p, "%s\\%s.log", dir, s); DeleteFileA(p);
            snprintf(p, sizeof p, "%s\\%s-crash.dmp", dir, s); DeleteFileA(p);
            snprintf(p, sizeof p, "%s\\%s-mh2.ini", dir, s); DeleteFileA(p);
        }
        free(names[i]);
    }
}

/* at start-up, before anything is logged */
void log_open(void) {
    const char *e = getenv("MH2_LOG_DIR"), *la = getenv("LOCALAPPDATA"), *up = getenv("USERPROFILE");
    if (up && strlen(up) >= 4 && strlen(up) < sizeof prof) { strcpy(prof, up); plen = strlen(prof); }
    if (e && *e) {
        snprintf(dir, sizeof dir, "%s", e);
        size_t l = strlen(dir); while (l > 3 && (dir[l - 1] == '\\' || dir[l - 1] == '/')) dir[--l] = 0;
        snprintf(shown, sizeof shown, "%s", dir);
    }
    else if (la && *la) {
        char top[3 * MAX_PATH]; snprintf(top, sizeof top, "%s\\MatHoffman2Recomp", la);
        CreateDirectoryA(top, NULL);
        snprintf(dir, sizeof dir, "%s\\logs", top);
        snprintf(shown, sizeof shown, "%%LOCALAPPDATA%%\\MatHoffman2Recomp\\logs");
    } else return;
    CreateDirectoryA(dir, NULL);
    prune();
    SYSTEMTIME t; GetLocalTime(&t);
    snprintf(stem, sizeof stem, "mh2-%04u%02u%02u-%02u%02u%02u-%lu", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
             t.wSecond, GetCurrentProcessId());
    char p[3 * MAX_PATH + 128]; snprintf(p, sizeof p, "%s\\%s.log", dir, stem);
    sess = CreateFileA(p, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                       CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (sess == INVALID_HANDLE_VALUE) dir[0] = 0;   /* no folder: stderr only */
}

const char *log_dir(void) { return sess != INVALID_HANDLE_VALUE ? dir : NULL; }   /* NULL: no session log */
const char *log_dir_shown(void) { return shown; }   /* the folder as a message shows it (no user name) */
const char *log_stem(void) { return stem; }
HANDLE log_handle(void) { return sess; }

/* the user's profile folder (any case) -> %USERPROFILE%; out has room for n + the growth */
static size_t strip(const char *in, size_t n, char *out) {
    size_t o = 0;
    for (size_t i = 0; i < n; ) {
        /* a whole folder name only: C:\Users\Bob must not match in C:\Users\Bobby */
        char nx = i + plen < n ? in[i + plen] : 0;
        if (plen && n - i >= plen && (in[i] | 32) == (prof[0] | 32) && !_strnicmp(in + i, prof, plen) &&
            (!nx || nx == '\\' || nx == '/' || nx == '"' || nx == '\'' || nx == ' ' || nx == ':' || (unsigned char)nx < 32)) {
            memcpy(out + o, "%USERPROFILE%", 13); o += 13; i += plen;
        }
        else out[o++] = in[i++];
    }
    return o;
}

void rt_log(const char *fmt, ...) {
    char b[1024], *p = b;
    va_list ap; va_start(ap, fmt); int n = vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= sizeof b) {
        p = malloc((size_t)n + 1);
        if (!p) { p = b; n = (int)sizeof b - 1; }
        else { va_start(ap, fmt); vsnprintf(p, (size_t)n + 1, fmt, ap); va_end(ap); }
    }
    char sb[2048], *s = sb; size_t len = (size_t)n;
    if (plen) {   /* growth: each match of at least 4 bytes becomes 13 */
        size_t cap = (size_t)n * 4 + 16;
        if (cap > sizeof sb) s = malloc(cap);
        if (s) len = strip(p, (size_t)n, s); else { s = p; }
    } else s = p;
    AcquireSRWLockExclusive(&lk);
    fwrite(s, 1, len, stderr);
    if (sess != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(sess, s, (DWORD)len, &w, NULL); }
    ReleaseSRWLockExclusive(&lk);
    if (s != sb && s != p) free(s);
    if (p != b) free(p);
}
