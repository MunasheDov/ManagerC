#include "ui.h"
#include <stddef.h>
#include <assert.h>

static void ui_default_draw(Sim *s, void *user) {
    (void)s; (void)user;
}

void ui_render(UiPanel *panel, Sim *s) {
    assert(panel != NULL);
    if (panel->draw) panel->draw(s, panel->user);
    else ui_default_draw(s, panel->user);
    panel->dirty = 0;
}

void ui_mark_dirty(UiPanel *panel) {
    panel->dirty = 1;
}

void ui_wire_default(UiPanel *panel) {
    panel->draw = ui_default_draw;
}
