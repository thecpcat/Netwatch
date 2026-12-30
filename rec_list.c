/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (OFFWORLD)
 * Netwatch REC: bounded, frequency-sorted flow aggregation and bounded scrolling. */
#include "rec_list.h"
#include "rec_youtube_networks.h"
#ifdef __PI32V2__
extern void *memset(void *, int, unsigned);
#else
#include <string.h>
#endif

static void add(uint32_t *value, uint32_t increment)
{
    *value = UINT32_MAX - *value < increment ? UINT32_MAX : *value + increment;
}

static int rec_ipv4_private(uint32_t ip)
{
    return (ip & 0xFF000000u) == 0x0A000000u ||
           (ip & 0xFFF00000u) == 0xAC100000u ||
           (ip & 0xFFFF0000u) == 0xC0A80000u;
}

static int rec_ipv6_youtube(const uint8_t *ip)
{
    uint32_t i;
    uint8_t j;
    for (i = 0; i < REC_YOUTUBE_IPV6_COUNT; i++) {
        for (j = 0; j < 16u; j++)
            if ((ip[j] & rec_youtube_ipv6[i][1][j]) != rec_youtube_ipv6[i][0][j])
                break;
        if (j == 16u)
            return 1;
    }
    return 0;
}

static int rec_ipv4_youtube(uint32_t ip)
{
    uint32_t i;
    for (i = 0; i < REC_YOUTUBE_IPV4_COUNT; i++)
        if ((ip & rec_youtube_ipv4[i][1]) == rec_youtube_ipv4[i][0])
            return 1;
    return 0;
}

static void normalized_flow(rec_flow_t *f, const netflow_flow_t *flow)
{
    int out, in;
    memset(f, 0, sizeof *f);
    if (flow->ip_version == 6u) {
        uint8_t i;
        const uint8_t *peer;
        out = 0;
        in = 0;
        f->ip_version = 6u;
        f->direction = REC_DIR_X;
        peer = flow->src_ipv6;
        for (i = 0; i < 16u; i++) {
            f->peer_ipv6[i] = peer[i];
            f->local_ipv6[i] = flow->dst_ipv6[i];
        }
    } else {
        out = rec_ipv4_private(flow->src_ip);
        in = rec_ipv4_private(flow->dst_ip);
        f->direction = out ? in ? REC_DIR_L : REC_DIR_O : in ? REC_DIR_I : REC_DIR_X;
        out = out && !in;
        f->ip_version = 4u;
        f->peer = out ? flow->dst_ip : flow->src_ip;
        f->local = out ? flow->src_ip : flow->dst_ip;
    }
    f->peer_port = out ? flow->dst_port : flow->src_port;
    f->local_port = out ? flow->src_port : flow->dst_port;
    f->protocol = flow->protocol;
}

static int selected_flow(const rec_flow_t *a, const rec_flow_t *b)
{
    uint8_t i;
    if (a->peer != b->peer || a->local != b->local || a->peer_port != b->peer_port ||
        a->local_port != b->local_port || a->protocol != b->protocol || a->ip_version != b->ip_version)
        return 0;
    if (a->ip_version == 6u)
        for (i = 0; i < 16u; i++)
            if (a->peer_ipv6[i] != b->peer_ipv6[i] || a->local_ipv6[i] != b->local_ipv6[i])
                return 0;
    return 1;
}

static int later(const rec_flow_t *a, const rec_flow_t *b)
{
    return a->hits == b->hits ? a->identity > b->identity : a->hits < b->hits;
}

void rec_list_init(rec_list_t *list)
{
    memset(list, 0, sizeof *list);
}

void rec_list_scroll(rec_list_t *list, int32_t delta)
{
    if (!list->count)
        return;
    if (delta > 0 && (uint32_t)delta >= list->count - list->selected)
        list->selected = list->count - 1u;
    else if (delta < 0 && (uint32_t)(-(int64_t)delta) >= list->selected + 1u)
        list->selected = 0;
    else
        list->selected = (uint32_t)((int32_t)list->selected + delta);
    if (list->selected < list->top)
        list->top = list->selected;
    else if (list->selected >= list->top + REC_VISIBLE)
        list->top = list->selected + 1u - REC_VISIBLE;
    list->selected_identity = list->rows[list->selected].identity;
}

void rec_list_receive(rec_list_t *list, const netflow_flow_t *flow)
{
    uint32_t i, index = list->count;
    rec_flow_t candidate, f;
    normalized_flow(&candidate, flow);
    for (i = 0; i < list->count; i++)
        if (selected_flow(&list->rows[i], &candidate)) {
            index = i;
            break;
        }
    if (index == REC_CAPACITY) {
        uint32_t old = 0;
        for (i = 1; i < list->count; i++)
            if (list->rows[i].seen < list->rows[old].seen ||
                (list->rows[i].seen == list->rows[old].seen && list->rows[i].identity < list->rows[old].identity))
                old = i;
        index = old;
        add(&list->evicted, 1u);
    }
    if (index == list->count)
        list->count++;
    memset(&f, 0, sizeof f);
    if (index < list->count && list->rows[index].identity) {
        f = list->rows[index];
        if (f.seen < UINT32_MAX)
            f.seen++;
    } else {
        f.identity = ++list->next_identity;
        f.seen = 1;
    }
    f.peer = candidate.peer;
    f.local = candidate.local;
    f.peer_port = candidate.peer_port;
    f.local_port = candidate.local_port;
    f.ip_version = candidate.ip_version;
    if (candidate.ip_version == 6u)
        for (i = 0; i < 16u; i++) {
            f.peer_ipv6[i] = candidate.peer_ipv6[i];
            f.local_ipv6[i] = candidate.local_ipv6[i];
        }
    f.protocol = flow->protocol;
    f.tcp_flags = flow->tcp_flags;
    f.out_interface = flow->out_interface;
    f.direction = candidate.direction;
    add(&f.bytes, flow->bytes);
    add(&f.packets, flow->packets);
    add(&f.hits, 1u);
    add(&list->total_flows, 1u);
    list->rows[index] = f;
    while (index && later(&list->rows[index - 1u], &list->rows[index])) {
        rec_flow_t swap = list->rows[index - 1u];
        list->rows[index - 1u] = list->rows[index];
        list->rows[index] = swap;
        index--;
    }
    if (list->selected_identity) {
        for (i = 0; i < list->count; i++)
            if (list->rows[i].identity == list->selected_identity)
                break;
        list->selected = i < list->count ? i : index;
    }
    if (!list->selected_identity)
        list->selected_identity = list->rows[list->selected].identity;
    if (list->count <= REC_VISIBLE)
        list->top = 0;
    else {
        uint32_t limit = list->count - REC_VISIBLE;
        if (list->top > limit)
            list->top = limit;
        if (list->selected < list->top)
            list->top = list->selected;
        else if (list->selected >= list->top + REC_VISIBLE)
            list->top = list->selected + 1u - REC_VISIBLE;
    }
}

const char *rec_service(const rec_flow_t *f)
{
    static const char *const names[27] = {"IP", "ICMP", "IGMP", "TCP", "UDP", "GRE", "ESP", "SCTP", "ICMP6"};
    if (f->ip_version == 6u ? rec_ipv6_youtube(f->peer_ipv6) || rec_ipv6_youtube(f->local_ipv6) :
        rec_ipv4_youtube(f->peer) || rec_ipv4_youtube(f->local))
        return "YOUTUBE";
    if (f->protocol == 1u)
        return names[1];
    if (f->protocol == 2u)
        return names[2];
    if (f->protocol == 47u)
        return names[5];
    if (f->protocol == 50u)
        return names[6];
    if (f->protocol == 58u)
        return names[8];
    if ((f->peer_port == 5353u || f->local_port == 5353u) && f->protocol == 17u)
        return "MDNS";
    if ((f->peer_port == 1900u || f->local_port == 1900u) && f->protocol == 17u)
        return "SSDP";
    if (f->protocol == 17u && (f->peer_port == 67u || f->peer_port == 68u || f->local_port == 67u || f->local_port == 68u))
        return "DHCP";
    if ((f->peer_port == 53u || f->local_port == 53u) && (f->protocol == 17u || f->protocol == 6u))
        return "DNS";
    if ((f->peer_port == 123u || f->local_port == 123u) && f->protocol == 17u)
        return "NTP";
    if (f->peer_port == 443u || f->local_port == 443u)
        return "HTTPS";
    if (f->peer_port == 80u || f->local_port == 80u)
        return "HTTP";
    if (f->peer_port == 22u || f->local_port == 22u)
        return "SSH";
    if (f->peer_port == 993u || f->local_port == 993u)
        return "IMAPS";
    if (f->peer_port == 995u || f->local_port == 995u)
        return "POP3S";
    if ((f->peer_port >= 6881u && f->peer_port <= 6999u) || (f->local_port >= 6881u && f->local_port <= 6999u))
        return "TORRENT";
    if (f->protocol == 6u)
        return names[3];
    if (f->protocol == 17u)
        return names[4];
    if (f->protocol == 132u)
        return names[7];
    return names[0];
}
