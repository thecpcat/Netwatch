/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Netwatch contributors */
#include <stdio.h>
#include <string.h>
#include "netflow.h"

static unsigned checks;
static unsigned failures;
static unsigned seen;
static netflow_flow_t last;
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)
static void put16(uint8_t *p, uint32_t v) { p[0] = v >> 8; p[1] = v; }
static void put32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void on_flow(const netflow_flow_t *f, void *ctx)
{
    CHECK(ctx == &seen);
    seen++;
    last = *f;
}
int main(void)
{
    static const netflow_field_t fields[] = {{8, 4}, {12, 4}, {4, 1}, {7, 2}, {11, 2}, {1, 4}, {2, 4}, {6, 1}, {14, 2}};
    netflow_t c;
    uint8_t p[128] = {0};
    unsigned i;
    netflow_set_flow_handler(0, on_flow, &seen);
    netflow_init(&c);
    CHECK(c.flow_handler == 0 && c.flow_ctx == 0 && seen == 0);
    netflow_set_flow_handler(&c, on_flow, &seen);
    put16(p, 5); put16(p + 2, 1); put32(p + 24, 0xC0A80164u); put32(p + 28, 0x5DB8D822u);
    put32(p + 32, 0x0a000002u); put16(p + 36, 4); put16(p + 38, 14); put32(p + 40, 0xDEADBEEFu); put32(p + 44, 0xFEDCBA98u);
    put16(p + 56, 51000); put16(p + 58, 443); p[61] = 0x12; p[62] = 6;
    CHECK(netflow_datagram(&c, 0xC0A80101u, 2055, p, 19) == NETFLOW_RX_TRUNCATED && seen == 0);
    CHECK(netflow_datagram(&c, 0xC0A80101u, 2055, p, 72) == NETFLOW_RX_SUPPORTED && seen == 1);
    CHECK(last.src_ip == 0xC0A80164u && last.dst_ip == 0x5DB8D822u && last.src_port == 51000u && last.dst_port == 443u);
    CHECK(last.bytes == 0xFEDCBA98u && last.packets == 0xDEADBEEFu && last.out_interface == 14u);
    CHECK(last.protocol == 6 && last.tcp_flags == 0x12u && last.version == 5u);
    netflow_init(&c);
    netflow_set_flow_handler(&c, on_flow, &seen);
    memset(p, 0, sizeof p);
    put16(p, 9); put16(p + 2, 1); put32(p + 16, 1);
    put16(p + 20, 0); put16(p + 22, 44); put16(p + 24, 256); put16(p + 26, 9);
    for (i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        put16(p + 28 + i * 4u, fields[i].type);
        put16(p + 30 + i * 4u, fields[i].length);
    }
    put16(p + 64, 256); put16(p + 66, 28);
    put32(p + 68, 0xC0A80164u); put32(p + 72, 0x8EFA48EEu);
    p[76] = 6;
    put16(p + 77, 51234); put16(p + 79, 443);
    put32(p + 81, 123456u); put32(p + 85, 321u); p[89] = 0x18; put16(p + 90, 7);
    CHECK(netflow_datagram(&c, 0xC0A80101u, 2055, p, 64) == NETFLOW_RX_SUPPORTED && seen == 1);
    put16(p + 2, 2);
    CHECK(netflow_datagram(&c, 0xC0A80101u, 2055, p, 91) != NETFLOW_RX_SUPPORTED && seen == 1);
    CHECK(netflow_datagram(&c, 0xC0A80101u, 2055, p, 92) == NETFLOW_RX_SUPPORTED && seen == 2);
    CHECK(last.src_ip == 0xC0A80164u && last.dst_ip == 0x8EFA48EEu && last.src_port == 51234u && last.dst_port == 443u);
    CHECK(last.bytes == 123456u && last.packets == 321u && last.out_interface == 7u);
    CHECK(last.protocol == 6 && last.tcp_flags == 0x18u && last.version == 9u);
    /* Ports alone are not volume counters. Unknown fields preserve the wire width. */
    for (i = 1; i <= 3; i++) {
        put16(p + 48, (i & 1u) ? 21 : 1);
        put16(p + 52, (i & 2u) ? 22 : 2);
        CHECK(netflow_datagram(&c, 0xC0A80101u, 2055, p, 92) == NETFLOW_RX_SUPPORTED && seen == 2);
    }
    put16(p + 48, 1); put16(p + 52, 2);
    put16(p + 2, 3); /* One template and two records, in two FlowSets. */
    put16(p + 66, 52);
    memcpy(p + 92, p + 68, 24);
    put32(p + 92, 0xC0A80165u);
    put16(p + 103, 80);
    CHECK(netflow_datagram(&c, 0xC0A80101u, 2055, p, 116) == NETFLOW_RX_SUPPORTED && seen == 4);
    CHECK(last.src_ip == 0xC0A80165u && last.dst_port == 80u && last.bytes == 123456u && last.packets == 321u);
    CHECK(last.src_port == 51234u && last.protocol == 6 && last.tcp_flags == 0x18u && last.out_interface == 7u);
    for (i = 0; i < 92u; i++) {
        unsigned before = seen;
        CHECK(netflow_datagram(&c, 0xC0A80101u, 2055, p, i) != NETFLOW_RX_SUPPORTED && seen == before);
    }
    put16(p + 2, 2);
    CHECK(netflow_datagram(&c, 0xC0A80101u, 2055, p, 95) != NETFLOW_RX_SUPPORTED && seen == 4);
    CHECK(netflow_datagram(&c, 0xC0A80101u, 2055, p, 116) == NETFLOW_RX_MALFORMED && seen == 4);
    put16(p + 2, 3);
    netflow_set_flow_handler(&c, 0, 0);
    CHECK(netflow_datagram(&c, 0xC0A80101u, 2055, p, 116) == NETFLOW_RX_SUPPORTED && seen == 4);
    printf("netflow_flow_unit: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
