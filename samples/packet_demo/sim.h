#ifndef PACKET_DEMO_SIM_H
#define PACKET_DEMO_SIM_H
#include "packet.h"
typedef struct {
    Packet inq[4];
    Packet outq[4];
    int head;
    int tail;
    uint32_t dropped;
} Sim;
void sim_init(Sim *s);
void sim_step(Sim *s, Packet *p);
int sim_pending(const Sim *s);
static inline int sim_is_empty(const Sim *s);
#endif
