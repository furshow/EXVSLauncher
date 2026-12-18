// Linux build: the part of the Win32 API the launcher uses, written on POSIX, so main.cpp and the feature
// headers compile unchanged. Only what the launcher calls is here, with the behaviour it relies on:
//   - paths: wide strings with '\' or '/' separators; looked up case-insensitively (Windows names on a
//     case-sensitive disk), so "Server\Server.exe" finds server/Server.exe
//   - INI files: GetPrivateProfileString / WritePrivateProfileString semantics (case-insensitive sections and
//     keys, the file's own line endings kept, a key deleted with a NULL value)
//   - processes: the game runs under Wine/Proton. CreateProcessW starts a Windows program (.exe/.bat) through the
//     runner the launcher picks (plat_runner, main.cpp) and a Linux program directly; the process list (Toolhelp)
//     names a Wine process by its Windows exe, as Task Manager would
//   - WinHTTP: the requests are made by the curl program (no TLS library to bundle), all in memory
//   - BCrypt SHA-1 / SHA-256 / random, the MachineGuid registry value (= /etc/machine-id)
//   - GetAdaptersAddresses from getifaddrs (Wine names its adapters after the Linux interfaces, so the names
//     the launcher writes to config.ini are the ones the game sees)
// Text: CP_ACP and CP_UTF8 are both UTF-8 here; wchar_t is UTF-32.
#pragma once
#ifndef _WIN32

#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/random.h>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fnmatch.h>
#include <strings.h>
#include <wctype.h>
#include <wchar.h>
#include <errno.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>
#include <map>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <thread>
#include <algorithm>
#include <functional>

// ---------------------------------------------------------------------------------------------- types
typedef uint32_t DWORD; typedef int BOOL; typedef uint8_t BYTE; typedef uint16_t WORD; typedef unsigned int UINT;
typedef uint32_t ULONG; typedef int32_t LONG; typedef int64_t LONGLONG; typedef uint64_t ULONGLONG; typedef int16_t SHORT;
typedef unsigned char UCHAR, *PUCHAR; typedef void *HANDLE, *HWND, *HINSTANCE, *HMODULE, *HKEY, *HICON, *HMONITOR, *HDC, *HRSRC, *HGLOBAL;
typedef intptr_t INT_PTR, LPARAM, LRESULT; typedef uintptr_t UINT_PTR, DWORD_PTR, WPARAM; typedef int32_t HRESULT;
typedef DWORD *LPDWORD; typedef wchar_t WCHAR; typedef const wchar_t *LPCWSTR; typedef wchar_t *LPWSTR; typedef uint16_t LANGID;
typedef int SOCKET;
#define WINAPI
#define CALLBACK
#define TRUE 1
#define FALSE 0
#define MAX_PATH 4096
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define INVALID_FILE_ATTRIBUTES 0xFFFFFFFFu
#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
#define closesocket close
#define CP_ACP 0
#define CP_UTF8 65001
#define S_OK 0
#define SUCCEEDED(h) ((HRESULT)(h) >= 0)
#define FAILED(h) ((HRESULT)(h) < 0)
#define HIWORD(x) ((WORD)(((DWORD_PTR)(x) >> 16) & 0xFFFF))
#define LOWORD(x) ((WORD)((DWORD_PTR)(x) & 0xFFFF))
#define MAKEINTRESOURCEW(i) ((const wchar_t *)(uintptr_t)(i))
#define ERROR_SUCCESS 0
#define NO_ERROR 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_ACCESS_DENIED 5
#define ERROR_ALREADY_EXISTS 183
#define ERROR_BUFFER_OVERFLOW 111
#define ERROR_CANCELLED 1223
#define STILL_ACTIVE 259
#define INFINITE 0xFFFFFFFFu
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 258
#define WAIT_FAILED 0xFFFFFFFFu
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_NORMAL 0x80
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define FILE_SHARE_DELETE 4
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define FILE_BEGIN 0
#define MOVEFILE_REPLACE_EXISTING 1
#define MOVEFILE_WRITE_THROUGH 8
#define CREATE_NEW_CONSOLE 0x10
#define CREATE_NO_WINDOW 0x08000000
#define SYNCHRONIZE 0x00100000
#define PROCESS_TERMINATE 1
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#define TH32CS_SNAPPROCESS 2
#define SW_SHOWNORMAL 1
#define SW_HIDE 0
#define SHGFI_EXETYPE 0x2000
#define GetFileExInfoStandard 0
#define HKEY_LOCAL_MACHINE ((HKEY)(uintptr_t)0x80000002)
#define HKEY_CURRENT_USER ((HKEY)(uintptr_t)0x80000001)
#define KEY_READ 0x20019
#define KEY_WOW64_64KEY 0x100
#define REG_SZ 1
#define RRF_RT_REG_SZ 2
#define WM_CLOSE 0x10
#define COINIT_APARTMENTTHREADED 2
#define COINIT_DISABLE_OLE1DDE 4

struct LARGE_INTEGER { LONGLONG QuadPart; };
struct FILETIME { DWORD dwLowDateTime, dwHighDateTime; };
struct SYSTEMTIME { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; };
struct RECT { LONG left, top, right, bottom; };
struct WIN32_FILE_ATTRIBUTE_DATA { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime; DWORD nFileSizeHigh, nFileSizeLow; };
struct WIN32_FIND_DATAW { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime; DWORD nFileSizeHigh, nFileSizeLow; wchar_t cFileName[MAX_PATH]; };
struct PROCESSENTRY32W { DWORD dwSize, cntUsage, th32ProcessID; wchar_t szExeFile[MAX_PATH]; };
struct STARTUPINFOW { DWORD cb; };
struct PROCESS_INFORMATION { HANDLE hProcess, hThread; DWORD dwProcessId, dwThreadId; };
struct SECURITY_ATTRIBUTES { DWORD nLength; void *lpSecurityDescriptor; BOOL bInheritHandle; };

// ---------------------------------------------------------------------------------------------- errors, time
static thread_local DWORD g_plat_err = 0;
static inline DWORD GetLastError() { return g_plat_err; }
static inline void SetLastError(DWORD e) { g_plat_err = e; }
static inline void plat_errno() { g_plat_err = errno == ENOENT || errno == ENOTDIR ? ERROR_FILE_NOT_FOUND : errno == EEXIST ? ERROR_ALREADY_EXISTS : errno == EACCES || errno == EPERM ? ERROR_ACCESS_DENIED : (DWORD)errno + 10000; }
static inline void Sleep(DWORD ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static inline ULONGLONG GetTickCount64() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (ULONGLONG)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static inline DWORD GetTickCount() { return (DWORD)GetTickCount64(); }
static inline void GetLocalTime(SYSTEMTIME *s) {
    timeval tv; gettimeofday(&tv, NULL); tm t; localtime_r(&tv.tv_sec, &t);
    *s = { (WORD)(t.tm_year + 1900), (WORD)(t.tm_mon + 1), (WORD)t.tm_wday, (WORD)t.tm_mday, (WORD)t.tm_hour, (WORD)t.tm_min, (WORD)t.tm_sec, (WORD)(tv.tv_usec / 1000) };
}
static inline DWORD GetCurrentProcessId() { return (DWORD)getpid(); }
static inline HRESULT CoInitializeEx(void *, DWORD) { return S_OK; }
static inline void CoUninitialize() {}
static inline HMODULE GetModuleHandleW(const wchar_t *) { return NULL; }

// ---------------------------------------------------------------------------------------------- text
static std::string plat_utf8(const wchar_t *w, size_t n) {
    std::string s; s.reserve(n);
    for (size_t i = 0; i < n; i++) {
        uint32_t c = (uint32_t)w[i];
        if (c < 0x80) s += (char)c;
        else if (c < 0x800) { s += (char)(0xC0 | c >> 6); s += (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { s += (char)(0xE0 | c >> 12); s += (char)(0x80 | (c >> 6 & 63)); s += (char)(0x80 | (c & 63)); }
        else { s += (char)(0xF0 | c >> 18); s += (char)(0x80 | (c >> 12 & 63)); s += (char)(0x80 | (c >> 6 & 63)); s += (char)(0x80 | (c & 63)); }
    }
    return s;
}
static std::string plat_utf8(const wchar_t *w) { return w ? plat_utf8(w, wcslen(w)) : std::string(); }
static std::string plat_utf8(const std::wstring &w) { return plat_utf8(w.data(), w.size()); }
#define ERROR_WINHTTP_SECURE_FAILURE 12175
#define ERROR_WINHTTP_TIMEOUT 12002
#define ERROR_WINHTTP_CANNOT_CONNECT 12029
#define ERROR_WINHTTP_NAME_NOT_RESOLVED 12007
static std::wstring plat_wide(const char *s, size_t n) {
    std::wstring w; w.reserve(n);
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        uint32_t cp; int extra;
        if (c < 0x80) { cp = c; extra = 0; } else if ((c & 0xE0) == 0xC0) { cp = c & 31; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 15; extra = 2; } else if ((c & 0xF8) == 0xF0) { cp = c & 7; extra = 3; }
        else { w += (wchar_t)0xFFFD; i++; continue; }
        if (i + extra >= n + (extra ? 0 : 1) && extra) { w += (wchar_t)0xFFFD; break; }
        bool bad = false;
        for (int k = 1; k <= extra; k++) { unsigned char d = (unsigned char)s[i + k]; if ((d & 0xC0) != 0x80) { bad = true; break; } cp = cp << 6 | (d & 63); }
        if (bad) { w += (wchar_t)0xFFFD; i++; continue; }
        w += (wchar_t)cp; i += extra + 1;
    }
    return w;
}
static std::wstring plat_wide(const char *s) { return s ? plat_wide(s, strlen(s)) : std::wstring(); }
static inline int MultiByteToWideChar(UINT, DWORD, const char *s, int n, wchar_t *out, int cap) {
    std::wstring w = plat_wide(s, n < 0 ? strlen(s) + 1 : (size_t)n);
    if (!out || !cap) return (int)w.size();
    int m = std::min((int)w.size(), cap); wmemcpy(out, w.data(), m); return m;
}
static inline int WideCharToMultiByte(UINT, DWORD, const wchar_t *w, int n, char *out, int cap, const char *, BOOL *) {
    std::string s = plat_utf8(w, n < 0 ? wcslen(w) + 1 : (size_t)n);
    if (!out || !cap) return (int)s.size();
    int m = std::min((int)s.size(), cap); memcpy(out, s.data(), m); return m;
}
static inline int _stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
static inline int _wcsicmp(const wchar_t *a, const wchar_t *b) { return wcscasecmp(a, b); }
static inline int _wcsnicmp(const wchar_t *a, const wchar_t *b, size_t n) { return wcsncasecmp(a, b, n); }

// ---------------------------------------------------------------------------------------------- paths
// "\" -> "/", then each missing part looked up without case (the last one may not exist yet: it's kept as given)
static std::string plat_path(const std::string &in) {
    std::string p = in;
    for (auto &c : p) if (c == '\\') c = '/';
    std::string q; for (char c : p) { if (c == '/' && !q.empty() && q.back() == '/') continue; q += c; }
    p = q;
    struct stat st;
    if (p.empty() || lstat(p.c_str(), &st) == 0) return p;
    std::string out = p[0] == '/' ? "/" : "";
    size_t i = p[0] == '/' ? 1 : 0;
    while (i <= p.size()) {
        size_t j = p.find('/', i); if (j == std::string::npos) j = p.size();
        std::string part = p.substr(i, j - i);
        if (!part.empty()) {
            std::string cand = out + part;
            if (lstat(cand.c_str(), &st) != 0) {
                if (DIR *d = opendir(out.empty() ? "." : out.c_str())) {
                    while (dirent *e = readdir(d)) if (strcasecmp(e->d_name, part.c_str()) == 0) { cand = out + e->d_name; break; }
                    closedir(d);
                }
            }
            out = cand;
            if (j < p.size()) out += "/";
        }
        i = j + 1;
    }
    return out;
}
static std::string plat_path(const wchar_t *w) { return plat_path(plat_utf8(w)); }
static std::string plat_path(const std::wstring &w) { return plat_path(plat_utf8(w.c_str())); }

static inline FILE *_wfopen(const wchar_t *p, const wchar_t *mode) { FILE *f = fopen(plat_path(p).c_str(), plat_utf8(mode).c_str()); if (!f) plat_errno(); return f; }
static inline FILETIME plat_ft(time_t t) { ULONGLONG v = ((ULONGLONG)t + 11644473600ull) * 10000000ull; return { (DWORD)v, (DWORD)(v >> 32) }; }
static inline DWORD GetFileAttributesW(const wchar_t *p) {
    struct stat st; if (stat(plat_path(p).c_str(), &st) != 0) { plat_errno(); return INVALID_FILE_ATTRIBUTES; }
    return S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
}
static inline BOOL GetFileAttributesExW(const wchar_t *p, int, void *out) {
    struct stat st; if (stat(plat_path(p).c_str(), &st) != 0) { plat_errno(); return FALSE; }
    auto *a = (WIN32_FILE_ATTRIBUTE_DATA *)out;
    a->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    a->ftCreationTime = a->ftLastAccessTime = a->ftLastWriteTime = plat_ft(st.st_mtime);
    a->nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32); a->nFileSizeLow = (DWORD)st.st_size;
    return TRUE;
}
static inline BOOL CreateDirectoryW(const wchar_t *p, void *) { if (mkdir(plat_path(p).c_str(), 0755) == 0) return TRUE; plat_errno(); return FALSE; }
static inline BOOL DeleteFileW(const wchar_t *p) { if (unlink(plat_path(p).c_str()) == 0) return TRUE; plat_errno(); return FALSE; }
static bool plat_copy(const std::string &src, const std::string &dst) {
    int in = open(src.c_str(), O_RDONLY); if (in < 0) { plat_errno(); return false; }
    struct stat st; fstat(in, &st);
    std::string tmp = dst + ".copytmp";
    int out = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, st.st_mode & 0777);
    if (out < 0) { plat_errno(); close(in); return false; }
    char buf[65536]; ssize_t n; bool ok = true;
    while ((n = read(in, buf, sizeof buf)) > 0) if (write(out, buf, n) != n) { ok = false; break; }
    if (n < 0) ok = false;
    close(in); ok = close(out) == 0 && ok;
    if (!ok || rename(tmp.c_str(), dst.c_str()) != 0) { plat_errno(); unlink(tmp.c_str()); return false; }
    return true;
}
static inline BOOL CopyFileW(const wchar_t *src, const wchar_t *dst, BOOL fail_if_exists) {
    std::string d = plat_path(dst); struct stat st;
    if (fail_if_exists && stat(d.c_str(), &st) == 0) { g_plat_err = ERROR_ALREADY_EXISTS; return FALSE; }
    return plat_copy(plat_path(src), d);
}
static inline BOOL MoveFileExW(const wchar_t *src, const wchar_t *dst, DWORD flags) {
    std::string s = plat_path(src), d = plat_path(dst); struct stat st;
    if (!(flags & MOVEFILE_REPLACE_EXISTING) && stat(d.c_str(), &st) == 0) { g_plat_err = ERROR_ALREADY_EXISTS; return FALSE; }
    if (rename(s.c_str(), d.c_str()) == 0) return TRUE;
    if (errno == EXDEV && plat_copy(s, d)) { unlink(s.c_str()); return TRUE; }
    plat_errno(); return FALSE;
}
static inline BOOL MoveFileW(const wchar_t *src, const wchar_t *dst) { return MoveFileExW(src, dst, 0); }

// ---------------------------------------------------------------------------------------------- handles
struct PlatHandle {
    int kind = 0;   // 1 file, 2 process, 3 event, 4 directory listing, 5 process list
    FILE *f = nullptr;
    pid_t pid = 0; bool child = false, reaped = false; int status = 0;
    std::mutex m; std::condition_variable cv; bool signaled = false, manual = true;
    std::vector<WIN32_FIND_DATAW> found; std::vector<PROCESSENTRY32W> procs; size_t pos = 0;
};
static inline BOOL CloseHandle(HANDLE h);
static inline HANDLE CreateFileW(const wchar_t *p, DWORD access, DWORD, void *, DWORD disp, DWORD, HANDLE) {
    const char *mode = disp == CREATE_ALWAYS ? ((access & GENERIC_READ) ? "w+b" : "wb") : ((access & GENERIC_WRITE) ? "r+b" : "rb");
    FILE *f = fopen(plat_path(p).c_str(), mode);
    if (!f) { plat_errno(); return INVALID_HANDLE_VALUE; }
    auto *h = new PlatHandle; h->kind = 1; h->f = f; return h;
}
static inline BOOL ReadFile(HANDLE h, void *buf, DWORD n, DWORD *got, void *) {
    auto *p = (PlatHandle *)h; size_t r = fread(buf, 1, n, p->f); if (got) *got = (DWORD)r; return r == n || !ferror(p->f);
}
static inline BOOL WriteFile(HANDLE h, const void *buf, DWORD n, DWORD *put, void *) {
    auto *p = (PlatHandle *)h; size_t w = fwrite(buf, 1, n, p->f); if (put) *put = (DWORD)w; return w == n;
}
static inline DWORD SetFilePointer(HANDLE h, LONG d, LONG *, DWORD) { auto *p = (PlatHandle *)h; fseek(p->f, d, SEEK_SET); return (DWORD)ftell(p->f); }
static inline BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER *sz) { auto *p = (PlatHandle *)h; struct stat st; if (fstat(fileno(p->f), &st) != 0) return FALSE; sz->QuadPart = st.st_size; return TRUE; }
static inline BOOL FlushFileBuffers(HANDLE h) { auto *p = (PlatHandle *)h; return fflush(p->f) == 0 && fsync(fileno(p->f)) == 0; }

static inline HANDLE CreateEventW(void *, BOOL manual, BOOL initial, const wchar_t *) {
    auto *h = new PlatHandle; h->kind = 3; h->manual = manual; h->signaled = initial; return h;
}
static inline BOOL SetEvent(HANDLE h) { auto *p = (PlatHandle *)h; if (!p) return FALSE; { std::lock_guard<std::mutex> l(p->m); p->signaled = true; } p->cv.notify_all(); return TRUE; }
static inline BOOL ResetEvent(HANDLE h) { auto *p = (PlatHandle *)h; if (!p) return FALSE; std::lock_guard<std::mutex> l(p->m); p->signaled = false; return TRUE; }

static bool plat_proc_done(PlatHandle *p, bool block) {
    if (p->reaped) return true;
    if (p->child) {
        int st = 0; pid_t r = waitpid(p->pid, &st, block ? 0 : WNOHANG);
        if (r == p->pid || (r < 0 && errno == ECHILD)) { p->reaped = true; p->status = WIFEXITED(st) ? WEXITSTATUS(st) : 1; return true; }
        return false;
    }
    if (kill(p->pid, 0) != 0 && errno == ESRCH) { p->reaped = true; return true; }
    char path[64]; snprintf(path, sizeof path, "/proc/%d/stat", (int)p->pid);
    if (FILE *f = fopen(path, "r")) { int pid; char comm[256], state = 0; int n = fscanf(f, "%d %255s %c", &pid, comm, &state); fclose(f); if (n == 3 && state == 'Z') { p->reaped = true; return true; } }
    return false;
}
static inline DWORD WaitForSingleObject(HANDLE h, DWORD ms) {
    auto *p = (PlatHandle *)h;
    if (!p || p == INVALID_HANDLE_VALUE) return WAIT_FAILED;
    if (p->kind == 3) {
        std::unique_lock<std::mutex> l(p->m);
        auto ok = [p] { return p->signaled; };
        bool got = ms == INFINITE ? (p->cv.wait(l, ok), true) : p->cv.wait_for(l, std::chrono::milliseconds(ms), ok);
        if (!got) return WAIT_TIMEOUT;
        if (!p->manual) p->signaled = false;
        return WAIT_OBJECT_0;
    }
    if (p->kind == 2) {
        if (ms == INFINITE && p->child) { plat_proc_done(p, true); return WAIT_OBJECT_0; }
        for (ULONGLONG t0 = GetTickCount64();;) {
            if (plat_proc_done(p, false)) return WAIT_OBJECT_0;
            if (ms != INFINITE && GetTickCount64() - t0 >= ms) return WAIT_TIMEOUT;
            Sleep(20);
        }
    }
    return WAIT_FAILED;
}
static inline BOOL GetExitCodeProcess(HANDLE h, DWORD *code) {
    auto *p = (PlatHandle *)h; *code = plat_proc_done(p, false) ? (DWORD)p->status : STILL_ACTIVE; return TRUE;
}
static inline BOOL TerminateProcess(HANDLE h, UINT) {
    auto *p = (PlatHandle *)h; if (!p || p->kind != 2) return FALSE;
    return kill(p->pid, SIGKILL) == 0;
}
static inline HANDLE OpenProcess(DWORD, BOOL, DWORD pid) {
    if (kill((pid_t)pid, 0) != 0 && errno == ESRCH) return NULL;
    auto *h = new PlatHandle; h->kind = 2; h->pid = (pid_t)pid; return h;
}
static inline BOOL CloseHandle(HANDLE h) {
    auto *p = (PlatHandle *)h;
    if (!p || p == INVALID_HANDLE_VALUE) return FALSE;
    if (p->kind == 1 && p->f) fclose(p->f);
    if (p->kind == 2 && p->child && !p->reaped) {   // nobody waits for it: reap it when it ends (no zombie)
        pid_t pid = p->pid; std::thread([pid] { int st; waitpid(pid, &st, 0); }).detach();
    }
    if (p->kind == 3) return TRUE;   // events live as long as the program (static ones are shared)
    delete p; return TRUE;
}

// ---------------------------------------------------------------------------------------------- directory listing
static inline BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW *fd) {
    auto *p = (PlatHandle *)h; if (p->pos >= p->found.size()) return FALSE; *fd = p->found[p->pos++]; return TRUE;
}
static inline HANDLE FindFirstFileW(const wchar_t *pattern, WIN32_FIND_DATAW *fd) {
    std::string full = plat_utf8(pattern); for (auto &c : full) if (c == '\\') c = '/';
    size_t s = full.find_last_of('/');
    std::string dir = s == std::string::npos ? "." : plat_path(full.substr(0, s)), pat = s == std::string::npos ? full : full.substr(s + 1);
    DIR *d = opendir(dir.c_str());
    if (!d) { plat_errno(); return INVALID_HANDLE_VALUE; }
    auto *h = new PlatHandle; h->kind = 4;
    while (dirent *e = readdir(d)) {
        if (fnmatch(pat.c_str(), e->d_name, FNM_CASEFOLD) != 0 && !(pat == "*.*")) continue;
        WIN32_FIND_DATAW f = {}; struct stat st;
        if (stat((dir + "/" + e->d_name).c_str(), &st) == 0) {
            f.dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
            f.ftCreationTime = f.ftLastAccessTime = f.ftLastWriteTime = plat_ft(st.st_mtime);
            f.nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32); f.nFileSizeLow = (DWORD)st.st_size;
        }
        std::wstring n = plat_wide(e->d_name); wcsncpy(f.cFileName, n.c_str(), MAX_PATH - 1);
        h->found.push_back(f);
    }
    closedir(d);
    if (h->found.empty()) { delete h; g_plat_err = ERROR_FILE_NOT_FOUND; return INVALID_HANDLE_VALUE; }
    FindNextFileW(h, fd);
    return h;
}
static inline BOOL FindClose(HANDLE h) { delete (PlatHandle *)h; return TRUE; }

// ---------------------------------------------------------------------------------------------- INI files
// Same rules as Windows: [section] and key= without case, the value trimmed, one pair of quotes around it dropped.
struct PlatIniLine { std::string text; };
static std::mutex g_plat_ini_mx;
static bool plat_read_all(const std::string &p, std::string &out) {
    FILE *f = fopen(p.c_str(), "rb"); if (!f) return false;
    out.clear(); char buf[65536]; size_t n; while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    fclose(f); return true;
}
static std::string plat_trim(const std::string &s) { size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n"); return a == std::string::npos ? "" : s.substr(a, b - a + 1); }
static std::vector<std::string> plat_lines(const std::string &t) {
    std::vector<std::string> v; size_t p = 0;
    while (p < t.size()) { size_t e = t.find('\n', p); if (e == std::string::npos) e = t.size(); else e++; v.push_back(t.substr(p, e - p)); p = e; }
    return v;
}
static bool plat_is_section(const std::string &line, std::string *name) {
    std::string t = plat_trim(line);
    if (t.size() < 2 || t[0] != '[') return false;
    size_t e = t.find(']'); if (e == std::string::npos) return false;
    if (name) *name = plat_trim(t.substr(1, e - 1));
    return true;
}
static bool plat_key_of(const std::string &line, std::string &key, std::string &val) {
    std::string t = plat_trim(line);
    if (t.empty() || t[0] == ';' || t[0] == '#' || t[0] == '[') return false;
    size_t eq = t.find('='); if (eq == std::string::npos) return false;
    key = plat_trim(t.substr(0, eq)); val = plat_trim(t.substr(eq + 1));
    return true;
}
static bool plat_ini_get(const std::string &file, const std::string &sec, const std::string &key, std::string &out) {
    std::lock_guard<std::mutex> l(g_plat_ini_mx);
    std::string t; if (!plat_read_all(file, t)) return false;
    if (t.size() >= 3 && (unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB && (unsigned char)t[2] == 0xBF) t.erase(0, 3);
    bool in = false; std::string name, k, v;
    for (auto &line : plat_lines(t)) {
        if (plat_is_section(line, &name)) { in = strcasecmp(name.c_str(), sec.c_str()) == 0; continue; }
        if (in && plat_key_of(line, k, v) && strcasecmp(k.c_str(), key.c_str()) == 0) {
            if (v.size() >= 2 && ((v.front() == '"' && v.back() == '"') || (v.front() == '\'' && v.back() == '\''))) v = v.substr(1, v.size() - 2);
            out = v; return true;
        }
    }
    return false;
}
// val NULL = delete the key; key NULL = delete the section
static bool plat_ini_set(const std::string &file, const std::string &sec, const char *key, const char *val) {
    std::lock_guard<std::mutex> l(g_plat_ini_mx);
    std::string t; bool had = plat_read_all(file, t);
    if (!had && (!key || !val)) return true;
    std::string bom;
    if (t.size() >= 3 && (unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB && (unsigned char)t[2] == 0xBF) { bom = t.substr(0, 3); t.erase(0, 3); }
    const std::string nl = t.empty() || t.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    auto lines = plat_lines(t);
    if (!lines.empty() && lines.back().back() != '\n') lines.back() += nl;
    std::vector<std::string> out; bool in = false, done = false, sec_seen = false; std::string name, k, v;
    int last_in_sec = -1;
    for (auto &line : lines) {
        if (plat_is_section(line, &name)) {
            if (in && !done && key && val) {   // end of our section without the key: add it after its last entry
                out.insert(out.begin() + (last_in_sec + 1), std::string(key) + "=" + val + nl); done = true;
            }
            in = strcasecmp(name.c_str(), sec.c_str()) == 0;
            if (in) sec_seen = true;
            if (in && !key) continue;   // dropping the whole section
            out.push_back(line); if (in) last_in_sec = (int)out.size() - 1;
            continue;
        }
        if (in && !key) continue;
        if (in && plat_key_of(line, k, v) && strcasecmp(k.c_str(), key) == 0) {
            if (!done && val) out.push_back(std::string(key) + "=" + val + nl);
            done = true; if (!out.empty()) last_in_sec = (int)out.size() - 1;
            continue;
        }
        out.push_back(line);
        if (in && !plat_trim(line).empty()) last_in_sec = (int)out.size() - 1;
    }
    if (in && !done && key && val) out.insert(out.begin() + (last_in_sec + 1), std::string(key) + "=" + val + nl), done = true;
    if (!sec_seen && key && val) out.push_back("[" + sec + "]" + nl + key + "=" + val + nl);
    std::string res = bom; for (auto &x : out) res += x;
    if (had && res == bom + t) return true;
    std::string tmp = file + ".initmp";
    FILE *f = fopen(tmp.c_str(), "wb"); if (!f) { plat_errno(); return false; }
    bool ok = fwrite(res.data(), 1, res.size(), f) == res.size(); ok = fclose(f) == 0 && ok;
    struct stat st; if (had && stat(file.c_str(), &st) == 0) chmod(tmp.c_str(), st.st_mode & 0777);
    if (!ok || rename(tmp.c_str(), file.c_str()) != 0) { plat_errno(); unlink(tmp.c_str()); return false; }
    return true;
}
static inline DWORD GetPrivateProfileStringW(const wchar_t *sec, const wchar_t *key, const wchar_t *def, wchar_t *buf, DWORD size, const wchar_t *file) {
    std::string v;
    std::wstring w = plat_ini_get(plat_path(file), plat_utf8(sec), plat_utf8(key), v) ? plat_wide(v.c_str()) : std::wstring(def ? def : L"");
    if (!size) return 0;
    size_t n = std::min((size_t)size - 1, w.size()); wmemcpy(buf, w.data(), n); buf[n] = 0;
    return (DWORD)n;
}
static inline UINT GetPrivateProfileIntW(const wchar_t *sec, const wchar_t *key, int def, const wchar_t *file) {
    std::string v; if (!plat_ini_get(plat_path(file), plat_utf8(sec), plat_utf8(key), v) || v.empty()) return (UINT)def;
    char *e = NULL; long n = strtol(v.c_str(), &e, 10); return e == v.c_str() ? 0 : (UINT)n;
}
static inline BOOL WritePrivateProfileStringA(const char *sec, const char *key, const char *val, const char *file) {
    return plat_ini_set(plat_path(std::string(file)), sec, key, val);
}
static inline BOOL WritePrivateProfileStringW(const wchar_t *sec, const wchar_t *key, const wchar_t *val, const wchar_t *file) {
    std::string k = plat_utf8(key), v = plat_utf8(val);
    return plat_ini_set(plat_path(file), plat_utf8(sec), key ? k.c_str() : NULL, val ? v.c_str() : NULL);
}

// ---------------------------------------------------------------------------------------------- environment
static inline DWORD GetEnvironmentVariableW(const wchar_t *name, wchar_t *buf, DWORD size) {
    const char *v = getenv(plat_utf8(name).c_str()); if (!v) return 0;
    std::wstring w = plat_wide(v);
    if (!buf || size <= w.size()) return (DWORD)w.size() + 1;
    wmemcpy(buf, w.c_str(), w.size() + 1); return (DWORD)w.size();
}
static std::string plat_self_exe() {
    if (const char *ai = getenv("APPIMAGE")) return ai;   // an AppImage: the file the user has, not its mount
    char b[MAX_PATH]; ssize_t n = readlink("/proc/self/exe", b, sizeof b - 1); if (n <= 0) return "";
    b[n] = 0; return b;
}
static inline DWORD GetModuleFileNameW(HMODULE, wchar_t *buf, DWORD size) {
    std::wstring w = plat_wide(plat_self_exe().c_str()); size_t n = std::min((size_t)size - 1, w.size());
    wmemcpy(buf, w.data(), n); buf[n] = 0; return (DWORD)n;
}
static inline UINT GetSystemDirectoryW(wchar_t *buf, UINT size) { if (size) buf[0] = 0; return 0; }

// ---------------------------------------------------------------------------------------------- registry
// Only the value serialclaim.h reads: the machine id
struct PlatKey { int dummy; };
static inline LONG RegOpenKeyExW(HKEY, const wchar_t *sub, DWORD, DWORD, HKEY *out) {
    if (!sub || wcscasecmp(sub, L"SOFTWARE\\Microsoft\\Cryptography") != 0) return ERROR_FILE_NOT_FOUND;
    *out = (HKEY) new PlatKey(); return ERROR_SUCCESS;
}
static inline LONG RegQueryValueExW(HKEY, const wchar_t *name, DWORD *, DWORD *type, BYTE *data, DWORD *size) {
    if (!name || wcscasecmp(name, L"MachineGuid") != 0) return ERROR_FILE_NOT_FOUND;
    std::string id;
    for (const char *p : { "/etc/machine-id", "/var/lib/dbus/machine-id" }) if (plat_read_all(p, id) && !plat_trim(id).empty()) break;
    id = plat_trim(id); if (id.empty()) return ERROR_FILE_NOT_FOUND;
    std::wstring w = plat_wide(id.c_str());
    DWORD need = (DWORD)((w.size() + 1) * sizeof(wchar_t));
    if (*size < need) return ERROR_BUFFER_OVERFLOW;
    memcpy(data, w.c_str(), need); *size = need; if (type) *type = REG_SZ;
    return ERROR_SUCCESS;
}
static inline LONG RegGetValueW(HKEY, const wchar_t *, const wchar_t *, DWORD, DWORD *, void *, DWORD *) { return ERROR_FILE_NOT_FOUND; }
static inline LONG RegCloseKey(HKEY k) { delete (PlatKey *)k; return ERROR_SUCCESS; }

// ---------------------------------------------------------------------------------------------- hashes
struct PlatHash {
    int alg = 0;   // 1 SHA-1, 2 SHA-256
    uint32_t h[8]; uint64_t len = 0; unsigned char blk[64]; size_t n = 0;
};
typedef void *BCRYPT_ALG_HANDLE; typedef void *BCRYPT_HASH_HANDLE; typedef int32_t NTSTATUS;
#define BCRYPT_SHA256_ALGORITHM L"SHA256"
#define BCRYPT_SHA1_ALGORITHM L"SHA1"
#define BCRYPT_USE_SYSTEM_PREFERRED_RNG 2
static inline uint32_t plat_rol(uint32_t x, int n) { return x << n | x >> (32 - n); }
static inline uint32_t plat_ror(uint32_t x, int n) { return x >> n | x << (32 - n); }
static void plat_hash_block(PlatHash *s, const unsigned char *b) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)b[i * 4] << 24 | b[i * 4 + 1] << 16 | b[i * 4 + 2] << 8 | b[i * 4 + 3];
    if (s->alg == 1) {
        for (int i = 16; i < 80; i++) w[i] = plat_rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = s->h[0], bb = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) { f = (bb & c) | (~bb & d); k = 0x5A827999; } else if (i < 40) { f = bb ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (bb & c) | (bb & d) | (c & d); k = 0x8F1BBCDC; } else { f = bb ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t t = plat_rol(a, 5) + f + e + k + w[i]; e = d; d = c; c = plat_rol(bb, 30); bb = a; a = t;
        }
        s->h[0] += a; s->h[1] += bb; s->h[2] += c; s->h[3] += d; s->h[4] += e;
        return;
    }
    static const uint32_t K[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,
        0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,
        0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,
        0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = plat_ror(w[i - 15], 7) ^ plat_ror(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = plat_ror(w[i - 2], 17) ^ plat_ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = s->h[0], bb = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = plat_ror(e, 6) ^ plat_ror(e, 11) ^ plat_ror(e, 25), ch = (e & f) ^ (~e & g), t1 = h + S1 + ch + K[i] + w[i];
        uint32_t S0 = plat_ror(a, 2) ^ plat_ror(a, 13) ^ plat_ror(a, 22), mj = (a & bb) ^ (a & c) ^ (bb & c), t2 = S0 + mj;
        h = g; g = f; f = e; e = d + t1; d = c; c = bb; bb = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += bb; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
static inline NTSTATUS BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE *alg, const wchar_t *id, const wchar_t *, ULONG) {
    int a = wcscmp(id, L"SHA1") == 0 ? 1 : wcscmp(id, L"SHA256") == 0 ? 2 : 0;
    if (!a) return -1;
    *alg = (BCRYPT_ALG_HANDLE)(uintptr_t)a; return 0;
}
static inline NTSTATUS BCryptCloseAlgorithmProvider(BCRYPT_ALG_HANDLE, ULONG) { return 0; }
static inline NTSTATUS BCryptCreateHash(BCRYPT_ALG_HANDLE alg, BCRYPT_HASH_HANDLE *out, void *, ULONG, void *, ULONG, ULONG) {
    auto *s = new PlatHash; s->alg = (int)(uintptr_t)alg;
    static const uint32_t i1[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    static const uint32_t i2[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(s->h, s->alg == 1 ? i1 : i2, s->alg == 1 ? 20 : 32);
    *out = s; return 0;
}
static inline NTSTATUS BCryptHashData(BCRYPT_HASH_HANDLE h, PUCHAR d, ULONG n, ULONG) {
    auto *s = (PlatHash *)h; s->len += n;
    while (n) { size_t k = std::min((size_t)n, 64 - s->n); memcpy(s->blk + s->n, d, k); s->n += k; d += k; n -= (ULONG)k; if (s->n == 64) { plat_hash_block(s, s->blk); s->n = 0; } }
    return 0;
}
static inline NTSTATUS BCryptFinishHash(BCRYPT_HASH_HANDLE h, PUCHAR out, ULONG n, ULONG) {
    auto *s = (PlatHash *)h; uint64_t bits = s->len * 8;
    unsigned char pad = 0x80; BCryptHashData(h, &pad, 1, 0); unsigned char z = 0;
    while (s->n != 56) BCryptHashData(h, &z, 1, 0);
    unsigned char lb[8]; for (int i = 0; i < 8; i++) lb[i] = (unsigned char)(bits >> (56 - 8 * i));
    BCryptHashData(h, lb, 8, 0);
    int words = s->alg == 1 ? 5 : 8;
    for (int i = 0; i < words && (ULONG)(i * 4) < n; i++) for (int k = 0; k < 4; k++) out[i * 4 + k] = (unsigned char)(s->h[i] >> (24 - 8 * k));
    return 0;
}
static inline NTSTATUS BCryptDestroyHash(BCRYPT_HASH_HANDLE h) { delete (PlatHash *)h; return 0; }
static inline NTSTATUS BCryptGenRandom(void *, PUCHAR buf, ULONG n, ULONG) {
    for (ULONG got = 0; got < n;) { ssize_t r = getrandom(buf + got, n - got, 0); if (r <= 0) return -1; got += (ULONG)r; }
    return 0;
}

// ---------------------------------------------------------------------------------------------- network adapters
#define AF_UNSPEC_ 0
#define GAA_FLAG_SKIP_ANYCAST 2
#define GAA_FLAG_SKIP_MULTICAST 4
#define GAA_FLAG_SKIP_DNS_SERVER 8
#define IF_TYPE_SOFTWARE_LOOPBACK 24
#define IF_TYPE_ETHERNET_CSMACD 6
enum { IfOperStatusUp = 1, IfOperStatusDown = 2 };
struct SOCKET_ADDRESS { sockaddr *lpSockaddr; int iSockaddrLength; };
struct IP_ADAPTER_UNICAST_ADDRESS { IP_ADAPTER_UNICAST_ADDRESS *Next; SOCKET_ADDRESS Address; UCHAR OnLinkPrefixLength; };
struct IP_ADAPTER_ADDRESSES { IP_ADAPTER_ADDRESSES *Next; DWORD IfIndex; wchar_t *FriendlyName; DWORD IfType; int OperStatus; IP_ADAPTER_UNICAST_ADDRESS *FirstUnicastAddress; };
// Fills buf with the IPv4 adapters (structures, names and addresses all inside buf, like Windows)
static inline ULONG GetAdaptersAddresses(ULONG, ULONG, void *, IP_ADAPTER_ADDRESSES *buf, ULONG *size) {
    ifaddrs *ifa = NULL;
    if (getifaddrs(&ifa) != 0) return ERROR_FILE_NOT_FOUND;
    struct Ad { std::string name; unsigned idx = 0; bool loop = false, up = false; std::vector<std::pair<sockaddr_in, int>> addrs; };
    std::vector<Ad> ads;
    for (ifaddrs *p = ifa; p; p = p->ifa_next) {
        if (!p->ifa_name) continue;
        auto it = std::find_if(ads.begin(), ads.end(), [&](const Ad &a) { return a.name == p->ifa_name; });
        if (it == ads.end()) { ads.push_back({}); it = ads.end() - 1; it->name = p->ifa_name; it->idx = if_nametoindex(p->ifa_name); }
        it->loop = (p->ifa_flags & IFF_LOOPBACK) != 0; it->up = (p->ifa_flags & IFF_UP) && (p->ifa_flags & IFF_RUNNING);
        if (p->ifa_addr && p->ifa_addr->sa_family == AF_INET) {
            int prefix = 0;
            if (p->ifa_netmask) { uint32_t m = ntohl(((sockaddr_in *)p->ifa_netmask)->sin_addr.s_addr); while (m & 0x80000000u) { prefix++; m <<= 1; } }
            it->addrs.push_back({ *(sockaddr_in *)p->ifa_addr, prefix });
        }
    }
    freeifaddrs(ifa);
    ads.erase(std::remove_if(ads.begin(), ads.end(), [](const Ad &a) { return a.addrs.empty(); }), ads.end());
    std::stable_partition(ads.begin(), ads.end(), [](const Ad &a) { return !a.loop; });   // loopback last, like Windows
    size_t need = 0;
    for (auto &a : ads) need += sizeof(IP_ADAPTER_ADDRESSES) + (a.name.size() + 1) * sizeof(wchar_t) + 8 + a.addrs.size() * (sizeof(IP_ADAPTER_UNICAST_ADDRESS) + sizeof(sockaddr_in) + 8);
    if (!buf || *size < need) { *size = (ULONG)need + 64; return ERROR_BUFFER_OVERFLOW; }
    char *p = (char *)buf; IP_ADAPTER_ADDRESSES *prev = NULL;
    auto take = [&](size_t n) { char *r = p; p += (n + 7) & ~(size_t)7; return r; };
    for (auto &a : ads) {
        auto *x = (IP_ADAPTER_ADDRESSES *)take(sizeof(IP_ADAPTER_ADDRESSES)); memset(x, 0, sizeof *x);
        std::wstring w = plat_wide(a.name.c_str());
        x->FriendlyName = (wchar_t *)take((w.size() + 1) * sizeof(wchar_t)); wmemcpy(x->FriendlyName, w.c_str(), w.size() + 1);
        x->IfIndex = a.idx; x->IfType = a.loop ? IF_TYPE_SOFTWARE_LOOPBACK : IF_TYPE_ETHERNET_CSMACD; x->OperStatus = a.up ? IfOperStatusUp : IfOperStatusDown;
        IP_ADAPTER_UNICAST_ADDRESS *up = NULL;
        for (auto &ad : a.addrs) {
            auto *u = (IP_ADAPTER_UNICAST_ADDRESS *)take(sizeof(IP_ADAPTER_UNICAST_ADDRESS)); memset(u, 0, sizeof *u);
            auto *sa = (sockaddr_in *)take(sizeof(sockaddr_in)); *sa = ad.first;
            u->Address.lpSockaddr = (sockaddr *)sa; u->Address.iSockaddrLength = sizeof(sockaddr_in); u->OnLinkPrefixLength = (UCHAR)ad.second;
            if (up) up->Next = u; else x->FirstUnicastAddress = u;
            up = u;
        }
        if (prev) prev->Next = x;
        prev = x;
    }
    if (ads.empty()) return ERROR_FILE_NOT_FOUND;
    return NO_ERROR;
}
// the adapter of the route to dest (asks the kernel with an unconnected UDP socket: nothing is sent)
static inline DWORD GetBestInterface(uint32_t dest, DWORD *idx) {
    int s = socket(AF_INET, SOCK_DGRAM, 0); if (s < 0) return ERROR_FILE_NOT_FOUND;
    sockaddr_in d{}; d.sin_family = AF_INET; d.sin_port = htons(53); d.sin_addr.s_addr = dest;
    sockaddr_in me{}; socklen_t n = sizeof me;
    bool ok = connect(s, (sockaddr *)&d, sizeof d) == 0 && getsockname(s, (sockaddr *)&me, &n) == 0;
    close(s);
    if (!ok) return ERROR_FILE_NOT_FOUND;
    ifaddrs *ifa = NULL; if (getifaddrs(&ifa) != 0) return ERROR_FILE_NOT_FOUND;
    DWORD found = 0;
    for (ifaddrs *p = ifa; p; p = p->ifa_next)
        if (p->ifa_addr && p->ifa_addr->sa_family == AF_INET && ((sockaddr_in *)p->ifa_addr)->sin_addr.s_addr == me.sin_addr.s_addr) { found = if_nametoindex(p->ifa_name); break; }
    freeifaddrs(ifa);
    if (!found) return ERROR_FILE_NOT_FOUND;
    *idx = found; return NO_ERROR;
}
// Winsock-style calls: int lengths, SO_RCVTIMEO / SO_SNDTIMEO in milliseconds
static inline int getsockname(int s, sockaddr *a, int *n) { socklen_t l = (socklen_t)*n; int r = ::getsockname(s, a, &l); *n = (int)l; return r; }
static inline int recvfrom(int s, char *b, int n, int f, sockaddr *a, int *al) { socklen_t l = (socklen_t)*al; int r = (int)::recvfrom(s, b, n, f, a, &l); *al = (int)l; return r; }
static inline int plat_setsockopt(int s, int lvl, int name, const void *v, socklen_t n) {
    if (lvl == SOL_SOCKET && (name == SO_RCVTIMEO || name == SO_SNDTIMEO) && n == sizeof(DWORD)) {
        DWORD ms = *(const DWORD *)v; timeval tv = { (time_t)(ms / 1000), (suseconds_t)((ms % 1000) * 1000) };
        return ::setsockopt(s, lvl, name, &tv, sizeof tv);
    }
    return ::setsockopt(s, lvl, name, v, n);
}
#define setsockopt plat_setsockopt
struct WSADATA { int dummy; };
static inline int WSAStartup(WORD, WSADATA *) { return 0; }
static inline int WSACleanup() { return 0; }
#define MAKEWORD(a, b) ((WORD)(((BYTE)(a)) | ((WORD)((BYTE)(b))) << 8))

// ---------------------------------------------------------------------------------------------- processes
// Implemented in main.cpp (Linux part): how a Windows program is run (Wine, Proton or a custom command).
// argv: the full command; env: extra NAME=value; console: CREATE_NEW_CONSOLE was asked (show its output).
static void plat_runner(const std::string &exe, const std::vector<std::string> &args, bool console, std::vector<std::string> &argv, std::vector<std::string> &env);
static std::string plat_runner_log();   // where Wine's output goes ("" = nowhere)

static bool plat_is_windows_program(const std::string &p) {
    std::string l = p; for (auto &c : l) c = (char)tolower((unsigned char)c);
    auto ends = [&](const char *x) { size_t n = strlen(x); return l.size() >= n && l.compare(l.size() - n, n, x) == 0; };
    return ends(".exe") || ends(".bat") || ends(".cmd") || ends(".com");
}
// Windows command line -> arguments (CommandLineToArgvW rules)
static std::vector<std::string> plat_split_cmdline(const std::string &c) {
    std::vector<std::string> out; size_t i = 0;
    while (i < c.size()) {
        while (i < c.size() && (c[i] == ' ' || c[i] == '\t')) i++;
        if (i >= c.size()) break;
        std::string a; bool q = false;
        for (; i < c.size(); i++) {
            if (c[i] == '\\') { size_t n = 0; while (i < c.size() && c[i] == '\\') { n++; i++; }
                if (i < c.size() && c[i] == '"') { a.append(n / 2, '\\'); if (n % 2) { a += '"'; continue; } i--; continue; }
                a.append(n, '\\'); i--; continue; }
            if (c[i] == '"') { if (q && i + 1 < c.size() && c[i + 1] == '"') { a += '"'; i++; continue; } q = !q; continue; }
            if (!q && (c[i] == ' ' || c[i] == '\t')) break;
            a += c[i];
        }
        out.push_back(a);
    }
    return out;
}
// starts argv (env added) in cwd, detached in its own session, output appended to log ("" = /dev/null)
static pid_t plat_spawn(const std::vector<std::string> &argv, const std::vector<std::string> &env, const std::string &cwd, const std::string &log) {
    if (argv.empty()) return -1;
    std::vector<char *> av; for (auto &a : argv) av.push_back((char *)a.c_str()); av.push_back(NULL);
    std::vector<std::string> envs;
    extern char **environ;
    for (char **e = environ; *e; e++) {
        std::string kv = *e, k = kv.substr(0, kv.find('='));
        bool over = false; for (auto &x : env) if (x.compare(0, k.size() + 1, k + "=") == 0) over = true;
        if (!over) envs.push_back(kv);
    }
    for (auto &x : env) envs.push_back(x);
    std::vector<char *> ev; for (auto &e : envs) ev.push_back((char *)e.c_str()); ev.push_back(NULL);
    std::string out = log.empty() ? "/dev/null" : log;
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        if (!cwd.empty() && chdir(cwd.c_str()) != 0) _exit(127);
        int nul = open("/dev/null", O_RDONLY); if (nul >= 0) { dup2(nul, 0); close(nul); }
        int o = open(out.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644); if (o >= 0) { dup2(o, 1); dup2(o, 2); close(o); }
        for (int fd = 3; fd < 1024; fd++) close(fd);
        execvpe(av[0], av.data(), ev.data());
        _exit(127);
    }
    if (pid < 0) plat_errno();
    return pid;
}
static inline BOOL CreateProcessW(const wchar_t *app, wchar_t *cmdline, void *, void *, BOOL, DWORD flags, void *, const wchar_t *cwd, STARTUPINFOW *, PROCESS_INFORMATION *pi) {
    std::vector<std::string> args = plat_split_cmdline(plat_utf8(cmdline));
    std::string exe = app ? plat_utf8(app) : (args.empty() ? "" : args[0]);
    if (exe.empty()) { g_plat_err = ERROR_FILE_NOT_FOUND; return FALSE; }
    if (!args.empty()) args.erase(args.begin());
    std::string unix_exe = plat_path(exe);
    std::vector<std::string> argv, env;
    std::string log;
    if (plat_is_windows_program(unix_exe)) { plat_runner(unix_exe, args, (flags & CREATE_NEW_CONSOLE) != 0, argv, env); log = plat_runner_log(); }
    else { argv.push_back(unix_exe); for (auto &a : args) argv.push_back(a); }
    pid_t pid = plat_spawn(argv, env, cwd ? plat_path(cwd) : "", log);
    if (pid <= 0) return FALSE;
    auto *h = new PlatHandle; h->kind = 2; h->pid = pid; h->child = true;
    pi->hProcess = h; pi->hThread = NULL; pi->dwProcessId = (DWORD)pid; pi->dwThreadId = 0;
    return TRUE;
}
// "open" a URL, a folder or a file with the desktop's default program
static inline HINSTANCE ShellExecuteW(HWND, const wchar_t *, const wchar_t *file, const wchar_t *, const wchar_t *, int) {
    std::string f = plat_utf8(file);
    if (f.find("://") == std::string::npos) f = plat_path(f);
    pid_t pid = plat_spawn({ "xdg-open", f }, {}, "", "");
    if (pid > 0) std::thread([pid] { int st; waitpid(pid, &st, 0); }).detach();
    return (HINSTANCE)(intptr_t)(pid > 0 ? 42 : 2);
}
// PE header: 'PE' + subsystem version for a GUI program, 'PE' alone for a console one, 0 for anything else
static inline DWORD_PTR SHGetFileInfoW(const wchar_t *path, DWORD, void *, UINT, UINT) {
    std::string d; FILE *f = fopen(plat_path(path).c_str(), "rb"); if (!f) return 0;
    unsigned char h[1024] = {}; size_t n = fread(h, 1, sizeof h, f); fclose(f);
    if (n < 0x40 || h[0] != 'M' || h[1] != 'Z') return 0;
    uint32_t pe = h[0x3C] | h[0x3D] << 8 | h[0x3E] << 16 | (uint32_t)h[0x3F] << 24;
    if (pe + 0x5E >= n || memcmp(h + pe, "PE\0\0", 4) != 0) return 0;
    uint16_t sub = h[pe + 0x5C] | h[pe + 0x5D] << 8;
    return sub == 3 ? 0x4550 : 0x04004550;
}

// Process list. A Wine process shows its Windows command line ("Z:\games\EXVS\vsac29_Release.exe"): it's named
// after that exe; anything else after its program file.
static std::vector<std::string> plat_proc_args(pid_t pid) {
    std::vector<std::string> v; std::string d; char p[64];
    snprintf(p, sizeof p, "/proc/%d/cmdline", (int)pid);
    if (!plat_read_all(p, d)) return v;
    size_t s = 0; for (size_t i = 0; i < d.size(); i++) if (!d[i]) { v.push_back(d.substr(s, i - s)); s = i + 1; }
    if (s < d.size()) v.push_back(d.substr(s));
    return v;
}
static std::string plat_base(const std::string &p) { size_t i = p.find_last_of("\\/"); return i == std::string::npos ? p : p.substr(i + 1); }
static std::string plat_proc_win_arg(const std::vector<std::string> &args) {   // the first argument that is a Windows program
    for (auto &a : args) if (plat_is_windows_program(a)) return a;
    return "";
}
static inline HANDLE CreateToolhelp32Snapshot(DWORD, DWORD) {
    DIR *d = opendir("/proc"); if (!d) return INVALID_HANDLE_VALUE;
    auto *h = new PlatHandle; h->kind = 5;
    while (dirent *e = readdir(d)) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        pid_t pid = (pid_t)atoi(e->d_name);
        auto args = plat_proc_args(pid);
        std::string name, w = plat_proc_win_arg(args);
        if (!w.empty()) name = plat_base(w);
        else {
            char p[64], b[MAX_PATH]; snprintf(p, sizeof p, "/proc/%d/exe", (int)pid);
            ssize_t n = readlink(p, b, sizeof b - 1);
            if (n > 0) { b[n] = 0; name = plat_base(b); } else if (!args.empty()) name = plat_base(args[0]);
        }
        if (name.empty()) continue;
        PROCESSENTRY32W pe = {}; pe.dwSize = sizeof pe; pe.th32ProcessID = (DWORD)pid;
        std::wstring wn = plat_wide(name.c_str()); wcsncpy(pe.szExeFile, wn.c_str(), MAX_PATH - 1);
        h->procs.push_back(pe);
    }
    closedir(d);
    return h;
}
static inline BOOL Process32NextW(HANDLE h, PROCESSENTRY32W *pe) { auto *p = (PlatHandle *)h; if (p->pos >= p->procs.size()) return FALSE; *pe = p->procs[p->pos++]; return TRUE; }
static inline BOOL Process32FirstW(HANDLE h, PROCESSENTRY32W *pe) { ((PlatHandle *)h)->pos = 0; return Process32NextW(h, pe); }
// The process' program as a Linux path. Wine: "X:\dir\game.exe" through the prefix' drive links (dosdevices), else
// the folder it runs in + the exe name.
static std::string plat_proc_env(pid_t pid, const char *key) {
    std::string d; char p[64]; snprintf(p, sizeof p, "/proc/%d/environ", (int)pid);
    if (!plat_read_all(p, d)) return "";
    std::string k = std::string(key) + "=";
    size_t s = 0; for (size_t i = 0; i <= d.size(); i++) if (i == d.size() || !d[i]) { if (d.compare(s, k.size(), k) == 0) return d.substr(s + k.size(), i - s - k.size()); s = i + 1; }
    return "";
}
static inline BOOL QueryFullProcessImageNameW(HANDLE h, DWORD, wchar_t *buf, DWORD *size) {
    auto *ph = (PlatHandle *)h; if (!ph || ph->kind != 2) return FALSE;
    pid_t pid = ph->pid;
    std::string w = plat_proc_win_arg(plat_proc_args(pid)), out;
    char p[64], b[MAX_PATH];
    if (!w.empty()) {
        if (w.size() > 2 && w[1] == ':' && (w[2] == '\\' || w[2] == '/')) {
            std::string prefix = plat_proc_env(pid, "WINEPREFIX");
            if (prefix.empty()) { std::string cd = plat_proc_env(pid, "STEAM_COMPAT_DATA_PATH"); if (!cd.empty()) prefix = cd + "/pfx"; }
            if (prefix.empty()) { std::string home = plat_proc_env(pid, "HOME"); if (!home.empty()) prefix = home + "/.wine"; }
            std::string link = prefix + "/dosdevices/" + (char)tolower((unsigned char)w[0]) + ":";
            char rp[MAX_PATH];
            if (realpath(link.c_str(), rp)) { out = std::string(rp) + "/" + w.substr(3); for (auto &c : out) if (c == '\\') c = '/'; }
        } else if (w[0] == '/') out = w;
        if (out.empty() || access(plat_path(out).c_str(), F_OK) != 0) {   // a relative name, or an unknown drive
            snprintf(p, sizeof p, "/proc/%d/cwd", (int)pid);
            ssize_t n = readlink(p, b, sizeof b - 1);
            if (n <= 0) return FALSE;
            b[n] = 0; out = std::string(b) + "/" + plat_base(w);
        } else out = plat_path(out);
    } else {
        snprintf(p, sizeof p, "/proc/%d/exe", (int)pid);
        ssize_t n = readlink(p, b, sizeof b - 1);
        if (n <= 0) return FALSE;
        b[n] = 0; out = b;
    }
    std::wstring ws = plat_wide(out.c_str());
    if (ws.size() + 1 > *size) return FALSE;
    wmemcpy(buf, ws.c_str(), ws.size() + 1); *size = (DWORD)ws.size();
    return TRUE;
}

// windows of other programs: none to look at here (the game's are X11/Wayland windows of Wine)
typedef BOOL (*WNDENUMPROC)(HWND, LPARAM);
static inline BOOL EnumWindows(WNDENUMPROC, LPARAM) { return TRUE; }
static inline DWORD GetWindowThreadProcessId(HWND, DWORD *pid) { if (pid) *pid = 0; return 0; }
static inline BOOL IsWindowVisible(HWND) { return FALSE; }
static inline BOOL PostMessageW(HWND, UINT, WPARAM, LPARAM) { return FALSE; }

// ---------------------------------------------------------------------------------------------- embedded files
// tools/make_assets.py writes build/gen/linux_res.S (.incbin of every RCDATA of app.rc) and this table
struct PlatRes { const char *name; const unsigned char *start, *end; };
extern "C" const PlatRes plat_resources[];
static inline HANDLE FindResourceW(HMODULE, const wchar_t *name, const wchar_t *) {
    std::string n = plat_utf8(name);
    for (const PlatRes *r = plat_resources; r->name; r++) if (n == r->name) return (HANDLE)r;
    return NULL;
}
static inline HANDLE LoadResource(HMODULE, HANDLE r) { return r; }
static inline const void *LockResource(HANDLE r) { return r ? ((const PlatRes *)r)->start : NULL; }
static inline DWORD SizeofResource(HMODULE, HANDLE r) { return r ? (DWORD)(((const PlatRes *)r)->end - ((const PlatRes *)r)->start) : 0; }

// ---------------------------------------------------------------------------------------------- WinHTTP (curl)
typedef void *HINTERNET;
typedef uint16_t INTERNET_PORT;
#define INTERNET_SCHEME_HTTP 1
#define INTERNET_SCHEME_HTTPS 2
#define WINHTTP_ACCESS_TYPE_DEFAULT_PROXY 0
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#define WINHTTP_NO_REFERER NULL
#define WINHTTP_DEFAULT_ACCEPT_TYPES NULL
#define WINHTTP_NO_ADDITIONAL_HEADERS NULL
#define WINHTTP_NO_REQUEST_DATA NULL
#define WINHTTP_HEADER_NAME_BY_INDEX NULL
#define WINHTTP_NO_HEADER_INDEX NULL
#define WINHTTP_FLAG_SECURE 0x00800000
#define WINHTTP_QUERY_STATUS_CODE 19
#define WINHTTP_QUERY_CONTENT_LENGTH 5
#define WINHTTP_QUERY_FLAG_NUMBER 0x20000000
#define WINHTTP_ADDREQ_FLAG_ADD 0x20000000
#define WINHTTP_ADDREQ_FLAG_REPLACE 0x80000000
#define WINHTTP_OPTION_SECURITY_FLAGS 31
#define WINHTTP_OPTION_REDIRECT_POLICY 88
#define WINHTTP_OPTION_REDIRECT_POLICY_NEVER 0
#define SECURITY_FLAG_IGNORE_UNKNOWN_CA 0x100
#define SECURITY_FLAG_IGNORE_CERT_DATE_INVALID 0x2000
#define SECURITY_FLAG_IGNORE_CERT_CN_INVALID 0x1000
#define SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE 0x200
struct URL_COMPONENTS {
    DWORD dwStructSize; wchar_t *lpszScheme; DWORD dwSchemeLength; int nScheme; wchar_t *lpszHostName; DWORD dwHostNameLength; INTERNET_PORT nPort;
    wchar_t *lpszUserName; DWORD dwUserNameLength; wchar_t *lpszPassword; DWORD dwPasswordLength; wchar_t *lpszUrlPath; DWORD dwUrlPathLength;
    wchar_t *lpszExtraInfo; DWORD dwExtraInfoLength;
};
struct PlatHttp {
    int kind = 0;   // 1 session, 2 connection, 3 request
    PlatHttp *parent = nullptr;
    std::string agent, host, verb, path, headers_extra; int port = 0; bool secure = false, insecure = false, no_redirect = false;
    int t_connect = 60000, t_total = 60000;
    std::string body, resp; size_t pos = 0; int status = 0;
};
static inline BOOL WinHttpCrackUrl(const wchar_t *url, DWORD, DWORD, URL_COMPONENTS *uc) {
    std::string u = plat_utf8(url);
    size_t s = u.find("://"); if (s == std::string::npos) { g_plat_err = 12006; return FALSE; }
    std::string scheme = u.substr(0, s); for (auto &c : scheme) c = (char)tolower((unsigned char)c);
    if (scheme != "http" && scheme != "https") { g_plat_err = 12006; return FALSE; }
    uc->nScheme = scheme == "https" ? INTERNET_SCHEME_HTTPS : INTERNET_SCHEME_HTTP;
    size_t h = s + 3, pe = u.find_first_of("/?#", h);
    std::string hostport = u.substr(h, pe == std::string::npos ? std::string::npos : pe - h), rest = pe == std::string::npos ? "" : u.substr(pe);
    size_t at = hostport.rfind('@'); if (at != std::string::npos) hostport = hostport.substr(at + 1);
    std::string host = hostport; int port = uc->nScheme == INTERNET_SCHEME_HTTPS ? 443 : 80;
    size_t colon = hostport.rfind(':');
    if (colon != std::string::npos && hostport.find(']', colon) == std::string::npos) { host = hostport.substr(0, colon); port = atoi(hostport.c_str() + colon + 1); }
    if (host.empty()) { g_plat_err = 12006; return FALSE; }
    size_t hash = rest.find('#'); if (hash != std::string::npos) rest = rest.substr(0, hash);
    std::string path = rest, extra;
    if (uc->lpszExtraInfo && uc->dwExtraInfoLength) { size_t q = rest.find('?'); if (q != std::string::npos) { path = rest.substr(0, q); extra = rest.substr(q); } }
    auto put = [](wchar_t *dst, DWORD &len, const std::string &v) {
        if (!dst || !len) { len = (DWORD)v.size(); return true; }
        std::wstring w = plat_wide(v.c_str()); if (w.size() + 1 > len) return false;
        wmemcpy(dst, w.c_str(), w.size() + 1); len = (DWORD)w.size(); return true;
    };
    if (!put(uc->lpszHostName, uc->dwHostNameLength, host) || !put(uc->lpszUrlPath, uc->dwUrlPathLength, path)) { g_plat_err = ERROR_BUFFER_OVERFLOW; return FALSE; }
    if (uc->lpszExtraInfo) put(uc->lpszExtraInfo, uc->dwExtraInfoLength, extra);
    uc->nPort = (INTERNET_PORT)port;
    return TRUE;
}
static inline HINTERNET WinHttpOpen(const wchar_t *agent, DWORD, const wchar_t *, const wchar_t *, DWORD) { auto *s = new PlatHttp; s->kind = 1; s->agent = plat_utf8(agent); return s; }
static inline HINTERNET WinHttpConnect(HINTERNET s, const wchar_t *host, INTERNET_PORT port, DWORD) {
    auto *c = new PlatHttp; c->kind = 2; c->parent = (PlatHttp *)s; c->host = plat_utf8(host); c->port = port;
    c->t_connect = c->parent->t_connect; c->t_total = c->parent->t_total; return c;
}
static inline HINTERNET WinHttpOpenRequest(HINTERNET c, const wchar_t *verb, const wchar_t *path, const wchar_t *, const wchar_t *, const wchar_t **, DWORD flags) {
    auto *r = new PlatHttp; r->kind = 3; r->parent = (PlatHttp *)c; r->verb = verb ? plat_utf8(verb) : "GET"; r->path = path ? plat_utf8(path) : "/";
    if (r->path.empty() || (r->path[0] != '/' && r->path[0] != '?')) r->path = "/" + r->path;
    r->secure = (flags & WINHTTP_FLAG_SECURE) != 0; r->t_connect = r->parent->t_connect; r->t_total = r->parent->t_total; return r;
}
static inline BOOL WinHttpSetTimeouts(HINTERNET h, int resolve, int conn, int send, int recv) {
    auto *x = (PlatHttp *)h; x->t_connect = std::max(1000, resolve + conn); x->t_total = std::max(2000, resolve + conn + send + recv); return TRUE;
}
static inline BOOL WinHttpSetOption(HINTERNET h, DWORD opt, void *v, DWORD) {
    auto *x = (PlatHttp *)h;
    if (opt == WINHTTP_OPTION_SECURITY_FLAGS && v && *(DWORD *)v) x->insecure = true;
    if (opt == WINHTTP_OPTION_REDIRECT_POLICY && v && *(DWORD *)v == WINHTTP_OPTION_REDIRECT_POLICY_NEVER) x->no_redirect = true;
    return TRUE;
}
static inline BOOL WinHttpAddRequestHeaders(HINTERNET h, const wchar_t *hdr, DWORD, DWORD) { auto *x = (PlatHttp *)h; x->headers_extra += plat_utf8(hdr) + "\r\n"; return TRUE; }
static inline BOOL WinHttpSendRequest(HINTERNET h, const wchar_t *hdr, DWORD, const void *body, DWORD n, DWORD, DWORD_PTR) {
    auto *r = (PlatHttp *)h;
    if (hdr) r->headers_extra += plat_utf8(hdr) + "\r\n";
    if (body && n) r->body.assign((const char *)body, n);
    return TRUE;
}
// runs curl, reads the whole answer into memory
static inline BOOL WinHttpReceiveResponse(HINTERNET h, void *) {
    auto *r = (PlatHttp *)h; auto *c = r->parent;
    std::string host = c->host.find(':') != std::string::npos ? "[" + c->host + "]" : c->host;
    std::string url = std::string(r->secure ? "https://" : "http://") + host + ":" + std::to_string(c->port) + r->path;
    char tmpl[] = "/tmp/exvs-http-XXXXXX"; int fd = mkstemp(tmpl); if (fd < 0) { plat_errno(); return FALSE; }
    close(fd);
    std::string out_file = tmpl, in_file = out_file + ".in";
    std::vector<std::string> argv = { "curl", "-sS", "-o", out_file, "-w", "%{http_code}", "-X", r->verb,
        "--connect-timeout", std::to_string(std::max(1, r->t_connect / 1000)), "--max-time", std::to_string(std::max(2, r->t_total / 1000)) };
    if (!r->no_redirect) argv.push_back("-L");
    if (r->insecure) argv.push_back("-k");
    std::string agent = c->parent ? c->parent->agent : "";
    if (!agent.empty()) { argv.push_back("-A"); argv.push_back(agent); }
    size_t p = 0;
    while (p < r->headers_extra.size()) {
        size_t e = r->headers_extra.find("\r\n", p); if (e == std::string::npos) e = r->headers_extra.size();
        std::string line = plat_trim(r->headers_extra.substr(p, e - p)); if (!line.empty()) { argv.push_back("-H"); argv.push_back(line); }
        p = e + 2;
    }
    if (!r->body.empty() || r->verb == "POST" || r->verb == "PUT") {
        FILE *f = fopen(in_file.c_str(), "wb"); if (f) { fwrite(r->body.data(), 1, r->body.size(), f); fclose(f); }
        argv.push_back("--data-binary"); argv.push_back("@" + in_file);
    }
    argv.push_back("--"); argv.push_back(url);
    int pipefd[2]; if (pipe(pipefd) != 0) { unlink(out_file.c_str()); return FALSE; }
    std::vector<char *> av; for (auto &a : argv) av.push_back((char *)a.c_str()); av.push_back(NULL);
    pid_t pid = fork();
    if (pid == 0) {
        dup2(pipefd[1], 1); close(pipefd[0]); close(pipefd[1]);
        int nul = open("/dev/null", O_RDWR); if (nul >= 0) { dup2(nul, 0); dup2(nul, 2); close(nul); }
        execvp("curl", av.data()); _exit(127);
    }
    close(pipefd[1]);
    std::string code; char b[64]; ssize_t n;
    while (pid > 0 && (n = read(pipefd[0], b, sizeof b)) > 0) code.append(b, n);
    close(pipefd[0]);
    int st = 0; if (pid > 0) waitpid(pid, &st, 0);
    unlink(in_file.c_str());
    r->status = atoi(code.c_str());
    plat_read_all(out_file, r->resp); unlink(out_file.c_str());
    r->pos = 0;
    if (pid <= 0 || !r->status) { g_plat_err = pid > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 127 ? 12007 : 12029; return FALSE; }
    return TRUE;
}
static inline BOOL WinHttpQueryHeaders(HINTERNET h, DWORD what, const wchar_t *, void *buf, DWORD *size, DWORD *) {
    auto *r = (PlatHttp *)h; DWORD q = what & 0xFFFF;
    DWORD v = q == WINHTTP_QUERY_STATUS_CODE ? (DWORD)r->status : q == WINHTTP_QUERY_CONTENT_LENGTH ? (DWORD)r->resp.size() : 0;
    if (!(what & WINHTTP_QUERY_FLAG_NUMBER) || !buf || *size < sizeof(DWORD)) return FALSE;
    memcpy(buf, &v, sizeof v); *size = sizeof v; return q == WINHTTP_QUERY_STATUS_CODE || q == WINHTTP_QUERY_CONTENT_LENGTH;
}
static inline BOOL WinHttpQueryDataAvailable(HINTERNET h, DWORD *n) { auto *r = (PlatHttp *)h; *n = (DWORD)(r->resp.size() - r->pos); return TRUE; }
static inline BOOL WinHttpReadData(HINTERNET h, void *buf, DWORD n, DWORD *got) {
    auto *r = (PlatHttp *)h; size_t k = std::min((size_t)n, r->resp.size() - r->pos);
    memcpy(buf, r->resp.data() + r->pos, k); r->pos += k; *got = (DWORD)k; return TRUE;
}
static inline BOOL WinHttpCloseHandle(HINTERNET h) { delete (PlatHttp *)h; return TRUE; }

#endif   // !_WIN32
