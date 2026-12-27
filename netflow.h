/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Netwatch contributors */
#pragma once

#include <stdint.h>

#define NETFLOW_UDP_PORT 2055u
#define NETFLOW_V5_HEADER_LEN 24u
#define NETFLOW_V5_RECORD_LEN 48u
#define NETFLOW_V5_MAX_RECORDS 30u
#define NETFLOW_V9_HEADER_LEN 20u
#define NETFLOW_V9_TEMPLATE_CAP 8u
#define NETFLOW_V9_FIELD_CAP 16u

typedef enum {
    NETFLOW_RX_SUPPORTED = 0,
    NETFLOW_RX_UNSUPPORTED = 1,
    NETFLOW_RX_MALFORMED = 2,
    NETFLOW_RX_TRUNCATED = 3,
    NETFLOW_RX_DROPPED = 4
} netflow_result_t;

typedef struct {
    uint16_t type;
    uint16_t length;
} netflow_field_t;

typedef struct {
    uint32_t exporter_ip;
    uint32_t source_id;
    uint16_t template_id;
    uint16_t record_length;
    uint8_t field_count;
    uint8_t used;
    uint64_t expires_ms;
    netflow_field_t fields[NETFLOW_V9_FIELD_CAP];
} netflow_template_t;

typedef struct {
    uint32_t received_packets;
    uint32_t parsed_packets;
    uint32_t parsed_flow_records;
    uint32_t v5_flow_records;
    uint32_t v9_flow_records;
    uint32_t template_records;
    uint32_t unsupported_packets;
    uint32_t unsupported_templates;
    uint32_t options_flowsets;
    uint32_t unknown_templates;
    uint32_t malformed_packets;
    uint32_t truncated_packets;
    uint32_t dropped_packets;
    uint32_t exporter_ip;
    uint32_t source_id;
    uint32_t last_sequence;
    uint32_t last_flow_records;
    uint16_t exporter_port;
    uint16_t last_version;
    uint16_t last_result;
    uint16_t reserved;
} netflow_stats_t;

typedef struct {
    netflow_template_t templates[NETFLOW_V9_TEMPLATE_CAP];
    uint32_t next_template;
    uint64_t now_ms;
    netflow_stats_t stats;
} netflow_t;

void netflow_init(netflow_t *collector);
netflow_result_t netflow_datagram(netflow_t *collector, uint32_t exporter_ip, uint16_t exporter_port,
                                  const uint8_t *data, uint32_t length);
netflow_result_t netflow_datagram_at(netflow_t *collector, uint32_t exporter_ip, uint16_t exporter_port,
                                     const uint8_t *data, uint32_t length, uint64_t now_ms);
const netflow_stats_t *netflow_stats(const netflow_t *collector);
