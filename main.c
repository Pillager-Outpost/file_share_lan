#ifndef _WIN32
  #ifndef _DEFAULT_SOURCE
    #define _DEFAULT_SOURCE
  #endif
  #ifndef _POSIX_C_SOURCE
    #define _POSIX_C_SOURCE 200809L
  #endif
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #ifndef NOGDI
    #define NOGDI
  #endif
  #ifndef NOUSER
    #define NOUSER
  #endif
  #ifndef NOMCX
    #define NOMCX
  #endif
  #ifndef NOIME
    #define NOIME
  #endif
  #ifndef NOSERVICE
    #define NOSERVICE
  #endif
#endif
#include "raylib.h"
#include "rlgl.h"
#include "embedded_font.h"
#include "embedded_icon.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <time.h>
#include <locale.h>

#ifdef _WIN32
  #include <process.h>
  #ifndef _WIN32_WINNT
    #define _WIN32_WINNT 0x0600
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #include <iphlpapi.h>
  #include <winreg.h>
  #include <shellapi.h>
  #include <direct.h>
  #include <sys/stat.h>
  #ifndef IDI_APPLICATION
    #define IDI_APPLICATION 32512
  #endif
  #ifndef LAN_ICON_RES
    #define LAN_ICON_RES 101
  #endif
  #ifndef IMAGE_ICON
    #define IMAGE_ICON 1
  #endif
  #ifndef LR_DEFAULTCOLOR
    #define LR_DEFAULTCOLOR 0x0000
  #endif
  #ifndef LR_SHARED
    #define LR_SHARED 0x8000
  #endif
  #ifndef LAN_TRAY_MSG
    #define LAN_TRAY_MSG 0x0401
  #endif
  /* NOUSER excludes winuser.h; declare the user32/kernel32 functions we need */
  extern HICON WINAPI LoadIconA(HINSTANCE, LPCSTR);
  extern HANDLE WINAPI LoadImageW(HINSTANCE, LPCWSTR, UINT, int, int, UINT);
  typedef struct tagLAN_RECT { LONG left, top, right, bottom; } LAN_RECT;
  extern BOOL WINAPI GetClientRect(HWND, LAN_RECT *);
  #pragma comment(lib, "ws2_32.lib")
  #pragma comment(lib, "iphlpapi.lib")
  #pragma comment(lib, "advapi32.lib")
  #pragma comment(lib, "shell32.lib")
  typedef SOCKET sock_t;
  typedef uintptr_t thread_t;
  typedef unsigned (__stdcall *thread_fn)(void *);
  #define SOCK_INVALID INVALID_SOCKET
  #define SOCK_ERR SOCKET_ERROR
  static void sock_close(sock_t s){ if(s!=SOCK_INVALID) closesocket(s); }
  static int sock_last_error(void){ return WSAGetLastError(); }
  #define MKDIR(p) _mkdir(p)
  static CRITICAL_SECTION g_lock;
  static void lock_init(void) { InitializeCriticalSection(&g_lock); }
  static void lock_acquire(void) { EnterCriticalSection(&g_lock); }
  static void lock_release(void) { LeaveCriticalSection(&g_lock); }
  static void lock_destroy(void) { DeleteCriticalSection(&g_lock); }
  static int thread_start(thread_t *out, thread_fn fn, void *arg) {
      *out = _beginthreadex(NULL, 0, fn, arg, 0, NULL);
      return *out != 0;
  }
  static void thread_join(thread_t t) {
      if (!t) return;
      WaitForSingleObject((HANDLE)t, INFINITE);
      CloseHandle((HANDLE)t);
  }
  #define THREAD_RET unsigned __stdcall
  #define THREAD_END return 0
#else
  #include <unistd.h>
  #include <errno.h>
  #include <pthread.h>
  #include <sys/types.h>
  #include <sys/socket.h>
  #include <sys/select.h>
  #include <netinet/in.h>
  #include <arpa/inet.h>
  #include <netdb.h>
  #include <fcntl.h>
  #include <sys/stat.h>
  typedef int sock_t;
  typedef pthread_t thread_t;
  typedef void *(*thread_fn)(void *);
  #define SOCK_INVALID (-1)
  #define SOCK_ERR (-1)
  static void sock_close(sock_t s){ if(s!=SOCK_INVALID) close(s); }
  static int sock_last_error(void){ return errno; }
  #define MKDIR(p) mkdir(p, 0755)
  static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
  static void lock_init(void) { }
  static void lock_acquire(void) { pthread_mutex_lock(&g_lock); }
  static void lock_release(void) { pthread_mutex_unlock(&g_lock); }
  static void lock_destroy(void) { pthread_mutex_destroy(&g_lock); }
  static int thread_start(thread_t *out, thread_fn fn, void *arg) {
      return pthread_create(out, NULL, fn, arg) == 0;
  }
  static void thread_join(thread_t t) { pthread_join(t, NULL); }
  #define THREAD_RET void *
  #define THREAD_END return NULL
#endif

#define UDP_PORT 52524
#define TCP_PORT 52525
#define MAX_PEERS 32
#define MAX_LOG 128
#define BEACON_INTERVAL 1.0
#define PEER_TIMEOUT 6.0

typedef struct {
    char name[64];
    char ip[64];
    int tcp_port;
    double last_seen;
    int active;
} Peer;

typedef struct {
    char lines[MAX_LOG][256];
    int count;
} LogBuf;

static LogBuf g_log;
static Font g_font;
static float g_scale = 1.0f;
static float g_ox = 0.0f;
static float g_oy = 0.0f;
static Vector2 g_mouse = {0};
static int g_headless = 0;
static char g_recv_dir[1024] = "received";
static char g_notice[512] = {0};
static double g_notice_until = 0.0;
#ifdef _WIN32
static NOTIFYICONDATAW g_tray;
static int g_tray_added = 0;
static int utf8_to_wide(const char *src, wchar_t *dst, int dstsz) {
    return MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, dstsz);
}
#endif
#define COOLDOWN_SEC 10.0
#define MAX_XFERS 24
#define XFER_KEEP_SEC 8.0
#define MAX_RATE 64

typedef struct {
    char ip[64];
    double last_send;
    double last_recv;
} RateEntry;
static RateEntry g_rates[MAX_RATE];
static volatile int g_running = 1;

#define BASE_W 980
#define BASE_H 640

/* Truncate a NUL-terminated UTF-8 string at a character boundary (no half-glyphs). */
static void utf8_truncate(char *s, size_t cap) {
    if (cap == 0) { s[0] = 0; return; }
    size_t len = strlen(s);
    if (len < cap) return;
    size_t end = cap - 1;
    while (end > 0 && ((unsigned char)s[end] & 0xC0) == 0x80) end--;
    s[end] = 0;
}

static void log_addf(const char *fmt, ...) {
    lock_acquire();
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
#ifdef _WIN32
    vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, ap);
#else
    vsnprintf(buf, sizeof(buf), fmt, ap);
#endif
    va_end(ap);
    utf8_truncate(buf, sizeof(buf));
    if (g_log.count < MAX_LOG) {
        snprintf(g_log.lines[g_log.count], sizeof(g_log.lines[g_log.count]), "%s", buf);
        g_log.count++;
    } else {
        for (int i = 1; i < MAX_LOG; i++) memcpy(g_log.lines[i-1], g_log.lines[i], 256);
        snprintf(g_log.lines[MAX_LOG-1], sizeof(g_log.lines[MAX_LOG-1]), "%s", buf);
    }
    if (g_headless) { printf("%s\n", buf); fflush(stdout); }
    lock_release();
}

static double now_sec(void) {
#ifdef _WIN32
    return (double)GetTickCount64() / 1000.0;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1000000000.0;
#endif
}

#ifdef _WIN32
static void enable_dpi_awareness(void) {
    /* Must be called before InitWindow() so Windows does not bitmap-stretch the UI */
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32) {
        typedef BOOL (WINAPI *SetDpiCtxFn)(void *);
        SetDpiCtxFn f1 = (SetDpiCtxFn)(void *)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
        if (f1 && f1((void *)(INT_PTR)-4)) return; /* PER_MONITOR_AWARE_V2 */
        typedef HRESULT (WINAPI *SetProcessDpiAwarenessFn)(int);
        SetProcessDpiAwarenessFn f2 = (SetProcessDpiAwarenessFn)(void *)GetProcAddress(u32, "SetProcessDpiAwareness");
        if (f2 && f2(2) == 0) return; /* PROCESS_PER_MONITOR_DPI_AWARE */
    }
    SetProcessDPIAware();
}
#endif

static int path_exists(const char *path) {
    struct stat st;
    return (stat(path, &st) == 0);
}

static void ensure_recv_dir(void) {
    if (!path_exists(g_recv_dir)) MKDIR(g_recv_dir);
}

/* Resolve the OS "Downloads" folder (UTF-8), fall back to $HOME/Downloads / cwd. */
static void init_recv_dir(void) {
    char dir[1024] = {0};
#ifdef _WIN32
    /* FOLDERID_Downloads = {374DE290-123F-4565-9164-39C4925E467B} */
    static const wchar_t *wsub = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders";
    static const wchar_t *wval = L"{374DE290-123F-4565-9164-39C4925E467B}";
    HKEY hk = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, wsub, 0, KEY_READ, &hk) == ERROR_SUCCESS) {
        wchar_t raw[1024] = {0};
        DWORD len = sizeof(raw), type = 0;
        if (RegGetValueW(hk, NULL, wval, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
                         &type, raw, &len) == ERROR_SUCCESS && raw[0]) {
            wchar_t exp[1024] = {0};
            DWORD n = ExpandEnvironmentStringsW(raw, exp, 1024);
            const wchar_t *src = (n > 0 && n < 1024) ? exp : raw;
            int m = WideCharToMultiByte(CP_UTF8, 0, src, -1, dir, (int)sizeof(dir), NULL, NULL);
            if (m <= 0) dir[0] = 0;
        }
        RegCloseKey(hk);
    }
    if (!dir[0]) {
        const char *up = getenv("USERPROFILE");
        if (up) snprintf(dir, sizeof(dir), "%s\\Downloads", up);
    }
#else
    const char *xdg = getenv("XDG_DOWNLOAD_DIR");
    if (xdg && xdg[0] == '/') snprintf(dir, sizeof(dir), "%s", xdg);
    else {
        const char *home = getenv("HOME");
        if (home) {
            char cfg[1024];
            snprintf(cfg, sizeof(cfg), "%s/.config/user-dirs.dirs", home);
            FILE *f = fopen(cfg, "r");
            if (f) {
                char line[1024];
                while (fgets(line, sizeof(line), f)) {
                    if (strncmp(line, "XDG_DOWNLOAD_DIR=", 17) == 0) {
                        char *v = line + 17;
                        char *nl = strchr(v, '\n'); if (nl) *nl = 0;
                        if (v[0] == '"') { v++; char *q = strchr(v, '"'); if (q) *q = 0; }
                        if (strncmp(v, "$HOME/", 6) == 0) snprintf(dir, sizeof(dir), "%s/%s", home, v + 6);
                        else if (v[0] == '/') snprintf(dir, sizeof(dir), "%s", v);
                        break;
                    }
                }
                fclose(f);
            }
        }
    }
    if (!dir[0]) {
        const char *home = getenv("HOME");
        if (home) snprintf(dir, sizeof(dir), "%s/Downloads", home);
    }
#endif
    if (!dir[0]) {
#ifdef _WIN32
        if (!_getcwd(dir, (int)sizeof(dir) - 1)) dir[0] = 0;
#else
        if (!getcwd(dir, sizeof(dir) - 1)) dir[0] = 0;
#endif
    }
    if (!dir[0]) snprintf(dir, sizeof(dir), "received");
    size_t L = strlen(dir);
    while (L > 1 && (dir[L-1] == '/' || dir[L-1] == '\\')) dir[--L] = 0;
    snprintf(g_recv_dir, sizeof(g_recv_dir), "%s", dir);
    ensure_recv_dir();
}

/* Windows tray balloon notification (system-level receive prompt) */
#ifdef _WIN32
static void tray_init(void) {
    memset(&g_tray, 0, sizeof(g_tray));
    g_tray.cbSize = sizeof(g_tray);
    g_tray.hWnd = (HWND)GetWindowHandle();
    g_tray.uID = 1;
    g_tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_tray.uCallbackMessage = LAN_TRAY_MSG;
    g_tray.hIcon = (HICON)LoadImageW(GetModuleHandleW(NULL), (LPCWSTR)(uintptr_t)LAN_ICON_RES,
                                     IMAGE_ICON, 0, 0, LR_DEFAULTCOLOR | LR_SHARED);
    if (!g_tray.hIcon) g_tray.hIcon = LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
    utf8_to_wide("局域网互传", g_tray.szTip, (int)(sizeof(g_tray.szTip)/sizeof(g_tray.szTip[0])));
    g_tray_added = (int)Shell_NotifyIconW(NIM_ADD, &g_tray);
}
static void tray_cleanup(void) {
    if (g_tray_added) {
        g_tray.uFlags = 0;
        Shell_NotifyIconW(NIM_DELETE, &g_tray);
        g_tray_added = 0;
    }
}
#endif

static void notify_received(const char *filename, const char *path) {
    log_addf("已收到文件「%s」，已保存到下载文件夹: %s", filename, path);
    lock_acquire();
    snprintf(g_notice, sizeof(g_notice), "已收到：%s", filename);
    utf8_truncate(g_notice, sizeof(g_notice));
    g_notice_until = now_sec() + 8.0;
#ifdef _WIN32
    if (g_tray_added) {
        char info[256];
        snprintf(info, sizeof(info), "「%s」已保存到下载文件夹", filename);
        g_tray.uFlags = NIF_INFO;
        g_tray.uTimeout = 8000;
        utf8_to_wide("收到新文件", g_tray.szInfoTitle, (int)(sizeof(g_tray.szInfoTitle)/sizeof(g_tray.szInfoTitle[0])));
        utf8_to_wide(info, g_tray.szInfo, (int)(sizeof(g_tray.szInfo)/sizeof(g_tray.szInfo[0])));
        g_tray.dwInfoFlags = NIIF_INFO;
        Shell_NotifyIconW(NIM_MODIFY, &g_tray);
    }
#endif
    lock_release();
#ifdef _WIN32
    Beep(880, 100);
#else
    fprintf(stderr, "\a"); fflush(stderr);
#endif
}


static void net_init(void) {
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2,2), &wsa);
#endif
}
static void net_cleanup(void) {
#ifdef _WIN32
    WSACleanup();
#endif
}

static void set_nonblocking(sock_t s) {
#ifdef _WIN32
    u_long mode = 1;
    ioctlsocket(s, FIONBIO, &mode);
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags >= 0) fcntl(s, F_SETFL, flags | O_NONBLOCK);
#endif
}

/* Accepted sockets inherit non-blocking mode on Windows (and may on some POSIX
   stacks); worker threads need blocking I/O with SO_RCVTIMEO/SO_SNDTIMEO. */
static void set_blocking(sock_t s) {
#ifdef _WIN32
    u_long mode = 0;
    ioctlsocket(s, FIONBIO, &mode);
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags >= 0) fcntl(s, F_SETFL, flags & ~O_NONBLOCK);
#endif
}

/* transient error (would block / interrupted): retry instead of treating as EOF */
static int sock_would_block(void) {
#ifdef _WIN32
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINTR;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

static void set_reuse(sock_t s) {
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
}

static const char* get_username(void) {
    const char *u = getenv("USERNAME");
    if (!u || !*u) u = getenv("USER");
    if (!u || !*u) u = "user";
    return u;
}

static void get_local_ip(char *out, size_t outsz) {
    /* UDP connect trick to determine outbound IP */
    strncpy(out, "127.0.0.1", outsz-1); out[outsz-1]=0;
    sock_t s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == SOCK_INVALID) return;
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(80);
    inet_pton(AF_INET, "8.8.8.8", &addr.sin_addr);
    if (connect(s, (struct sockaddr*)&addr, sizeof(addr)) == 0) {
        struct sockaddr_in name; socklen_t nl = sizeof(name);
        if (getsockname(s, (struct sockaddr*)&name, &nl) == 0) {
            inet_ntop(AF_INET, &name.sin_addr, out, (int)outsz);
        }
    }
    sock_close(s);
}

/* Collect broadcast addresses for all local IPv4 interfaces (helps on multi-NIC machines). */
typedef struct {
    uint32_t addrs[16]; /* network byte order IPv4 */
    int count;
} BcastList;

static void bcast_add(BcastList *l, uint32_t addr) {
    if (addr == 0) return;
    for (int i=0;i<l->count;i++) if (l->addrs[i] == addr) return;
    if (l->count < 16) l->addrs[l->count++] = addr;
}

#ifdef _WIN32
#include <iphlpapi.h>
static void get_broadcasts(BcastList *out) {
    memset(out, 0, sizeof(*out));
    ULONG size = 15000;
    IP_ADAPTER_ADDRESSES *buf = (IP_ADAPTER_ADDRESSES*)malloc(size);
    if (!buf) return;
    ULONG ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_PREFIX, NULL, buf, &size);
    if (ret == ERROR_BUFFER_OVERFLOW) {
        free(buf);
        buf = (IP_ADAPTER_ADDRESSES*)malloc(size);
        if (!buf) return;
        ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_PREFIX, NULL, buf, &size);
    }
    if (ret == NO_ERROR) {
        for (IP_ADAPTER_ADDRESSES *a = buf; a; a = a->Next) {
            if (a->OperStatus != IfOperStatusUp) continue;
            for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u; u = u->Next) {
                if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
                uint32_t ip = ((struct sockaddr_in*)u->Address.lpSockaddr)->sin_addr.s_addr;
                ULONG plen = u->OnLinkPrefixLength;
                if (plen == 0 || plen >= 31) continue;
                uint32_t nmask = htonl(0xFFFFFFFFu << (32 - plen));
                uint32_t bcast = ip | ~nmask;
                bcast_add(out, bcast);
            }
        }
    }
    free(buf);
}
#else
#include <ifaddrs.h>
#include <net/if.h>
static void get_broadcasts(BcastList *out) {
    memset(out, 0, sizeof(*out));
    struct ifaddrs *ifa = NULL;
    if (getifaddrs(&ifa) != 0) return;
    for (struct ifaddrs *p = ifa; p; p = p->ifa_next) {
        if (!p->ifa_addr || !p->ifa_broadaddr) continue;
        if (!(p->ifa_flags & IFF_BROADCAST) || !(p->ifa_flags & IFF_UP)) continue;
        if (p->ifa_addr->sa_family != AF_INET) continue;
        uint32_t b = ((struct sockaddr_in*)p->ifa_broadaddr)->sin_addr.s_addr;
        bcast_add(out, b);
    }
    freeifaddrs(ifa);
}
#endif

static int same_ip(const char *a, const char *b) { return strcmp(a,b)==0; }

static Peer* peer_find_or_add(Peer peers[], int *count, const char *ip) {
    for (int i=0;i<*count;i++) if (peers[i].active && same_ip(peers[i].ip, ip)) return &peers[i];
    if (*count < MAX_PEERS) {
        Peer *p = &peers[*count];
        memset(p,0,sizeof(*p));
        strncpy(p->ip, ip, sizeof(p->ip)-1);
        p->active = 1;
        (*count)++;
        return p;
    }
    /* reuse oldest inactive or oldest */
    int oldest = 0;
    for (int i=1;i<*count;i++) if (peers[i].last_seen < peers[oldest].last_seen) oldest = i;
    Peer *p = &peers[oldest];
    memset(p,0,sizeof(*p));
    strncpy(p->ip, ip, sizeof(p->ip)-1);
    p->active = 1;
    return p;
}

static void peers_prune(Peer peers[], int count, double now) {
    for (int i=0;i<count;i++) {
        if (peers[i].active && (now - peers[i].last_seen) > PEER_TIMEOUT) {
            peers[i].active = 0;
        }
    }
}

static int peers_active_count(Peer peers[], int count) {
    int n=0; for(int i=0;i<count;i++) if(peers[i].active) n++; return n;
}
static sock_t udp_make_socket(void) {
    sock_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == SOCK_INVALID) { log_addf("UDP 套接字创建失败 (%d)", sock_last_error()); return s; }
    set_reuse(s);
    int broadcast = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char*)&broadcast, sizeof(broadcast));
    /* bind to receive */
    struct sockaddr_in addr; memset(&addr,0,sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(UDP_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (struct sockaddr*)&addr, sizeof(addr)) != 0) {
        log_addf("UDP 端口 %d 绑定失败 (%d)", UDP_PORT, sock_last_error());
        /* still usable for sending */
    }
    set_nonblocking(s);
    return s;
}

static void udp_send_beacon(sock_t s, const char *name, const char *ip, const BcastList *bcasts) {
    char msg[256];
    /* format: LANS2|name|tcp_port|ip */
    snprintf(msg, sizeof(msg), "LANS2|%s|%d|%s", name, TCP_PORT, ip);
    struct sockaddr_in addr; memset(&addr,0,sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(UDP_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    sendto(s, msg, (int)strlen(msg), 0, (struct sockaddr*)&addr, sizeof(addr));
    for (int i=0;i<bcasts->count;i++) {
        addr.sin_addr.s_addr = bcasts->addrs[i];
        sendto(s, msg, (int)strlen(msg), 0, (struct sockaddr*)&addr, sizeof(addr));
    }
}

static void udp_poll(sock_t s, Peer peers[], int *peer_count, const char *self_ip) {
    char buf[512];
    for (int i=0;i<16;i++) { /* drain a few */
        struct sockaddr_in from; socklen_t fl = sizeof(from);
        int n = recvfrom(s, buf, sizeof(buf)-1, 0, (struct sockaddr*)&from, &fl);
        if (n <= 0) break;
        buf[n] = 0;
        /* parse */
        char name[64]={0}, ip[64]={0}; int port = TCP_PORT;
        if (strncmp(buf, "LANS2|", 6) == 0) {
            /* LANS2|name|port|ip */
            char tmp[512]; strncpy(tmp, buf+6, sizeof(tmp)-1); tmp[sizeof(tmp)-1]=0;
            char *p1 = strchr(tmp, '|');
            char *p2 = p1 ? strchr(p1+1, '|') : NULL;
            if (p1) {
                *p1 = 0; strncpy(name, tmp, sizeof(name)-1);
                if (p2) {
                    *p2 = 0; port = atoi(p1+1);
                    strncpy(ip, p2+1, sizeof(ip)-1);
                } else {
                    port = atoi(p1+1);
                }
            } else {
                strncpy(name, tmp, sizeof(name)-1);
            }
        } else if (strncmp(buf, "LANS1|", 6) == 0) {
            /* legacy: LANS1|name|port */
            char tmp[512]; strncpy(tmp, buf+6, sizeof(tmp)-1);
            char *p1 = strchr(tmp,'|');
            if (p1) { *p1=0; strncpy(name,tmp,sizeof(name)-1); port=atoi(p1+1); }
            else strncpy(name,tmp,sizeof(name)-1);
        } else {
            continue;
        }
        if (ip[0] == 0) {
            inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip));
        }
        if (same_ip(ip, self_ip)) continue; /* ignore self */
        Peer *p = peer_find_or_add(peers, peer_count, ip);
        if (name[0]) strncpy(p->name, name, sizeof(p->name)-1);
        p->tcp_port = port > 0 ? port : TCP_PORT;
        p->last_seen = now_sec();
        p->active = 1;
    }
}
/* ---------- per-peer 10s rate limit ---------- */
static RateEntry *rate_entry(const char *ip) {
    for (int i = 0; i < MAX_RATE; i++)
        if (g_rates[i].ip[0] && strcmp(g_rates[i].ip, ip) == 0) return &g_rates[i];
    for (int i = 0; i < MAX_RATE; i++) {
        if (!g_rates[i].ip[0]) {
            strncpy(g_rates[i].ip, ip, sizeof(g_rates[i].ip)-1);
            g_rates[i].ip[sizeof(g_rates[i].ip)-1] = 0;
            g_rates[i].last_send = -1e9;
            g_rates[i].last_recv = -1e9;
            return &g_rates[i];
        }
    }
    RateEntry *old = &g_rates[0];
    for (int i = 1; i < MAX_RATE; i++) {
        double a = old->last_send < old->last_recv ? old->last_send : old->last_recv;
        double b = g_rates[i].last_send < g_rates[i].last_recv ? g_rates[i].last_send : g_rates[i].last_recv;
        if (b < a) old = &g_rates[i];
    }
    strncpy(old->ip, ip, sizeof(old->ip)-1); old->ip[sizeof(old->ip)-1] = 0;
    old->last_send = -1e9; old->last_recv = -1e9;
    return old;
}
/* must be called with g_lock held; returns remaining seconds (0 = allowed) */
static int rate_wait(const char *ip, int is_send) {
    RateEntry *e = rate_entry(ip);
    double last = is_send ? e->last_send : e->last_recv;
    double left = COOLDOWN_SEC - (now_sec() - last);
    if (last > -1e8 && left > 0) return (int)left + 1;
    return 0;
}
static void rate_mark(const char *ip, int is_send) {
    RateEntry *e = rate_entry(ip);
    if (is_send) e->last_send = now_sec(); else e->last_recv = now_sec();
}

/* ---------- concurrent transfer pool ---------- */
typedef struct {
    int used;
    int kind;       /* 0 = send, 1 = receive */
    int done;
    int ok;
    double done_time;
    sock_t sock;
    thread_t thread;
    char filename[260];
    char path[1024];
    char ip[64];
    char peer_ip[64];
    int port;
    unsigned long long total;
    unsigned long long bytes;
    char status[160];
} Transfer;

static Transfer g_xfers[MAX_XFERS];
static int sanitize_filename(const char *in, char *out, size_t outsz);
static void draw_text_ellipsis(const char *text, int x, int y, int fontSize, int maxWidth, Color color);

/* must be called with g_lock held; returns slot index or -1 */
static int xfer_claim(int kind, const char *ip, int port, const char *path) {
    int idx = -1;
    for (int i = 0; i < MAX_XFERS; i++) {
        if (!g_xfers[i].used) { idx = i; break; }
    }
    if (idx < 0) return -1;
    Transfer *t = &g_xfers[idx];
    memset(t, 0, sizeof(*t));
    t->used = 1;
    t->kind = kind;
    t->sock = SOCK_INVALID;
    snprintf(t->ip, sizeof(t->ip), "%s", ip);
    snprintf(t->peer_ip, sizeof(t->peer_ip), "%s", ip);
    t->port = port;
    if (kind == 0) {
        const char *base = path;
        for (const char *p = path; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
        sanitize_filename(base, t->filename, sizeof(t->filename));
        snprintf(t->path, sizeof(t->path), "%s", path);
        snprintf(t->status, sizeof(t->status), "正在连接...");
    } else {
        snprintf(t->status, sizeof(t->status), "正在接收...");
    }
    return idx;
}
static void xfer_finish(Transfer *t, int ok, const char *status) {
    lock_acquire();
    t->done = 1;
    t->ok = ok;
    t->done_time = now_sec();
    snprintf(t->status, sizeof(t->status), "%s", status);
    lock_release();
}

static sock_t tcp_listen(int port) {
    sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == SOCK_INVALID) { log_addf("TCP 套接字创建失败 (%d)", sock_last_error()); return s; }
    set_reuse(s);
    struct sockaddr_in addr; memset(&addr,0,sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (struct sockaddr*)&addr, sizeof(addr)) != 0) {
        log_addf("TCP 端口 %d 绑定失败 (%d)", port, sock_last_error());
        sock_close(s); return SOCK_INVALID;
    }
    if (listen(s, 16) != 0) {
        log_addf("TCP 监听失败 (%d)", sock_last_error());
        sock_close(s); return SOCK_INVALID;
    }
    set_nonblocking(s);
    log_addf("已启动并发文件接收监听 (TCP %d)", port);
    return s;
}

static int sanitize_filename(const char *in, char *out, size_t outsz) {
    /* take basename and strip bad chars */
    const char *base = in;
    for (const char *p = in; *p; p++) {
        if (*p == '/' || *p == '\\') base = p+1;
    }
    if (!*base) base = "file";
    size_t j=0;
    for (size_t i=0; base[i] && j+1 < outsz; ) {
        unsigned char c = (unsigned char)base[i];
        /* copy one whole UTF-8 character at a time */
        size_t clen = 1;
        if (c >= 0xF0) clen = 4;
        else if (c >= 0xE0) clen = 3;
        else if (c >= 0xC0) clen = 2;
        if (j + clen >= outsz) break;
        for (size_t k=0; k<clen && base[i+k]; k++) out[j+k] = base[i+k];
        if (clen == 1) {
            char cc = out[j];
            if (cc == '<' || cc == '>' || cc == ':' || cc == '"' || cc == '|' || cc == '?' || cc == '*' || (unsigned char)cc < 32) out[j] = '_';
        }
        j += clen;
        i += clen;
    }
    out[j] = 0;
    return (int)j;
}

static void make_unique_path(const char *dir, const char *name, char *out, size_t outsz) {
    char base[260]; char ext[64];
    strncpy(base, name, sizeof(base)-1); base[sizeof(base)-1]=0;
    ext[0]=0;
    char *dot = strrchr(base, '.');
    if (dot && dot != base) { strncpy(ext, dot, sizeof(ext)-1); ext[sizeof(ext)-1]=0; *dot=0; }
    snprintf(out, outsz, "%s/%s%s", dir, base, ext);
    if (!path_exists(out)) return;
    for (int i=1;i<10000;i++) {
        snprintf(out, outsz, "%s/%s_%d%s", dir, base, i, ext);
        if (!path_exists(out)) return;
    }
}

static void set_timeouts(sock_t s, int ms) {
#ifdef _WIN32
    DWORD t = (DWORD)ms;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&t, sizeof(t));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&t, sizeof(t));
#else
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));
#endif
}

/* ---------- send worker ---------- */
static void send_transfer_run(Transfer *t) {
    char err[160] = {0};
    FILE *fp = fopen(t->path, "rb");
    if (!fp) {
        snprintf(err, sizeof(err), "无法打开文件: %s", t->filename);
        log_addf("发送失败: %s", err);
        xfer_finish(t, 0, err);
        return;
    }
#ifdef _WIN32
    _fseeki64(fp, 0, SEEK_END);
    unsigned long long size = (unsigned long long)_ftelli64(fp);
    _fseeki64(fp, 0, SEEK_SET);
#else
    fseeko(fp, 0, SEEK_END);
    unsigned long long size = (unsigned long long)ftello(fp);
    fseeko(fp, 0, SEEK_SET);
#endif
    sock_t sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == SOCK_INVALID) {
        snprintf(err, sizeof(err), "套接字创建失败 (%d)", sock_last_error());
        log_addf("发送失败: %s", err);
        xfer_finish(t, 0, err);
        fclose(fp);
        return;
    }
    set_timeouts(sock, 10000);
    lock_acquire();
    t->sock = sock;
    t->total = size;
    lock_release();

    struct sockaddr_in addr; memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)t->port);
    inet_pton(AF_INET, t->ip, &addr.sin_addr);
    int failed = 0;
    int last_err = 0;
    if (connect(sock, (struct sockaddr*)&addr, sizeof(addr)) != 0) {
        last_err = sock_last_error();
        snprintf(err, sizeof(err), "连接 %s:%d 失败 (%d)", t->ip, t->port, last_err);
        failed = 1;
    }
    if (!failed) {
        char header[1024];
        int hl = snprintf(header, sizeof(header), "NAME %s\nSIZE %llu\n\n", t->filename, size);
        int off = 0;
        while (off < hl && g_running) {
            int n = send(sock, header + off, hl - off, 0);
            if (n <= 0) {
                if (sock_would_block()) continue;
                last_err = sock_last_error();
                failed = 1; break;
            }
            off += n;
        }
    }
    unsigned long long bytes = 0;
    if (!failed) {
        char buf[32768];
        while (g_running && bytes < size) {
            size_t want = sizeof(buf);
            if (size - bytes < want) want = (size_t)(size - bytes);
            size_t rd = fread(buf, 1, want, fp);
            if (rd == 0) break;
            size_t sent = 0;
            while (sent < rd) {
                int n = send(sock, buf + sent, (int)(rd - sent), 0);
                if (n <= 0) {
                    if (sock_would_block()) continue;
                    last_err = sock_last_error();
                    failed = 1; break;
                }
                sent += (size_t)n;
                bytes += (unsigned long long)n;
                lock_acquire(); t->bytes = bytes; lock_release();
            }
            if (failed) break;
        }
    }
    if (failed) {
        snprintf(err, sizeof(err), "发送失败 (%d)，已发 %llu 字节", last_err ? last_err : sock_last_error(), bytes);
        log_addf("发送失败: %s -> %s", err, t->ip);
        xfer_finish(t, 0, err);
    } else if (g_running && bytes >= size) {
        snprintf(err, sizeof(err), "发送完成，共 %llu 字节", bytes);
        log_addf("文件发送成功 (%llu 字节) -> %s", bytes, t->ip);
        xfer_finish(t, 1, err);
    } else {
        snprintf(err, sizeof(err), "发送中断 (%llu / %llu 字节)", bytes, size);
        log_addf("发送中断: %s -> %s", err, t->ip);
        xfer_finish(t, 0, err);
    }
    fclose(fp);
    lock_acquire();
    sock_close(t->sock);
    t->sock = SOCK_INVALID;
    lock_release();
}

/* ---------- receive worker ---------- */
static void recv_transfer_run(Transfer *t) {
    /* blocking socket + generous timeout: a slow peer or disk flush on large
       files must not be mistaken for a dropped connection */
    set_timeouts(t->sock, 30000);
    char header[1024];
    int hlen = 0;
    char *end = NULL;
    while (g_running && !end) {
        int space = (int)sizeof(header) - 1 - hlen;
        if (space <= 0) { log_addf("文件头过大，已断开"); xfer_finish(t, 0, "文件头过大"); goto done; }
        int n = recv(t->sock, header + hlen, space, 0);
        if (n <= 0) {
            if (sock_would_block()) continue;
            log_addf("对方在发送文件头前断开 (%d)", sock_last_error());
            xfer_finish(t, 0, "连接已断开"); goto done;
        }
        hlen += n;
        header[hlen] = 0;
        end = strstr(header, "\n\n");
    }
    if (!end || !g_running) { xfer_finish(t, 0, "接收中断"); goto done; }
    *end = 0;
    char fname[260] = {0};
    unsigned long long size = 0;
    char *line = header;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if (strncmp(line, "NAME ", 5) == 0) strncpy(fname, line+5, sizeof(fname)-1);
        else if (strncmp(line, "SIZE ", 5) == 0) {
#ifdef _WIN32
            size = _strtoui64(line+5, NULL, 10);
#else
            size = strtoull(line+5, NULL, 10);
#endif
        }
        if (!nl) break;
        line = nl + 1;
    }
    if (fname[0] == 0) { log_addf("文件头无效 (缺少 NAME)"); xfer_finish(t, 0, "文件头无效"); goto done; }
    sanitize_filename(fname, t->filename, sizeof(t->filename));
    ensure_recv_dir();
    char final_path[1024], tmp_path[1024];
    make_unique_path(g_recv_dir, t->filename, final_path, sizeof(final_path));
    snprintf(tmp_path, sizeof(tmp_path), "%s.part", final_path);
    FILE *fp = fopen(tmp_path, "wb");
    if (!fp) { log_addf("无法写入文件 %s", tmp_path); xfer_finish(t, 0, "无法写入文件"); goto done; }
    lock_acquire();
    snprintf(t->path, sizeof(t->path), "%s", final_path);
    t->total = size;
    lock_release();
    unsigned long long got = 0;
    char *body = end + 2;
    int body_len = hlen - (int)(body - header);
    if ((unsigned long long)body_len > size) body_len = (int)size;
    if (body_len > 0) { fwrite(body, 1, (size_t)body_len, fp); got += (unsigned long long)body_len; }
    log_addf("正在接收 '%s' (%llu 字节)，来自 %s", t->filename, size, t->peer_ip);
    char buf[32768];
    while (g_running && got < size) {
        size_t want = sizeof(buf);
        if (size - got < want) want = (size_t)(size - got);
        int n = recv(t->sock, buf, (int)want, 0);
        if (n <= 0) {
            if (sock_would_block()) continue;
            break;
        }
        fwrite(buf, 1, (size_t)n, fp);
        got += (unsigned long long)n;
        lock_acquire(); t->bytes = got; lock_release();
    }
    fclose(fp);
    if (g_running && got >= size) {
        remove(final_path);
        rename(tmp_path, final_path);
        notify_received(t->filename, final_path);
        xfer_finish(t, 1, "接收完成");
    } else {
        log_addf("传输不完整: 已收 %llu / %llu 字节", got, size);
        remove(tmp_path);
        xfer_finish(t, 0, "接收不完整");
    }
done:
    lock_acquire();
    sock_close(t->sock);
    t->sock = SOCK_INVALID;
    lock_release();
}

static THREAD_RET send_thread(void *arg) { send_transfer_run((Transfer *)arg); THREAD_END; }
static THREAD_RET recv_thread(void *arg) { recv_transfer_run((Transfer *)arg); THREAD_END; }

/* Start a concurrent send; on success returns 1 (in headless mode runs synchronously). */
static int start_send(const char *ip, int port, const char *path, char *err, size_t errsz) {
    lock_acquire();
    int wait = rate_wait(ip, 1);
    if (wait > 0) {
        snprintf(err, errsz, "发送过于频繁：与 %s 之间每 %.0f 秒最多 1 个文件，还需等待 %d 秒",
                 ip, COOLDOWN_SEC, wait);
        lock_release();
        return 0;
    }
    int idx = xfer_claim(0, ip, port, path);
    if (idx < 0) {
        snprintf(err, errsz, "并发任务已满，请稍后再试");
        lock_release();
        return 0;
    }
    Transfer *t = &g_xfers[idx];
    rate_mark(ip, 1);
    lock_release();
    if (g_headless) {
        send_transfer_run(t);
        snprintf(err, errsz, "%s", t->status);
        return t->ok;
    }
    thread_t th;
    if (!thread_start(&th, send_thread, t)) {
        xfer_finish(t, 0, "线程创建失败");
        snprintf(err, errsz, "线程创建失败");
        return 0;
    }
    lock_acquire(); t->thread = th; lock_release();
    log_addf("已启动并发发送到 %s:%d -> %s", ip, port, t->path);
    return 1;
}

/* Accept pending connections and give each one its own receive worker thread. */
static void recv_listen_poll(sock_t listen_sock) {
    for (int k = 0; k < 16; k++) {
        struct sockaddr_in from; socklen_t fl = sizeof(from);
        sock_t c = accept(listen_sock, (struct sockaddr*)&from, &fl);
        if (c == SOCK_INVALID) break;
        set_blocking(c); /* accepted sockets inherit O_NONBLOCK from the listener on Windows */
        char ip[64] = "?";
        inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip));
        lock_acquire();
        int wait = rate_wait(ip, 0);
        int idx = wait > 0 ? -1 : xfer_claim(1, ip, TCP_PORT, "");
        if (idx >= 0) {
            rate_mark(ip, 0);
            g_xfers[idx].sock = c;
        }
        lock_release();
        if (wait > 0) {
            log_addf("接收受限：与 %s 之间每 %.0f 秒最多接收 1 个文件，已拒绝传输", ip, COOLDOWN_SEC);
            sock_close(c);
            continue;
        }
        if (idx < 0) {
            log_addf("并发接收任务已满，已拒绝来自 %s 的传输", ip);
            sock_close(c);
            continue;
        }
        Transfer *t = &g_xfers[idx];
        log_addf("收到来自 %s 的连接，已启动并发接收", ip);
        thread_t th;
        if (!thread_start(&th, recv_thread, t)) {
            xfer_finish(t, 0, "线程创建失败");
            lock_acquire(); sock_close(t->sock); t->sock = SOCK_INVALID; lock_release();
            log_addf("接收线程创建失败");
        } else {
            lock_acquire(); t->thread = th; lock_release();
        }
    }
}

static void xfers_cleanup(void) {
    double now = now_sec();
    for (int i = 0; i < MAX_XFERS; i++) {
        Transfer *t = &g_xfers[i];
        lock_acquire();
        int done = t->used && t->done;
        double dt = done ? now - t->done_time : 0.0;
        thread_t th = t->thread;
        if (done && dt > XFER_KEEP_SEC) {
            memset(t, 0, sizeof(*t));
            t->sock = SOCK_INVALID;
        }
        lock_release();
        if (done && dt > XFER_KEEP_SEC) thread_join(th);
    }
}

static void xfers_shutdown(void) {
    lock_acquire();
    for (int i = 0; i < MAX_XFERS; i++) {
        Transfer *t = &g_xfers[i];
        if (t->used && t->sock != SOCK_INVALID) {
            sock_close(t->sock);
            t->sock = SOCK_INVALID;
        }
    }
    lock_release();
    for (int i = 0; i < MAX_XFERS; i++) {
        if (g_xfers[i].used && g_xfers[i].thread) {
            thread_join(g_xfers[i].thread);
            g_xfers[i].thread = 0;
        }
    }
}

/* Draw active/recent transfers; returns next free Y coordinate. */
static int xfers_draw(int x, int y, int w) {
    int drawn = 0;
    lock_acquire();
    for (int i = 0; i < MAX_XFERS && drawn < 5; i++) {
        Transfer *t = &g_xfers[i];
        if (!t->used) continue;
        char line[420];
        snprintf(line, sizeof(line), "[%s] %s", t->kind == 0 ? "发送" : "接收",
                 t->filename[0] ? t->filename : "(等待文件头)");
        Color col = t->done ? (t->ok ? (Color){150,240,160,255} : (Color){240,140,140,255})
                            : (Color){255,220,120,255};
        draw_text_ellipsis(line, x + 8, y, 15, w - 16, col);
        y += 18;
        if (t->done) {
            char st[300];
            snprintf(st, sizeof(st), "%s  (%llu / %llu 字节)", t->status, t->bytes, t->total);
            draw_text_ellipsis(st, x + 8, y, 13, w - 16, (Color){160,180,190,255});
            y += 15;
        } else if (t->total > 0) {
            float frac = (float)((double)t->bytes / (double)t->total);
            if (frac > 1.0f) frac = 1.0f;
            Rectangle bar = {(float)x + 8, (float)y, (float)w - 16, 8};
            DrawRectangleRec(bar, (Color){60,60,60,255});
            Rectangle fill = bar; fill.width = bar.width * frac;
            DrawRectangleRec(fill, t->kind == 0 ? (Color){80,180,120,255} : (Color){120,160,220,255});
            y += 12;
        } else {
            draw_text_ellipsis(t->status, x + 8, y, 13, w - 16, (Color){160,180,190,255});
            y += 15;
        }
        drawn++;
    }
    lock_release();
    return y;
}

static int text_width(const char *text, int fontSize) {
    return (int)MeasureTextEx(g_font, text, (float)fontSize, 1.0f).x;
}
static void draw_txt(const char *text, int x, int y, int fontSize, Color color) {
    DrawTextEx(g_font, text, (Vector2){(float)x, (float)y}, (float)fontSize, 1.0f, color);
}

static void draw_text_ellipsis(const char *text, int x, int y, int fontSize, int maxWidth, Color color) {
    if (text_width(text, fontSize) <= maxWidth) { draw_txt(text, x, y, fontSize, color); return; }
    char buf[512]; snprintf(buf, sizeof(buf), "%s", text);
    utf8_truncate(buf, sizeof(buf));
    int len = (int)strlen(buf);
    while (len > 0) {
        /* step back to the start of the last UTF-8 character, never cut mid-character */
        int prev = len - 1;
        while (prev > 0 && ((unsigned char)buf[prev] & 0xC0) == 0x80) prev--;
        len = prev;
        buf[len] = 0;
        char tmp[520]; snprintf(tmp,sizeof(tmp),"%s...", buf);
        if (text_width(tmp, fontSize) <= maxWidth) { draw_txt(tmp, x, y, fontSize, color); return; }
    }
    draw_txt("...", x, y, fontSize, color);
}

static int button(Rectangle r, const char *label, int enabled) {
    Vector2 m = g_mouse;
    int hover = CheckCollisionPointRec(m, r);
    Color bg = enabled ? (hover ? (Color){70,130,180,255} : (Color){50,100,150,255}) : (Color){80,80,80,255};
    if (hover && enabled) DrawRectangleLinesEx(r, 2, RAYWHITE);
    DrawRectangleRec(r, bg);
    int tw = text_width(label, 20);
    draw_txt(label, (int)(r.x + (r.width - tw)/2), (int)(r.y + (r.height - 20)/2), 20, enabled ? RAYWHITE : GRAY);
    return enabled && hover && IsMouseButtonPressed(MOUSE_LEFT_BUTTON);
}

static int run_headless_send(const char *ip, int port, const char *path) {
    g_headless = 1;
#ifdef _WIN32
    AttachConsole(ATTACH_PARENT_PROCESS);
    SetConsoleOutputCP(65001); /* UTF-8 console output */
    fflush(stdout);
#endif
    net_init();
    lock_init();
    char err[256] = {0};
    int ok = start_send(ip, port, path, err, sizeof(err));
    printf("%s\n", err);
    fflush(stdout);
    lock_destroy();
    net_cleanup();
    return ok ? 0 : 1;
}

static int app_main(int argc, char **argv) {
#ifdef _WIN32
    SetConsoleOutputCP(65001);
#endif
    setlocale(LC_ALL, ".UTF8");
    init_recv_dir();
    /* Optional headless mode: lan_share --send <ip> <file> [port] */
    if (argc >= 4 && strcmp(argv[1], "--send") == 0) {
        int port = (argc >= 5) ? atoi(argv[4]) : TCP_PORT;
        return run_headless_send(argv[2], port > 0 ? port : TCP_PORT, argv[3]);
    }
    net_init();
    lock_init();
#ifdef _WIN32
    enable_dpi_awareness();
#endif
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI);
    InitWindow(980, 640, "局域网互传 - LAN Share");
    {   /* window / taskbar icon from embedded ico.png (works on Windows and Linux) */
        Image icon = LoadImageFromMemory(".png", EMBEDDED_ICON_PNG, EMBEDDED_ICON_PNG_SIZE);
        if (icon.data) { SetWindowIcon(icon); UnloadImage(icon); }
    }
    g_font = LoadFontFromMemory(".ttf", EMBEDDED_FONT, EMBEDDED_FONT_SIZE, 64, (int *)EMBEDDED_CODEPOINTS, EMBEDDED_CODEPOINT_COUNT);
    if (g_font.texture.id == 0) g_font = GetFontDefault();
    SetTextureFilter(g_font.texture, TEXTURE_FILTER_BILINEAR);
    SetTargetFPS(60);
#ifdef _WIN32
    tray_init();
    if (!g_tray_added) log_addf("系统托盘提示不可用，仍将显示窗口内提示");
#endif

    char self_ip[64]; get_local_ip(self_ip, sizeof(self_ip));
    BcastList bcasts; get_broadcasts(&bcasts);
    {
        char binfo[512] = {0};
        for (int i=0;i<bcasts.count;i++) {
            char tmp[32];
            struct sockaddr_in a; memset(&a,0,sizeof(a)); a.sin_addr.s_addr = bcasts.addrs[i];
            inet_ntop(AF_INET, &a.sin_addr, tmp, sizeof(tmp));
            strncat(binfo, tmp, sizeof(binfo)-strlen(binfo)-1);
            strncat(binfo, " ", sizeof(binfo)-strlen(binfo)-1);
        }
        log_addf("广播地址: 255.255.255.255 %s", binfo);
    }
    const char *self_name = get_username();

    Peer peers[MAX_PEERS]; int peer_count = 0;
    memset(peers, 0, sizeof(peers));

    sock_t udp = udp_make_socket();
    sock_t listen_sock = tcp_listen(TCP_PORT);

    char selected_path[1024] = {0};
    int selected_peer = -1; /* index into peers[] */
    double last_beacon = -1000.0;
    double last_prune = 0.0;
    char manual_ip[64] = {0};
    int manual_ip_len = 0;
    int manual_focus = 0;

    log_addf("本机 IP: %s  名称: %s", self_ip, self_name);
    log_addf("把文件拖进窗口，选择对方后点击「发送文件」。");
    log_addf("接收的文件保存在系统下载文件夹: %s", g_recv_dir);

    while (!WindowShouldClose()) {
        double t = now_sec();
        if (t - last_beacon >= BEACON_INTERVAL) {
            if (udp != SOCK_INVALID) udp_send_beacon(udp, self_name, self_ip, &bcasts);
            last_beacon = t;
        }
        if (t - last_prune >= 1.0) { peers_prune(peers, peer_count, t); last_prune = t; }

        if (udp != SOCK_INVALID) udp_poll(udp, peers, &peer_count, self_ip);
        if (listen_sock != SOCK_INVALID) recv_listen_poll(listen_sock);
        xfers_cleanup();

        /* dropped files */
        if (IsFileDropped()) {
            FilePathList dropped = LoadDroppedFiles();
            if (dropped.count > 0) {
                strncpy(selected_path, dropped.paths[0], sizeof(selected_path)-1);
                selected_path[sizeof(selected_path)-1]=0;
                log_addf("已选择文件: %s", selected_path);
            }
            UnloadDroppedFiles(dropped);
        }

        /* manual IP input */
        if (manual_focus) {
            int ch = GetCharPressed();
            while (ch > 0) {
                if (ch >= 32 && ch <= 126 && manual_ip_len < (int)sizeof(manual_ip)-1) {
                    manual_ip[manual_ip_len++] = (char)ch;
                    manual_ip[manual_ip_len] = 0;
                }
                ch = GetCharPressed();
            }
            if (IsKeyPressed(KEY_BACKSPACE) && manual_ip_len > 0) { manual_ip[--manual_ip_len]=0; }
        }

        /* layout: logical BASE_W x BASE_H scaled uniformly to fit the window.
           raylib 5.5's Win32 GLFW resize callback can leave glViewport/screen size
           one resize behind (and switches them to framebuffer pixels under HIGHDPI).
           Sync the viewport to the real physical client size every frame, and derive
           logical coordinates using the DPI scale applied by BeginDrawing(). */
        Vector2 dpi = GetWindowScaleDPI();
        int fbW, fbH;
#ifdef _WIN32
        LAN_RECT rc;
        GetClientRect((HWND)GetWindowHandle(), &rc);
        fbW = (int)rc.right; fbH = (int)rc.bottom;
#else
        fbW = GetRenderWidth(); fbH = GetRenderHeight();
#endif
        if (fbW < 1 || fbH < 1) { fbW = GetRenderWidth(); fbH = GetRenderHeight(); }
        rlViewport(0, 0, fbW, fbH);
        rlMatrixMode(RL_PROJECTION);
        rlLoadIdentity();
        rlOrtho(0, (double)fbW, (double)fbH, 0, 0.0, 1.0);
        rlMatrixMode(RL_MODELVIEW);
        rlLoadIdentity();
        int winW = (int)(fbW / (dpi.x > 0.01f ? dpi.x : 1.0f) + 0.5f);
        int winH = (int)(fbH / (dpi.y > 0.01f ? dpi.y : 1.0f) + 0.5f);
        int W = BASE_W;
        int H = BASE_H;
        float sw = (float)winW / (float)BASE_W;
        float sh = (float)winH / (float)BASE_H;
        g_scale = (sw < sh) ? sw : sh;
        if (g_scale < 0.25f) g_scale = 0.25f;
        g_ox = ((float)winW - (float)BASE_W * g_scale) * 0.5f;
        g_oy = ((float)winH - (float)BASE_H * g_scale) * 0.5f;
        Vector2 raw_mp = GetMousePosition();
        g_mouse.x = (raw_mp.x - g_ox) / g_scale;
        g_mouse.y = (raw_mp.y - g_oy) / g_scale;
        int margin = 20;
        int leftW = 420;
        int rightX = margin + leftW + 20;
        int rightW = W - rightX - margin;
        if (rightW < 200) rightW = 200;

        /* peer list hit test */
        Vector2 mp = g_mouse;
        if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
            manual_focus = 0;
            int y = 150;
            for (int i=0;i<peer_count;i++) {
                if (!peers[i].active) continue;
                Rectangle r = {(float)margin, (float)y, (float)leftW, 28};
                if (CheckCollisionPointRec(mp, r)) { selected_peer = i; }
                y += 30;
            }
            Rectangle ipBox = {(float)margin, (float)(H - 140), 260, 30};
            if (CheckCollisionPointRec(mp, ipBox)) manual_focus = 1;
        }

        /* send button setup */
        Rectangle sendBtn = {(float)margin, (float)(H - 90), 180, 40};
        Rectangle clearBtn = {(float)margin + 200, (float)(H - 90), 140, 40};
        const char *target_ip = NULL; int target_port = TCP_PORT;
        if (selected_peer >= 0 && selected_peer < peer_count && peers[selected_peer].active) {
            target_ip = peers[selected_peer].ip; target_port = peers[selected_peer].tcp_port;
        } else if (manual_ip_len > 0) {
            target_ip = manual_ip; target_port = TCP_PORT;
        }
        int wait_sec = 0;
        if (target_ip) { lock_acquire(); wait_sec = rate_wait(target_ip, 1); lock_release(); }
        char sendLabel[64];
        if (wait_sec > 0) snprintf(sendLabel, sizeof(sendLabel), "请等待 %d 秒", wait_sec);
        else snprintf(sendLabel, sizeof(sendLabel), "发送文件");
        int canSend = (selected_path[0] != 0) && target_ip && wait_sec == 0;

        BeginDrawing();
        ClearBackground((Color){30,32,40,255});
        rlPushMatrix();
        rlTranslatef(g_ox, g_oy, 0.0f);
        rlScalef(g_scale, g_scale, 1.0f);

        /* buttons (must be drawn inside BeginDrawing/EndDrawing) */
        if (button(sendBtn, sendLabel, canSend)) {
            if (target_ip && selected_path[0]) {
                char err[256] = {0};
                if (!start_send(target_ip, target_port, selected_path, err, sizeof(err)))
                    log_addf("发送失败: %s", err);
            }
        }
        if (button(clearBtn, "清空文件", selected_path[0] != 0)) {
            selected_path[0] = 0;
            log_addf("已清空所选文件");
        }

        draw_txt("局域网互传", margin, 16, 32, RAYWHITE);
        draw_txt(TextFormat("本机: %s (%s)   TCP %d / UDP %d", self_name, self_ip, TCP_PORT, UDP_PORT), margin, 56, 18, (Color){180,200,220,255});

        /* left: peers */
        draw_txt("局域网设备 (自动发现):", margin, 100, 20, (Color){220,220,180,255});
        int y = 150;
        int activeN = 0;
        for (int i=0;i<peer_count;i++) {
            if (!peers[i].active) continue;
            activeN++;
            Rectangle r = {(float)margin, (float)y, (float)leftW, 28};
            int sel = (i == selected_peer);
            if (sel) DrawRectangleRec(r, (Color){60,90,60,255});
            else if (CheckCollisionPointRec(mp, r)) DrawRectangleRec(r, (Color){50,55,65,255});
            const char *nm = peers[i].name[0] ? peers[i].name : "(未知)";
            draw_txt(TextFormat("%s  -  %s:%d", nm, peers[i].ip, peers[i].tcp_port), margin + 8, y+5, 18, sel ? (Color){180,255,180,255} : RAYWHITE);
            y += 30;
            if (y > H - 200) break;
        }
        if (activeN == 0) draw_txt("暂未发现设备，请确保对方也运行本程序", margin, 150, 18, GRAY);

        /* manual IP */
        draw_txt("或手动输入对方 IP:", margin, H - 170, 18, (Color){220,220,180,255});
        Rectangle ipBox = {(float)margin, (float)(H - 140), 260, 30};
        DrawRectangleRec(ipBox, manual_focus ? (Color){70,70,90,255} : (Color){50,50,60,255});
        DrawRectangleLinesEx(ipBox, 1, manual_focus ? RAYWHITE : GRAY);
        draw_txt(manual_ip_len ? manual_ip : "例如 192.168.1.42", margin+8, H-134, 18, manual_ip_len ? RAYWHITE : GRAY);

        /* selected file */
        draw_txt("待发送文件 (把文件拖进窗口):", margin, H - 240, 18, (Color){220,220,180,255});
        Rectangle fileBox = {(float)margin, (float)(H - 215), (float)leftW, 30};
        DrawRectangleRec(fileBox, (Color){50,50,60,255});
        DrawRectangleLinesEx(fileBox, 1, GRAY);
        draw_text_ellipsis(selected_path[0] ? selected_path : "(未选择)", margin+8, H-209, 18, leftW-16, selected_path[0] ? (Color){180,255,220,255} : GRAY);

        /* right: status / log */
        draw_txt("状态 / 日志:", rightX, 100, 20, (Color){220,220,180,255});
        draw_text_ellipsis(TextFormat("下载目录: %s", g_recv_dir), rightX, 70, 14, rightW, (Color){150,170,190,255});
        Rectangle logBox = {(float)rightX, 130, (float)rightW, (float)(H - 180)};
        DrawRectangleRec(logBox, (Color){20,22,28,255});
        DrawRectangleLinesEx(logBox, 1, (Color){80,80,90,255});

        /* concurrent transfers */
        int sy = xfers_draw(rightX, 140, rightW);
        if (sy > 140) sy += 4;

        /* log: copy under the lock so worker threads never race with drawing */
        static char log_snap[MAX_LOG][256];
        int log_count;
        lock_acquire();
        log_count = g_log.count;
        if (log_count > 0) memcpy(log_snap, g_log.lines, (size_t)log_count * sizeof(log_snap[0]));
        lock_release();
        int maxLines = ((H - 180) - (sy - 130) - 10) / 18;
        if (maxLines < 1) maxLines = 1;
        int start = log_count - maxLines;
        if (start < 0) start = 0;
        int ly = sy + 6;
        for (int i=start; i<log_count; i++) {
            draw_text_ellipsis(log_snap[i], rightX + 8, ly, 16, rightW - 16, (Color){200,200,200,255});
            ly += 18;
        }

        draw_txt("提示: 两台电脑需在同一局域网，并放行端口 52524/52525", margin, H - 30, 16, (Color){160,160,160,255});

        /* receive notification banner (click to dismiss) */
        char notice[512]; double notice_until;
        lock_acquire();
        snprintf(notice, sizeof(notice), "%s", g_notice);
        notice_until = g_notice_until;
        lock_release();
        if (notice[0] && now_sec() < notice_until) {
            Rectangle nb = {(float)(W - 400), 12, 380, 70};
            DrawRectangleRec(nb, (Color){30,90,55,255});
            DrawRectangleLinesEx(nb, 2, (Color){120,240,150,255});
            draw_txt("新文件已接收", (int)nb.x + 12, (int)nb.y + 8, 18, (Color){195,255,205,255});
            draw_text_ellipsis(notice, (int)nb.x + 12, (int)nb.y + 34, 16, (int)nb.width - 24, RAYWHITE);
            if (CheckCollisionPointRec(mp, nb) && IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
                lock_acquire(); g_notice_until = 0; lock_release();
            }
        }

        rlPopMatrix();
        EndDrawing();
    }

    /* cleanup */
    g_running = 0;
    if (listen_sock != SOCK_INVALID) sock_close(listen_sock);
    xfers_shutdown();
#ifdef _WIN32
    tray_cleanup();
#endif
    if (udp != SOCK_INVALID) sock_close(udp);
    if (g_font.texture.id != GetFontDefault().texture.id) UnloadFont(g_font);
    CloseWindow();
    lock_destroy();
    net_cleanup();
    return 0;
}














#ifdef _WIN32
static char *wide_to_utf8(const wchar_t *w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return NULL;
    char *out = (char *)malloc((size_t)n);
    if (out) WideCharToMultiByte(CP_UTF8, 0, w, -1, out, n, NULL, NULL);
    return out;
}
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR lpCmdLine, int nCmdShow) {
    (void)hInstance; (void)hPrevInstance; (void)lpCmdLine; (void)nCmdShow;
    int argc = 0;
    LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
    char **argv = (char **)calloc((size_t)(argc > 0 ? argc : 1), sizeof(char *));
    if (wargv && argv) {
        for (int i = 0; i < argc; i++) argv[i] = wide_to_utf8(wargv[i]);
    }
    int rc = app_main(argc, argv);
    if (argv) {
        for (int i = 0; i < argc; i++) free(argv[i]);
        free(argv);
    }
    if (wargv) LocalFree(wargv);
    return rc;
}
#else
int main(int argc, char **argv) { return app_main(argc, argv); }
#endif
