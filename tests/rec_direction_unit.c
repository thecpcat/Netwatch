/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Netwatch contributors */
#include <stdio.h>
#include <stdlib.h>
#include "netflow.h"
#include "../rec_list.c"

static unsigned checks;
static unsigned failures;
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

static void receive(const netflow_flow_t *flow, void *ctx)
{
    rec_list_receive((rec_list_t *)ctx, flow);
}

static void check_rfc_boundaries(void)
{
    static const uint32_t addresses[] = {
        0x0A000000u, 0x09FFFFFFu, 0x0AFFFFFFu, 0x0B000000u,
        0xAC100000u, 0xAC0FFFFFu, 0xAC1FFFFFu, 0xAC200000u,
        0xC0A80000u, 0xC0A7FFFFu, 0xC0A8FFFFu, 0xC0A90000u
    };
    unsigned i;
    for (i = 0; i < sizeof addresses / sizeof addresses[0]; i++) {
        netflow_flow_t f = {0};
        rec_list_t list;
        int local = !(i & 1u);
        CHECK(rec_ipv4_private(addresses[i]) == local);
        rec_list_init(&list);
        f.src_ip = addresses[i];
        f.dst_ip = 0x08080808u;
        f.src_port = 51000u;
        f.dst_port = 443u;
        f.protocol = 17u;
        rec_list_receive(&list, &f);
        CHECK(list.count == 1u && list.rows[0].direction == (local ? REC_DIR_O : REC_DIR_X));
        rec_list_init(&list);
        f.src_ip = 0x08080808u;
        f.dst_ip = addresses[i];
        f.src_port = 443u;
        f.dst_port = 51000u;
        rec_list_receive(&list, &f);
        CHECK(list.count == 1u && list.rows[0].direction == (local ? REC_DIR_I : REC_DIR_X));
    }
}

static void check_cardinal_directions(void)
{
    static const uint32_t entries[4][2] = {
        {0x0A000001u, 0xC0A80101u},
        {0xAC100001u, 0x08080808u},
        {0x01020304u, 0x0A000001u},
        {0x08080808u, 0x01020304u}
    };
    unsigned i;
    for (i = 0; i < 4u; i++) {
        netflow_flow_t f = {0};
        rec_list_t list;
        rec_list_init(&list);
        f.src_ip = entries[i][0];
        f.dst_ip = entries[i][1];
        f.src_port = 51000u;
        f.dst_port = 443u;
        f.protocol = 6u;
        rec_list_receive(&list, &f);
        CHECK(list.count == 1u && list.rows[0].direction == i);
    }
}

int main(int argc, char **argv)
{
    netflow_t parser;
    rec_list_t list;
    uint8_t packet[512];
    unsigned count = 0;
    unsigned incoming = 0, outgoing = 0, local = 0, external = 0;
    unsigned i;
    FILE *input;
    netflow_init(&parser);
    check_rfc_boundaries();
    check_cardinal_directions();
    rec_list_init(&list);
    netflow_set_flow_handler(&parser, receive, &list);
    if (argc != 2 || !(input = fopen(argv[1], "rb"))) {
        fprintf(stderr, "usage: rec_direction_unit PACKET_FILE\n");
        return 2;
    }
    for (;;) {
        uint8_t length[2];
        unsigned n;
        if (!fread(length, 1, 2, input))
            break;
        if (ferror(input) || (n = (unsigned)length[0] << 8 | length[1]) < 20u || n > sizeof packet ||
            fread(packet, 1, n, input) != n) {
            fprintf(stderr, "invalid packet file\n");
            fclose(input);
            return 2;
        }
        CHECK(netflow_datagram_at(&parser, 0xC0A80101u, 50000, packet, n, (uint64_t)count * 3200u) == NETFLOW_RX_SUPPORTED);
        count++;
    }
    CHECK(!ferror(input) && feof(input));
    fclose(input);
    CHECK(count == 18u);
    CHECK(parser.stats.parsed_flow_records == 74u);
    CHECK(list.total_flows == 74u && list.count == 54u);
    for (i = 0; i < list.count; i++) {
        CHECK(list.rows[i].direction <= REC_DIR_X);
        CHECK((list.rows[i].local & 0xFFFFFF00u) == 0xC0A80100u);
        if (list.rows[i].direction == REC_DIR_O)
            outgoing++;
        else if (list.rows[i].direction == REC_DIR_I)
            incoming++;
        else if (list.rows[i].direction == REC_DIR_L)
            local++;
        else
            external++;
    }
    CHECK(outgoing == 19u);
    CHECK(incoming == 19u);
    CHECK(local == 16u);
    CHECK(external == 0u);
    printf("D aggregates: O=%u I=%u L=%u X=%u\n", outgoing, incoming, local, external);
    printf("rec_direction_unit: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
