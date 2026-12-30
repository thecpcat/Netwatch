/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (OFFWORLD) */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "netwatch.h"

static unsigned checks, failures;
#define CHK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

int main(void)
{
    static const uint32_t expected[15] = {48u, 51u, 53u, 55u, 58u, 60u, 63u, 65u, 67u, 70u, 72u, 75u, 77u, 79u, 82u};
    netwatch_queue_t q;
    netwatch_event_t a = {0x0A000001u, 56u, 1u, 0, NETWATCH_EVENT_ICMP, 0u};
    netwatch_event_t b = {0xC0A801FFu, 56u, 1u, 0, NETWATCH_EVENT_ICMP, 0u};
    netwatch_event_t out = {0u, 0u, 0u, 0, NETWATCH_EVENT_ICMP, 0u};
    uint32_t i;
    a.kind = NETWATCH_EVENT_DHCP;
    a.detail = 2u;
    CHK(netwatch_event_note(&a) == 45u);
    a.detail = 5u;
    CHK(netwatch_event_note(&a) == 57u);
    a.detail = 6u;
    CHK(netwatch_event_note(&a) == 36u);
    a.kind = NETWATCH_EVENT_NETFLOW;
    a.detail = 5u;
    CHK(netwatch_event_note(&a) == 52u);
    a.detail = 9u;
    CHK(netwatch_event_note(&a) == 64u);
    a.detail = 0u;
    CHK(netwatch_event_note(&a) == 45u);
    CHK(netwatch_event_note(0) == 48u);
    a.kind = NETWATCH_EVENT_ICMP;
    b.kind = NETWATCH_EVENT_ICMP;
    out.kind = NETWATCH_EVENT_ICMP;
    CHK(sizeof(a) >= 16u && sizeof(a) <= 24u && sizeof(q.entries) == 32u * sizeof(a) && sizeof(q) <= sizeof(q.entries) + 16u);
    for (i = 0; i < 65536u; i++) {
        uint32_t note = netwatch_note((uint16_t)i);
        int pc = (int)(note - 48u) % 12;
        CHK(note == expected[i >> 6 < 14u ? i >> 6 : 14u]);
        CHK(pc == 0 || pc == 3 || pc == 5 || pc == 7 || pc == 10);
        CHK(i < 896u || note == 82u);
    }
    CHK(netwatch_note(0u) == 48u && netwatch_note(63u) == 48u);
    CHK(netwatch_note(64u) == 51u && netwatch_note(895u) == 79u);
    CHK(netwatch_note(896u) == 82u && netwatch_note(65535u) == 82u);
    CHK(netwatch_queue_push(0, &a) == 0 && netwatch_queue_push(&q, 0) == 0);
    CHK(netwatch_queue_pop(0, &out) == 0 && netwatch_queue_pop(&q, 0) == 0);
    netwatch_queue_init(0);
    netwatch_queue_init(&q);
    CHK(netwatch_queue_push(&q, &a) == 1);
    CHK(netwatch_queue_pop(&q, &out) == 1 && memcmp(&a, &out, sizeof a) == 0);
    CHK(netwatch_queue_pop(&q, &out) == 0 && q.dropped == 0u);
    netwatch_queue_init(&q);
    q.read_pos = q.write_pos = UINT32_MAX - 10u;
    CHK(netwatch_queue_push(&q, &a) == 1 && q.write_pos == UINT32_MAX - 9u);
    CHK(netwatch_queue_pop(&q, &out) == 1 && out.payload_len == 56u);
    q.read_pos = q.write_pos = UINT32_MAX;
    CHK(netwatch_queue_push(&q, &a) == 1 && q.write_pos == 0u);
    CHK(netwatch_queue_pop(&q, &out) == 1 && q.read_pos == 0u && out.payload_len == 56u);
    netwatch_queue_init(&q);
    for (i = 0; i < 60u; i++) {
        a.src_ip = i * 0x1020304u;
        a.payload_len = (uint16_t)(i * 64u);
        CHK(netwatch_queue_push(&q, &a) == (i < 32u));
    }
    CHK(q.dropped == 28u);
    for (i = 0; i < 32u; i++) {
        CHK(netwatch_queue_pop(&q, &out) == 1);
        CHK(out.payload_len == i * 64u);
        CHK(netwatch_note(out.payload_len) == netwatch_note(i * 64u));
    }
    CHK(q.read_pos == q.write_pos);
    CHK(netwatch_queue_pop(&q, &out) == 0);
    CHK(netwatch_queue_push(&q, &b) == 1);
    CHK(netwatch_queue_pop(&q, &out) == 1);
    CHK(!memcmp(&out, &b, sizeof b));
    a.src_ip = 0x0A000001u;
    a.payload_len = 56u;
    b.src_ip = 0xC0A801FFu;
    CHK(netwatch_note(a.payload_len) == netwatch_note(b.payload_len));
    q.read_pos = q.write_pos = 1u;
    q.dropped = UINT32_MAX - 1u;
    for (i = 0; i < 32u; i++)
        netwatch_queue_push(&q, &b);
    netwatch_queue_push(&q, &b);
    CHK(q.dropped == UINT32_MAX && q.write_pos == 33u);
    netwatch_queue_push(&q, &b);
    CHK(q.dropped == UINT32_MAX);
    if (failures) {
        printf("%u checks, %u failures\n", checks, failures);
        return 1;
    }
    printf("netwatch: %u checks, %u failures; pitch boundaries (65536 inputs), C-minor pentatonic, queue overflow/drop/recovery\n",
           checks, failures);
    return 0;
}
