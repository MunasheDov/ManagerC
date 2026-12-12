#ifndef PACKET_DEMO_PACKET_H
#define PACKET_DEMO_PACKET_H
#include <stdint.h>
typedef struct {
    uint32_t seq;
    uint16_t flags;
    uint16_t len;
    uint32_t payload_crc;
    uint8_t data[64];
} Packet;
void packet_init(Packet *p, uint32_t seq);
int packet_validate(const Packet *p);
void packet_touch(Packet *p);
#endif
