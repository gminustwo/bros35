// Online play: where the game's connections go - see online.h.
#include "online.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../rt.h"
#include "../settings.h"
#include "localnex.h"
#include "../../server/server.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET hsock;
#define BAD_SOCK INVALID_SOCKET
#define sock_close closesocket
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
typedef int hsock;
#define BAD_SOCK (-1)
#define sock_close close
#endif

// ---------------------------------------------------------------- this host's sockets
static pthread_once_t g_net_once = PTHREAD_ONCE_INIT;
static void net_once(void) {
#ifdef _WIN32
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w)) LOG("[net] Winsock didn't start (%d)\n", WSAGetLastError());
#endif
}
void net_host_init(void) { pthread_once(&g_net_once, net_once); }

uint32_t net_local_ipv4(void) {
    net_host_init();
    hsock s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == BAD_SOCK) return 0;
    struct sockaddr_in to = {0}, me = {0};
    to.sin_family = AF_INET;
    to.sin_port = htons(9);
    to.sin_addr.s_addr = htonl(0x33B21DC2);  // (any public address: a UDP "connect" only picks the route)
    socklen_t ml = sizeof me;
    uint32_t ip = 0;
    if (connect(s, (struct sockaddr *)&to, sizeof to) == 0 && getsockname(s, (struct sockaddr *)&me, &ml) == 0)
        ip = me.sin_addr.s_addr;
    sock_close(s);
    return ip;
}

// ---------------------------------------------------------------- Nintendo's online names
static bool ends_with(const char *s, const char *suffix) {
    size_t a = strlen(s), b = strlen(suffix);
    if (a < b) return false;
    for (size_t i = 0; i < b; i++)
        if ((s[a - b + i] | 0x20) != (suffix[i] | 0x20)) return false;
    return true;
}

bool online_is_game_name(const char *host) {
    if (!host || !*host) return false;
    static const char *const doms[] = {".nintendo.net", ".nintendo.com", ".nintendowifi.net", ".nintendo.co.jp"};
    for (size_t i = 0; i < sizeof doms / sizeof *doms; i++)
        if (ends_with(host, doms[i])) return true;
    return false;
}

typedef struct { char ip[64]; time_t expires; } Resolved;

static bool resolve_cached(const char *name, Resolved *c) {
    time_t now = time(NULL);
    if (c->ip[0] && now < c->expires) return true;
    net_host_init();
    struct addrinfo hints = {0}, *res = NULL;
    hints.ai_family = AF_INET;
    if (getaddrinfo(name, NULL, &hints, &res) == 0 && res) {
        struct sockaddr_in *sa = (struct sockaddr_in *)res->ai_addr;
        char ip[64];
        inet_ntop(AF_INET, &sa->sin_addr, ip, sizeof ip);
        if (strcmp(ip, c->ip)) LOG("[net] %s is %s\n", name, ip);
        snprintf(c->ip, sizeof c->ip, "%s", ip);
        c->expires = now + 600;
        freeaddrinfo(res);
        return true;
    }
    LOG("[net] %s couldn't be looked up%s\n", name, c->ip[0] ? ": the address found before is used" : "");
    c->expires = now + 30;
    return c->ip[0] != 0;
}

// ---------------------------------------------------------------- a bros35 server (bros35-server, docs/server.md)
bool online_server_set(void) { return g_settings.online_server[0] != 0; }
bool custom_server_active(void) { return online_server_set() && !local_match_active(); }

// host and port from Settings.online_server ("host" or "host:port"); port defaults to SERVER_DEFAULT_PORT
static void custom_server_parts(char *host, size_t hn, uint16_t *port) {
    snprintf(host, hn, "%s", g_settings.online_server);
    *port = SERVER_DEFAULT_PORT;
    char *colon = strrchr(host, ':');
    if (colon) {
        *colon = 0;
        int p = atoi(colon + 1);
        if (p > 0 && p < 65536) *port = (uint16_t)p;
    }
}

// the server's IPv4 (network order), resolved and cached; 0 if it can't be looked up
static uint32_t custom_server_ip(void) {
    static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
    static Resolved c;
    static char last[128];
    char host[128];
    uint16_t port;
    custom_server_parts(host, sizeof host, &port);
    struct in_addr lit;
    uint32_t ip = 0;
    pthread_mutex_lock(&lk);
    if (strcmp(last, host)) { c.ip[0] = 0, c.expires = 0; snprintf(last, sizeof last, "%s", host); }
    if (inet_pton(AF_INET, host, &lit) == 1) ip = lit.s_addr;
    else if (resolve_cached(host, &c) && inet_pton(AF_INET, c.ip, &lit) == 1) ip = lit.s_addr;
    pthread_mutex_unlock(&lk);
    return ip;
}

bool custom_server_map_connect(uint32_t ip_net, uint16_t port, uint32_t *real_ip, uint16_t *real_port) {
    if (!custom_server_active()) return false;
    char host[128];
    uint16_t hp;
    custom_server_parts(host, sizeof host, &hp);
    uint32_t cip = custom_server_ip();
    // The server advertises its game server and relay as 10.53.53.1 / 10.53.53.2 in the station and relay URLs (the
    // same addresses the in-process bot server uses). Send those to the configured server: the NEX / secure server on
    // its port, the relay on the next one. All plain (no TLS).
    if (ip_net == LOCAL_NEX_IP && cip) { *real_ip = cip; *real_port = htons(hp); return true; }
    if (ip_net == LOCAL_RELAY_IP && cip) { *real_ip = cip; *real_port = htons((uint16_t)(hp + 1)); return true; }
    if (cip && ip_net == cip) {  // the initial game-server name resolved straight to the server (online_redirect)
        *real_ip = cip;
        *real_port = ntohs(port) == 443 ? htons(hp) : port;  // :443 websocket -> the server's port
        return true;
    }
    return false;
}

// An HTTP request to the bros35 server (server/conn.c answers GET /status, /runs, /habits and POST /runs, then
// closes): the answer's body (malloc'd, NUL-terminated), its length and its status; NULL when it can't be reached
// (connect_ms to connect, then wait_ms with nothing coming). At most max bytes. (body: a POST's, bn bytes)
char *online_server_request(const char *method, const char *path, const void *body, size_t bn, size_t *len,
                            int *status, int connect_ms, int wait_ms, size_t max) {
    *len = 0;
    if (status) *status = 0;
    uint32_t ip = custom_server_ip();
    if (!ip) return NULL;
    char host[128];
    uint16_t port;
    custom_server_parts(host, sizeof host, &port);
    net_host_init();
    hsock s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == BAD_SOCK) return NULL;
#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
#else
    int fl = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, fl | O_NONBLOCK);
#endif
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET, a.sin_port = htons(port), a.sin_addr.s_addr = ip;
    connect(s, (struct sockaddr *)&a, sizeof a);
    fd_set w;
    FD_ZERO(&w);
    FD_SET(s, &w);
    struct timeval tv = {connect_ms / 1000, (connect_ms % 1000) * 1000};
    int err = 1;
    socklen_t el = sizeof err;
    if (select((int)s + 1, NULL, &w, NULL, &tv) != 1 || getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&err, &el) || err) {
        sock_close(s);
        return NULL;
    }
#ifdef _WIN32
    nb = 0;
    ioctlsocket(s, FIONBIO, &nb);
    DWORD to = (DWORD)wait_ms;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&to, sizeof to);
#else
    fcntl(s, F_SETFL, fl);
    struct timeval rt = {wait_ms / 1000, (wait_ms % 1000) * 1000};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &rt, sizeof rt);
#endif
    char req[320];
    int rl = body ? snprintf(req, sizeof req, "%s %s HTTP/1.1\r\nHost: bros35-server\r\nContent-Type: text/plain\r\n"
                             "Content-Length: %zu\r\nConnection: close\r\n\r\n", method, path, bn)
                  : snprintf(req, sizeof req, "%s %s HTTP/1.1\r\nHost: bros35-server\r\nConnection: close\r\n\r\n",
                             method, path);
    send(s, req, rl, 0);
    for (size_t at = 0; body && at < bn;) {  // (the body: blocking, in pieces)
        int w = (int)send(s, (const char *)body + at, (int)(bn - at > 65536 ? 65536 : bn - at), 0);
        if (w <= 0) {
            sock_close(s);
            return NULL;
        }
        at += (size_t)w;
    }
    size_t cap = 65536, got = 0;
    char *buf = malloc(cap + 1);
    int k = 0;
    while (buf && got < max + 512) {
        if (got == cap) {
            char *more = realloc(buf, (cap *= 2) + 1);
            if (!more) break;
            buf = more;
        }
        if ((k = (int)recv(s, buf + got, (int)(cap - got), 0)) <= 0) break;
        got += (size_t)k;
    }
    sock_close(s);
    if (!buf) return NULL;
    buf[got] = 0;
    char *at = strstr(buf, "\r\n\r\n");
    if (!at || strncmp(buf, "HTTP/1.", 7) || k < 0) {  // (k < 0: cut off by the wait - not all of it)
        free(buf);
        return NULL;
    }
    if (status) *status = atoi(buf + 9);
    at += 4;
    *len = got - (size_t)(at - buf);
    memmove(buf, at, *len + 1);
    return buf;
}

char *online_server_get(const char *path, size_t *len, int connect_ms, int wait_ms, size_t max) {
    int status;
    char *b = online_server_request("GET", path, NULL, 0, len, &status, connect_ms, wait_ms, max);
    if (b && status != 200) free(b), b = NULL, *len = 0;
    return b;
}

// How many players wait for a match on the bros35 server (its GET /status, server/conn.c): -2 it can't be reached
// (1.5 s to connect, 1.5 s to answer), -1 it answered without saying (a server from before 2026-11-27)
int online_server_waiting(void) {
    size_t n;
    char *t = online_server_get("/status", &n, 1500, 1500, 1024);
    if (!t) return -2;
    const char *at = strstr(t, "\"waiting\":");
    int v = at ? atoi(at + 10) : -1;
    free(t);
    return v;
}

bool online_redirect(const char *host, char *ip, size_t n) {
    if (!online_is_game_name(host)) return false;
    if (!strncmp(host, "g21f12900-", 10)) local_match_decide();  // (the game server: a new online session)
    if (custom_server_active()) {  // a bros35 server: the game's online names all go to it
        uint32_t cip = custom_server_ip();
        if (cip) inet_ntop(AF_INET, &cip, ip, (socklen_t)n);
        else snprintf(ip, n, "0.0.0.0");
        return true;
    }
    snprintf(ip, n, "%s", LOCAL_NEX_IP_TEXT);  // (none set: a bot match, the game's own server on this computer)
    return true;
}

// ---------------------------------------------------------------- the player's id
// A random secret made once per install (bros35-player.id next to the settings file: bros35.ini's folder), sent with
// the player's login and with its Coin Ranking calls: a bros35 server makes the same account number of it every
// session (server/server.h pid_of_id), so the player keeps its place in Coin Ranking. It names nobody; deleting the
// file makes the player someone new.
//
// The id is one computer's. A game folder copied to another computer took its id along (seen on the cloud server
// 2026-12-17: one id from 14 addresses): those computers were one player - in a lobby twice, the relay turning one
// away, one Coin Ranking place for all. So the file says which computer each id is: line 1 the id (all a bros35
// from before 2026-12-17 reads), then "computer <stamp> <id>", one line per computer that played from it, with its
// own id (computer_stamp). A computer the file doesn't name makes an id of its own and adds its line - a folder
// shared by two systems (Windows and Linux on one PC) keeps one id for each. A file from before then names no
// computer: whose its id is, the bros35 server set says (player_check: the first computer to ask keeps it).
static pthread_mutex_t g_id_lk = PTHREAD_MUTEX_INITIALIZER;
static char g_player_id[33];
static char g_id_path[1100];
static bool g_id_used;       // (handed out: this session keeps it)
static bool g_id_unclaimed;  // (from before 2026-12-17, no computer named: player_check asks the server whose it is)

// Which computer this is, as the id file says it: 8 bytes of the SHA-1 of the system's own name for it (Windows'
// MachineGuid, macOS's host UUID, Linux's machine-id) with the id - neither can be read back from it, and it stays
// in that file and the server set. false where there is none (Android: an app's data isn't copied between devices).
static bool computer_stamp(const char *id, char out[17]) {
    char sys[128] = "";
#if defined(_WIN32)
    DWORD n = sizeof sys;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", "MachineGuid", RRF_RT_REG_SZ, NULL, sys,
                     &n) != ERROR_SUCCESS)
        sys[0] = 0;
#elif defined(__APPLE__)
    uuid_t u;
    struct timespec wait = {1, 0};
    if (!gethostuuid(u, &wait))
        for (int i = 0; i < 16; i++) snprintf(sys + 2 * i, 3, "%02x", u[i]);
#elif !defined(__ANDROID__)
    static const char *const files[] = {"/etc/machine-id", "/var/lib/dbus/machine-id"};
    for (int i = 0; i < 2 && !sys[0]; i++) {
        FILE *f = fopen(files[i], "r");
        if (!f) continue;
        if (!fgets(sys, sizeof sys, f)) sys[0] = 0;
        fclose(f);
        sys[strcspn(sys, "\r\n")] = 0;
    }
#endif
    if (!sys[0]) return false;
    extern void sha1(const void *d, size_t n, uint8_t out[20]);  // (server/util.c)
    char text[200];
    int tn = snprintf(text, sizeof text, "bros35 computer %s %s", sys, id);
    uint8_t h[20];
    sha1(text, (size_t)tn, h);
    for (int i = 0; i < 8; i++) snprintf(out + 2 * i, 3, "%02x", h[i]);
    return true;
}

static void new_id(char id[33]) {
    extern void rand_bytes(void *out, size_t n);  // (server/util.c: the system's random numbers)
    uint8_t r[16];
    rand_bytes(r, sizeof r);
    for (int i = 0; i < 16; i++) snprintf(id + 2 * i, 3, "%02x", r[i]);
}

// The id file again, with this computer's line added (id: its id, made from stamp). false: it can't be written.
static bool id_file_add(const char *first, const char *stamp, const char *id) {
    char old[4096] = "";
    size_t n = 0;
    FILE *f = fopen(g_id_path, "r");
    if (f) {
        n = fread(old, 1, sizeof old - 1, f);
        fclose(f);
    }
    old[n] = 0;
    f = fopen(g_id_path, "w");
    if (!f) return false;
    fprintf(f, "%s\n", first);
    for (char *line = strchr(old, '\n'); line && line[1]; line = strchr(line + 1, '\n'))  // (the computers named)
        if (!strncmp(line + 1, "computer ", 9)) fprintf(f, "%.*s\n", (int)strcspn(line + 1, "\r\n"), line + 1);
    fprintf(f, "computer %s %s\n", stamp, id);
    return fclose(f) == 0;
}

static void player_id_load(void) {
    snprintf(g_id_path, sizeof g_id_path, "bros35-player.id");
    const char *ini = getenv("LARECOMP_SETTINGS");  // (runtime/settings.c: test runs keep their own)
    if (ini && *ini) {
        const char *s = strrchr(ini, '/'), *b = strrchr(ini, '\\');
        if (b > s) s = b;
        if (s) snprintf(g_id_path, sizeof g_id_path, "%.*s/bros35-player.id", (int)(s - ini), ini);
    }
    char first[40] = "", id[33] = "", line[128];
    bool named = false;  // (the file names a computer)
    FILE *f = fopen(g_id_path, "r");
    if (f) {
        if (fgets(first, sizeof first, f)) first[strcspn(first, "\r\n")] = 0;
        else first[0] = 0;
        while (!id[0] && fgets(line, sizeof line, f)) {
            char stamp[20], its[40], mine[17];
            if (sscanf(line, "computer %19s %39s", stamp, its) != 2 || !pid_of_id(its)) continue;
            named = true;
            if (computer_stamp(its, mine) && !strcmp(mine, stamp)) snprintf(id, sizeof id, "%s", its);
        }
        fclose(f);
    }
    if (!pid_of_id(first)) first[0] = 0;
    char stamp[17];
    if (id[0]) {  // (this computer's own)
    } else if (first[0] && !named) {
        // (from before 2026-12-17: kept until the server says it's another computer's - unless this one has no name
        // for itself, where it stays as it is)
        snprintf(id, sizeof id, "%s", first);
        g_id_unclaimed = computer_stamp(id, stamp);
    } else if (first[0] && !computer_stamp(first, stamp)) {  // (no name for this computer: the file's, as before)
        snprintf(id, sizeof id, "%s", first);
    } else {  // (none yet, or other computers' only: one of its own)
        new_id(id);
        bool stamped = computer_stamp(id, stamp), kept;
        if (!first[0]) {
            f = fopen(g_id_path, "w");
            kept = f && fprintf(f, "%s\n", id) > 0;
            if (f) kept &= fclose(f) == 0;
            if (kept && stamped) kept = id_file_add(id, stamp, id);
        } else kept = id_file_add(first, stamp, id);
        LOG("[net] this player's id for bros35 servers: made%s (%s)\n",
            first[0] ? " for this computer - bros35-player.id came from another one" : "",
            kept ? "kept in bros35-player.id" : "not kept: the folder can't be written");
    }
    snprintf(g_player_id, sizeof g_player_id, "%s", id);
    LOG("[net] this player's account on bros35 servers: %llx%s\n", (unsigned long long)pid_of_id(g_player_id),
        g_id_unclaimed ? " (an id from before 2026-12-17, no computer named yet)" : "");
}
static void player_id_once(void) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, player_id_load);
}
const char *online_player_id(void) {
    player_id_once();
    pthread_mutex_lock(&g_id_lk);
    g_id_used = true;  // (no change from now on: the login, Coin Ranking and the bot matches' server agree)
    pthread_mutex_unlock(&g_id_lk);
    return g_player_id[0] ? g_player_id : NULL;
}
uint64_t online_player_pid(void) { return pid_of_id(online_player_id()); }

// An id from before 2026-12-17 (no computer named): the bros35 server set says whose it is (POST /player, server/
// conn.c -> ranking.c ranking_claim) - this computer's: its line is added and the server isn't asked again; another
// computer's: this one makes its own (used at once if nothing used the old one yet, else from the next start). No
// answer: asked again at the next start.
static void *player_check(void *arg) {
    (void)arg;
    char id[33], stamp[17], path[128];
    pthread_mutex_lock(&g_id_lk);
    snprintf(id, sizeof id, "%s", g_player_id);
    pthread_mutex_unlock(&g_id_lk);
    if (!computer_stamp(id, stamp)) return NULL;
    snprintf(path, sizeof path, "/player?id=%s&computer=%s", id, stamp);
    size_t len = 0;
    int status = 0;
    char *b = online_server_request("POST", path, "", 0, &len, &status, 3000, 5000, 256);
    if (!b || status != 200 || (strcmp(b, "yours") && strcmp(b, "another"))) {
        LOG("[net] whose this player's id is: no answer from the bros35 server (%s) - asked again next start\n",
            !b ? "it can't be reached, or it's from before 2026-12-17 and closes at once" : "it doesn't know");
        free(b);
        return NULL;
    }
    if (!strcmp(b, "yours")) {
        bool kept = id_file_add(id, stamp, id);
        LOG("[net] whose this player's id is: this computer's, says the bros35 server (%s)\n",
            kept ? "kept in bros35-player.id" : "not kept: the folder can't be written");
    } else {
        char mine[33], ms[17];
        new_id(mine);
        bool kept = computer_stamp(mine, ms) && id_file_add(id, ms, mine);
        pthread_mutex_lock(&g_id_lk);
        bool now = !g_id_used;
        if (now) snprintf(g_player_id, sizeof g_player_id, "%s", mine);
        pthread_mutex_unlock(&g_id_lk);
        LOG("[net] whose this player's id is: another computer's, says the bros35 server (bros35-player.id was copied) - "
            "this computer's own made (%s), account %llx %s\n", kept ? "kept in bros35-player.id" : "not kept: the "
            "folder can't be written", (unsigned long long)pid_of_id(mine), now ? "from now on" : "from the next start");
    }
    free(b);
    return NULL;
}
void online_player_check_start(void) {
    player_id_once();
    if (!g_id_unclaimed || !online_server_set()) return;
    pthread_t t;
    if (pthread_create(&t, NULL, player_check, NULL) == 0) pthread_detach(t);
}
