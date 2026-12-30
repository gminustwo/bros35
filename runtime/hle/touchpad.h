// The on-screen buttons of a course: runtime/hle/touchpad.c
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef union SDL_Event SDL_Event;

enum { TOUCH_PAD, TOUCH_JUMP, TOUCH_RUN, TOUCH_ITEM, TOUCH_PAUSE, TOUCH_CONTROLS };
typedef struct {
    float x, y, r;  // the window's pixels
    bool down;
    int dx, dy;     // (the pad: the direction held, y down)
} TouchControl;

bool touchpad_finger(const SDL_Event *e);
void touchpad_other_device(void);
uint64_t touchpad_buttons(int *lx, int *ly, int *rx, int *ry);
void touchpad_frame(bool course, bool battle);
bool touchpad_controls(TouchControl c[TOUCH_CONTROLS]);

#ifdef __cplusplus
}
#endif
