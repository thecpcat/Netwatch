/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Netwatch contributors */
#include "netflow.h"
#ifdef __PI32V2__
extern void *memset(void *, int, __SIZE_TYPE__);
#else
#include <string.h>
#endif

static uint16_t u16be(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}
static uint32_t u32be(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static void add32(uint32_t *p, uint32_t n)
{
    *p = UINT32_MAX - *p < n ? UINT32_MAX : *p + n;
}
typedef struct {
    const uint8_t *data;
    uint16_t id;
    uint16_t width;
    uint16_t fields;
} template_memory;
typedef struct {
    uint32_t records, templates, unsupported_templates, unknown_templates, options;
    uint8_t dropped;
} v9_totals;
static netflow_template_t *find_template(netflow_t *c, uint32_t ip, uint32_t source, uint16_t id, int create)
{
    uint32_t i;
    for (i = 0; i < NETFLOW_V9_TEMPLATE_CAP; i++) {
        netflow_template_t *t = &c->templates[i];
        if (!t->used)
            continue;
        if (t->exporter_ip != ip || t->source_id != source)
            continue;
        if (t->expires_ms && c->now_ms >= t->expires_ms)
            continue;
        if (t->template_id == id)
            return t;
    }
    if (!create)
        return 0;
    for (i = 0; i < NETFLOW_V9_TEMPLATE_CAP; i++) {
        if (c->templates[i].used && c->templates[i].exporter_ip == ip &&
            c->templates[i].source_id == source && c->templates[i].template_id == id)
            break;
    }
    if (i == NETFLOW_V9_TEMPLATE_CAP)
        i = c->next_template++ % NETFLOW_V9_TEMPLATE_CAP;
    memset(&c->templates[i], 0, sizeof c->templates[i]);
    c->templates[i].used = 1;
    c->templates[i].exporter_ip = ip;
    c->templates[i].source_id = source;
    c->templates[i].template_id = id;
    c->templates[i].expires_ms = c->now_ms + 1800000ULL;
    return &c->templates[i];
}
static int width_of(const netflow_t *c, uint32_t ip, uint32_t source, uint16_t id,
                    const template_memory *memory, uint32_t memory_count, uint32_t *width)
{
    uint32_t i = memory_count;
    netflow_template_t *t;
    while (i) {
        i--;
        if (memory[i].id == id) {
            if (!memory[i].width)
                return 0;
            *width = memory[i].width;
            return 1;
        }
    }
    t = find_template((netflow_t *)c, ip, source, id, 0);
    if (t) {
        *width = t->record_length;
        return 1;
    }
    return 0;
}
static netflow_result_t definition(netflow_t *c, uint32_t ip, uint32_t source, const uint8_t *p, uint32_t n,
                                   template_memory *memory,
                                   uint32_t *memory_count, v9_totals *totals)
{
    uint32_t at = 4u, count = 0;
    (void)c;
    (void)ip;
    (void)source;
    if (n == 4u)
        return NETFLOW_RX_MALFORMED;
    while (at < n) {
        uint32_t width = 0, bytes, k, slot;
        uint16_t id, fields;
        template_memory *mem;
        if (n - at < 4u)
            return NETFLOW_RX_MALFORMED;
        id = u16be(p + at);
        fields = u16be(p + at + 2u);
        bytes = (uint32_t)fields * 4u;
        if (id < 256u || !fields || bytes > n - at - 4u)
            return NETFLOW_RX_MALFORMED;
        for (k = 0; k < fields; k++) {
            uint16_t field_length = u16be(p + at + 6u + k * 4u);
            if (!field_length || (uint32_t)field_length > (uint32_t)UINT16_MAX - width)
                return NETFLOW_RX_MALFORMED;
            width += field_length;
        }
        slot = *memory_count;
        for (k = 0; k < slot; k++)
            if (memory[k].id == id)
                break;
        if (k == slot) {
            if (slot >= NETFLOW_V9_TEMPLATE_CAP)
                return NETFLOW_RX_MALFORMED;
            *memory_count = slot + 1u;
        }
        mem = &memory[k];
        mem->id = id;
        if (fields > NETFLOW_V9_FIELD_CAP) {
            totals->dropped = 1;
            add32(&totals->unsupported_templates, 1u);
            mem->data = 0;
            mem->width = 0;
            mem->fields = 0;
        } else {
            mem->data = p + at;
            mem->width = (uint16_t)width;
            mem->fields = fields;
        }
        at += 4u + bytes;
        count++;
    }
    if (count)
        add32(&totals->templates, count);
    return count ? NETFLOW_RX_SUPPORTED : NETFLOW_RX_MALFORMED;
}
static void commit_templates(netflow_t *c, uint32_t ip, uint32_t source,
                                    template_memory *memory, uint32_t memory_count)
{
    uint32_t i, k;
    for (i = 0; i < memory_count; i++) {
        const template_memory *mem = &memory[i];
        netflow_template_t *t;
        if (!mem->fields)
            continue;
        t = find_template(c, ip, source, mem->id, 1);
        for (k = 0; k < mem->fields; k++) {
            t->fields[k].type = u16be(mem->data + 4u + k * 4u);
            t->fields[k].length = u16be(mem->data + 6u + k * 4u);
        }
        t->field_count = (uint8_t)mem->fields;
        t->record_length = mem->width;
        t->expires_ms = c->now_ms + 1800000ULL;
    }
}
static netflow_result_t check_v9(netflow_t *c, const uint8_t *p, uint32_t n,
                                 template_memory *memory,
                                 uint32_t *memory_count, v9_totals *totals)
{
    uint32_t at = NETFLOW_V9_HEADER_LEN, expected = u16be(p + 2u), counted;
    uint32_t possible_padding_records = 0;
    uint32_t ip = c->stats.exporter_ip, source = c->stats.source_id;
    if (!expected)
        return NETFLOW_RX_MALFORMED;
    /* RFC 3954 §5.1: Count is records, not sets. Walk by each set's length. */
    while (n - at >= 4u) {
        netflow_result_t r;
        uint32_t length, body, records;
        uint16_t id;
        id = u16be(p + at);
        length = u16be(p + at + 2u);
        if (length < 4u)
            return NETFLOW_RX_MALFORMED;
        if (length > n - at)
            return NETFLOW_RX_TRUNCATED;
        body = length - 4u;
        if (!id) {
            r = definition(c, ip, source, p + at, length, memory, memory_count, totals);
            if (r != NETFLOW_RX_SUPPORTED)
                return r;
        } else if (id == 1u) {
            uint32_t scope, options, used, fields, k;
            uint16_t template_id;
            if (body < 14u)
                return NETFLOW_RX_MALFORMED;
            template_id = u16be(p + at + 4u);
            scope = u16be(p + at + 6u);
            options = u16be(p + at + 8u);
            used = 6u + scope + options;
            if (template_id < 256u || !scope || !options || (scope & 3u) || (options & 3u) ||
                used > body || body - used > 3u)
                return NETFLOW_RX_MALFORMED;
            fields = (scope + options) / 4u;
            for (k = 0; k < fields; k++)
                if (!u16be(p + at + 10u + k * 4u))
                    return NETFLOW_RX_MALFORMED;
            add32(&totals->options, 1u);
        } else if (id >= 256u) {
            uint32_t width = 0;
            if (!width_of(c, ip, source, id, memory, *memory_count, &width)) {
                add32(&totals->unknown_templates, 1u);
                totals->dropped = 1;
            } else {
                records = body / width;
                if (!records || body % width > 3u)
                    return NETFLOW_RX_MALFORMED;
                add32(&totals->records, records);
                /* With narrow templates a zero record can also be alignment padding.
                 * Count disambiguates the total across sets; keep at least one per set. */
                if (width < 4u && !(length & 3u)) {
                    uint32_t zeros = 0;
                    while (zeros < 3u && zeros < body - width && !p[at + length - 1u - zeros])
                        zeros++;
                    if (zeros > body % width)
                        possible_padding_records += (zeros - body % width) / width;
                }
            }
        } else {
            return NETFLOW_RX_MALFORMED;
        }
        at += length;
    }
    counted = totals->records + totals->templates + totals->options;
    /* Unknown widths preclude an exact total, but each data set needs a record. */
    if (counted + totals->unknown_templates > expected) {
        uint32_t excess = counted + totals->unknown_templates - expected;
        if (excess > possible_padding_records)
            return NETFLOW_RX_MALFORMED;
        totals->records -= excess;
    }
    if (!totals->unknown_templates && counted < expected)
        return NETFLOW_RX_TRUNCATED;
    return totals->dropped ? NETFLOW_RX_DROPPED : NETFLOW_RX_SUPPORTED;
}
void netflow_init(netflow_t *c)
{
    if (c)
        memset(c, 0, sizeof *c);
}
void netflow_set_flow_handler(netflow_t *c, netflow_flow_handler_t handler, void *ctx)
{
    if (c) {
        c->flow_handler = handler;
        c->flow_ctx = ctx;
    }
}
static uint32_t field_u32(const uint8_t *p, uint16_t length)
{
    if (length == 1u)
        return p[0];
    if (length == 2u)
        return u16be(p);
    if (length == 4u)
        return u32be(p);
    if (length > 4u)
        return u32be(p + length - 4u);
    return 0;
}
static void emit_v9(netflow_t *c, const uint8_t *p, uint32_t n, uint16_t version)
{
    uint32_t at = NETFLOW_V9_HEADER_LEN;
    while (at + 4u <= n) {
        uint16_t id = u16be(p + at), length = u16be(p + at + 2u), width;
        uint32_t i, count;
        const netflow_template_t *t = find_template(c, c->stats.exporter_ip, c->stats.source_id, id, 0);
        if (!id || !t || t->field_count < 5u)
            goto next;
        width = t->record_length;
        count = (length - 4u) / width;
        for (i = 0; i < count; i++) {
            const uint8_t *r = p + at + 4u + i * width;
            uint32_t k, off = 0u, mask = 0u;
            uint8_t family = 0;
            netflow_flow_t f;
            memset(&f, 0, sizeof f);
            f.version = (uint8_t)version;
            for (k = 0; k < t->field_count; k++) {
                uint32_t v = field_u32(r + off, t->fields[k].length);
                uint16_t type = t->fields[k].type;
                if (type == NETFLOW_FIELD_IPV4_SRC_ADDR && t->fields[k].length == 4u) {
                    f.src_ip = v;
                    mask |= 1u;
                    family |= 1u;
                } else if (type == NETFLOW_FIELD_IPV4_DST_ADDR && t->fields[k].length == 4u) {
                    f.dst_ip = v;
                    mask |= 2u;
                    family |= 1u;
                } else if (type == NETFLOW_FIELD_IPV6_SRC_ADDR && t->fields[k].length == 16u) {
                    uint32_t j;
                    for (j = 0; j < 16u; j++)
                        f.src_ipv6[j] = r[off + j];
                    mask |= 1u;
                    family |= 2u;
                } else if (type == NETFLOW_FIELD_IPV6_DST_ADDR && t->fields[k].length == 16u) {
                    uint32_t j;
                    for (j = 0; j < 16u; j++)
                        f.dst_ipv6[j] = r[off + j];
                    mask |= 2u;
                    family |= 2u;
                } else if (type == NETFLOW_FIELD_L4_SRC_PORT) {
                    f.src_port = (uint16_t)v;
                } else if (type == NETFLOW_FIELD_L4_DST_PORT) {
                    f.dst_port = (uint16_t)v;
                } else if (type == NETFLOW_FIELD_IN_BYTES) {
                    f.bytes = v;
                    mask |= 16u;
                } else if (type == NETFLOW_FIELD_IN_PKTS) {
                    f.packets = v;
                    mask |= 32u;
                } else if (type == NETFLOW_FIELD_PROTOCOL) {
                    f.protocol = (uint8_t)v;
                    mask |= 64u;
                } else if (type == NETFLOW_FIELD_TCP_FLAGS)
                    f.tcp_flags = (uint8_t)v;
                else if (type == NETFLOW_FIELD_OUTPUT_SNMP)
                    f.out_interface = (uint16_t)v;
                off += t->fields[k].length;
            }
            f.ip_version = family == 2u ? 6u : 4u;
            /* Both endpoints, both counters and protocol are mandatory; ports are optional. */
            if ((family == 1u || family == 2u) && mask == (1u | 2u | 16u | 32u | 64u))
                c->flow_handler(&f, c->flow_ctx);
        }
next:
        at += length;
    }
}
static void emit_records(netflow_t *c, const uint8_t *p, uint32_t n, uint16_t version)
{
    uint32_t i, count;
    if (!c->flow_handler)
        return;
    if (version == 9u) {
        emit_v9(c, p, n, version);
        return;
    }
    count = u16be(p + 2u);
    for (i = 0; i < count; i++) {
        const uint8_t *r = p + NETFLOW_V5_HEADER_LEN + i * NETFLOW_V5_RECORD_LEN;
        netflow_flow_t f;
        memset(&f, 0, sizeof f);
        f.src_ip = u32be(r);
        f.dst_ip = u32be(r + 4u);
        f.out_interface = u16be(r + 14u);
        f.packets = u32be(r + 16u);
        f.bytes = u32be(r + 20u);
        f.src_port = u16be(r + 32u);
        f.dst_port = u16be(r + 34u);
        f.protocol = r[38u];
        f.tcp_flags = r[37u];
        f.ip_version = 4u;
        f.version = (uint8_t)version;
        c->flow_handler(&f, c->flow_ctx);
    }
}

netflow_result_t netflow_datagram_at(netflow_t *c, uint32_t exporter_ip, uint16_t exporter_port,
                                     const uint8_t *data, uint32_t length, uint64_t now_ms)
{
    netflow_result_t r;
    uint16_t version = 0;
    uint32_t count = 0, records = 0, templates = 0;
    if (!c)
        return NETFLOW_RX_DROPPED;
    c->now_ms = now_ms;
    add32(&c->stats.received_packets, 1u);
    c->stats.exporter_ip = exporter_ip;
    c->stats.exporter_port = exporter_port;
    c->stats.source_id = 0;
    if (!data || length < 2u) {
        r = NETFLOW_RX_TRUNCATED;
        c->stats.last_version = 0;
    } else {
        version = u16be(data);
        c->stats.last_version = version;
        if (version != 5u && version != 9u) {
            r = NETFLOW_RX_UNSUPPORTED;
        } else if (length < (version == 5u ? NETFLOW_V5_HEADER_LEN : NETFLOW_V9_HEADER_LEN)) {
            r = NETFLOW_RX_TRUNCATED;
        } else if (version == 5u) {
            count = u16be(data + 2u);
            if (!count || count > NETFLOW_V5_MAX_RECORDS) {
                r = NETFLOW_RX_MALFORMED;
            } else if (length < NETFLOW_V5_HEADER_LEN + count * NETFLOW_V5_RECORD_LEN) {
                r = NETFLOW_RX_TRUNCATED;
            } else if (length - (NETFLOW_V5_HEADER_LEN + count * NETFLOW_V5_RECORD_LEN) > 3u) {
                r = NETFLOW_RX_MALFORMED;
            } else {
                r = NETFLOW_RX_SUPPORTED;
                records = count;
            }
        } else {
            template_memory memory[NETFLOW_V9_TEMPLATE_CAP];
            v9_totals totals;
            uint32_t memory_count = 0;
            memset(&totals, 0, sizeof totals);
            c->stats.source_id = u32be(data + 16u);
            r = check_v9(c, data, length, memory, &memory_count, &totals);
            if (r == NETFLOW_RX_SUPPORTED)
                commit_templates(c, c->stats.exporter_ip, c->stats.source_id, memory, memory_count);
            templates = r == NETFLOW_RX_DROPPED ? 0 : totals.templates;
            if (r == NETFLOW_RX_SUPPORTED || r == NETFLOW_RX_DROPPED) {
                records = totals.records;
                c->stats.v9_flow_records = UINT32_MAX - c->stats.v9_flow_records < records ?
                                            UINT32_MAX : c->stats.v9_flow_records + records;
                add32(&c->stats.options_flowsets, totals.options);
                add32(&c->stats.unsupported_templates, totals.unsupported_templates);
                add32(&c->stats.unknown_templates, totals.unknown_templates);
            }
        }
    }
    c->stats.last_result = r;
    if (r == NETFLOW_RX_UNSUPPORTED || r == NETFLOW_RX_MALFORMED || r == NETFLOW_RX_TRUNCATED) {
        if (r == NETFLOW_RX_UNSUPPORTED) add32(&c->stats.unsupported_packets, 1u);
        if (r == NETFLOW_RX_MALFORMED) add32(&c->stats.malformed_packets, 1u);
        if (r == NETFLOW_RX_TRUNCATED) add32(&c->stats.truncated_packets, 1u);
        add32(&c->stats.dropped_packets, 1u);
        return r;
    }
    add32(&c->stats.parsed_packets, 1u);
    add32(&c->stats.parsed_flow_records, records);
    add32(&c->stats.template_records, templates);
    c->stats.last_sequence = u32be(data + (version == 5u ? 16u : 12u));
    c->stats.last_flow_records = records;
    if (version == 5u)
        add32(&c->stats.v5_flow_records, records);
    if (r == NETFLOW_RX_DROPPED)
        add32(&c->stats.dropped_packets, 1u);
    emit_records(c, data, length, version);
    return r;
}
netflow_result_t netflow_datagram(netflow_t *c, uint32_t exporter_ip, uint16_t exporter_port,
                                  const uint8_t *data, uint32_t length)
{
    if (!c)
        return NETFLOW_RX_DROPPED;
    return netflow_datagram_at(c, exporter_ip, exporter_port, data, length, c->now_ms);
}
const netflow_stats_t *netflow_stats(const netflow_t *c)
{
    return c ? &c->stats : 0;
}
