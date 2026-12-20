// bros35-server: the server's own numbers, for its public stats page (site/; conn.c GET /stats) - battles and players
// a day, when people play, where battles start, how they end, and the Coin Ranking's top. Only the program keeps them
// (g_cfg.stats: server/main.c), not a game's own server. Kept in <ghost_dir>/stats.txt, written again whole at most
// once a minute. Days and hours are UTC.
//
// What goes out holds no addresses and no account numbers: counts, and the names the Coin Ranking shows in the game.
#include "match.h"

#include <time.h>

#define DAYS_SENT 60     // (the page's daily charts)
#define HOURS_DAYS 28    // (its hours: the last four weeks)
#define TOP 10           // (the ranking's places sent)
#define COIN_CATEGORY 100

typedef struct {
    int32_t day;       // since 1970-01-01
    uint32_t battles;  // "GO!"s
    uint32_t together; // (those with two or more real players)
    uint32_t players;  // different players that day
    uint32_t fresh;    // (those never seen before it)
    uint32_t kos;      // knockouts by players' enemies, bots and players alike
    uint32_t wins;     // battles a real player won
    uint32_t home;     // runs sent in from bot battles on players' own computers
    uint32_t peak;     // the most players here at once
    uint32_t hours[24]; // different players starting a battle in each hour
} Day;
typedef struct { uint64_t pid; int32_t first, last, hour; uint32_t battles; } Seen;  // (days; the last battle's hour)

static pthread_mutex_t g_lk = PTHREAD_MUTEX_INITIALIZER;
static Day *g_days;
static int g_ndays, g_capdays;
static Seen *g_seen;
static int g_nseen, g_capseen;
static uint64_t g_coins, g_secs;       // coins earned, seconds played
static uint32_t g_ends[STATS_ENDS];    // how players' battles ended
static uint32_t g_courses[32];         // each battle's first course
static bool g_dirty;
static uint64_t g_t0;

static int32_t today(void) { return (int32_t)(time(NULL) / 86400); }
static void day_text(int32_t day, char out[16]) {
    time_t t = (time_t)day * 86400;
    struct tm tm;
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    strftime(out, 16, "%Y-%m-%d", &tm);
}

// (the lock held) the day's line: days come in order, so it's the last one or a new one
static Day *day_of(int32_t day) {
    if (g_ndays && g_days[g_ndays - 1].day >= day) {  // (a clock set back: the newest day)
        for (int i = g_ndays - 1; i >= 0; i--)
            if (g_days[i].day == day) return &g_days[i];
        return &g_days[g_ndays - 1];
    }
    if (g_ndays == g_capdays) {
        Day *more = realloc(g_days, sizeof *g_days * (size_t)(g_capdays = g_capdays ? g_capdays * 2 : 64));
        if (!more) abort();
        g_days = more;
    }
    Day *d = &g_days[g_ndays++];
    memset(d, 0, sizeof *d);
    d->day = day;
    return d;
}
static Seen *seen_add(uint64_t pid) {  // (the lock held)
    if (g_nseen == g_capseen) {
        Seen *more = realloc(g_seen, sizeof *g_seen * (size_t)(g_capseen = g_capseen ? g_capseen * 2 : 256));
        if (!more) abort();
        g_seen = more;
    }
    Seen *s = &g_seen[g_nseen++];
    memset(s, 0, sizeof *s);
    s->pid = pid;
    return s;
}

// ---------------------------------------------------------------- the file
static void file_path(char *out, size_t n) { snprintf(out, n, "%s/stats.txt", g_cfg.ghost_dir); }

static void save(void) {  // (the lock held)
    char path[800], tmp[820];
    file_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    make_dir(g_cfg.ghost_dir);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# bros35 stats 1: totals (t), ends (e), courses (c), days (d), players (p) - server/stats.c\n");
    fprintf(f, "t %llu %llu\ne", (unsigned long long)g_coins, (unsigned long long)g_secs);
    for (int i = 0; i < STATS_ENDS; i++) fprintf(f, " %u", g_ends[i]);
    fprintf(f, "\nc");
    for (int i = 0; i < 32; i++) fprintf(f, " %u", g_courses[i]);
    fprintf(f, "\n");
    for (int i = 0; i < g_ndays; i++) {
        const Day *d = &g_days[i];
        fprintf(f, "d %d %u %u %u %u %u %u %u %u", d->day, d->battles, d->together, d->players, d->fresh, d->kos, d->wins,
                d->home, d->peak);
        for (int h = 0; h < 24; h++) fprintf(f, " %u", d->hours[h]);
        fprintf(f, "\n");
    }
    for (int i = 0; i < g_nseen; i++)
        fprintf(f, "p %llx %d %d %d %u\n", (unsigned long long)g_seen[i].pid, g_seen[i].first, g_seen[i].last,
                g_seen[i].hour, g_seen[i].battles);
    bool ok = !ferror(f);
    ok &= fclose(f) == 0;
    if (!ok) { remove(tmp); return; }  // (a full disk: the file from before stays)
#ifdef _WIN32
    remove(path);  // (its rename doesn't replace)
#endif
    if (rename(tmp, path) == 0) g_dirty = false;
}

static int numbers(const char *p, uint32_t *out, int max) {
    int n = 0;
    for (char *e; n < max; p = e) {
        unsigned long v = strtoul(p, &e, 10);
        if (e == p) break;
        out[n++] = (uint32_t)v;
    }
    return n;
}

void stats_init(void) {
    g_t0 = mono_ms();
    if (!g_cfg.stats) return;
    char path[800], line[600];
    file_path(path, sizeof path);
    pthread_mutex_lock(&g_lk);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        unsigned long long a, b;
        int first, last, hour;
        unsigned n;
        uint32_t v[33];
        if (sscanf(line, "t %llu %llu", &a, &b) == 2) g_coins = a, g_secs = b;
        else if (line[0] == 'e') numbers(line + 1, g_ends, STATS_ENDS);
        else if (line[0] == 'c') numbers(line + 1, g_courses, 32);
        else if (line[0] == 'd' && numbers(line + 1, v, 33) == 33) {
            Day *d = day_of((int32_t)v[0]);
            d->battles = v[1], d->together = v[2], d->players = v[3], d->fresh = v[4];
            d->kos = v[5], d->wins = v[6], d->home = v[7], d->peak = v[8];
            memcpy(d->hours, v + 9, sizeof d->hours);
        } else if (sscanf(line, "p %llx %d %d %d %u", &a, &first, &last, &hour, &n) == 5) {
            Seen *s = seen_add(a);
            s->first = first, s->last = last, s->hour = hour, s->battles = n;
        }
    }
    if (f) fclose(f);
    uint32_t battles = 0;
    for (int i = 0; i < g_ndays; i++) battles += g_days[i].battles;
    LOG("[stats] %u battles of %d players on %d days kept\n", battles, g_nseen, g_ndays);
    pthread_mutex_unlock(&g_lk);
}

// ---------------------------------------------------------------- what happens (match.c, bots.c, nex.c, ghosts.c)
void stats_battle(const uint64_t *pids, int n, int course) {
    if (!g_cfg.stats || n < 1) return;
    pthread_mutex_lock(&g_lk);
    int32_t hour = (int32_t)(time(NULL) / 3600);
    Day *d = day_of(hour / 24);
    d->battles++;
    d->together += n > 1;
    g_courses[course & 31]++;
    for (int i = 0; i < n; i++) {
        // (only an account made from a game's id is the same player next time: server.h pid_of_id)
        if (pids[i] >> 32 != 0xB2) continue;
        Seen *s = NULL;
        for (int k = 0; k < g_nseen && !s; k++)
            if (g_seen[k].pid == pids[i]) s = &g_seen[k];
        if (!s) s = seen_add(pids[i]), s->first = d->day, d->fresh++;
        if (s->last != d->day) s->last = d->day, d->players++;
        if (s->hour != hour) s->hour = hour, d->hours[hour % 24]++;
        s->battles++;
    }
    g_dirty = true;
    pthread_mutex_unlock(&g_lk);
}
void stats_end(int how, uint64_t played_ms) {
    if (!g_cfg.stats || how < 0 || how >= STATS_ENDS) return;
    pthread_mutex_lock(&g_lk);
    g_ends[how]++;
    g_secs += played_ms / 1000;
    if (how == STATS_WON) day_of(today())->wins++;
    g_dirty = true;
    pthread_mutex_unlock(&g_lk);
}
void stats_ko(void) {
    if (!g_cfg.stats) return;
    pthread_mutex_lock(&g_lk);
    day_of(today())->kos++;
    g_dirty = true;
    pthread_mutex_unlock(&g_lk);
}
void stats_coins(uint32_t coins) {
    if (!g_cfg.stats || coins > 99999) return;  // (more than a battle can give: ranking.c MAX_SCORE)
    pthread_mutex_lock(&g_lk);
    g_coins += coins;
    g_dirty = true;
    pthread_mutex_unlock(&g_lk);
}
void stats_home_run(void) {
    if (!g_cfg.stats) return;
    pthread_mutex_lock(&g_lk);
    day_of(today())->home++;
    g_dirty = true;
    pthread_mutex_unlock(&g_lk);
}

void stats_tick(void) {  // (lobby.c's thread, every 100 ms, no lock held)
    static uint64_t looked, saved;
    uint64_t now = mono_ms();
    if (!g_cfg.stats || now - looked < 1000) return;
    looked = now;
    int battles, playing;
    match_live(&battles, &playing);
    uint32_t here = (uint32_t)(playing + lobby_waiting());
    pthread_mutex_lock(&g_lk);
    if (here) {
        Day *d = day_of(today());
        if (here > d->peak) d->peak = here, g_dirty = true;
    }
    if (g_dirty && now - saved >= 60000) saved = now, save();
    pthread_mutex_unlock(&g_lk);
}

// ---------------------------------------------------------------- GET /stats
static void put(Wr *w, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(Wr *w, const char *fmt, ...) {
    char b[400];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n > 0) w_bytes(w, b, (size_t)n < sizeof b ? (size_t)n : sizeof b - 1);
}
static void put_name(Wr *w, const char *s) {  // (a player's own text: quoted as JSON)
    put(w, "\"");
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') put(w, "\\%c", c);
        else if (c < 32 || c == 127) put(w, " ");
        else w_u8(w, c);
    }
    put(w, "\"");
}
static void put_top(Wr *w, int back, int max) {
    RankTop top[TOP];
    int ranked, n = ranking_top(COIN_CATEGORY, back, top, max, &ranked);
    put(w, "{\"players\":%d,\"top\":[", ranked);
    for (int i = 0; i < n; i++) {
        put(w, "%s[", i ? "," : "");
        put_name(w, top[i].name);
        put(w, ",%u,%u]", top[i].level, top[i].score);
    }
    put(w, "]}");
}

char *stats_json(size_t *n) {
    Wr w = {0};
    int battles, playing;
    match_live(&battles, &playing);
    put(&w, "{\"v\":1,\"now\":%lld,\"up\":%llu,\"live\":{\"waiting\":%d,\"playing\":%d,\"battles\":%d}", (long long)time(NULL),
        (unsigned long long)(mono_ms() - g_t0) / 1000, lobby_waiting(), playing, battles);
    pthread_mutex_lock(&g_lk);
    uint64_t sum[5] = {0}, hours[24] = {0};
    uint32_t peak = 0;
    for (int i = 0; i < g_ndays; i++) {
        const Day *d = &g_days[i];
        const uint32_t v[5] = {d->battles, d->together, d->kos, d->wins, d->home};
        for (int k = 0; k < 5; k++) sum[k] += v[k];
        if (d->peak > peak) peak = d->peak;
        if (d->day > today() - HOURS_DAYS)
            for (int h = 0; h < 24; h++) hours[h] += d->hours[h];
    }
    put(&w, ",\"total\":{\"battles\":%llu,\"together\":%llu,\"players\":%d,\"kos\":%llu,\"wins\":%llu,\"home\":%llu,"
        "\"peak\":%u,\"coins\":%llu,\"seconds\":%llu}", (unsigned long long)sum[0], (unsigned long long)sum[1], g_nseen,
        (unsigned long long)sum[2], (unsigned long long)sum[3], (unsigned long long)sum[4], peak,
        (unsigned long long)g_coins, (unsigned long long)g_secs);
    char text[16] = "";
    if (g_ndays) day_text(g_days[0].day, text);
    put(&w, ",\"since\":\"%s\",\"days\":[", text);
    for (int i = g_ndays > DAYS_SENT ? g_ndays - DAYS_SENT : 0, first = i; i < g_ndays; i++) {
        const Day *d = &g_days[i];
        day_text(d->day, text);
        put(&w, "%s[\"%s\",%u,%u,%u,%u,%u,%u,%u,%u]", i > first ? "," : "", text, d->battles, d->together, d->players,
            d->fresh, d->kos, d->wins, d->home, d->peak);
    }
    int span = g_ndays ? today() - g_days[0].day + 1 : 1;
    put(&w, "],\"hours\":{\"days\":%d,\"players\":[", span < HOURS_DAYS ? span : HOURS_DAYS);
    for (int h = 0; h < 24; h++) put(&w, "%s%llu", h ? "," : "", (unsigned long long)hours[h]);
    put(&w, "]},\"courses\":[");
    for (int i = 0; i < 32; i++) put(&w, "%s%u", i ? "," : "", g_courses[i]);
    put(&w, "],\"ends\":{\"won\":%u,\"course\":%u,\"bot\":%u,\"player\":%u,\"left\":%u}", g_ends[STATS_WON],
        g_ends[STATS_COURSE], g_ends[STATS_BOT], g_ends[STATS_PLAYER], g_ends[STATS_LEFT]);
    pthread_mutex_unlock(&g_lk);
    int kinds[32], runs = habits_kinds(kinds);
    put(&w, ",\"enemies\":{\"runs\":%d,\"kinds\":[", runs);
    for (int i = 0; i < 32; i++) put(&w, "%s%d", i ? "," : "", kinds[i]);
    put(&w, "]},\"ranking\":{\"ends\":%lld,\"week\":", (long long)ranking_week_end());
    put_top(&w, 0, TOP);
    put(&w, ",\"last\":");
    put_top(&w, 1, 3);
    put(&w, "}}");
    *n = w.n;
    return (char *)w.b;
}
