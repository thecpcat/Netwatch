/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Netwatch contributors */
#include <stdio.h>
#include <string.h>
#include "../netflow.h"

static unsigned checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)
static void put16(uint8_t *p, uint32_t v) { p[0] = v >> 8; p[1] = v; }
static void put32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static uint32_t v5(uint8_t *p, uint16_t count, uint32_t sequence)
{
    memset(p, 0, 24u + count * 48u);
    put16(p, 5); put16(p + 2, count); put32(p + 16, sequence);
    return 24u + count * 48u;
}
static uint32_t v9(uint8_t *p, uint16_t count, uint32_t sequence, uint32_t source)
{
    memset(p, 0, 20);
    put16(p, 9); put16(p + 2, count); put32(p + 12, sequence); put32(p + 16, source);
    return 20;
}
static uint32_t flowset(uint8_t *p, uint16_t id, uint16_t fields, uint16_t data_count)
{
    uint16_t i;
    uint32_t length = id ? 4u + data_count * fields * 4u : 8u + fields * 4u;
    put16(p, id); put16(p + 2, length);
    if (!id) {
        put16(p + 4, 256); put16(p + 6, fields);
        for (i = 0; i < fields; i++) {
            put16(p + 8 + i * 4, i + 1); put16(p + 10 + i * 4, 4);
        }
    }
    return length;
}
static void v5_all_truncations(void)
{
    netflow_t c;
    uint8_t p[24 + NETFLOW_V5_MAX_RECORDS * 48 + 16];
    uint32_t n = v5(p, 1, 7), i;
    for (i = 0; i < n; i++) {
        netflow_init(&c);
        CHECK(netflow_datagram(&c, 1, 2, p, i) == NETFLOW_RX_TRUNCATED);
        CHECK(c.stats.parsed_flow_records == 0);
    }
    netflow_init(&c);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    CHECK(netflow_stats(&c) == &c.stats);
    CHECK(c.stats.received_packets == 1 && c.stats.parsed_packets == 1 && c.stats.parsed_flow_records == 1);
    CHECK(c.stats.v5_flow_records == 1 && c.stats.v9_flow_records == 0);
    CHECK(c.stats.last_sequence == 7 && c.stats.last_flow_records == 1 && c.stats.last_version == 5);
    CHECK(c.stats.last_result == NETFLOW_RX_SUPPORTED && c.stats.exporter_ip == 1 && c.stats.exporter_port == 2);
    CHECK(netflow_datagram(0, 1, 2, p, n) == NETFLOW_RX_DROPPED);
    CHECK(netflow_stats(0) == 0);
    p[n] = 0; p[n + 1] = 0; p[n + 2] = 0; p[n + 3] = 0;
    CHECK(netflow_datagram(&c, 1, 2, p, n + 3) == NETFLOW_RX_SUPPORTED);
    CHECK(netflow_datagram(&c, 1, 2, p, n + 4) == NETFLOW_RX_MALFORMED);
    for (i = 0; i < NETFLOW_V5_MAX_RECORDS; i++) {
        uint8_t *r = p + 24 + i * 48;
        put32(r, 0x0A000001u + i); put32(r + 4, 0x0A000002u + i);
        put32(r + 20, i + 1); put32(r + 24, i * 100);
    }
    put16(p + 2, NETFLOW_V5_MAX_RECORDS);
    i = 24u + NETFLOW_V5_MAX_RECORDS * 48u;
    CHECK(netflow_datagram(&c, 1, 2, p, i) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.last_flow_records == NETFLOW_V5_MAX_RECORDS);
    CHECK(netflow_datagram(&c, 1, 2, 0, 0) == NETFLOW_RX_TRUNCATED);
}
static void v9_scope_and_data(void)
{
    netflow_t c;
    uint8_t p[256];
    uint32_t n, tlen;
    netflow_init(&c);
    n = v9(p, 1, 1, 10); tlen = flowset(p + n, 0, 2, 0);
    CHECK(netflow_datagram(&c, 0x0A000002u, 9999, p, n + tlen) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.template_records == 1 && c.stats.parsed_flow_records == 0);
    n = v9(p, 3, 2, 10); tlen = flowset(p + n, 256, 2, 3);
    CHECK(netflow_datagram(&c, 0x0A000002u, 9999, p, n + tlen) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.v9_flow_records == 3 && c.stats.parsed_flow_records == 3 && c.stats.last_sequence == 2);
    CHECK(c.stats.source_id == 10);
    n = v9(p, 1, 3, 10); tlen = flowset(p + n, 256, 2, 1);
    p[n + tlen] = p[n + tlen + 1] = p[n + tlen + 2] = 0;
    CHECK(netflow_datagram(&c, 0x0A000002u, 9999, p, n + tlen + 3) == NETFLOW_RX_SUPPORTED);
    CHECK(netflow_datagram(&c, 0x0A000002u, 9999, p, n + tlen + 4) == NETFLOW_RX_MALFORMED);
    netflow_init(&c);
    n = v9(p, 10, 4, 10); tlen = flowset(p + n, 0, 2, 0);
    CHECK(netflow_datagram(&c, 0x0A000002u, 9999, p, n + tlen) == NETFLOW_RX_TRUNCATED);
    n = v9(p, 2, 5, 10); tlen = flowset(p + n, 300, 2, 2);
    CHECK(netflow_datagram(&c, 0x0A000002u, 9999, p, n + tlen) == NETFLOW_RX_DROPPED);
    CHECK(c.stats.unknown_templates == 1 && c.stats.dropped_packets >= 1u);
    n = v9(p, 1, 6, 10); put16(p + n, 1); put16(p + n + 2, 20); memset(p + n + 4, 0, 16);
    put16(p + n + 4, 256); put16(p + n + 6, 4); put16(p + n + 8, 4);
    put16(p + n + 10, 1); put16(p + n + 12, 4);
    put16(p + n + 14, 1); put16(p + n + 16, 4);
    CHECK(netflow_datagram(&c, 0x0A000002u, 9999, p, n + 20) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.options_flowsets == 1 && c.stats.last_flow_records == 0);
    CHECK(netflow_datagram(&c, 0x0A000002u, 9999, p, n + 19) == NETFLOW_RX_TRUNCATED);
    put16(p + n + 4, 1);
    CHECK(netflow_datagram(&c, 0x0A000002u, 9999, p, n + 20) == NETFLOW_RX_MALFORMED);
    put16(p + n + 4, 256); put16(p + n + 6, 3);
    CHECK(netflow_datagram(&c, 0x0A000002u, 9999, p, n + 20) == NETFLOW_RX_MALFORMED);
    put16(p + n + 6, 4); put16(p + n + 14, 0);
    CHECK(netflow_datagram(&c, 0x0A000002u, 9999, p, n + 20) == NETFLOW_RX_MALFORMED);
    n = v9(p, 1, 7, 11); tlen = flowset(p + n, 256, 2, 1);
    CHECK(netflow_datagram(&c, 0x0A000002u, 9999, p, n + tlen) == NETFLOW_RX_DROPPED);
    netflow_init(&c);
    n = v9(p, 1, 8, 10); flowset(p + n, 256, 2, 1);
    CHECK(netflow_datagram(&c, 0x0A000003u, 9999, p, n + 12) == NETFLOW_RX_DROPPED);
    memset(p + n + 4, 0, 32); p[2] = 0; p[3] = 1;
    tlen = flowset(p + n, 0, 17, 0);
    CHECK(netflow_datagram(&c, 1, 2, p, n + tlen) == NETFLOW_RX_DROPPED);
    if (c.stats.unsupported_templates != 1)
        printf("unsupported count=%u\n", c.stats.unsupported_templates);
    CHECK(c.stats.unsupported_templates == 1);
    CHECK(netflow_datagram(&c, 1, 2, p, n + tlen - 1) == NETFLOW_RX_TRUNCATED);
}
static void v9_record_count(void)
{
    netflow_t c;
    uint8_t p[128] = {0};
    uint32_t n = v9(p, 5, 1, 10);
    netflow_init(&c);
    /* Two templates in one FlowSet, then three records in the next. */
    flowset(p + n, 0, 2, 0);
    memcpy(p + n + 16, p + n + 4, 12);
    put16(p + n + 16, 257);
    put16(p + n + 2, 28);
    n += 28;
    n += flowset(p + n, 257, 2, 3);
    put16(p + 2, 2);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_MALFORMED);
    put16(p + 2, 6);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_TRUNCATED);
    CHECK(c.stats.template_records == 0 && !c.templates[0].used && c.stats.parsed_flow_records == 0);
    put16(p + 2, 5);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.template_records == 2 && c.stats.parsed_flow_records == 3);
}
static void v9_short_records(void)
{
    netflow_t c;
    uint8_t p[64] = {0};
    uint32_t n = v9(p, 1, 1, 10);
    netflow_init(&c);
    n += flowset(p + n, 0, 1, 0);
    put16(p + 28, 14); put16(p + 30, 2); /* OUTPUT_SNMP */
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    n = v9(p, 1, 2, 10);
    put16(p + n, 256); put16(p + n + 2, 8);
    put16(p + n + 4, 7); put16(p + n + 6, 0);
    CHECK(netflow_datagram(&c, 1, 2, p, n + 8) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.last_flow_records == 1); /* Two bytes of alignment padding. */
    put16(p + 2, 2);
    CHECK(netflow_datagram(&c, 1, 2, p, n + 8) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.last_flow_records == 2); /* A real zero-valued second record. */
    memcpy(p + n + 8, p + n, 8);
    put16(p + 2, 3);
    CHECK(netflow_datagram(&c, 1, 2, p, n + 16) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.last_flow_records == 3);
    put16(p + 2, 1);
    CHECK(netflow_datagram(&c, 1, 2, p, n + 16) == NETFLOW_RX_MALFORMED);
    /* Eight bytes with width three cannot contain just one record and five pad bytes. */
    n = v9(p, 1, 3, 10);
    n += flowset(p + n, 0, 1, 0);
    put16(p + 30, 3);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    n = v9(p, 1, 4, 10);
    put16(p + n, 256); put16(p + n + 2, 12);
    memset(p + n + 4, 0, 8);
    CHECK(netflow_datagram(&c, 1, 2, p, n + 12) == NETFLOW_RX_MALFORMED);
}
static void v9_malformed(void)
{
    static const uint8_t empty_template[] = {0,9,0,1,0,0,0,0,0,0,0,1,0,0,0,1,0,0,0,1,0,0,0,4};
    netflow_t c;
    uint8_t p[128];
    uint32_t n, i, lengths[] = {0, 1, 2, 4, 5, 7, 8, 26};
    netflow_init(&c);
    CHECK(netflow_datagram(&c, 1, 2, empty_template, sizeof empty_template) == NETFLOW_RX_MALFORMED);
    CHECK(c.templates[0].used == 0);
    for (i = 0; i < sizeof lengths / sizeof lengths[0]; i++) {
        n = v9(p, 1, 1, 1); put16(p + n, 0); put16(p + n + 2, lengths[i]);
        CHECK(netflow_datagram(&c, 1, 2, p, sizeof p) != NETFLOW_RX_SUPPORTED);
    }
    n = v9(p, 2, 1, 1); put16(p + n, 0); put16(p + n + 2, 65535);
    CHECK(netflow_datagram(&c, 1, 2, p, n + 4) == NETFLOW_RX_TRUNCATED);
    n = v9(p, 1, 1, 1); put16(p + n, 0); put16(p + n + 2, 8); put16(p + n + 4, 255); put16(p + n + 6, 1);
    CHECK(netflow_datagram(&c, 1, 2, p, n + 8) == NETFLOW_RX_MALFORMED);
    put16(p + n + 4, 256); put16(p + n + 6, 65535);
    CHECK(netflow_datagram(&c, 1, 2, p, n + 8) == NETFLOW_RX_MALFORMED);
    n = v9(p, 1, 1, 1); put16(p + n, 0); put16(p + n + 2, 12);
    put16(p + n + 4, 256); put16(p + n + 6, 1); put16(p + n + 8, 1); put16(p + n + 10, 0);
    CHECK(netflow_datagram(&c, 1, 2, p, n + 12) == NETFLOW_RX_MALFORMED);
    for (i = 0; i < 20; i++) {
        netflow_init(&c);
        CHECK(netflow_datagram(&c, 1, 2, p, i) == NETFLOW_RX_TRUNCATED);
    }
    n = flowset(p + 20, 0, 2, 0);
    v9(p, 1, 2, 3);
    for (i = 0; i < 20 + n; i++) {
        netflow_init(&c);
        CHECK(netflow_datagram(&c, 1, 2, p, i) != NETFLOW_RX_SUPPORTED);
        CHECK(c.stats.parsed_flow_records == 0);
    }
}
static void v9_limit_and_retention(void)
{
    netflow_t c;
    uint8_t p[256];
    uint32_t n, i;
    netflow_init(&c);
    for (i = 0; i < NETFLOW_V9_TEMPLATE_CAP + 2; i++) {
        n = v9(p, 1, i, 1);
        flowset(p + n, 0, 2, 0); put16(p + n + 4, 256 + i);
        CHECK(netflow_datagram(&c, 1, 2, p, n + 16) == NETFLOW_RX_SUPPORTED);
    }
    CHECK(c.templates[0].template_id == 264);
    n = v9(p, 1, 99, 1); flowset(p + n, 256, 2, 1);
    CHECK(netflow_datagram(&c, 1, 2, p, n + 12) == NETFLOW_RX_DROPPED);
    n = v5(p, 1, 0); put16(p + 2, 31);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_MALFORMED);
    put16(p, 1); put16(p + 2, 0);
    CHECK(netflow_datagram(&c, 1, 2, p, 4) == NETFLOW_RX_UNSUPPORTED);
    CHECK(c.stats.unsupported_packets == 1 && c.stats.dropped_packets >= 2);
}
static void v9_expiry_rollback_and_limits(void)
{
    netflow_t c;
    netflow_template_t original;
    uint8_t p[256];
    uint32_t n, i, retained, tlen;
    netflow_init(&c);
    n = v9(p, 1, 1, 10);
    flowset(p + n, 0, 2, 0);
    CHECK(netflow_datagram_at(&c, 1, 2, p, n + 16, 1000) == NETFLOW_RX_SUPPORTED);
    original = c.templates[0];
    CHECK(original.expires_ms == 1801000u);
    CHECK(netflow_datagram_at(&c, 1, 2, p, n + 16, 1800999u) == NETFLOW_RX_SUPPORTED);
    n = v9(p, 1, 2, 10); flowset(p + n, 256, 2, 1);
    CHECK(netflow_datagram_at(&c, 1, 2, p, n + 12, 3601999u) == NETFLOW_RX_DROPPED);
    n = v9(p, 1, 2, 10); tlen = flowset(p + n, 0, 2, 0);
    CHECK(netflow_datagram_at(&c, 1, 2, p, n + tlen, 3602000u) == NETFLOW_RX_SUPPORTED);
    CHECK(c.templates[0].template_id == 256 && c.templates[0].expires_ms == 5402000u);
    CHECK(memcmp(c.templates[0].fields, original.fields, sizeof original.fields) == 0);

    CHECK(c.templates[0].template_id == 256 && c.templates[1].used == 0);
    n = v9(p, 1, 2, 10); flowset(p + n, 256, 2, 1);
    CHECK(netflow_datagram_at(&c, 1, 2, p, n + 12, 3602000u) == NETFLOW_RX_SUPPORTED);
    n = v9(p, 1, 2, 10); flowset(p + n, 0, 2, 0);
    CHECK(netflow_datagram_at(&c, 2, 2, p, n + 16, 3602000u) == NETFLOW_RX_SUPPORTED);
    CHECK(c.templates[1].exporter_ip == 2 && c.templates[1].template_id == 256);
    retained = c.templates[0].template_id;
    n = v9(p, 2, 3, 10); flowset(p + n, 0, 2, 0); put16(p + n + 4, retained);
    put16(p + n + 16, 0); put16(p + n + 18, 4);
    original = c.templates[0];
    CHECK(netflow_datagram(&c, 2, 2, p, n + 20) == NETFLOW_RX_MALFORMED);
    CHECK(memcmp(&c.templates[0], &original, sizeof original) == 0);
    CHECK(c.stats.parsed_flow_records == 1);
    CHECK(c.stats.parsed_packets == 6);
    netflow_init(&c);
    retained = 0;
    put16(p + 2, NETFLOW_V9_TEMPLATE_CAP + 1);
    for (i = 0; i < NETFLOW_V9_TEMPLATE_CAP + 1; i++) {
        flowset(p + n, 0, 1, 0); put16(p + n + 4, (uint32_t)256 + i);
        n += 12;
        retained++;
    }
    CHECK(retained == NETFLOW_V9_TEMPLATE_CAP + 1);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_MALFORMED);
    CHECK(!c.templates[0].used && c.stats.malformed_packets == 1);
    netflow_init(&c);
    n = v9(p, 2, 4, 10);
    tlen = flowset(p + n, 0, 17, 0);
    n += tlen;
    tlen = flowset(p + n, 300, 2, 1);
    CHECK(netflow_datagram(&c, 1, 2, p, n + tlen) == NETFLOW_RX_DROPPED);
    CHECK(c.stats.unsupported_templates == 1 && c.stats.template_records == 0);
    CHECK(c.stats.unknown_templates == 1 && !c.templates[0].used);
}
static uint32_t template8or16(uint8_t *p, uint16_t id, uint16_t width)
{
    uint16_t fields = width == 16u ? 2u : 1u;
    uint32_t n = flowset(p, 0, fields, 0);
    uint16_t i;
    put16(p + 4, id);
    for (i = 0; i < fields; i++)
        put16(p + 10 + i * 4u, width / fields);
    return n;
}
static uint32_t data8or16(uint8_t *p, uint16_t id, uint16_t width)
{
    put16(p, id);
    put16(p + 2, width + 4u);
    memset(p + 4, 0, width);
    return width + 4u;
}
static void v9_redefinition_and_rollback(void)
{
    netflow_t c;
    netflow_template_t before[NETFLOW_V9_TEMPLATE_CAP];
    uint8_t p[256];
    uint32_t n, at, i, next, before_templates, before_flows;
    netflow_init(&c);
    n = v9(p, 1, 1, 10);
    n += template8or16(p + n, 256, 8);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    n = v9(p, 3, 2, 10);
    at = n;
    at += template8or16(p + at, 256, 16);
    at += template8or16(p + at, 300, 8);
    at += data8or16(p + at, 256, 16);
    CHECK(netflow_datagram(&c, 1, 2, p, at) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.template_records == 3 && c.templates[0].record_length == 16 && c.templates[0].field_count == 2);
    CHECK(c.templates[1].used && c.templates[1].template_id == 300 && c.templates[1].record_length == 8);
    n = v9(p, 1, 3, 10);
    n += data8or16(p + n, 300, 8);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    n = v9(p, 3, 4, 10);
    at = n;
    at += template8or16(p + at, 256, 8);
    at += template8or16(p + at, 256, 16);
    at += data8or16(p + at, 256, 16);
    CHECK(netflow_datagram(&c, 1, 2, p, at) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.template_records == 5 && c.templates[0].record_length == 16);
    memcpy(before, c.templates, sizeof before);
    next = c.next_template;
    before_templates = c.stats.template_records;
    before_flows = c.stats.parsed_flow_records;
    n = v9(p, 4, 5, 10);
    at = n;
    at += template8or16(p + at, 301, 8);
    at += data8or16(p + at, 256, 16);
    at += template8or16(p + at, 256, 8);
    put16(p + at, 0);
    put16(p + at + 2, 4);
    at += 4;
    CHECK(netflow_datagram(&c, 1, 2, p, at) == NETFLOW_RX_MALFORMED);
    for (i = 0; i < NETFLOW_V9_TEMPLATE_CAP; i++)
        CHECK(memcmp(&c.templates[i], &before[i], sizeof before[i]) == 0);
    CHECK(c.next_template == next && c.stats.template_records == before_templates);
    CHECK(c.stats.parsed_flow_records == before_flows && c.stats.last_sequence == 4);
}
static void test_delayed(void)
{
    netflow_t c;
    netflow_template_t before[NETFLOW_V9_TEMPLATE_CAP];
    uint8_t p[512];
    uint32_t n, at, i;
    netflow_init(&c);
    n = v9(p, 1, 1, 10);
    n += template8or16(p + n, 256, 8);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    CHECK(c.templates[0].record_length == 8);
    n = v9(p, 1, 2, 10);
    n += data8or16(p + n, 256, 8);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.v9_flow_records == 1);
    memcpy(before, c.templates, sizeof before);
    n = v9(p, 2, 3, 10);
    at = n;
    at += flowset(p + at, 0, 17, 0);
    put16(p + n + 4, 256);
    at += data8or16(p + at, 256, 8);
    CHECK(netflow_datagram(&c, 1, 2, p, at) == NETFLOW_RX_DROPPED);
    for (i = 0; i < NETFLOW_V9_TEMPLATE_CAP; i++)
        CHECK(memcmp(&c.templates[i], &before[i], sizeof before[i]) == 0);
    CHECK(c.stats.unknown_templates == 1);
    CHECK(c.stats.unsupported_templates == 1);
    CHECK(c.stats.v9_flow_records == 1);
    CHECK(c.stats.parsed_packets == 3);
    CHECK(c.stats.template_records == 1);
    n = v9(p, 1, 4, 10);
    n += data8or16(p + n, 256, 8);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.v9_flow_records == 2);
    memcpy(before, c.templates, sizeof before);
    n = v9(p, 3, 5, 10);
    at = n;
    at += template8or16(p + at, 256, 16);
    at += flowset(p + at, 0, 17, 0);
    at += data8or16(p + at, 256, 8);
    CHECK(netflow_datagram(&c, 1, 2, p, at) == NETFLOW_RX_DROPPED);
    for (i = 0; i < NETFLOW_V9_TEMPLATE_CAP; i++)
        CHECK(memcmp(&c.templates[i], &before[i], sizeof before[i]) == 0);
    CHECK(c.stats.unknown_templates == 2);
    CHECK(c.stats.unsupported_templates == 2);
    CHECK(c.stats.v9_flow_records == 2);
    CHECK(c.stats.malformed_packets == 0);
    CHECK(c.stats.template_records == 1);
    n = v9(p, 2, 6, 10);
    n += data8or16(p + n, 256, 16);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.malformed_packets == 0);
    CHECK(c.templates[0].record_length == 8);
    CHECK(c.stats.v9_flow_records == 4);
    n = v9(p, 1, 7, 10);
    n += data8or16(p + n, 256, 8);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    CHECK(c.stats.v9_flow_records == 5);
    n = v9(p, 1, 8, 10);
    n += template8or16(p + n, 256, 16);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    CHECK(c.templates[0].record_length == 16);
}
static void counter_saturation(void)
{
    netflow_t c;
    uint8_t p[128];
    uint32_t *const counters[] = {
        &c.stats.received_packets, &c.stats.parsed_packets, &c.stats.parsed_flow_records,
        &c.stats.v5_flow_records, &c.stats.v9_flow_records, &c.stats.template_records,
        &c.stats.unsupported_packets, &c.stats.unsupported_templates, &c.stats.options_flowsets,
        &c.stats.unknown_templates, &c.stats.malformed_packets, &c.stats.truncated_packets, &c.stats.dropped_packets
    };
    uint32_t n, i;
    netflow_init(&c);
    for (i = 0; i < sizeof counters / sizeof counters[0]; i++)
        *counters[i] = UINT32_MAX - 1u;
    n = v5(p, 1, 7);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    n = v9(p, 1, 8, 10);
    n += template8or16(p + n, 256, 8);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    n = v9(p, 1, 8, 10);
    n += data8or16(p + n, 256, 8);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_SUPPORTED);
    n = v9(p, 1, 9, 10);
    n += flowset(p + n, 0, 17, 0);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_DROPPED);
    n = v9(p, 1, 10, 10);
    n += data8or16(p + n, 302, 8);
    CHECK(netflow_datagram(&c, 1, 2, p, n) == NETFLOW_RX_DROPPED);
    n = v9(p, 1, 11, 10);
    memset(p + n, 0, 20);
    put16(p + n, 1);
    put16(p + n + 2, 20);
    put16(p + n + 4, 256);
    put16(p + n + 6, 4);
    put16(p + n + 8, 4);
    put16(p + n + 10, 1);
    put16(p + n + 14, 1);
    CHECK(netflow_datagram(&c, 1, 2, p, n + 20) == NETFLOW_RX_SUPPORTED);
    put16(p + n + 10, 0);
    CHECK(netflow_datagram(&c, 1, 2, p, n + 20) == NETFLOW_RX_MALFORMED);
    netflow_datagram(&c, 1, 2, p, 19);
    put16(p, 1);
    netflow_datagram(&c, 1, 2, p, 4);
    for (i = 0; i < sizeof counters / sizeof counters[0]; i++)
        CHECK(*counters[i] == UINT32_MAX);
}
static void mutations(void)
{
    netflow_t c;
    uint8_t p[96], source[96];
    uint32_t n, i;
    v5(source, 1, 900);
    for (i = 0; i < 6000; i++) {
        netflow_init(&c);
        memcpy(p, source, 72);
        p[i % 72] ^= (uint8_t)(1u + i % 255u);
        n = 72 + (i % 24);
        (void)netflow_datagram(&c, 0x0A000001u, 40000, p, n);
    }
    n = v9(source, 1, 11, 0); flowset(source + n, 0, 2, 0);
    for (i = 0; i < 2000; i++) {
        netflow_init(&c);
        memcpy(p, source, sizeof source);
        p[i % sizeof source] ^= (uint8_t)(i + 1u);
        (void)netflow_datagram(&c, 0x0A000001u, 40000, p, i % 96);
    }
    netflow_init(&c);
    n = v9(source, 1, 11, 0); flowset(source + n, 0, 2, 0);
    CHECK(netflow_datagram(&c, 1, 40000, source, n + 16) == NETFLOW_RX_SUPPORTED);
    v9(source, 1, 12, 0); flowset(source + n, 256, 2, 1);
    for (i = 0; i < 4000; i++) {
        memcpy(p, source, sizeof source);
        p[i % sizeof source] ^= (uint8_t)(i + 3u);
        (void)netflow_datagram(&c, 0x0A000001u, 40000, p, i % 96);
    }
    CHECK(1);
}
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("phase v5\n");
    v5_all_truncations();
    printf("phase v9\n");
    v9_scope_and_data();
    v9_record_count();
    v9_short_records();
    printf("phase malformed\n");
    v9_malformed();
    printf("phase retention\n");
    v9_limit_and_retention();
    printf("phase rollback\n");
    v9_expiry_rollback_and_limits();
    printf("phase redefinition\n");
    v9_redefinition_and_rollback();
    printf("phase delayed\n");
    test_delayed();
    printf("phase saturation\n");
    counter_saturation();
    printf("phase mutations\n");
    mutations();
    printf("netflow_unit: %u checks, 12000 mutations, %u failures\n", checks, failures);
    return failures != 0;
}
