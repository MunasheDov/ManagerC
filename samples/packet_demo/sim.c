#include "sim.h"
#include <string.h>
#include <assert.h>

static uint32_t g_ticks;

void packet_init(Packet *p, uint32_t seq) {
    assert(p != NULL);
    p->seq = seq;
    p->flags = 0;
    p->len = 0;
    p->payload_crc = 0;
    memset(p->data, 0, sizeof(p->data));
}

int packet_validate(const Packet *p) {
    if (!p) return -1;
    if (p->len > 64) return -2;
    return (p->flags & 0x1) ? 1 : 0;
}

void packet_touch(Packet *p) {
    p->flags |= 0x2;
    p->data[0] = (uint8_t)p->seq;
}

void sim_init(Sim *s) {
    s->head = 0;
    s->tail = 0;
    s->dropped = 0;
    g_ticks = 0;
}

static void sim_enqueue(Sim *s, const Packet *p) {
    int next = (s->tail + 1) % 4;
    if (next == s->head) { s->dropped++; return; }
    s->outq[s->tail] = *p;
    s->tail = next;
}

void sim_step(Sim *s, Packet *p) {
    assert(s != NULL);
    assert(p != NULL);
    for (int i = 0; i < 4; i++) {
        if (packet_validate(&s->inq[i]) == 0) {
            p->seq = s->inq[i].seq;
            p->payload_crc = s->inq[i].payload_crc;
            packet_touch(p);
            sim_enqueue(s, &s->inq[i]);
            break;
        }
    }
    g_ticks++;
    s->inq[s->head] = *p;
}

int sim_pending(const Sim *s) {
    return s->tail - s->head;
}
