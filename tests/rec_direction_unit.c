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
    rec_list_receive((rec_list_t *)ctx, flow, 0xC0A8010Du, 0xFFFFFF00u);
}

int main(int argc, char **argv)
{
    netflow_t parser;
    rec_list_t list;
    uint8_t packet[512];
    unsigned count = 0;
    unsigned incoming = 0, outgoing = 0, unknown = 0;
    unsigned i;
    FILE *input;
    netflow_init(&parser);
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
        CHECK(netflow_datagram_at(&parser, 0xC0A80101u, 50000, packet, n, (uint64_t)count * 3200u) >= 0);
        count++;
    }
    CHECK(!ferror(input) && feof(input));
    fclose(input);
    CHECK(count == 18u);
    CHECK(parser.stats.parsed_flow_records == 74u);
    CHECK(list.total_flows == 74u && list.count == 54u);
    for (i = 0; i < list.count; i++) {
        CHECK(list.rows[i].outgoing == 1u || list.rows[i].outgoing == 2u);
        CHECK((list.rows[i].local & 0xFFFFFF00u) == 0xC0A80100u);
        if (list.rows[i].outgoing == 1u)
            outgoing++;
        else if (list.rows[i].outgoing == 2u)
            incoming++;
        else
            unknown++;
    }
    CHECK(outgoing == 35u);
    CHECK(incoming == 19u);
    CHECK(unknown == 0u);
    printf("rec_direction_unit: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
