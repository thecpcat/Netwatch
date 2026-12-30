/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (OFFWORLD) */
#ifndef NETWATCH_H
#define NETWATCH_H
#include <stdint.h>

#define NETWATCH_QUEUE_CAPACITY 32u
#define NETWATCH_NOTE_GATE_MS 220u
#define NETWATCH_PITCH_BYTES 64u
#define NETWATCH_PITCH_TOP 14u
#define NETWATCH_EVENT_ICMP 0u
#define NETWATCH_EVENT_DHCP 1u
#define NETWATCH_EVENT_NETFLOW 2u

typedef struct {
    uint32_t src_ip;
    uint16_t payload_len;
    uint16_t sequence;
    int64_t now_us;
    uint8_t kind;
    uint8_t detail;
} netwatch_event_t;

typedef struct {
    netwatch_event_t entries[NETWATCH_QUEUE_CAPACITY];
    volatile uint32_t read_pos;
    volatile uint32_t write_pos;
    volatile uint32_t dropped;
} netwatch_queue_t;

#ifndef NETWATCH_BARRIER
#define NETWATCH_BARRIER() __asm__ volatile ("" ::: "memory")
#endif

static inline void netwatch_queue_init(netwatch_queue_t *q)
{
    if (q)
        q->read_pos = q->write_pos = q->dropped = 0u;
}

static inline int netwatch_queue_push(netwatch_queue_t *q, const netwatch_event_t *event)
{
    uint32_t pos;
    if (!q || !event)
        return 0;
    pos = q->write_pos;
    if (pos - q->read_pos >= NETWATCH_QUEUE_CAPACITY) {
        if (q->dropped != UINT32_MAX)
            q->dropped++;
        return 0;
    }
    q->entries[pos % NETWATCH_QUEUE_CAPACITY] = *event;
    NETWATCH_BARRIER();
    q->write_pos = pos + 1u;
    return 1;
}

static inline int netwatch_queue_pop(netwatch_queue_t *q, netwatch_event_t *event)
{
    uint32_t pos;
    if (!q || !event)
        return 0;
    pos = q->read_pos;
    if (pos == q->write_pos)
        return 0;
    *event = q->entries[pos % NETWATCH_QUEUE_CAPACITY];
    NETWATCH_BARRIER();
    q->read_pos = pos + 1u;
    return 1;
}

static inline uint32_t netwatch_note(uint16_t payload_len)
{
    static const uint8_t SCALE[5] = {0u, 3u, 5u, 7u, 10u};
    uint32_t degree = payload_len / NETWATCH_PITCH_BYTES;
    if (degree > NETWATCH_PITCH_TOP)
        degree = NETWATCH_PITCH_TOP;
    return 48u + (degree / 5u) * 12u + SCALE[degree % 5u];
}

static inline uint32_t netwatch_event_note(const netwatch_event_t *event)
{
    if (!event || event->kind == NETWATCH_EVENT_ICMP)
        return netwatch_note(event ? event->payload_len : 0u);
    if (event->kind == NETWATCH_EVENT_DHCP) {
        if (event->detail == 2u)
            return 45u;
        if (event->detail == 5u)
            return 57u;
        return 36u;
    }
    if (event->detail == 5u)
        return 52u;
    if (event->detail == 9u)
        return 64u;
    return 45u;
}
#endif
