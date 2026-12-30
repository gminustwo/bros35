// On-screen buttons for a course (a phone or tablet without a controller: user 2026-12-29): a pad to move with at the
// left, Jump, Run and Item at the right, Pause in the corner, and in a 35-Player Battle the game's own targeting cross
// (Random, Lowest Time, Most Coins, Attackers), which is the right stick on a controller, by a tap on each. Drawn by
// the overlay (runtime/ui/menu.mm touch_controls_draw) from touchpad_controls.
//
// They're there while a course is on the screen with no menu over it (runtime/hle/touch.c tells: touchpad_frame), and
// only after a touch: a controller's or keyboard's button puts them away until the next touch. The menus have their
// own way (touch.c).
// - A thumb can roll: between Run and Jump it presses both, and one that started on Run keeps it held while it's on
//   Jump, as on a controller. On the pad it can start and slide anywhere around the middle.
// - Jump and Run are whichever buttons the game has for them (playpad.c), and the pad is the directional buttons or
//   the left stick, whichever its Controls Setup has for moving (playpad_move_mask).
// - A button is held for at least one of the game's reads, however short the tap.
#include <SDL3/SDL.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "../hle.h"
#include "../input_bind.h"
#include "../settings.h"
#include "touchpad.h"

extern bool vk_window_size(float *w, float *h);       // runtime/nvn/vulkan/device.c (pixels)
extern float vk_window_density(void);
extern uint32_t playpad_action_buttons(int action);   // runtime/hle/playpad.c
extern uint32_t playpad_move_mask(void);
extern void touch_to_switch(float fx, float fy, float *x, float *y);  // runtime/hle/touch.c

enum { H_LEFT = 1, H_RIGHT = 2, H_UP = 4, H_DOWN = 8, H_JUMP = 16, H_RUN = 32, H_ITEM = 64, H_PAUSE = 128,
       H_AIM_LEFT = 256, H_AIM_RIGHT = 512, H_AIM_UP = 1024, H_AIM_DOWN = 2048 };

#define THUMBS 8
static struct { bool used; SDL_FingerID id; int on; bool ran; float x, y; } g_thumb[THUMBS];  // on: the control it started on
static pthread_mutex_t g_lk = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_held, g_latch;  // (g_latch: pressed since the game's last read)
static _Atomic bool g_up, g_battle;
static _Atomic bool g_touch_last = true;  // the last thing used was the screen

static bool available(void) {
#ifdef __ANDROID__
    return g_settings.touch_buttons;
#else
    static int test = -1;  // (a PC: only in tests, runtime/hle/touch.c LARECOMP_TOUCH)
    if (test < 0) test = getenv("LARECOMP_TOUCH") && *getenv("LARECOMP_TOUCH");
    return test && g_settings.touch_buttons;
#endif
}

// Where they are, in the window's pixels: sized for thumbs (by the screen's height, but no larger than a thumb needs on
// a tablet)
static float layout(TouchControl c[TOUCH_CONTROLS]) {
    float w = 1280, h = 720;
    vk_window_size(&w, &h);
    float s = h / 1080, most = vk_window_density() / 2.8f * 1.25f;
#ifdef __ANDROID__
    if (most > 0.3f && s > most) s = most;
#else
    (void)most;
#endif
    c[TOUCH_PAD] = (TouchControl){.x = 240 * s, .y = h - 275 * s, .r = 180 * s};
    c[TOUCH_JUMP] = (TouchControl){.x = w - 180 * s, .y = h - 255 * s, .r = 118 * s};
    c[TOUCH_RUN] = (TouchControl){.x = w - 430 * s, .y = h - 170 * s, .r = 104 * s};
    c[TOUCH_ITEM] = (TouchControl){.x = w - 175 * s, .y = h - 515 * s, .r = 78 * s};
    c[TOUCH_PAUSE] = (TouchControl){.x = w - 80 * s, .y = (g_settings.show_fps ? 235 : 80) * s, .r = 42 * s};  // (under the frame rate)
    return s;
}

// The control under a finger that comes down, -1 none
static int control_at(const TouchControl *c, float x, float y) {
    static const float k_reach[TOUCH_CONTROLS] = {1.75f, 1.35f, 1.35f, 1.35f, 1.7f};
    int best = -1;
    float least = 1;
    for (int i = 0; i < TOUCH_CONTROLS; i++) {
        float d = hypotf(x - c[i].x, y - c[i].y) / (c[i].r * k_reach[i]);
        if (d < least) least = d, best = i;
    }
    return best;
}

// The targeting cross, on the Switch's 1280 x 720: its middle at 640, 84
static uint32_t aim_at(float wx, float wy) {
    if (!g_battle) return 0;
    float x, y, w = 1, h = 1;
    vk_window_size(&w, &h);
    touch_to_switch(wx / w, wy / h, &x, &y);
    x -= 640, y -= 84;
    if (fabsf(x) > 180 || y < -84 || y > 66) return 0;
    if (y < -18 && fabsf(x) < 100) return H_AIM_UP;
    if (y > 20 && fabsf(x) < 100) return H_AIM_DOWN;
    return x < 0 ? H_AIM_LEFT : H_AIM_RIGHT;
}

static void held_update(void) {  // (g_lk held)
    TouchControl c[TOUCH_CONTROLS];
    float s = layout(c);
    uint32_t h = 0;
    for (int i = 0; i < THUMBS; i++) {
        if (!g_thumb[i].used) continue;
        float x = g_thumb[i].x, y = g_thumb[i].y;
        if (g_thumb[i].on == TOUCH_PAD) {
            float dx = x - c[TOUCH_PAD].x, dy = y - c[TOUCH_PAD].y;
            if (hypotf(dx, dy) < 34 * s) continue;
            // sideways unless it's clearly up or down: a thumb that drifts while running mustn't duck
            if (fabsf(dy) > 1.5f * fabsf(dx)) h |= dy < 0 ? H_UP : H_DOWN;
            else h |= dx < 0 ? H_LEFT : H_RIGHT;
        } else if (g_thumb[i].on == TOUCH_JUMP || g_thumb[i].on == TOUCH_RUN) {
            bool jump = hypotf(x - c[TOUCH_JUMP].x, y - c[TOUCH_JUMP].y) < c[TOUCH_JUMP].r * 1.35f;
            bool run = hypotf(x - c[TOUCH_RUN].x, y - c[TOUCH_RUN].y) < c[TOUCH_RUN].r * 1.35f;
            if (!jump && !run) jump = g_thumb[i].on == TOUCH_JUMP, run = !jump;  // (slid off: what it started on)
            g_thumb[i].ran |= g_thumb[i].on == TOUCH_RUN;
            h |= (jump ? H_JUMP : 0) | (run || g_thumb[i].ran ? H_RUN : 0);
        } else if (g_thumb[i].on == TOUCH_ITEM) h |= H_ITEM;
        else if (g_thumb[i].on == TOUCH_PAUSE) h |= H_PAUSE;
        else h |= (uint32_t)g_thumb[i].on >> 8 << 8;  // (the cross: its direction)
    }
    g_latch |= h & ~g_held;
    g_held = h;
}

// A finger's event before the menus' (runtime/hle/input.c; the window's thread): true when it's one of these buttons'
bool touchpad_finger(const SDL_Event *e) {
    float w = 1, h = 1;
    if (!vk_window_size(&w, &h)) return false;
    float x = e->tfinger.x * w, y = e->tfinger.y * h;
    if (e->type == SDL_EVENT_FINGER_DOWN) g_touch_last = true;
    pthread_mutex_lock(&g_lk);
    int t = -1, empty = -1;
    for (int i = 0; i < THUMBS; i++) {
        if (g_thumb[i].used && g_thumb[i].id == e->tfinger.fingerID) t = i;
        else if (!g_thumb[i].used && empty < 0) empty = i;
    }
    bool ours = t >= 0;
    if (e->type == SDL_EVENT_FINGER_DOWN && !ours && g_up && empty >= 0) {
        TouchControl c[TOUCH_CONTROLS];
        layout(c);
        uint32_t aim = aim_at(x, y);
        int on = aim ? (int)aim : control_at(c, x, y);
        if (on >= 0) t = empty, ours = true, g_thumb[t].used = true, g_thumb[t].id = e->tfinger.fingerID, g_thumb[t].on = on, g_thumb[t].ran = false;
    }
    if (ours) {
        g_thumb[t].x = x, g_thumb[t].y = y;
        if (e->type == SDL_EVENT_FINGER_UP || e->type == SDL_EVENT_FINGER_CANCELED) g_thumb[t].used = false;
        held_update();
    }
    pthread_mutex_unlock(&g_lk);
    return ours;
}

// A controller or keyboard was used (runtime/hle/input.c)
void touchpad_other_device(void) { g_touch_last = false; }

// What the thumbs press, for the game's next controller read; the sticks' directions as -1, 0, 1
uint64_t touchpad_buttons(int *lx, int *ly, int *rx, int *ry) {
    *lx = *ly = *rx = *ry = 0;
    pthread_mutex_lock(&g_lk);
    uint32_t h = g_up ? g_held | g_latch : 0;
    g_latch = 0;
    pthread_mutex_unlock(&g_lk);
    if (!h) return 0;
    uint64_t b = 0;
    if (h & H_JUMP) b |= playpad_action_buttons(PLAY_FACE_JUMP);
    if (h & H_RUN) b |= playpad_action_buttons(PLAY_FACE_RUN);
    if (h & H_ITEM) b |= playpad_action_buttons(PLAY_FACE_ITEM);
    if (h & H_PAUSE) b |= 1ull << BIND_PLUS;
    int x = !!(h & H_RIGHT) - !!(h & H_LEFT), y = !!(h & H_UP) - !!(h & H_DOWN);
    if (playpad_move_mask() & 0xf00) {  // (the game's bits: 0x100-0x800 the directional buttons, 0x10000-0x80000 the stick)
        if (x) b |= 1ull << (x > 0 ? BIND_RIGHT : BIND_LEFT);
        if (y) b |= 1ull << (y > 0 ? BIND_UP : BIND_DOWN);
    } else *lx = x, *ly = y;
    *rx = !!(h & H_AIM_RIGHT) - !!(h & H_AIM_LEFT), *ry = !!(h & H_AIM_UP) - !!(h & H_AIM_DOWN);
    return b;
}

// Once a frame (runtime/hle/touch.c, the game's thread): a course is on the screen with no menu over it; a battle's
void touchpad_frame(bool course, bool battle) {
    extern bool game_in_play(void);  // (a course reads its controls)
    static int out;                  // frames since it last did, -1: this course hasn't yet (its countdown)
    if (!course) out = -1;
    else if (game_in_play()) out = 0;
    else if (out >= 0 && out < 1000) out++;
    // (90: in a pipe or a door the course reads nothing for a moment; knocked out, it doesn't again)
    bool up = available() && g_touch_last && course && out < 90;
    g_battle = battle;
    if (up == g_up) return;
    g_up = up;
    if (!up) {
        pthread_mutex_lock(&g_lk);
        memset(g_thumb, 0, sizeof g_thumb);
        g_held = g_latch = 0;
        pthread_mutex_unlock(&g_lk);
    }
    static int lines;
    if (lines++ < 60) LOG("[input] on-screen buttons %s\n", up ? "shown" : "hidden");
}

// For the overlay (the render thread): where they are and what's pressed; false: none on the screen
bool touchpad_controls(TouchControl c[TOUCH_CONTROLS]) {
    if (!g_up) return false;
    layout(c);
    pthread_mutex_lock(&g_lk);
    uint32_t h = g_held;
    pthread_mutex_unlock(&g_lk);
    c[TOUCH_PAD].dx = !!(h & H_RIGHT) - !!(h & H_LEFT), c[TOUCH_PAD].dy = !!(h & H_DOWN) - !!(h & H_UP);
    c[TOUCH_JUMP].down = h & H_JUMP, c[TOUCH_RUN].down = h & H_RUN, c[TOUCH_ITEM].down = h & H_ITEM;
    c[TOUCH_PAUSE].down = h & H_PAUSE;
    return true;
}
