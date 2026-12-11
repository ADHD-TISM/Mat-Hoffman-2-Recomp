/* Tests the safe saves of runtime/mc.c (staging, undo of a delete, card backups). Exit 0 = all passed.
 * Run it from an EMPTY folder, never the game folder: it makes its own memcard folder there, and refuses to
 * start if one exists.
 *   clang -Iruntime tools/test_mc.c runtime/mc.c -o test_mc.exe
 * Add the object of runtime/mh2.rc (build/obj/runtime_mh2.rc.o) to test it with the game's UTF-8 code page too.
 * It starts itself again ("test_mc.exe STEP") for the cases where a run ends, or is killed, during a save. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <direct.h>

typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
void mc_rpc(u32 fn, u8 *b);
void mc_lock(const char *why);

/* what mc.c needs from the rest of the runtime: EE memory */
u8 *ee_page[1 << 20];
unsigned long long g_frame;
int mc_claim(void);
void io_write32(u32 a, u32 v) { (void)a; (void)v; }
void io_write16(u32 a, u16 v) { (void)a; (void)v; }
void io_write8(u32 a, u8 v) { (void)a; (void)v; }
u8 io_read8(u32 a) { (void)a; return 0; }

static int failed;
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) failed++; }

static int ret(const u8 *b) { int r; memcpy(&r, b, 4); return r; }
static int path_call(u32 fn, const char *path, u32 mode) {
    u8 b[1044] = { 0 }; memcpy(b + 8, &mode, 4); snprintf((char *)b + 20, 1000, "%s", path);
    mc_rpc(fn, b); return ret(b);
}
static int mc_open(const char *path, u32 mode) { return path_call(2, path, mode); }
static int mc_delete(const char *path) { return path_call(15, path, 0); }
static int mc_close(int fd) { u8 b[48] = { 0 }; memcpy(b, &fd, 4); mc_rpc(3, b); return ret(b); }
static int mc_write(int fd, const char *s) {   /* head bytes only (<= 16): no EE memory needed */
    u8 b[48] = { 0 }; u32 n = (u32)strlen(s); memcpy(b, &fd, 4); memcpy(b + 20, &n, 4); memcpy(b + 32, s, n);
    mc_rpc(6, b); return ret(b);
}
static int save(const char *name, const char *text) {   /* as the game does it: delete, create, write, close */
    mc_delete(name);
    int fd = mc_open(name, 0x202); if (fd < 0) return fd;
    int n = mc_write(fd, text), c = mc_close(fd);
    return n < 0 ? n : c;
}

static int holds(const char *path, const char *text) {
    char t[64] = { 0 }; FILE *f = fopen(path, "rb"); if (!f) return 0;
    size_t n = fread(t, 1, sizeof t - 1, f); fclose(f); t[n] = 0;
    return !strcmp(t, text);
}
static int there_w(const wchar_t *path) { return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES; }
static int there(const char *path) { return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES; }
static int empty(const char *pat) { WIN32_FIND_DATAA d; HANDLE h = FindFirstFileA(pat, &d); if (h == INVALID_HANDLE_VALUE) return 1; FindClose(h); return 0; }
static int step(const char *name) {            /* run "test_mc.exe NAME": a new run of the game */
    char exe[MAX_PATH], cmd[MAX_PATH + 64]; GetModuleFileNameA(NULL, exe, sizeof exe);
    snprintf(cmd, sizeof cmd, "\"%s\" %s", exe, name);
    STARTUPINFOA si = { sizeof si }; PROCESS_INFORMATION pi; DWORD code = 99;
    fflush(stdout);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return 98;
    WaitForSingleObject(pi.hProcess, INFINITE); GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread); return (int)code;
}
static void die(void) { TerminateProcess(GetCurrentProcess(), 7); }

#define MARK "memcard\\test_mc"
#define F "memcard\\mc0\\DIR\\F"
#define F2 "memcard\\mc0\\DIR\\F2"

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1) {
        if (!there(MARK)) return 97;   /* only where the test made the card */
        if (!strcmp(argv[1], "kill-after-delete")) { mc_delete("/DIR/F"); die(); }
        if (!strcmp(argv[1], "kill-in-write")) { mc_delete("/DIR/F"); int fd = mc_open("/DIR/F", 0x202); if (mc_write(fd, "half") != 4) return 8; die(); }
        if (!strcmp(argv[1], "kill-in-overwrite")) { int fd = mc_open("/DIR/F", 0x402); if (mc_write(fd, "half") != 4) return 8; die(); }
        if (!strcmp(argv[1], "kill-after-close")) { if (save("/DIR/F", "newer")) return 8; die(); }
        if (!strcmp(argv[1], "claim")) return mc_claim();
        if (!strcmp(argv[1], "delete-for-good")) {
            mc_delete("/DIR/F"); g_frame = 3599; mc_open("/NOFILE", 1);
            check(!empty("memcard\\undo\\*!*"), "a deleted file is kept for a minute");
            g_frame = 3600; mc_open("/NOFILE", 1);
            check(empty("memcard\\undo\\*!*"), "... and then it is final");
            return failed;
        }
        if (!strcmp(argv[1], "list")) {   /* GetInfo (free space), then a listing with room for 8 entries */
            u8 b[48] = { 0 }; u32 one = 1; memcpy(b + 16, &one, 4); mc_rpc(1, b);
            u8 d[1044] = { 0 }; u32 max = 8; memcpy(d + 12, &max, 4); snprintf((char *)d + 20, 100, "/DIR/*"); mc_rpc(13, d);
            return ret(d);
        }
        if (!strcmp(argv[1], "start")) return mc_open("/NOFILE", 1) == -4 ? 0 : 1;   /* any first card call */
        if (!strcmp(argv[1], "locked")) { mc_lock("test"); mc_open("/NOFILE", 1); return mc_delete("/DIR/F") == -5 ? 0 : 1; }
        if (!strncmp(argv[1], "save=", 5)) return save("/DIR/F", argv[1] + 5) ? 1 : 0;
        return 9;
    }
    if (there("memcard")) { printf("there is a memcard folder here: run this from an empty folder\n"); return 2; }
    _mkdir("memcard"); _mkdir("memcard\\mc0"); { FILE *m = fopen(MARK, "w"); if (m) fclose(m); }

    check(mc_open("/DIR", 0x40) == 0, "mkdir");
    check(save("/DIR/F", "one") == 0 && holds(F, "one"), "a first save");
    check(!there("memcard\\backup1"), "an empty card is not backed up");
    check(save("/DIR/F", "two") == 0 && holds(F, "two"), "delete and save again");
    check(empty("memcard\\stage*") && empty("memcard\\undo\\*!*"), "nothing left over");

    int fd = mc_open("/DIR/F", 0x202);
    mc_write(fd, "TW");
    check(holds(F, "two"), "while a file is written the card keeps the old one");
    check(mc_open("/DIR/F", 2) == -5, "a second writer is refused");
    check(mc_close(fd) == 0 && holds(F, "TWo"), "an overwrite without truncation keeps the rest");
    fd = mc_open("/DIR/F", 0x402); mc_write(fd, "x");
    check(mc_close(fd) == 0 && holds(F, "x"), "an overwrite with truncation");
    fd = mc_open("/DIR/F", 2);
    check(mc_close(fd) == 0 && holds(F, "x"), "opened to write, nothing written");
    fd = mc_open("/DIR/NEW", 0x202);
    check(mc_close(fd) == 0 && there("memcard\\mc0\\DIR\\NEW"), "a new empty file");
    check(mc_open("/NODIR/F", 0x202) == -4, "a file in a folder that is not there");
    check(mc_delete("/DIR/NEW") == 0 && !there("memcard\\mc0\\DIR\\NEW"), "delete");
    check(mc_delete("/DIR/NEW") == -4, "delete of nothing");

    /* the save cannot take its place: a handle without sharing holds the stage file's target */
    save("/DIR/F2", "keep");
    mc_delete("/DIR/F2"); fd = mc_open("/DIR/F2", 0x202); mc_write(fd, "lost");
    _mkdir(F2); HANDLE h = CreateFileA(F2 "\\hold", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);   /* a folder in the way */
    check(mc_close(fd) == -3, "a Close that cannot finish says card full");
    CloseHandle(h); remove(F2 "\\hold"); _rmdir(F2);
    check(empty("memcard\\stage*"), "... and leaves no stage file");
    check(step("start") == 0 && holds(F2, "keep"), "... and the next start brings the old save back");

    save("/DIR/F", "good");
    check(step("kill-after-delete") == 7 && !there(F), "killed after the delete");
    check(step("start") == 0 && holds(F, "good"), "... the next start brings it back");
    check(step("kill-in-write") == 7 && !there(F), "killed while writing the new one");
    check(step("start") == 0 && holds(F, "good") && empty("memcard\\stage*"), "... the next start brings it back");
    check(step("kill-in-overwrite") == 7 && holds(F, "good"), "killed while overwriting");
    check(step("kill-after-close") == 7 && step("start") == 0 && holds(F, "newer"), "killed right after Close: the new one stays");
    check(step("kill-after-delete") == 7 && step("locked") == 0 && !there(F), "write-protected: nothing is put back");
    check(step("start") == 0 && holds(F, "newer"), "... but the next start does");

    step("save=b1"); step("save=b2"); step("save=b3"); step("save=b4");
    check(holds(F, "b4") && holds("memcard\\backup1\\DIR\\F", "b3") && holds("memcard\\backup2\\DIR\\F", "b2") &&
          holds("memcard\\backup3\\DIR\\F", "b1"), "the 3 newest runs are backed up");
    check(!there("memcard\\backup.new"), "no half backup is left");
    _mkdir("memcard\\stage0.tmp"); mc_delete("/DIR/F");
    check(mc_open("/DIR/F", 0x202) < 0 && holds(F, "b4"), "a save that cannot start: the deleted file comes back");
    _rmdir("memcard\\stage0.tmp");
    step("start"); check(holds("memcard\\backup1\\DIR\\F", "b3"), "a run that does not save makes no backup");

    HANDLE held = CreateFileA("memcard\\backup3\\DIR\\F", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    step("save=b5"); CloseHandle(held);
    check(holds(F, "b5") && holds("memcard\\backup1\\DIR\\F", "b3") && holds("memcard\\backup2\\DIR\\F", "b2"), "a backup in use: the save works, the other backups stay");
    step("save=b6");
    check(holds("memcard\\backup1\\DIR\\F", "b5") && holds("memcard\\backup2\\DIR\\F", "b3") && holds("memcard\\backup3\\DIR\\F", "b2"), "... and the next run moves them up");
    _mkdir("outside"); { FILE *m = fopen("outside\\keep", "w"); if (m) fclose(m); }
    rename("memcard\\backup3", "memcard\\b3"); system("mklink /J memcard\\backup3 outside >nul");
    check(there("memcard\\backup3\\keep"), "(the link works)");
    step("save=b7");
    check(there("outside\\keep") && holds("memcard\\backup1\\DIR\\F", "b6"), "a backup folder that is a link: what it points to stays");

    /* a host file whose name takes more than 260 bytes in UTF-8 (90 letters of 3 bytes): it ended the game. A second
     * one, which sorts before the saves, must not end a scan early. The card calls see them only if the code page has
     * their letters; the backups take them along always. */
    wchar_t odd[2][96], wp[200], wu[200];
    for (int o = 0; o < 2; o++) { int n = 0; if (o) odd[o][n++] = 'A'; while (n < 90) odd[o][n++] = 0x6f22; odd[o][n] = 0; }
    char mb[400]; BOOL lossy = FALSE;
    int utf8 = GetACP() == CP_UTF8;
    int seen = WideCharToMultiByte(CP_ACP, utf8 ? 0 : WC_NO_BEST_FIT_CHARS, odd[0], -1, mb, sizeof mb, NULL, utf8 ? NULL : &lossy) > 0 && !lossy;
    int before = step("list");
    for (int o = 0; o < 2; o++) {
        swprintf(wp, 200, L"memcard\\mc0\\DIR\\%ls", odd[o]);
        HANDLE w = CreateFileW(wp, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
        check(w != INVALID_HANDLE_VALUE, "(a file with a long name in other letters is made)"); CloseHandle(w);
    }
    check(before > 2 && before < 7 && step("list") == before + 2 * seen, seen ? "the card with them is listed" : "the card with them is listed without them (letters not in the code page)");
    check(step("save=b8") == 0 && holds(F, "b8") && holds("memcard\\backup1\\DIR\\F", "b7") && holds("memcard\\backup1\\DIR\\F2", "keep"), "a save and a backup with them");
    for (int o = 0; o < 2; o++) { swprintf(wp, 200, L"memcard\\backup1\\DIR\\%ls", odd[o]); check(there_w(wp), "the backup has every file, whatever its name"); }
    for (int i = 0; i < 4; i++) { char s[16]; snprintf(s, sizeof s, "save=c%d", i); step(s); }
    check(holds("memcard\\backup1\\DIR\\F", "c2") && holds("memcard\\backup3\\DIR\\F", "c0") && !there("memcard\\backup.new"), "backups that hold them are removed in turn");
    swprintf(wu, 200, L"memcard\\undo\\mc0!DIR!%ls", odd[0]); swprintf(wp, 200, L"memcard\\mc0\\DIR\\%ls", odd[0]);
    _mkdir("memcard\\undo");
    check(MoveFileW(wp, wu) && step("start") == 0 && there_w(wp) == seen, seen ? "a deleted one comes back" : "a deleted one stays aside (letters not in the code page)");
    DeleteFileW(wp); DeleteFileW(wu); swprintf(wp, 200, L"memcard\\mc0\\DIR\\%ls", odd[1]); DeleteFileW(wp);

    HANDLE busy = CreateFileA(F2, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);   /* cannot be copied */
    step("save=d0"); CloseHandle(busy);
    check(busy != INVALID_HANDLE_VALUE && holds(F, "d0") && holds("memcard\\backup1\\DIR\\F", "c2") && holds("memcard\\backup2\\DIR\\F", "c1") && holds("memcard\\backup3\\DIR\\F", "c0"),
          "a card that cannot be read whole: the save works, no backup is replaced");

    step("save=b7");
    check(step("claim") == 1, "a run takes the card");
    check(mc_claim() == 1 && step("claim") == 0, "a second run at the same time cannot");
    fd = mc_open("/DIR/F", 0x402); mc_write(fd, "late"); mc_lock("test");
    check(mc_close(fd) != 0 && holds(F, "b7"), "write-protected while a file is open: the card keeps the old one");
    if (failed) { printf("%d FAILED\n", failed); return 1; }
    return step("delete-for-good") == 0 ? (printf("all passed\n"), 0) : 1;
}
