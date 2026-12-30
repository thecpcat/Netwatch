/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (OFFWORLD)
 * Netwatch REC: bounded, frequency-sorted flow aggregation and bounded scrolling. */
#pragma once

#include <stdint.h>
#include "netflow.h"

#define REC_CAPACITY 64u
#define REC_VISIBLE 6u

typedef struct {
    uint32_t peer;
    uint32_t local;
    uint32_t bytes;
    uint32_t packets;
    uint32_t hits;
    uint64_t identity;
    uint32_t seen;
    uint8_t peer_ipv6[16];
    uint8_t local_ipv6[16];
    uint16_t peer_port;
    uint16_t local_port;
    uint16_t out_interface;
    uint8_t protocol;
    uint8_t tcp_flags;
    uint8_t ip_version;
    uint8_t direction;
} rec_flow_t;

typedef struct {
    rec_flow_t rows[REC_CAPACITY];
    uint64_t next_identity;
    uint32_t total_flows;
    uint32_t evicted;
    uint32_t count;
    uint32_t selected;
    uint32_t top;
    uint64_t selected_identity;
} rec_list_t;

void rec_list_init(rec_list_t *list);
void rec_list_receive(rec_list_t *list, const netflow_flow_t *flow);
void rec_list_scroll(rec_list_t *list, int32_t delta);
const char *rec_service(const rec_flow_t *flow);

#define REC_DIR_L 0u
#define REC_DIR_O 1u
#define REC_DIR_I 2u
#define REC_DIR_X 3u
