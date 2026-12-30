// Touch screens (a phone's, a tablet's): fingers on the game's image are what nn::hid::GetTouchScreenStates answers (the
// game asks once a frame for the newest states, for up to 16 fingers), and they work the game's menus ("the game's menus
// by touch" below). runtime/hle/input.c hands the events on, after the overlay menu took its own.
//
// The Switch's screen is 1280 x 720. The game's image can be wider than 16:9 (Matching screen, ultrawide): the menus are
// laid out in its middle 16:9 part, which is what those 1280 x 720 are here; a finger beside it is left of 0 or right of
// 1279, held at the edge.
// (debug) LARECOMP_LOG_TOUCH=1: each finger put down and lifted, and what the menus make of it.
#include <SDL3/SDL.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "../hle.h"
#include "touchpad.h"

extern void vk_game_rect(float r[4]);                 // runtime/nvn/vulkan/device.c
extern bool vk_window_size(float *w, float *h);       // (the window in pixels)
extern bool menu_input_captured(void);                // runtime/ui/menu.mm: the overlay menu is up

#define MAX_FINGERS 16
#define MIN_READS 2  // a tap can be down and up between two of the game's frames: it stays this many reads

typedef struct {
    bool used, up;  // up: lifted, kept until the game has read it MIN_READS times
    SDL_FingerID id;
    int32_t number;  // the Switch's finger id: 0.. as they were put down
    int32_t x, y;
    int reads, serial;  // (serial: each touch its own)
} Finger;
static Finger fingers[MAX_FINGERS];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int64_t reads;
static int g_serial;
static int g_log = -1;

static bool logging(void) {
    if (g_log < 0) g_log = getenv("LARECOMP_LOG_TOUCH") != NULL;
    return g_log != 0;
}

// A place in the window (fractions of it) on the Switch's screen, and back
static void switch_screen(float *left, float *top, float *wide, float *high) {
    float r[4], w = 16, h = 9;
    vk_game_rect(r);
    vk_window_size(&w, &h);
    float gw = r[2] * w, gh = r[3] * h, mid = gh * 16 / 9;  // the image, and its 16:9 middle, in pixels
    float x = r[0] * w;
    if (gw > mid) x += (gw - mid) / 2;
    else mid = gw;
    *left = x / w, *top = r[1], *wide = mid / w, *high = r[3];
}
void touch_to_switch(float fx, float fy, float *x, float *y) {
    float l, t, w, h;
    switch_screen(&l, &t, &w, &h);
    *x = (fx - l) / w * 1280, *y = (fy - t) / h * 720;
}
static void to_switch(float fx, float fy, int32_t *x, int32_t *y) {
    float sx, sy;
    touch_to_switch(fx, fy, &sx, &sy);
    *x = (int32_t)(sx < 0 ? 0 : sx > 1279 ? 1279 : sx);
    *y = (int32_t)(sy < 0 ? 0 : sy > 719 ? 719 : sy);
}

void touch_event(const SDL_Event *e) {  // (the window's thread)
    pthread_mutex_lock(&lock);
    Finger *f = NULL, *empty = NULL;
    for (int i = 0; i < MAX_FINGERS; i++) {
        if (fingers[i].used && !fingers[i].up && fingers[i].id == e->tfinger.fingerID) f = &fingers[i];
        if (!fingers[i].used && !empty) empty = &fingers[i];
    }
    switch (e->type) {
    case SDL_EVENT_FINGER_DOWN:
        if (!f) f = empty;
        if (!f) break;
        *f = (Finger){.used = true, .id = e->tfinger.fingerID, .serial = ++g_serial};
        for (int i = 0; i < MAX_FINGERS; i++)  // (the lowest number no other finger has)
            if (&fingers[i] != f && fingers[i].used && fingers[i].number == f->number) f->number++, i = -1;
        to_switch(e->tfinger.x, e->tfinger.y, &f->x, &f->y);
        if (logging()) LOG("[touch] finger %d down at %d, %d\n", f->number, f->x, f->y);
        break;
    case SDL_EVENT_FINGER_MOTION:
        if (f) to_switch(e->tfinger.x, e->tfinger.y, &f->x, &f->y);
        break;
    case SDL_EVENT_FINGER_UP: case SDL_EVENT_FINGER_CANCELED:
        if (!f) break;
        if (logging()) LOG("[touch] finger %d up at %d, %d (%d reads)\n", f->number, f->x, f->y, f->reads);
        if (f->reads >= MIN_READS || e->type == SDL_EVENT_FINGER_CANCELED) f->used = false;
        else f->up = true;
        break;
    default: break;
    }
    pthread_mutex_unlock(&lock);
}

// ---- The game's menus by touch
// The game keeps the touches it reads and nothing in it looks at them: its menus only know buttons. So a finger becomes
// the buttons a player would press, read from the menus themselves (Super Mario Bros. 35 v1.0.2, main's offsets):
// - Each menu (CUI...) has a virtual update the game calls while the menu is there (vtable +0x20): ui_update notes which
//   ones a frame had. Its layouts are components (+0x138 the nn::ui2d layout, +0x26d whether it's drawn).
// - The button prompts along the bottom are objects that know their button (GUIDE, HOLD below): a finger on one holds that
//   button for as long as it stays, so the prompts to hold work as they do on a controller.
// - A tap on an item moves the menu's own cursor there with the directional buttons, a step every other frame, and
//   then presses A. The course select and the icons start with the cursor only (a second tap is A): a course costs coins.
// - A finger moved up or down scrolls: the lists by their own scroll position, the icons a row at a time.
// The layouts are 1920 x 1080 around the middle, y up. A pane: +0x18 parent, +0x28 its first child's link (child + 8; the
// next at link + 8), +0x50 size, +0x58 bit 0 visible, +0x5b where in it its position is, +0x70 its matrix (3 rows of 4),
// +0xb0 name.
// (debug) LARECOMP_TOUCH=<frame>:<x>,<y>[:<frames>[:<x2>,<y2>]];...: fingers a test puts down (on the Switch's 1280 x 720;
// beside it left of 0 or right of 1280), as many at once as it says.
#define PTR_OK(p) ((p) >= GUEST_LO && (p) < GUEST_HI && !((p) & 7))
#define VT(a) (MAIN_BASE + (a))
#define GUIDE_VT 0xd90e38     // a prompt: +8 its pane, +0xa0 which button (GUIDE_MASKS)
#define HOLD_VT 0xd90e10      // a prompt to hold: +8 its pane, +0x30 its buttons, +0x34 on
#define COMPONENT_VT 0xdd79c0
#define GUIDE_MASKS 0xb9a4cc  // 16 u32 (0x7000092aa0)

enum { G_A = 1, G_B = 2, G_X = 4, G_L = 0x10, G_R = 0x20, G_LEFT = 0x100, G_RIGHT = 0x200, G_DOWN = 0x400, G_UP = 0x800,
       G_PLUS = 0x1000, G_MINUS = 0x2000, G_LSTICK = 0x4000, G_RSTICK = 0x8000 };  // (the game's own button bits)

typedef enum { M_PLAIN, M_DIALOG, M_MAIN, M_ICONS, M_COURSES, M_OPTIONS, M_STATS, M_RANKING, M_SCROLL, M_COURSE, M_TACTICS } Kind;
typedef struct { uint32_t vtable, update; Kind kind; const char *name; } MenuClass;
static const MenuClass k_menus[] = {
    {0xd90088, 0x78990, M_MAIN, "main menu"},           {0xd90140, 0x7c8a0, M_ICONS, "icons"},
    {0xd8ec28, 0x588c0, M_COURSES, "course select"},    {0xd90430, 0x7f290, M_OPTIONS, "options"},
    {0xd90ce8, 0x91b10, M_STATS, "stats"},              {0xd90a38, 0x8bd00, M_SCROLL, "list"},
    {0xd90510, 0x87d10, M_RANKING, "ranking"},          {0xd8f1a0, 0x5b690, M_PLAIN, "pause menu"},
    {0xd8f830, 0x68ee0, M_PLAIN, "matching"},           {0xd8fd60, 0x6d620, M_PLAIN, "result"},
    {0xd8fe40, 0x706b0, M_PLAIN, "practice result"},    {0xd8f210, 0x5c850, M_PLAIN, "daily challenge done"},
    {0xd8f2d0, 0x5d5d0, M_PLAIN, "level up"},           {0xd8f350, 0x5ee60, M_PLAIN, "superior"},
    {0xd8eca0, 0x59340, M_DIALOG, "daily challenges"},  {0xd8ed60, 0x59c10, M_DIALOG, "disclaimer"},
    {0xd8ee38, 0x5a5a0, M_DIALOG, "ranking start"},     {0xd8eee0, 0x5a5a0, M_DIALOG, "dialog"},
    {0xd8ef88, 0x5a5a0, M_DIALOG, "special battle end"},{0xd8f030, 0x5ac10, M_DIALOG, "special battle open"},
    {0xd8f0f8, 0x5a5a0, M_DIALOG, "special battle"},    {0xd8f3d0, 0x5f790, M_DIALOG, "coin ranking open"},
    {0xd8f5b0, 0x63db0, M_COURSE, "battle"},            {0xd8f6c8, 0x63db0, M_COURSE, "course practice"},
    {0xd8feb0, 0x71eb0, M_TACTICS, "targeting"},
};
#define NMENUS (sizeof k_menus / sizeof *k_menus)
static GuestFn g_update[NMENUS];  // the game's own update of each

typedef struct { uint64_t o; const MenuClass *k; } Menu;
static Menu g_menus[24];  // this frame's, in the order the game updates them
static int g_nmenus;
static uint64_t g_menus_at;  // the frame of the first of them

static void ui_update(Cpu *c) {
    extern uint64_t vk_frame_counter(void);
    uint64_t o = c->x[0], vt = LD64(o), fn = LD64(vt + 0x20);
    GuestFn game = NULL;
    for (size_t i = 0; i < NMENUS; i++) {
        if (VT(k_menus[i].update) == fn) game = g_update[i];
        if (VT(k_menus[i].vtable) != vt) continue;
        pthread_mutex_lock(&lock);
        // (nobody read the touches for some frames, as while loading: those menus may be gone)
        if (!g_nmenus || vk_frame_counter() > g_menus_at + 2) g_nmenus = 0, g_menus_at = vk_frame_counter();
        if (g_nmenus < 24) g_menus[g_nmenus++] = (Menu){o, &k_menus[i]};
        pthread_mutex_unlock(&lock);
    }
    if (game) game(c);
}

void touch_hooks_init(void) {  // (each boot: game.c game_hooks_init)
    static bool hooked;
    if (hooked) return;
    hooked = true;
#ifndef __ANDROID__
    if (!getenv("LARECOMP_TOUCH") && !getenv("LARECOMP_LOG_TOUCH")) {
        int n = 0;  // (nothing to do on a PC without a touch screen)
        SDL_free(SDL_GetTouchDevices(&n));
        if (n <= 0) return;
    }
#endif
    for (size_t i = 0; i < NMENUS; i++) {
        for (size_t k = 0; k < i; k++) if (k_menus[k].update == k_menus[i].update) g_update[i] = g_update[k];
        if (g_update[i]) continue;  // (a dialog's update is shared)
        g_update[i] = dispatch_lookup(VT(k_menus[i].update));
        if (g_update[i]) hle_override(VT(k_menus[i].update), ui_update, "menu update (touch)");
        else LOG("[touch] the %s (%#x) isn't in this game code\n", k_menus[i].name, k_menus[i].update);
    }
}

static float ldf(uint64_t a) { uint32_t v = LD32(a); float f; memcpy(&f, &v, 4); return f; }
static void stf(uint64_t a, float f) { uint32_t v; memcpy(&v, &f, 4); ST32(a, v); }

static bool pane_ok(uint64_t p) { return PTR_OK(p) && LD64(p) >= VT(0xdc8000) && LD64(p) < VT(0xdc9000); }
static uint64_t pane_root(uint64_t p, bool *visible) {
    bool v = true;
    for (int i = 0; i < 32 && pane_ok(p); i++) {
        v = v && (LD8(p + 0x58) & 1);
        if (!pane_ok(LD64(p + 0x18))) break;
        p = LD64(p + 0x18);
    }
    *visible = v;
    return p;
}
static uint64_t pane_find(uint64_t p, const char *name, int depth) {  // (0: none)
    if (!pane_ok(p) || depth > 16) return 0;
    if (!strncmp((const char *)(uintptr_t)(p + 0xb0), name, 24)) return p;
    int n = 0;
    for (uint64_t k = LD64(p + 0x28); PTR_OK(k) && k != p + 0x20 && n < 200; k = LD64(k + 8), n++) {
        uint64_t f = pane_find(k - 8, name, depth + 1);
        if (f) return f;
    }
    return 0;
}
// Whether (x, y) is on the pane, grown by `more` on each side; its middle's distance in *far
static bool pane_hit(uint64_t p, float x, float y, float more, float *far) {
    bool visible;
    if (!pane_ok(p)) return false;
    pane_root(p, &visible);
    if (!visible) return false;
    float w = fabsf(ldf(p + 0x50) * ldf(p + 0x70)), h = fabsf(ldf(p + 0x54) * ldf(p + 0x84)), cx = ldf(p + 0x7c), cy = ldf(p + 0x8c);
    int base = LD8(p + 0x5b), bh = base & 3, bv = base >> 2 & 3;
    cx += bh == 1 ? w / 2 : bh == 2 ? -w / 2 : 0;
    cy += bv == 1 ? -h / 2 : bv == 2 ? h / 2 : 0;
    if (far) *far = hypotf(x - cx, y - cy);
    return fabsf(x - cx) <= w / 2 + more && fabsf(y - cy) <= h / 2 + more;
}

// A component's root pane, 0 when it isn't drawn
static uint64_t component_root(uint64_t k) {
    if (!PTR_OK(k) || LD64(k) != VT(COMPONENT_VT) || !LD8(k + 0x26d)) return 0;
    uint64_t l = LD64(k + 0x138), r = PTR_OK(l) ? LD64(l + 0x18) : 0;
    return pane_ok(r) ? r : 0;
}
static bool menu_shown(uint64_t o) {
    for (int i = 0x10; i <= 0x58; i += 8) if (component_root(LD64(o + i))) return true;
    return false;
}
static bool menu_owns(uint64_t o, uint64_t root) {
    for (int i = 0x10; i <= 0x100; i += 8) if (component_root(LD64(o + i)) == root) return true;
    return false;
}

// The button prompt under a finger: its button, 0 none. `any`: the only prompt there is, wherever the finger is.
static uint32_t guide_at(uint64_t o, float x, float y, bool any, float *best) {
    uint32_t mask = 0, only = 0;
    int shown = 0;
    for (int i = 0x18; i < 0x400; i += 8) {
        uint64_t g = LD64(o + i), vt = PTR_OK(g) ? LD64(g) : 0, p;
        if (vt != VT(GUIDE_VT) && vt != VT(HOLD_VT)) continue;
        bool visible;
        p = LD64(g + 8);
        if (!pane_ok(p) || !menu_owns(o, pane_root(p, &visible)) || !visible) continue;
        uint32_t m = vt == VT(HOLD_VT) ? (LD8(g + 0x34) ? LD32(g + 0x30) : 0)
                                       : LD32(g + 0xa0) < 16 ? LD32(VT(GUIDE_MASKS) + 4 * LD32(g + 0xa0)) : 0;
        if (!m) continue;
        if (m == (G_L | G_R)) {  // two buttons in one prompt: the finger's side
            uint64_t l = pane_find(p, "img_button_l", 0), r = pane_find(p, "img_button", 0);
            m = l && r && x < (ldf(l + 0x7c) + ldf(r + 0x7c)) / 2 ? G_L : G_R;
        }
        m &= -m;  // (one button of those that do)
        shown++, only = m;
        float far;
        if (pane_hit(p, x, y, 30, &far) && far < *best) *best = far, mask = m;
    }
    return mask ? mask : any && shown == 1 ? only : 0;
}

// Items a menu keeps as a chain: the n-th from the first, and the current one's number
static int chain_index(uint64_t cur, int prev) {
    int n = 0;
    for (uint64_t p = cur; n < 16 && PTR_OK(p) && PTR_OK(LD64(p + prev)) && LD64(p + prev) != p; n++) p = LD64(p + prev);
    return n;
}

#define COURSES 32
static int menu_current(const Menu *m) {
    uint64_t o = m->o;
    switch (m->k->kind) {
    case M_MAIN: return chain_index(LD64(o + 0x30), 0x10);
    case M_OPTIONS: return chain_index(LD64(o + 0x48), 0x30);
    case M_ICONS: return (int)LD32(o + 0x11cc);
    case M_COURSES: return (int)(LD32(o + 0x954) * 4 + LD32(o + 0x958));
    case M_STATS: {
        int n = 0;
        uint64_t p = LD64(o + 0x48), cur = LD64(o + 0x50);
        while (n < 8 && PTR_OK(p) && p != cur) p = LD64(p + 8), n++;
        return n;
    }
    default: return -1;
    }
}
// Whether the item under the cursor takes a button yet: not while it's still lighting up (0x700007d730, 0x700007f5bc;
// an animation's +0x24: playing)
static bool menu_ready(const Menu *m) {
    uint64_t item = LD64(m->o + (m->k->kind == M_MAIN ? 0x30 : 0x48)), e = PTR_OK(item) ? LD64(item + 0x18) : 0;
    if (!PTR_OK(e)) return true;
    if (m->k->kind == M_OPTIONS) return LD8(e + 0x24) != 0;  // (its own animation, once the change is over)
    static const uint8_t k_anim[] = {0x8, 0x10, 0x28};
    for (int i = 0; m->k->kind == M_MAIN && i < 3; i++) {
        uint64_t a = LD64(e + k_anim[i]);
        if (PTR_OK(a) && LD8(a + 0x24)) return false;
    }
    return true;
}
// The button that brings the cursor closer
static uint32_t menu_step(const Menu *m, int cur, int to) {
    switch (m->k->kind) {
    case M_MAIN: case M_OPTIONS: return to > cur ? G_DOWN : G_UP;
    case M_STATS: return to > cur ? G_R : G_L;
    case M_ICONS:  // (6 to a row; it waits between steps while a direction is held: not for these)
        ST32(m->o + 0x11e0, LD32(m->o + 0x11e4));
        return to / 6 != cur / 6 ? to > cur ? G_DOWN : G_UP : to > cur ? G_RIGHT : G_LEFT;
    case M_COURSES: {  // worlds 1-4 in the left half, a row each, 5-8 in the right one
        int cr = cur / 4 % 4, tr = to / 4 % 4, cc = cur / 16 * 4 + cur % 4, tc = to / 16 * 4 + to % 4;
        return tr != cr ? tr > cr ? G_DOWN : G_UP : tc > cc ? G_RIGHT : G_LEFT;
    }
    default: return 0;
    }
}
// The start item chosen on the course select (0-3)
static int course_item(uint64_t o) {
    uint64_t s = LD64(VT(LD8(o + 0x968) ? 0xe00498 : 0xe00358));
    return s >= GUEST_LO && s < GUEST_HI && !(s & 3) ? (int)LD32(s + 8) & 3 : 0;  // (4-byte aligned: not PTR_OK)
}

// What a tap does: the cursor to item `to` (-1: none), then a button
typedef struct { uint64_t o; const MenuClass *k; int to, item; uint32_t then; } Tap;
static bool tap_at(const Menu *m, float x, float y, Tap *t) {
    uint64_t o = m->o, root = component_root(LD64(o + 0x10));
    char name[24];
    *t = (Tap){o, m->k, -1, -1, 0};
    switch (m->k->kind) {
    case M_MAIN:
        if (!root) return false;
        for (int i = 0; i < 5; i++) {
            snprintf(name, sizeof name, "parts_button_%02d", i);
            uint64_t p = pane_find(root, name, 0);
            if (!p) continue;
            if (pane_hit(pane_find(p, "parts_coin_ranking", 0) ? pane_find(pane_find(p, "parts_coin_ranking", 0), "img_base", 0) : 0, x, y, 24, NULL))
                return t->to = i, t->then = G_PLUS, true;
            if (pane_hit(pane_find(p, "img_button", 0), x, y, 0, NULL)) return t->to = i, t->then = G_A, true;
        }
        if (pane_hit(pane_find(root, "img_profile_base", 0), x, y, 0, NULL)) return t->then = G_X, true;  // (Icons)
        if (pane_hit(pane_find(root, "parts_mission", 0), x, y, 10, NULL)) return t->then = G_RSTICK, true;  // (Daily Challenges)
        return false;
    case M_OPTIONS:
        for (int i = 0; root && i < 8; i++) {
            snprintf(name, sizeof name, "img_itembase_%02d", i);
            if (pane_hit(pane_find(root, name, 0), x, y, 0, NULL)) return t->to = i, t->then = G_A, true;
        }
        return false;
    case M_STATS:
        for (int i = 0; root && i < 3; i++) {
            snprintf(name, sizeof name, "img_tab_on_%02d", i);
            uint64_t on = pane_find(root, name, 0);
            snprintf(name, sizeof name, "img_tab_off_%02d", i);
            if (pane_hit(on, x, y, 12, NULL) || pane_hit(pane_find(root, name, 0), x, y, 12, NULL)) return t->to = i, true;
        }
        return false;
    case M_ICONS: {  // (the grid from its cursor, the component at +0x10: 168 apart, rows 184)
        uint64_t panel = pane_find(component_root(LD64(o + 0x28)), "img_iconselect", 0);
        if (!root || !pane_hit(panel, x, y, 0, NULL)) return false;
        int cur = menu_current(m), col = cur % 6 + (int)lroundf((x - ldf(root + 0x7c)) / 168);
        int row = cur / 6 + (int)lroundf((ldf(root + 0x8c) - y) / 184);
        if (col < 0 || col > 5 || row < 0 || row * 6 + col > 63) return false;
        t->to = row * 6 + col;
        if (t->to == cur) t->then = G_A;
        return true;
    }
    case M_COURSES:
        for (int i = 0; i < COURSES; i++)
            if (pane_hit(LD64(o + 0x368 + 8 * i), x, y, 0, NULL)) {
                t->to = i;
                if (i == menu_current(m)) t->then = G_A;
                return true;
            }
        for (int i = 0; i < 4; i++) {
            snprintf(name, sizeof name, "parts_support_%02d", i);
            if (pane_hit(pane_find(component_root(LD64(o + 0x28)), name, 0), x, y, 0, NULL)) return t->item = i, true;
        }
        return false;
    default: return false;
    }
}

static uint64_t to_pad(uint32_t g) {  // the game's button bits as the Switch's
    static const uint8_t k_bit[16] = {0, 1, 2, 3, 6, 7, 8, 9, 12, 14, 15, 13, 10, 11, 4, 5};
    uint64_t b = 0;
    for (int i = 0; i < 16; i++) if (g >> i & 1) b |= 1ull << k_bit[i];
    return b;
}
static _Atomic uint64_t g_buttons;
uint64_t touch_buttons(void) { return atomic_load(&g_buttons); }  // (runtime/hle/input.c: held in the next read)

#define TAP_MOVE 24  // a finger that moved less is still a tap (in the layouts' 1920 x 1080)
static struct {
    bool down, scrolling, tapped;  // tapped: `tap` is what it does when it's lifted
    bool over;                     // its menu closed under it: does nothing more
    int number;
    float x0, y0, y, scroll0, speed;
    int stepped;                   // rows already moved by this drag
    uint32_t hold;                 // the prompt under it: its button
    Tap tap;
} g_touch;
static struct { Tap t; int frames; } g_go;            // a tap being carried out
static struct { uint32_t mask; int frames; } g_press;  // a button held a few frames

static void press(uint32_t mask) { g_press.mask = mask, g_press.frames = 4; }

static void finger_down(const Menu *m, int n, float x, float y) {
    bool dialog = false, icons = false;
    for (int i = 0; i < n; i++) {
        dialog |= m[i].k->kind == M_DIALOG && menu_shown(m[i].o);
        icons |= m[i].k->kind == M_ICONS && menu_shown(m[i].o);
    }
    float best = 1e9f;
    for (int i = 0; i < n; i++) {  // (a window over a menu has the finger; so do the icons, over the main menu)
        const Menu *u = &m[i];
        if (u->k->kind == M_SCROLL || (dialog && u->k->kind != M_DIALOG) || !menu_shown(u->o)) continue;
        uint32_t g = guide_at(u->o, x, y, false, &best);
        if (g) g_touch.hold = g;
    }
    if (g_touch.hold) {
        if (logging()) LOG("[touch] %.0f, %.0f: the prompt for button %#x\n", x, y, g_touch.hold);
        return;
    }
    for (int i = 0; i < n && !g_touch.tapped; i++) {
        const Menu *u = &m[i];
        if (u->k->kind == M_SCROLL || (dialog && u->k->kind != M_DIALOG) || !menu_shown(u->o)) continue;
        if (u->k->kind == M_DIALOG) {  // a window with one button: a tap anywhere
            float far = 1e9f;
            uint32_t g = guide_at(u->o, x, y, true, &far);
            g_touch.tap = (Tap){u->o, u->k, -1, -1, g}, g_touch.tapped = g != 0;
        } else if (!(icons && u->k->kind == M_MAIN)) g_touch.tapped = tap_at(u, x, y, &g_touch.tap);
        if (g_touch.tapped && logging())
            LOG("[touch] %.0f, %.0f: %s, to %d, item %d, then %#x\n", x, y, u->k->name, g_touch.tap.to, g_touch.tap.item, g_touch.tap.then);
    }
    if (!g_touch.tapped && logging()) {
        LOG("[touch] %.0f, %.0f: nothing to press\n", x, y);
        for (int i = 0; i < n; i++) LOG("[touch]   %s%s\n", m[i].k->name, menu_shown(m[i].o) ? "" : " (not shown)");
    }
}

// Moves the lists that scroll: `by` (layout units) from where they were when the finger went down
static void scroll_lists(const Menu *m, int n, float by, bool start) {
    for (int i = 0; i < n; i++) {
        uint64_t o = m[i].o, end, at, to;  // (its fields: where the list ends, where it is, where it's going)
        if (m[i].k->kind == M_SCROLL && LD8(o + 0x88)) end = o + 0x7c, at = o + 0x80, to = o + 0x84;
        else if (m[i].k->kind == M_RANKING && LD8(o + 0x28)) end = o + 0x554, at = o + 0x54c, to = o + 0x558;  // (0x7000083b7c)
        else continue;
        if (start) g_touch.scroll0 = ldf(to);
        float v = fmaxf(0, fminf(g_touch.scroll0 + by, ldf(end)));
        stf(at, v), stf(to, v);
    }
}

static void menus_frame(const Finger *f, bool blocked) {  // (the game's thread, once a frame, before its next controller read)
    Menu m[24];
    int n = 0;
    bool course = false, battle = false, over = blocked;  // (over: a menu over the course)
    for (int i = 0; i < g_nmenus; i++)  // (still what they were; each once)
        if (LD64(g_menus[i].o) == VT(g_menus[i].k->vtable)) {
            Kind kind = g_menus[i].k->kind;
            if (kind == M_COURSE) course = true;
            else if (kind == M_TACTICS) battle |= menu_shown(g_menus[i].o);
            else over |= menu_shown(g_menus[i].o);
            if (kind == M_COURSE || kind == M_TACTICS) continue;
            int k = 0;
            while (k < n && m[k].o != g_menus[i].o) k++;
            if (k == n) m[n++] = g_menus[i];
        }
    g_nmenus = 0;
    touchpad_frame(course && !over, battle);  // (the on-screen buttons)
    uint32_t held = 0;
    static uint32_t tick;
    tick++;
    if (blocked || !n) {
        memset(&g_touch, 0, sizeof g_touch), memset(&g_go, 0, sizeof g_go), memset(&g_press, 0, sizeof g_press);
        if (f) g_touch.down = g_touch.over = true, g_touch.number = f->serial;  // (still down when the next menu comes: not a touch on it)
        atomic_store(&g_buttons, 0);
        return;
    }
    float x = f ? (f->x - 640) * 1.5f : 0, y = f ? (360 - f->y) * 1.5f : 0;
    if (f && (!g_touch.down || g_touch.number != f->serial)) {
        memset(&g_touch, 0, sizeof g_touch);
        g_touch.down = true, g_touch.number = f->serial, g_touch.x0 = x, g_touch.y0 = g_touch.y = y;
        memset(&g_go, 0, sizeof g_go);
        finger_down(m, n, x, y);
        if (g_touch.hold) press(g_touch.hold);
    } else if (f && !g_touch.hold && !g_touch.over) {
        if (!g_touch.scrolling && hypotf(x - g_touch.x0, y - g_touch.y0) > TAP_MOVE) {
            g_touch.scrolling = true, g_touch.tapped = false;
            scroll_lists(m, n, 0, true);
        }
        if (g_touch.scrolling) scroll_lists(m, n, y - g_touch.y0, false), g_touch.speed = g_touch.speed * 0.5f + (y - g_touch.y) * 0.5f;
        g_touch.y = y;
    } else if (!f && g_touch.down) {
        g_touch.down = false;
        if (g_touch.tapped) g_go.t = g_touch.tap, g_go.frames = 0;
    }
    if (!g_touch.down && g_touch.scrolling) {  // let go while moving: it rolls to a stop
        g_touch.y += g_touch.speed, g_touch.speed *= 0.93f;
        scroll_lists(m, n, g_touch.y - g_touch.y0, false);
        if (fabsf(g_touch.speed) < 0.5f) g_touch.scrolling = false;
    }
    if (g_touch.down && g_touch.hold) held |= g_touch.hold;
    if (g_touch.scrolling)
        for (int i = 0; i < n; i++) {  // the icons move a row at a time
            if (m[i].k->kind != M_ICONS || !menu_shown(m[i].o)) continue;
            int want = (int)((g_touch.y - g_touch.y0) / 184);
            if (want == g_touch.stepped || !(tick & 1)) continue;
            ST32(m[i].o + 0x11e0, LD32(m[i].o + 0x11e4));
            held |= want > g_touch.stepped ? G_DOWN : G_UP;
            g_touch.stepped += want > g_touch.stepped ? 1 : -1;
        }
    if (g_go.t.o) {
        const Menu *u = NULL;
        for (int i = 0; i < n; i++) if (m[i].o == g_go.t.o && m[i].k == g_go.t.k) u = &m[i];
        int cur = u ? menu_current(u) : -1;
        if (!u || ++g_go.frames > 150) {
            if (logging()) LOG("[touch] gave up: %s, at %d, to %d\n", g_go.t.k->name, cur, g_go.t.to);
            g_go.t.o = 0;
        } else if (g_go.t.to >= 0 && cur != g_go.t.to) {
            if (tick & 1) held |= menu_step(u, cur, g_go.t.to);
        } else if (g_go.t.item >= 0 && course_item(u->o) != g_go.t.item) {
            if (tick & 1) held |= G_X;  // (the next start item)
        } else if (!(tick & 1) && ((u->k->kind != M_MAIN && u->k->kind != M_OPTIONS) || menu_ready(u))) {  // (after a frame with nothing held)
            if (logging()) LOG("[touch] %s: at %d after %d frames, button %#x\n", g_go.t.k->name, cur, g_go.frames, g_go.t.then);
            if (g_go.t.then) press(g_go.t.then);
            g_go.t.o = 0;
        }
    }
    if (g_press.frames > 0) g_press.frames--, held |= g_press.mask;
    atomic_store(&g_buttons, to_pad(held));
}

// (debug) LARECOMP_TOUCH: the fingers a test has down this frame, as the window's events
static void test_fingers(void) {
    extern uint64_t vk_frame_counter(void);
    static bool down[64];
    int64_t now = (int64_t)vk_frame_counter();
    int k = 0;
    for (const char *s = ENV("LARECOMP_TOUCH"); s && *s && k < 64; k++) {
        long at = 0;
        int x = 0, y = 0, len = 4, x2, y2, got = sscanf(s, "%ld:%d,%d:%d:%d,%d", &at, &x, &y, &len, &x2, &y2);
        bool on = got >= 3 && now >= at && now < at + len;
        if (on || down[k]) {
            float a = got == 6 ? fminf(1, (float)(now - at) / (float)len) : 0, l, t, w, h;
            if (got < 6) x2 = x, y2 = y;
            switch_screen(&l, &t, &w, &h);
            SDL_Event e = {.tfinger = {.type = on ? down[k] ? SDL_EVENT_FINGER_MOTION : SDL_EVENT_FINGER_DOWN : SDL_EVENT_FINGER_UP,
                                       .fingerID = (SDL_FingerID)(1000 + k),
                                       .x = l + ((float)x + (float)(x2 - x) * a) / 1280 * w,
                                       .y = t + ((float)y + (float)(y2 - y) * a) / 720 * h}};
            down[k] = on;
            if (!touchpad_finger(&e)) touch_event(&e);
        }
        s = strchr(s, ';');
        if (s) s++;
    }
}

// nn::hid::TouchScreenState<16>, TouchState
typedef struct { int64_t delta_ns; uint32_t attributes; int32_t finger, x, y, diameter_x, diameter_y, angle; uint32_t pad; } TouchState;
typedef struct { int64_t sampling; int32_t count; uint32_t pad; TouchState touches[16]; } TouchScreenState;
_Static_assert(sizeof(TouchState) == 0x28 && sizeof(TouchScreenState) == 0x290, "touch state layout");

// int GetTouchScreenStates<16>(TouchScreenState<16> *out, int count): the newest first, how many there were
HLE_FUNC("_ZN2nn3hid20GetTouchScreenStatesILm16EEEiPNS0_16TouchScreenStateIXT_EEEi", hid_touch_states) {
    TouchScreenState *out = (TouchScreenState *)(uintptr_t)c->x[0];
    int n = (int32_t)c->x[1];
    c->x[0] = 0;
    if (n <= 0) return;
    memset(out, 0, sizeof *out);
    if (ENV("LARECOMP_TOUCH")) test_fingers();
    pthread_mutex_lock(&lock);
    out->sampling = ++reads;
    bool captured = menu_input_captured();
    if (captured) memset(fingers, 0, sizeof fingers);  // (the overlay menu has them: the game's are lifted)
    const Finger *first = NULL;
    for (int i = 0; i < MAX_FINGERS; i++)
        if (fingers[i].used && (!first || fingers[i].serial < first->serial)) first = &fingers[i];
    menus_frame(first, captured);
    for (int i = 0; i < MAX_FINGERS; i++) {
        Finger *f = &fingers[i];
        if (!f->used) continue;
        out->touches[out->count++] = (TouchState){.finger = f->number, .x = f->x, .y = f->y, .diameter_x = 15, .diameter_y = 15};
        if (++f->reads >= MIN_READS && f->up) f->used = false;
    }
    pthread_mutex_unlock(&lock);
    c->x[0] = 1;
}
