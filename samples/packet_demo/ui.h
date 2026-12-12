#ifndef PACKET_DEMO_UI_H
#define PACKET_DEMO_UI_H
#include "sim.h"
typedef void (*UiDrawFn)(Sim *s, void *user);
typedef struct {
    UiDrawFn draw;
    void *user;
    int dirty;
} UiPanel;
void ui_render(UiPanel *panel, Sim *s);
void ui_mark_dirty(UiPanel *panel);
#endif
