/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (OFFWORLD)
 * Netwatch REC: deterministic aggregation, ordering and overflow tests. */
#include <stdio.h>
#include "../rec_list.c"

static unsigned checks;
static unsigned failures;
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

static netflow_flow_t flow(uint32_t peer, uint16_t port, uint32_t bytes, uint8_t protocol)
{
    netflow_flow_t f = {0};
    f.src_ip = 0xC0A8010Eu;
    f.dst_ip = peer;
    f.src_port = 51000u;
    f.dst_port = port;
    f.bytes = bytes;
    f.packets = 3u;
    f.tcp_flags = 0x12u;
    f.out_interface = 14u;
    f.protocol = protocol;
    f.version = 9u;
    return f;
}

static void receive(rec_list_t *l, netflow_flow_t f, unsigned count)
{
    unsigned i;
    for (i = 0; i < count; i++)
        rec_list_receive(l, &f);
}

int main(void)
{
    netflow_flow_t a = flow(0x08080808u, 53u, 64u, 17u);
    netflow_flow_t b = flow(0x8EFA48EEu, 443u, 1200u, 6u);
    netflow_flow_t c = flow(0xE00000FBu, 5353u, 60u, 17u);
    rec_list_t list;
    uint32_t i;
    rec_list_init(&list);
    rec_list_scroll(&list, -1);
    rec_list_scroll(&list, 1);
    CHECK(list.count == 0 && list.selected == 0 && list.top == 0);
    receive(&list, a, 5);
    receive(&list, b, 5);
    CHECK(list.count == 2 && list.rows[0].peer == 0x08080808u && list.rows[1].peer == 0x8EFA48EEu);
    CHECK(strcmp(rec_service(&list.rows[0]), "DNS") == 0 && list.rows[0].hits == 5 && list.rows[0].direction == 1);
    CHECK(list.rows[1].tcp_flags == 0x12u && strcmp(rec_service(&list.rows[1]), "YOUTUBE") == 0);
    CHECK(list.rows[1].peer_port == 443 && list.rows[1].local_port == 51000u && list.rows[1].out_interface == 14u);
    CHECK(list.rows[0].bytes == 320u && list.rows[0].packets == 15u);
    CHECK(list.selected == 0 && list.total_flows == 10 && list.evicted == 0);
    receive(&list, c, 2);
    receive(&list, b, 1);
    CHECK(list.rows[0].peer == 0x8EFA48EEu && list.rows[1].peer == 0x08080808u && list.rows[2].peer == 0xE00000FBu);
    CHECK(list.selected == 1 && list.selected_identity == 1u);
    CHECK(strcmp(rec_service(&list.rows[2]), "MDNS") == 0);
    rec_list_scroll(&list, -INT32_MAX - 1);
    CHECK(list.selected == 0 && list.top == 0);
    rec_list_scroll(&list, INT32_MAX);
    CHECK(list.selected == 2 && list.top == 0);
    rec_list_scroll(&list, 1);
    CHECK(list.selected == 2 && list.top == 0);
    rec_list_scroll(&list, -1);
    CHECK(list.selected == 1);
    b = a;
    b.src_ip = a.dst_ip;
    b.dst_ip = 0xC0A8010Eu;
    receive(&list, a, 1);
    receive(&list, b, 1);
    CHECK(list.count == 4u && list.rows[1].direction == 1u && list.rows[3].direction == 2u);
    CHECK(list.rows[3].local_port == 53u && list.rows[3].peer_port == 51000u);
    for (i = 0; i < REC_CAPACITY * 2u; i++) {
        if (i != 2u && i != 0u && i != 1u)
            receive(&list, flow(0x01000000u + i, 443u, (uint32_t)i + 1u, 6u), i & 3u);
    }
    CHECK(list.count == REC_CAPACITY && list.total_flows > REC_CAPACITY && list.evicted > 0);
    CHECK(list.rows[0].hits >= list.rows[REC_CAPACITY - 1u].hits);
    CHECK(list.selected < list.count && list.top < list.count);
    rec_list_scroll(&list, INT32_MAX);
    CHECK(list.selected == REC_CAPACITY - 1u && list.top == REC_CAPACITY - REC_VISIBLE);
    rec_list_scroll(&list, INT32_MAX);
    CHECK(list.selected == REC_CAPACITY - 1u && list.top == REC_CAPACITY - REC_VISIBLE);
    rec_list_scroll(&list, -INT32_MAX - 1);
    CHECK(list.selected == 0 && list.top == 0);
    CHECK(list.selected_identity == list.rows[0].identity);
    rec_list_init(&list);
    receive(&list, a, 1);
    list.rows[0].bytes = UINT32_MAX - 1u;
    list.rows[0].packets = UINT32_MAX - 1u;
    receive(&list, a, 1);
    CHECK(list.rows[0].bytes == UINT32_MAX && list.rows[0].packets == UINT32_MAX);
    list.rows[0].hits = UINT32_MAX;
    list.total_flows = UINT32_MAX - 1u;
    list.rows[0].seen = UINT32_MAX;
    receive(&list, a, 1);
    CHECK(list.rows[0].hits == UINT32_MAX && list.total_flows == UINT32_MAX && list.rows[0].seen == UINT32_MAX);
    rec_list_init(&list);
    /* Evict the first of 64 tied entries; the replacement is a fresh row at the end. */
    for (i = 0; i < REC_CAPACITY; i++)
        receive(&list, flow(0x01000000u + i, 80u, 100u, 6u), 1);
    receive(&list, a, 1);
    CHECK(list.evicted == 1 && list.count == REC_CAPACITY);
    CHECK(list.rows[0].identity == 2 && list.rows[REC_CAPACITY - 1].peer == a.dst_ip);
    CHECK(list.selected_identity == REC_CAPACITY + 1 && list.selected == REC_CAPACITY - 1);
    CHECK(list.rows[list.selected].hits == 1 && list.rows[list.selected].seen == 1);
    CHECK(list.rows[list.selected].bytes == a.bytes && list.rows[list.selected].packets == a.packets);
    receive(&list, a, 1);
    CHECK(list.selected == 0 && list.top == 0 && list.rows[0].hits == 2);
    receive(&list, c, 1);
    CHECK(list.selected == 0 && list.selected_identity == list.rows[0].identity);
    CHECK(list.rows[0].peer == a.dst_ip && list.rows[1].identity == 3);
    rec_list_init(&list);
    list.next_identity = UINT32_MAX;
    receive(&list, a, 1);
    receive(&list, b, 1);
    rec_list_scroll(&list, 1);
    receive(&list, a, 1);
    CHECK(list.count == 2 && list.selected == 1 && list.rows[0].local_port != list.rows[1].local_port);
    CHECK(list.selected_identity == UINT64_C(4294967297));
    printf("rec_list_unit: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
