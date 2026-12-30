/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Netwatch contributors */
#include <stdio.h>
#include <string.h>
#include "netflow.h"
#include "../rec_list.c"

static unsigned checks;
static unsigned failures;
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

static void receive(const netflow_flow_t *flow, void *ctx)
{
    rec_list_receive((rec_list_t *)ctx, flow);
}

static int rec_ipv4_other(uint32_t ip, uint32_t skip)
{
    uint32_t i;
    for (i = 0; i < REC_YOUTUBE_IPV4_COUNT; i++)
        if (i != skip && (ip & rec_youtube_ipv4[i][1]) == rec_youtube_ipv4[i][0])
            return 1;
    return 0;
}

static int rec_ipv6_other(const uint8_t *ip, uint32_t skip)
{
    uint32_t i;
    uint8_t j;
    for (i = 0; i < REC_YOUTUBE_IPV6_COUNT; i++) {
        if (i == skip)
            continue;
        for (j = 0; j < 16u; j++)
            if ((ip[j] & rec_youtube_ipv6[i][1][j]) != rec_youtube_ipv6[i][0][j])
                break;
        if (j == 16u)
            return 1;
    }
    return 0;
}

static void check_ipv4_ranges(void)
{
    uint32_t i;
    for (i = 0; i < REC_YOUTUBE_IPV4_COUNT; i++) {
        uint32_t network = rec_youtube_ipv4[i][0];
        uint32_t mask = rec_youtube_ipv4[i][1];
        uint32_t last = network | ~mask;
        CHECK((network & mask) == network);
        CHECK(rec_ipv4_youtube(network));
        CHECK(rec_ipv4_youtube(last));
        if (network && !rec_ipv4_other(network - 1u, i))
            CHECK(!rec_ipv4_youtube(network - 1u));
        if (last != UINT32_MAX && !rec_ipv4_other(last + 1u, i))
            CHECK(!rec_ipv4_youtube(last + 1u));
    }
}

static void check_ipv6_ranges(void)
{
    uint32_t i;
    for (i = 0; i < REC_YOUTUBE_IPV6_COUNT; i++) {
        uint8_t first[16], last[16];
        uint8_t j;
        for (j = 0; j < 16u; j++) {
            first[j] = rec_youtube_ipv6[i][0][j];
            last[j] = (uint8_t)(rec_youtube_ipv6[i][0][j] | ~rec_youtube_ipv6[i][1][j]);
            CHECK((first[j] & rec_youtube_ipv6[i][1][j]) == first[j]);
        }
        CHECK(rec_ipv6_youtube(first));
        CHECK(rec_ipv6_youtube(last));
        if (memcmp(first, rec_youtube_ipv6[0][0], 16) && !rec_ipv6_other(first, i)) {
            for (j = 0; j < 16u && !first[j]; j++)
                ;
            first[j]--;
            CHECK(!rec_ipv6_youtube(first));
        }
        if (!rec_ipv6_other(last, i) && memcmp(last, (const uint8_t[16]){
                255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u,
                255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u }, 16)) {
            for (j = 16u; j;) {
                j--;
                if (++last[j])
                    break;
            }
            if (!rec_ipv6_other(last, i))
                CHECK(!rec_ipv6_youtube(last));
        }
    }
}

static unsigned ipv6_packet(uint8_t *packet, const uint8_t *source, const uint8_t *target)
{
    static const uint8_t head[60] = {
        0x00u, 0x09u, 0x00u, 0x02u,
        0x00u, 0x00u, 0x00u, 0x00u,
        0x00u, 0x03u, 0xE8u, 0x65u,
        0x00u, 0x00u, 0x00u, 0x04u,
        0x00u, 0x00u, 0x00u, 0x01u,
        0x00u, 0x00u, 0x00u, 0x24u,
        0x01u, 0x00u, 0x00u, 0x07u,
        0x00u, 0x1Bu, 0x00u, 0x10u,
        0x00u, 0x1Cu, 0x00u, 0x10u,
        0x00u, 0x07u, 0x00u, 0x02u,
        0x00u, 0x0Bu, 0x00u, 0x02u,
        0x00u, 0x01u, 0x00u, 0x04u,
        0x00u, 0x02u, 0x00u, 0x04u,
        0x00u, 0x04u, 0x00u, 0x01u,
        0x01u, 0x00u, 0x00u, 0x31u
    };
    static const uint8_t counters[13] = {
        0xC3u, 0xBFu, 0x01u, 0xBBu,
        0x00u, 0x00u, 0x04u, 0xB0u,
        0x00u, 0x00u, 0x00u, 0x03u, 0x11u
    };
    uint8_t i;
    for (i = 0; i < sizeof head; i++)
        packet[i] = head[i];
    for (i = 0; i < 16u; i++) {
        packet[60u + i] = source[i];
        packet[76u + i] = target[i];
    }
    for (i = 0; i < sizeof counters; i++)
        packet[92u + i] = counters[i];
    return 105u;
}

static void check_ipv6_v9(void)
{
    netflow_t parser;
    rec_list_t list;
    uint8_t packet[128];
    uint8_t target[16] = {0x20u, 0x01u, 0x0Du, 0xB8u};
    unsigned length, i;
    netflow_init(&parser);
    rec_list_init(&list);
    netflow_set_flow_handler(&parser, receive, &list);
    memset(packet, 0, sizeof packet);
    length = ipv6_packet(packet, rec_youtube_ipv6[0][0], target);
    CHECK(length == 105u);
    {
        netflow_result_t result = netflow_datagram_at(&parser, 0xC0A80101u, 50000u, packet, length, 1000u);
        CHECK(result == NETFLOW_RX_SUPPORTED);
    }
    CHECK(parser.stats.parsed_flow_records == 1u && list.count == 1u && list.total_flows == 1u);
    CHECK(list.rows[0].ip_version == 6u && list.rows[0].direction == REC_DIR_X);
    CHECK(!strcmp(rec_service(&list.rows[0]), "YOUTUBE"));
    CHECK(!memcmp(list.rows[0].peer_ipv6, rec_youtube_ipv6[0][0], 16));
    CHECK(!memcmp(list.rows[0].local_ipv6, target, 16));
    CHECK(list.rows[0].peer_port == 50111u && list.rows[0].local_port == 443u);
    CHECK(list.rows[0].bytes == 1200u && list.rows[0].packets == 3u && list.rows[0].protocol == 17u);
    CHECK(!rec_ipv6_youtube(target));
    rec_list_receive(&list, &(netflow_flow_t){ .src_ip = list.rows[0].peer_ipv6[15],
                                               .dst_ip = 0xC0A80101u,
                                               .src_port = 50111u,
                                               .dst_port = 443u,
                                               .protocol = 17u,
                                               .ip_version = 4u });
    CHECK(list.count == 2u && list.total_flows == 2u);
    CHECK(list.rows[0].ip_version == 6u && list.rows[1].ip_version == 4u);
    for (i = 0; i < 16u; i++)
        CHECK(list.rows[0].peer_ipv6[i] == rec_youtube_ipv6[0][0][i]);
}

static void check_ipv6_v9_rejected(void)
{
    static const uint8_t source[16] = {0x26u, 0x07u, 0xF8u, 0xB0u};
    uint8_t valid[128], packet[128];
    unsigned length, kind, original_length;
    original_length = ipv6_packet(valid, source, rec_youtube_ipv6[0][0]);
    for (kind = 0; kind < 5u; kind++) {
        netflow_t parser;
        rec_list_t list;
        netflow_result_t result;
        length = original_length;
        memcpy(packet, valid, length);
        if (kind == 1u)
            packet[31] = 15u;
        if (kind == 2u)
            packet[35] = 15u;
        if (kind == 3u) {
            uint8_t i;
            for (i = 32u; i < length; i++)
                packet[i - 4u] = packet[i];
            packet[22] = (uint8_t)(packet[22] - 4u);
            packet[62] = (uint8_t)(packet[62] - 4u);
            length -= 4u;
        }
        if (kind == 4u) {
            packet[28] = 0;
            packet[29] = 8;
            packet[30] = 0;
            packet[31] = 4;
        }
        netflow_init(&parser);
        rec_list_init(&list);
        netflow_set_flow_handler(&parser, receive, &list);
        result = netflow_datagram_at(&parser, 0xC0A80101u, 50000u, packet, length - (kind == 0u), 1000u);
        CHECK(kind == 1u || kind == 2u ? result == NETFLOW_RX_SUPPORTED : result != NETFLOW_RX_SUPPORTED);
        CHECK(parser.stats.parsed_flow_records == (kind == 1u || kind == 2u ? 1u : 0u));
        CHECK(list.count == 0u && list.total_flows == 0u);
    }
}

int main(void)
{
    check_ipv4_ranges();
    check_ipv6_ranges();
    check_ipv6_v9();
    check_ipv6_v9_rejected();
    printf("youtube_networks_unit: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
