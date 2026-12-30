/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (OFFWORLD) */
/* Netwatch: input, the knobs and their sweetspots, DRONE, EPIC, the low split and the melody that follows it,
 * pressure, the pages, settings. Part of the unity build (device/unity.c, host/plat_host.c), after the platform:
 * gfx.c and announce.c are in scope. The sound is dsp/engine.c, the film on the screen film.c.
 *
 * Controls (v0.2)
 *   the keys        the brass, with velocity (harder = brighter) and pressure (PRESSURE); OCT- / OCT+ the octave
 *   K1..K4          MAIN: SWELL, DRIFT, SPACE, RAIN, macros resting on sweetspots
 *                   SPLIT (SEL): SPLIT (off, 1..3 octaves down), POINT, SCALE, FOLLOW (OFF, SNAP, WHITE)
 *                   PRESSURE (GLO): PRESSURE (OFF, FILTER, SWELL, POWER, VIBRATO), AMOUNT, TONE, VIBRATO
 *   SEL             the SPLIT page (again: MAIN); held + a key: the split there
 *   GLO             the PRESSURE page (again: MAIN)       HOME  MAIN; held 1 s: the preset's knobs as they came
 *   PRESET          the preset (each keeps its own knobs)
 *   SELECT          TONE              ALGORITHM  VIBRATO
 *   PLAY            DRONE: every note stays (a key with no key down on its side starts a new chord), a deep root
 *   SEQ             LOW HOLD: the low split's notes stay (a new low note replaces them); the right hand plays free
 *   ARP             EPIC: root, fifth and octave from one finger
 *   REC             parsed NetFlow list (again: back); held 1 s: every note let go
 * The melody: with the split on and FOLLOW on, the right hand plays in SCALE from the low split's note (the lowest
 * that sounds, or the last one): SNAP moves every key to the scale's note at or below it, WHITE puts the scale on the
 * white keys (the black keys rest). */
#include "fastmath.h"
#include "engine.h"
#include "fm1-base/wifi/wifi_ip.h"
#include "netflow.h"
#include "netwatch.h"
#include "rec_list.h"
#include "rec_list.c"

#define SET_MAGIC 0x32574F46u            /* "FOW2" (0.4): the settings record; FOW1 (0.1 .. 0.3) is taken over */
#define NCUE 8
#define CUE_NOTES 6
typedef struct {
    uint32_t magic;
    uint8_t m[NPRESETS][4];              /* every preset's knobs */
    uint8_t preset;
    int8_t tone;                         /* -50 .. 50 */
    uint8_t vib;                         /* 0 .. 100 */
    int8_t octave;                       /* -2 .. 1 */
    uint8_t epic;
    uint8_t split_oct;                   /* 0 off, 1..3 octaves down */
    uint8_t split_key;                   /* the right part's first key 1..26 */
    uint8_t scale;                       /* SCALES */
    uint8_t follow;                      /* FOLLOW_* */
    uint8_t press;                       /* PRESS_* */
    uint8_t pamt;                        /* 0 .. 100 */
    uint8_t glide_l, mode_l;             /* GLIDE: the low split's time 0..100 and GM_* */
    uint8_t glide_h, mode_h;             /* and the right hand's (the whole keyboard with the split off) */
    uint8_t city;                        /* WORLD: the scenes' sound 0..100 */
    uint8_t story;                       /* the night as a story: on / off */
    uint8_t logs;                        /* the little stories on the screen: on / off */
    uint8_t cue_fade;                    /* CUES: how long a change slides 0..100 (0.3 .. 30 s) */
    uint8_t cue_hold;                    /* how long each cue stays with AUTO, s 4..60 */
    uint8_t cue_auto;
    uint8_t cue_n[NCUE];                 /* each cue's notes: how many, which (MIDI) */
    uint8_t cue_p[NCUE][CUE_NOTES];
    uint8_t rsv[2];
} settings_t;

/* 0.1 .. 0.3's record (FOW1: eight presets, RAIN CITY the second; 48 bytes before GLIDE, 52 with it) */
typedef struct {
    uint32_t magic;
    uint8_t m[8][4];
    uint8_t preset, tone, vib, octave, epic, split_oct, split_key, scale, follow, press, pamt;
    uint8_t glide_l, mode_l, glide_h, mode_h, rsv;
} settings_v1_t;
#define SET_MAGIC_V1 0x31574F46u
static settings_t set;
static uint8_t set_dirty;
static uint32_t dirty_at;

#define DEEP_ID 999                      /* the drone's deep root */
#define MIDI_ID 300                      /* MIDI notes: 300 + note (+100, +200: EPIC's fifth and octave) */

#define C_CYAN RGB(60, 230, 255)
#define C_MAG RGB(255, 60, 170)
#define C_AMBER RGB(255, 170, 60)
#define C_FIRE RGB(255, 120, 30)
#define C_RAIN RGB(110, 130, 168)

/* ------------------------------------------------------------------ scales --- */
typedef struct {
    const char *name;
    uint8_t n;
    uint8_t st[7];
} scale_t;
static const scale_t SCALES[] = {
    {"MINOR", 7, {0, 2, 3, 5, 7, 8, 10}},
    {"DORIAN", 7, {0, 2, 3, 5, 7, 9, 10}},
    {"PHRYGIAN", 7, {0, 1, 3, 5, 7, 8, 10}},
    {"HARM MINOR", 7, {0, 2, 3, 5, 7, 8, 11}},
    {"MAJOR", 7, {0, 2, 4, 5, 7, 9, 11}},
    {"LYDIAN", 7, {0, 2, 4, 6, 7, 9, 11}},
    {"PENTATONIC", 5, {0, 3, 5, 7, 10}},
    {"ARABIC", 7, {0, 1, 4, 5, 7, 8, 11}},
};
#define NSCALE (sizeof SCALES / sizeof SCALES[0])
enum { FOLLOW_OFF, FOLLOW_SNAP, FOLLOW_WHITE, NFOLLOW };
/* GLIDE's modes: POLY every note its own voice, gliding from the last note of its side; MONO one voice a side, a new
 * key slides it there (no new attack while one sounds), always gliding; LEGATO as MONO, but gliding only legato */
enum { GM_POLY, GM_MONO, GM_LEGATO, NGMODE };
static const char *const GMODE_NAME[NGMODE] = {"POLY", "MONO", "LEGATO"};
static const char *const FOLLOW_NAME[NFOLLOW] = {"OFF", "SNAP", "WHITE"};
static const char *const PRESS_NAME[NPRESS] = {"OFF", "FILTER", "SWELL", "POWER", "VIBRATO"};
static const char *const NOTE_NAME[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

/* --------------------------------------------------------------- settings --- */
static void settings_v4(void)            /* the parts 0.4 added, as they start */
{
    uint32_t i;
    set.city = 60;
    set.story = 1;
    set.logs = 1;
    set.cue_fade = 45;
    set.cue_hold = 16;
    set.cue_auto = 0;
    for (i = 0; i < NCUE; i++)
        set.cue_n[i] = 0;
}

static void settings_v2(void)            /* the parts 0.2 added, as they start */
{
    set.split_oct = 0;
    set.split_key = 7;                   /* F3..B3 left, C4 the right's first */
    set.scale = 0;
    set.follow = FOLLOW_WHITE;
    set.press = PRESS_FILTER;
    set.pamt = 70;
}

static void settings_v3(void)            /* GLIDE, as it starts: off, every note its own voice */
{
    set.glide_l = set.glide_h = 0;
    set.mode_l = set.mode_h = 0;
}

static void settings_defaults(void)
{
    uint32_t i, k;
    memset(&set, 0, sizeof set);
    set.magic = SET_MAGIC;
    for (i = 0; i < NPRESETS; i++)
        for (k = 0; k < 4u; k++)
            set.m[i][k] = PRESETS[i].m[k];
    set.vib = 30;
    settings_v2();
    settings_v3();
    settings_v4();
}

static int cues_ok(void)
{
    uint32_t i;
    for (i = 0; i < NCUE; i++)
        if (set.cue_n[i] > CUE_NOTES)
            return 0;
    return 1;
}

static int settings_ok(void)
{
    uint32_t i, k;
    for (i = 0; i < NPRESETS; i++)
        for (k = 0; k < 4u; k++)
            if (set.m[i][k] > 127u)
                return 0;
    return set.magic == SET_MAGIC && set.preset < NPRESETS && set.tone >= -50 && set.tone <= 50 && set.vib <= 100u &&
           set.octave >= -2 && set.octave <= 1 && set.epic <= 1u && set.split_oct <= 3u && set.split_key >= 1u &&
           set.split_key < NKEYS && set.scale < NSCALE && set.follow < NFOLLOW && set.press < NPRESS &&
           set.pamt <= 100u && set.glide_l <= 100u && set.glide_h <= 100u && set.mode_l < NGMODE && set.mode_h < NGMODE &&
           set.city <= 100u && set.story <= 1u && set.logs <= 1u && set.cue_fade <= 100u && set.cue_hold >= 4u &&
           set.cue_hold <= 60u && set.cue_auto <= 1u && cues_ok();
}

static void settings_load(void)
{
    static union {
        settings_t now;
        settings_v1_t v1;
        uint8_t b[sizeof(settings_t) > sizeof(settings_v1_t) ? sizeof(settings_t) : sizeof(settings_v1_t)];
    } u;
    int r;
    memset(&u, 0, sizeof u);
    r = plat_store_load(OBJ_SETTINGS, &u, sizeof u);
    if (r == (int)sizeof(settings_t) && u.now.magic == SET_MAGIC) {
        set = u.now;
    } else if ((r == 48 || r == (int)sizeof(settings_v1_t)) && u.v1.magic == SET_MAGIC_V1) {
        /* an older generation's: its knobs and settings kept, RAIN CITY (the second preset) gone */
        const settings_v1_t *o = &u.v1;
        uint32_t i, j = 0, k;
        settings_defaults();
        for (i = 0; i < 8u; i++) {
            if (i == 1u)
                continue;
            for (k = 0; k < 4u; k++)
                set.m[j][k] = o->m[i][k];
            j++;
        }
        set.m[3][0] = PRESETS[3].m[0];   /* LAST SUNRISE is a new sound: its knobs as it comes */
        set.m[3][1] = PRESETS[3].m[1];
        set.m[3][2] = PRESETS[3].m[2];
        set.m[3][3] = PRESETS[3].m[3];
        set.preset = (uint8_t)(o->preset > 1u ? o->preset - 1u : 0u);
        set.tone = (int8_t)o->tone;
        set.vib = o->vib;
        set.octave = (int8_t)o->octave;
        set.epic = o->epic;
        if (o->split_key) {              /* 0.2 and on */
            set.split_oct = o->split_oct;
            set.split_key = o->split_key;
            set.scale = o->scale;
            set.follow = o->follow;
            set.press = o->press;
            set.pamt = o->pamt;
        }
        if (r == (int)sizeof(settings_v1_t)) {   /* 0.3 */
            set.glide_l = o->glide_l;
            set.mode_l = o->mode_l;
            set.glide_h = o->glide_h;
            set.mode_h = o->mode_h;
        }
        set_dirty = 1;
    } else
        settings_defaults();
    if (!settings_ok())
        settings_defaults();
}

static void dirty(void)
{
    set_dirty = 1;
    dirty_at = plat_ms();
}

static void settings_save(void)
{
    if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0)
        set_dirty = 0;
}

#define KM (set.m[set.preset])           /* the picked preset's knobs */
#define PR (PRESETS[set.preset])

static void sound(void);                 /* (after the night: RAIN follows it) */

#define NET_KEY 40000u
#define NET_LOG_N 3u
typedef struct {
    uint32_t src_ip;
    uint16_t payload_len;
    uint8_t kind;
    uint8_t detail;
} netwatch_log_t;
static struct {
    netwatch_queue_t q;
    netwatch_log_t log[NET_LOG_N];
    uint32_t note_at, note_gate, last_note;
    uint32_t played, last_len, log_count;
    uint8_t sounding, note_kind, note_detail;
} nw;

static void netwatch_record(const netwatch_event_t *ev)
{
    nw.log[2] = nw.log[1];
    nw.log[1] = nw.log[0];
    nw.log[0].src_ip = ev->src_ip;
    nw.log[0].payload_len = ev->payload_len;
    nw.log[0].kind = ev->kind;
    nw.log[0].detail = ev->detail;
    if (nw.log_count < NET_LOG_N)
        nw.log_count++;
    (void)netwatch_queue_push(&nw.q, ev);
}

static void netwatch_on_echo(const wifi_ip_echo_event_t *event, void *ctx)
{
    netwatch_event_t ev;
    (void)ctx;
    ev.src_ip = event->src_ip;
    ev.payload_len = event->payload_len;
    ev.sequence = event->sequence;
    ev.now_us = event->now_us;
    ev.kind = NETWATCH_EVENT_ICMP;
    ev.detail = 0;
    netwatch_record(&ev);
}

static void netwatch_on_dhcp(const wifi_ip_dhcp_event_t *event, void *ctx)
{
    netwatch_event_t ev;
    (void)ctx;
    ev.src_ip = event->src_ip;
    ev.payload_len = event->payload_len;
    ev.sequence = 0;
    ev.now_us = 0;
    ev.kind = NETWATCH_EVENT_DHCP;
    ev.detail = event->type;
    netwatch_record(&ev);
}

static netflow_t netflow;
static struct wifi_ip *netflow_ip;
static rec_list_t rec_flows;
static uint8_t rec_redraw;

static void netwatch_on_flow(const netflow_flow_t *flow, void *ctx)
{
    (void)ctx;
    if (!netflow_ip)
        return;
    rec_list_receive(&rec_flows, flow);
    rec_redraw = 1;
}
#ifdef PLAT_HOST
static unsigned nf_host_bind_test, nf_host_bind_failed, nf_host_sysex_dropped, nf_host_scope_failed;
#endif

static void netwatch_on_udp(int64_t now_us, uint32_t src_ip, uint16_t src_port, uint32_t dst_ip, uint16_t dst_port,
                            const uint8_t *p, uint32_t n)
{
    (void)dst_ip;
    if (dst_port == NETFLOW_UDP_PORT) {
        netwatch_event_t ev;
        ev.src_ip = src_ip;
        ev.payload_len = (uint16_t)(n > UINT16_MAX ? UINT16_MAX : n);
        ev.sequence = src_port;
        ev.now_us = now_us;
        ev.kind = NETWATCH_EVENT_NETFLOW;
        ev.detail = n >= 2u ? (uint8_t)((uint32_t)p[0] << 8 | p[1]) : 0u;
        netwatch_record(&ev);
        (void)netflow_datagram_at(&netflow, src_ip, src_port, p, n,
                                  now_us > 0 ? (uint64_t)now_us / 1000u : 0u);
    }
}

void app_wifi_udp(void *ctx, int64_t now_us, uint32_t src_ip, uint16_t src_port, uint32_t dst_ip, uint16_t dst_port,
                  const uint8_t *p, uint32_t n)
{
    if (ctx && ctx == netflow_ip)
        netwatch_on_udp(now_us, src_ip, src_port, dst_ip, dst_port, p, n);
}

void app_wifi_attach(struct wifi_ip *wip, int collector)
{
    netflow_ip = 0;
    netflow_init(&netflow);
    netflow_set_flow_handler(&netflow, netwatch_on_flow, 0);
    wifi_ip_set_echo_event_handler(wip, netwatch_on_echo, 0);
    wifi_ip_set_dhcp_event_handler(wip, netwatch_on_dhcp, 0);
    if (!collector || wip->ap)
        return;
    wip->ctx = wip;
    if (wifi_ip_bind(wip, NETFLOW_UDP_PORT) == 0) {
        netflow_ip = wip;
        netflow_set_flow_handler(&netflow, netwatch_on_flow, 0);
    }
}

static void netflow_put32(uint8_t *p, uint32_t v)
{
    uint32_t i;
    for (i = 0; i < 5u; i++)
        p[i] = (uint8_t)(v >> (7u * i) & 127u);
}

int app_sysex(const uint8_t *p, uint32_t n)
{
    uint8_t out[6u + 18u * 5u];
    const netflow_stats_t *s;
    uint32_t v[18], i;
    if (n != 4u || p[0] != 0x7Du || p[1] != 0x4Eu || p[2] != 0x46u || p[3] != 1u)
        return 0;
    if (plat_sysex_room() < sizeof out) {
#ifdef PLAT_HOST
        nf_host_sysex_dropped++;
#endif
        return 1;
    }
    s = netflow_stats(&netflow);
    v[0] = s->received_packets;
    v[1] = s->parsed_packets;
    v[2] = s->parsed_flow_records;
    v[3] = s->v5_flow_records;
    v[4] = s->v9_flow_records;
    v[5] = s->template_records;
    v[6] = s->unsupported_packets;
    v[7] = s->unsupported_templates;
    v[8] = s->options_flowsets;
    v[9] = s->unknown_templates;
    v[10] = s->malformed_packets;
    v[11] = s->truncated_packets;
    v[12] = s->dropped_packets;
    v[13] = s->exporter_ip;
    v[14] = s->source_id;
    v[15] = s->last_version;
    v[16] = s->exporter_port;
    v[17] = s->last_result;
    out[0] = 0xF0u;
    out[1] = 0x7Du;
    out[2] = 0x4Eu;
    out[3] = 0x46u;
    out[4] = 1u;
    for (i = 0; i < 18u; i++)
        netflow_put32(out + 5u + i * 5u, v[i]);
    out[sizeof out - 1u] = 0xF7u;
    if (plat_sysex_room() >= sizeof out)
        (void)plat_sysex_send(out, sizeof out);
    return 1;
}

static void netwatch_drain(uint32_t now)
{
    netwatch_event_t ev;
    uint32_t note;
    if (nw.sounding && (uint32_t)(now - nw.note_at) >= nw.note_gate) {
        eng_note_off(NET_KEY);
        nw.sounding = 0;
    }
    if (!nw.sounding && netwatch_queue_pop(&nw.q, &ev)) {
        note = netwatch_event_note(&ev);
        nw.last_len = ev.payload_len;
        nw.last_note = note;
        nw.note_at = now;
        nw.note_kind = ev.kind;
        nw.note_detail = ev.detail;
        nw.note_gate = ev.kind == NETWATCH_EVENT_ICMP ? NETWATCH_NOTE_GATE_MS :
                       ev.kind == NETWATCH_EVENT_DHCP && ev.detail == 5u ? 320u : 120u;
        eng_note_on(NET_KEY, (float)note, ev.kind == NETWATCH_EVENT_ICMP ? 0.8f :
                    ev.kind == NETWATCH_EVENT_DHCP && ev.detail == 5u ? 0.65f :
                    ev.kind == NETWATCH_EVENT_NETFLOW ? 0.55f : 0.4f);
        nw.sounding = 1;
        nw.played++;
    }
}

#ifdef PLAT_HOST
static void nf_host_bind_rx(void *ctx, uint32_t src_ip, uint16_t src_port, const uint8_t *p, uint32_t n, int64_t at_us)
{
    (void)ctx, (void)src_ip, (void)src_port, (void)p, (void)n, (void)at_us;
}
static void nf_host_scope_test(void)
{
    uint8_t packet[72];
    uint32_t mode;
    memset(packet, 0, sizeof packet);
    packet[1] = 5;
    packet[3] = 1;
    nf_host_scope_failed = 0;
    for (mode = 1u; mode <= WIFI_IP_IBSS; mode++) {
        static struct wifi_ip ip;
        if (mode == 1u)
            wifi_ip_ap_init(&ip, (const uint8_t[]){2, 0, 0, 0, 0, 1}, 0x0A000001u, 0);
        else
            wifi_ip_ibss_init(&ip, (const uint8_t[]){2, 0, 0, 0, 0, 1}, (const uint8_t[]){2, 0, 0, 0, 0, 2}, 0xA9FE0001u, 0);
        app_wifi_attach(&ip, 1);
        app_wifi_udp(&ip, 0, 0x0A000002u, 40000u, 0x0A000001u, NETFLOW_UDP_PORT, packet, sizeof packet);
        nf_host_scope_failed += !!netflow_ip || wifi_ip_bound(&ip, NETFLOW_UDP_PORT) || netflow.stats.received_packets != 0;
    }
}
static void nf_host_saturate(void)
{
    uint32_t *const counters[] = {
        &netflow.stats.received_packets, &netflow.stats.parsed_packets, &netflow.stats.parsed_flow_records,
        &netflow.stats.v5_flow_records, &netflow.stats.v9_flow_records, &netflow.stats.template_records,
        &netflow.stats.unsupported_packets, &netflow.stats.unsupported_templates, &netflow.stats.options_flowsets,
        &netflow.stats.unknown_templates, &netflow.stats.malformed_packets, &netflow.stats.truncated_packets,
        &netflow.stats.dropped_packets
    };
    uint32_t i;
    for (i = 0; i < sizeof counters / sizeof counters[0]; i++)
        *counters[i] = UINT32_MAX;
}
static void netflow_host_query(void)
{
    const netflow_stats_t *s = netflow_stats(&netflow);
    printf("netflow packets %u parsed %u flows %u v5 %u v9 %u templates %u "
           "unsupported %u templates_unsupported %u options %u unknown %u "
           "malformed %u truncated %u dropped %u version %u exporter %08X "
           "port %u source %u result %u\n",
           s->received_packets, s->parsed_packets, s->parsed_flow_records,
           s->v5_flow_records, s->v9_flow_records, s->template_records,
           s->unsupported_packets, s->unsupported_templates, s->options_flowsets,
           s->unknown_templates, s->malformed_packets, s->truncated_packets,
           s->dropped_packets, s->last_version, s->exporter_ip,
           s->exporter_port, s->source_id, s->last_result);
    fflush(stdout);
}

int app_host_cmd(const char *what, const char *a, const char *b, const char *c, const char *d)
{
    if (!strcmp(what, "netflow")) {
        netflow_host_query();
        return 1;
    }
    if (!strcmp(what, "nf_scope_test")) {
        nf_host_scope_test();
        return 1;
    }
    if (!strcmp(what, "nf_saturate")) {
        nf_host_saturate();
        return 1;
    }
    if (!strcmp(what, "nf_bind_test")) {
        static const uint16_t ports[5] = {40001u, 40002u, 40003u, 40004u, 40005u};
        uint32_t i;
        nf_host_bind_test = 0;
        nf_host_bind_failed = 0;
        for (i = 0; i < 4u; i++) {
            if (plat_net_udp_open(ports[i], nf_host_bind_rx, 0) != 0)
                break;
            nf_host_bind_test++;
        }
        nf_host_bind_failed = plat_net_udp_open(ports[4], nf_host_bind_rx, 0) != 0;
        if (!nf_host_bind_failed)
            plat_net_udp_close(ports[4]);
        for (i = 0; i < 4u; i++)
            plat_net_udp_close(ports[i]);
        return 1;
    }
    if (!strcmp(what, "rec_reset")) {
        rec_list_init(&rec_flows);
        return 1;
    }
    if (!strcmp(what, "rec_fill")) {
        uint32_t n = (uint32_t)atoi(a), i;
        netflow_flow_t f;
        for (i = 0; i < n; i++) {
            memset(&f, 0, sizeof f);
            f.src_ip = 0xC0A8010Eu;
            f.dst_ip = 0x08080800u + i + 1u;
            f.src_port = 51000u;
            f.dst_port = 443u;
            f.protocol = 6u;
            f.version = 9u;
            rec_list_receive(&rec_flows, &f);
        }
        return 1;
    }
    if (!strcmp(what, "nw_ping")) {
        wifi_ip_echo_event_t ev = {
            (uint32_t)strtoul(b, 0, 0),
            (uint16_t)atoi(a), (uint16_t)atoi(c), (int64_t)plat_wifi_us()
        };
        netwatch_on_echo(&ev, 0);
        return 1;
    }
    if (!strcmp(what, "nf_hex")) {
        uint8_t packet[640];
        unsigned long port;
        uint32_t len = 0;
        while (a[0] && a[1] && len < sizeof packet) {
            unsigned v;
            char byte[3] = {a[0], a[1], 0};
            if (sscanf(byte, "%2x", &v) != 1)
                return 1;
            packet[len++] = (uint8_t)v;
            a += 2;
        }
        if (a[0])
            return 1;
        port = b && b[0] ? strtoul(b, 0, 0) : NETFLOW_UDP_PORT;
        if (!port || port > 65535u || !netflow_ip || !netflow_ip->udp_rx ||
            !wifi_ip_bound(netflow_ip, NETFLOW_UDP_PORT))
            return 1;
        netflow_ip->udp_rx(netflow_ip->ctx, 0, 0xC0A80102u, 40000u, netflow_ip->ip,
                           (uint16_t)port, packet, len);
        return 1;
    }
    if (!strcmp(what, "nw_flood")) {
        uint32_t n = (uint32_t)atoi(a), i;
        for (i = 0; i < n && i < 1000; i++) {
            wifi_ip_echo_event_t ev = { 0x0A00012Au, (uint16_t)atoi(b), (uint16_t)i, (int64_t)plat_wifi_us() };
            netwatch_on_echo(&ev, 0);
        }
        return 1;
    }
    if (!strcmp(what, "nw_clear")) {
        eng_note_off(NET_KEY);
        memset(&nw, 0, sizeof nw);
        return 1;
    }
    (void)c, (void)d;
    if (strcmp(what, "ping") == 0) {
        wifi_ip_echo_event_t ev;
        uint32_t len = (uint32_t)atoi(a);
        if (len > WIFI_IP_ICMP_MAX_LEN - 8u)
            return 1;
        ev.src_ip = b && b[0] ? (uint32_t)strtoul(b, 0, 0) : 0xC0A80102u;
        ev.payload_len = (uint16_t)len;
        ev.sequence = 0;
        ev.now_us = 0;
        netwatch_on_echo(&ev, 0);
        return 1;
    }
    return 0;
}
#endif

/* ------------------------------------------------------- knobs: sweetspots --- */
#define REST 5
static int32_t knob_pos[4];

static int32_t pos_max(const macro_t *mc) { return 127 + mc->nzones * REST; }

static int32_t val_of_pos(const macro_t *mc, int32_t p)
{
    uint32_t z;
    for (z = 0; z < mc->nzones; z++) {
        int32_t c = mc->centre[z];
        if (p <= c)
            return p;
        if (p <= c + REST)
            return c;
        p -= REST;
    }
    return p > 127 ? 127 : p;
}

static int32_t pos_of_val(const macro_t *mc, int32_t v)
{
    int32_t p = v;
    uint32_t z;
    for (z = 0; z < mc->nzones; z++) {
        if (mc->centre[z] < v)
            p += REST;
        else if (mc->centre[z] == v)
            p += REST / 2;
    }
    return p;
}

static int zone_at(const macro_t *mc, int32_t v)
{
    uint32_t z;
    for (z = 0; z < mc->nzones; z++)
        if (mc->centre[z] == v)
            return (int)z;
    return -1;
}

static int zone_near(const macro_t *mc, int32_t v)
{
    uint32_t z;
    int best = 0;
    int32_t d = 999;
    for (z = 0; z < mc->nzones; z++) {
        int32_t e = v - mc->centre[z];
        if (e < 0)
            e = -e;
        if (e < d) {
            d = e;
            best = (int)z;
        }
    }
    return best;
}

static void knobs_from_settings(void)
{
    uint32_t k;
    for (k = 0; k < 4u; k++)
        knob_pos[k] = pos_of_val(&MACROS[k], KM[k]);
}

/* ---------------------------------------------------------------------- UI --- */
enum { PG_MAIN, PG_SPLIT, PG_PRESS, PG_GLIDE, PG_WORLD, PG_CUES, NPAGE };
enum { SIDE_L, SIDE_R };
static struct {
    char msg[2][24];
    uint32_t msg_until;
    int8_t zone_k, zone_z;
    uint32_t zone_until;
    uint32_t knob_at[4];
    uint32_t keys, btn;                  /* held last frame */
    uint32_t latched;                    /* keys whose notes stay (DRONE, LOW HOLD) */
    uint32_t sounding;                   /* keys whose notes sound now (held or latched) */
    float kp[NKEYS];                     /* the pitch each key started at */
    uint8_t prs[NKEYS];                  /* each key's pressure as last sent */
    uint8_t drone, lowhold, page;
    uint8_t root;                        /* the melody's root: the low split's note, 0..11 */
    float deep;                          /* the deep root's pitch (0: none) */
    uint32_t rec_t, home_t, sel_t;
    uint8_t sel_used;
    uint32_t enc_at[NE];
    int32_t enc_acc[4];
    uint8_t redraw, head_redraw;
    uint8_t intro;
    uint32_t intro_t0;
    uint32_t scene_at;
    uint8_t win[NKEYS];                  /* each key's light 0..255 (the film's lights follow them) */
    uint8_t mono[2];                     /* MONO / LEGATO: the key whose note sounds on that side, + 1 (0: none) */
    float last_p[2];                     /* the last pitch played on each side (where a glide starts) */
    uint8_t has_last[2];
    uint8_t kvel[NKEYS];
    uint32_t ptime[NKEYS], pcount;       /* the order the keys went down (MONO goes back to the last one held) */
    uint8_t memory;                      /* MEMORY: the last seconds frozen */
    uint8_t net_info;
    uint8_t sheet;                       /* the controls drawn over the screen (HOME twice) */
    uint32_t home_last;
    int32_t story_off;                   /* the night: where it is, ms (the clock runs from 19:00) */
    uint8_t rain_now;                    /* RAIN as it plays (with the story: the night's weather) */
    uint8_t cue_sel, cue_cur;            /* CUES: the slot picked (0: none / stop), the one sounding */
    uint8_t cue_pn;                      /* the notes sounding from the cues, their pitches */
    uint8_t cue_pp[CUE_NOTES];
    uint32_t cue_at;
    uint32_t save_t;
    uint8_t ducking;
    /* the power cell */
    int8_t batt_lvl;                     /* plat_battery: 0..3, 4 USB, -1 not read */
    int8_t batt_pct;                     /* 0..100 (from the cell's voltage), -1 unknown */
    int8_t batt_chg;                     /* plat_battery_charging: 2 charging */
    uint8_t grid_low;                    /* the cell nearly empty: the city's power failing */
    uint8_t pmsg;                        /* the power line typed in the film: 0 none, 1 failing, 2 charging */
    uint32_t pmsg_at, batt_at;
    uint32_t duck_t;
    uint32_t rnd;
} ui;

static uint32_t urand(void)
{
    ui.rnd = ui.rnd * 1664525u + 1013904223u;
    return ui.rnd >> 8;
}

static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}

static void int_text(int32_t v, char *b)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}

static void uint32_text(uint32_t v, char *b)
{
    char t[10];
    unsigned n = 0;
    do
        t[n++] = (char)('0' + v % 10u);
    while (v /= 10u);
    while (n)
        *b++ = t[--n];
    *b = 0;
}

static void signed_text(int32_t v, char *b)
{
    if (v >= 0)
        *b++ = '+';
    int_text(v, b);
}

static void note_text(int32_t midi, char *b)   /* C4 = 60 */
{
    b[0] = 0;
    text_cat(b, NOTE_NAME[midi % 12]);
    int_text(midi / 12 - 1, b + (NOTE_NAME[midi % 12][1] ? 2 : 1));
}

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[48];
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1200u;
    ui.redraw = 1;
    if (ann_on()) {
        t[0] = 0;
        text_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) {
            text_cat(t, " ");
            text_cat(t, ui.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

static int32_t accel(int k, int32_t e, int32_t mid, int32_t fast)
{
    uint32_t now = plat_ms(), dt = now - ui.enc_at[k];
    ui.enc_at[k] = now;
    if (dt < 35u)
        return e * fast;
    if (dt < 80u)
        return e * mid;
    return e;
}

/* ------------------------------------------------------------------ notes --- */
static int split_on(void) { return set.split_oct != 0u; }
static int side_of(uint32_t k) { return split_on() && k < set.split_key ? SIDE_L : SIDE_R; }
static uint32_t side_mask(int side)
{
    uint32_t all = (1u << NKEYS) - 1u, left = split_on() ? (1u << set.split_key) - 1u : 0u;
    return side == SIDE_L ? left : all & ~left;
}
static int holds(int side) { return ui.drone || (side == SIDE_L && ui.lowhold && split_on()); }
static int is_white(uint32_t k)
{
    static const uint8_t WK[16] = PLAT_WHITE_KEYS;
    uint32_t i;
    for (i = 0; i < 16u; i++)
        if (WK[i] == k)
            return 1;
    return 0;
}

/* what key k plays now: 0 = nothing (a black key in WHITE) */
static int key_pitch(uint32_t k, float *p)
{
    float nat = 53.0f + (float)k + 12.0f * (float)set.octave;
    const scale_t *sc = &SCALES[set.scale % NSCALE];
    if (!split_on()) {
        *p = nat;
        return 1;
    }
    if (k < set.split_key) {             /* the low split: octaves down */
        *p = nat - 12.0f * (float)set.split_oct;
        return 1;
    }
    if (set.follow == FOLLOW_SNAP) {     /* to the scale's note at or below it */
        int32_t n = (int32_t)nat, rel = ((n - (int32_t)ui.root) % 12 + 12) % 12, best = 0, i;
        for (i = 0; i < sc->n; i++)
            if (sc->st[i] <= rel)
                best = sc->st[i];
        *p = (float)(n - rel + best);
        return 1;
    }
    if (set.follow == FOLLOW_WHITE) {    /* the scale on the white keys, from the root near the first one */
        uint32_t j, first = 0, d = 0;
        int32_t p0, base;
        if (!is_white(k))
            return 0;
        for (j = set.split_key; j < NKEYS; j++)
            if (is_white(j)) {
                first = j;
                break;
            }
        for (j = first; j < k; j++)
            d += (uint32_t)is_white(j);
        p0 = 53 + (int32_t)first + 12 * set.octave;
        base = p0 - (((p0 - (int32_t)ui.root) % 12 + 12) % 12);
        if (p0 - base > 6)
            base += 12;
        *p = (float)(base + 12 * (int32_t)(d / sc->n) + sc->st[d % sc->n]);
        return 1;
    }
    *p = nat;
    return 1;
}

static int gmode(int side) { return side == SIDE_L ? set.mode_l : set.mode_h; }
static float gl_secs(uint32_t v) { return (float)(v * v) * (3.0f / 10000.0f); }   /* 0..100: 0..3 s, fine at the start */
static float gtime(int side) { return gl_secs(side == SIDE_L ? set.glide_l : set.glide_h); }

static int follows(uint32_t k) { return split_on() && set.follow != FOLLOW_OFF && k >= set.split_key; }

/* EPIC's fifth above pitch p: a perfect fifth, but where FOLLOW is on, the scale's note nearest to it (the scale
 * decides: a B in A minor gets its F or G, never an F#) */
static float fifth_of(uint32_t k, float p)
{
    const scale_t *sc = &SCALES[set.scale % NSCALE];
    int32_t t = (int32_t)p + 7, best = t, bd = 99, c, i;
    if (!follows(k))
        return p + 7.0f;
    for (c = t - 2; c <= t + 2; c++) {
        int32_t rel = ((c - (int32_t)ui.root) % 12 + 12) % 12, d = c > t ? c - t : t - c;
        for (i = 0; i < sc->n; i++)
            if (sc->st[i] == rel && (d < bd || (d == bd && c > best))) {
                bd = d;
                best = c;
            }
    }
    return (float)best;
}

/* a key's notes (the root, and with EPIC the fifth and the octave) */
static void notes_on(uint32_t k, float p, float v, float from, float g)
{
    static const float VS[3] = {1.0f, 0.85f, 0.8f};
    float iv[3];
    uint32_t i, n = set.epic ? 3u : 1u;
    iv[0] = 0.0f;
    iv[1] = fifth_of(k, p) - p;
    iv[2] = 12.0f;
    for (i = 0; i < n; i++) {
        if (from != p)
            eng_note_glide((int)(k + 100u * i), p + iv[i], v * VS[i], from + iv[i], g);
        else
            eng_note_on((int)(k + 100u * i), p + iv[i], v * VS[i]);
    }
}
static void notes_move(uint32_t m, uint32_t k, float p, float v, float g)
{
    float iv[3];
    uint32_t i, n = set.epic ? 3u : 1u;
    iv[0] = 0.0f;
    iv[1] = fifth_of(k, p) - p;
    iv[2] = 12.0f;
    for (i = 0; i < n; i++)
        eng_note_move((int)(m + 100u * i), (int)(k + 100u * i), p + iv[i], v, g, 0);
}

static void key_start(uint32_t k, uint8_t vel)
{
    float p, v = (float)vel / 127.0f, g;
    int side = side_of(k), mode = gmode(side);
    uint32_t m;
    if (!key_pitch(k, &p))
        return;
    g = gtime(side);
    ui.kp[k] = p;
    ui.kvel[k] = vel;
    ui.ptime[k] = ++ui.pcount;
    m = ui.mono[side] ? ui.mono[side] - 1u : 99u;
    if (mode != GM_POLY && m < NKEYS && m != k && (ui.sounding >> m & 1u)) {   /* legato: the voice slides here */
        notes_move(m, k, p, v, g);
        ui.sounding &= ~(1u << m);
        ui.latched &= ~(1u << m);
    } else {
        float from = g > 0.0f && mode != GM_LEGATO && ui.has_last[side] ? ui.last_p[side] : p;
        notes_on(k, p, v, from, g);
    }
    if (mode != GM_POLY)
        ui.mono[side] = (uint8_t)(k + 1u);
    ui.last_p[side] = p;
    ui.has_last[side] = 1;
    ui.sounding |= 1u << k;
}

static void key_stop(uint32_t k)
{
    int side = side_of(k);
    eng_note_off((int)k);
    eng_note_off(100 + (int)k);
    eng_note_off(200 + (int)k);
    ui.sounding &= ~(1u << k);
    ui.prs[k] = 0;
    if (ui.mono[side] == k + 1u)
        ui.mono[side] = 0;
}

/* the melody's root: the lowest note of the low split that sounds (else it stays the last) */
static void root_update(void)
{
    uint32_t k, left = side_mask(SIDE_L) & ui.sounding;
    if (!left)
        return;
    for (k = 0; k < NKEYS; k++)
        if (left >> k & 1u) {
            uint8_t r = (uint8_t)(((int32_t)ui.kp[k] % 12 + 12) % 12);
            if (r != ui.root) {
                ui.root = r;
                ui.redraw = 1;
            }
            return;
        }
}

/* the deep root under a drone: an octave below the lowest note that stays */
static void deep_update(void)
{
    float want = 0.0f;
    uint32_t k;
    if (ui.drone)
        for (k = 0; k < NKEYS; k++)
            if ((ui.latched & ui.sounding) >> k & 1u) {
                want = ui.kp[k] - 12.0f;
                break;
            }
    if (want == ui.deep)
        return;
    if (ui.deep > 0.0f && want > 0.0f && set.glide_l + set.glide_h) {   /* it slides with the glide */
        eng_note_move(DEEP_ID, DEEP_ID, want, 0.65f, gtime(split_on() ? SIDE_L : SIDE_R), 0);
        ui.deep = want;
        return;
    }
    if (ui.deep > 0.0f)
        eng_note_off(DEEP_ID);
    if (want > 0.0f)
        eng_note_on(DEEP_ID, want, 0.65f);
    ui.deep = want;
}

static void latched_release(uint32_t mask)   /* the latched notes in mask let go */
{
    uint32_t k;
    for (k = 0; k < NKEYS; k++)
        if ((ui.latched & mask) >> k & 1u)
            key_stop(k);
    ui.latched &= ~mask;
}

static void key_press(uint32_t k, uint8_t vel, uint32_t down_before)
{
    int side = side_of(k);
    if (holds(side)) {
        if (!(down_before & side_mask(side))) {   /* no key down on its side: a new chord there (MONO: it slides) */
            uint32_t keep = gmode(side) != GM_POLY && ui.mono[side] ? 1u << (ui.mono[side] - 1u) : 0u;
            latched_release(side_mask(side) & ~keep);
        }
        ui.latched |= 1u << k;
    }
    key_start(k, vel);
    if (!(ui.sounding >> k & 1u))
        ui.latched &= ~(1u << k);        /* (a resting black key) */
    root_update();
    deep_update();
}

static void key_release(uint32_t k)
{
    int side = side_of(k);
    if (holds(side) && (ui.latched >> k & 1u)) {
        /* it stays */
    } else if (gmode(side) != GM_POLY && ui.mono[side] == k + 1u) {   /* MONO: back to the last key still held */
        uint32_t j, best = 99u, bt = 0, held = ui.keys & side_mask(side) & ~(1u << k);
        float p;
        for (j = 0; j < NKEYS; j++)
            if ((held >> j & 1u) && ui.ptime[j] > bt) {
                bt = ui.ptime[j];
                best = j;
            }
        if (best < NKEYS && key_pitch(best, &p)) {
            notes_move(k, best, p, (float)ui.kvel[best] / 127.0f, gtime(side));
            ui.sounding = (ui.sounding & ~(1u << k)) | (1u << best);
            ui.kp[best] = p;
            ui.mono[side] = (uint8_t)(best + 1u);
            ui.last_p[side] = p;
            ui.prs[k] = 0;
        } else
            key_stop(k);
    } else if (ui.sounding >> k & 1u)
        key_stop(k);
    if ((ui.latched >> k & 1u) && ui.prs[k]) {   /* it stays, but no longer pressed */
        eng_press((int)k, 0.0f);
        eng_press(100 + (int)k, 0.0f);
        eng_press(200 + (int)k, 0.0f);
        ui.prs[k] = 0;
    }
    root_update();
    deep_update();
}

static void holds_changed(void)          /* DRONE or LOW HOLD switched: what no longer holds lets go */
{
    uint32_t keep = 0;
    if (holds(SIDE_L))
        keep |= side_mask(SIDE_L);
    if (holds(SIDE_R))
        keep |= side_mask(SIDE_R);
    latched_release(~keep & ~ui.keys);
    ui.latched &= keep;
    ui.latched |= ui.keys & ui.sounding & keep;   /* the keys down now stay */
    root_update();
    deep_update();
    ui.head_redraw = 1;
}

static void all_off(void)
{
    eng_all_off();
    nw.sounding = 0;
    nw.q.write_pos = nw.q.read_pos;
    ui.latched = 0;
    ui.sounding = 0;
    ui.deep = 0.0f;
}

/* ------------------------------------------------------------------- cues --- */
/* CUES: up to eight chords kept (SAVE on the CUES page keeps what sounds), played as a film score: one slides into
 * the next over FADE (each note to its neighbour: the lowest to the lowest), by hand (CUE) or by itself (AUTO, each
 * HOLD seconds). Their notes are their own voices (ids 820.., with EPIC 840.. and 860..), under what the keys play. */
#define CUE_ID 820
static float cue_fade_s(void) { return 0.3f + (float)(set.cue_fade * set.cue_fade) * 0.00297f; }

static void cue_stop(void)
{
    uint32_t j;
    for (j = 0; j < CUE_NOTES; j++) {
        eng_note_off(CUE_ID + (int)j);
        eng_note_off(CUE_ID + 20 + (int)j);
        eng_note_off(CUE_ID + 40 + (int)j);
    }
    ui.cue_cur = 0;
    ui.cue_pn = 0;
}

static void cue_play(uint32_t c)         /* c 1..NCUE (0: stop; 0xFF: the first one kept) */
{
    uint32_t j, nb, na = ui.cue_pn, n;
    float g = cue_fade_s();
    if (c == 0xFFu)
        for (c = 1; c <= NCUE && !set.cue_n[c - 1]; c++) {
        }
    if (c == 0u || c > NCUE || !set.cue_n[c - 1]) {
        if (c == 0u)
            cue_stop();
        return;
    }
    nb = set.cue_n[c - 1];
    n = na > nb ? na : nb;
    for (j = 0; j < n; j++) {
        float b = (float)set.cue_p[c - 1][j < nb ? j : nb - 1];
        uint32_t e, ne = set.epic ? 3u : 1u;
        static const float IV[3] = {0.0f, 7.0f, 12.0f};
        for (e = 0; e < 3u; e++) {
            int id = CUE_ID + (int)(20u * e + j);
            if (j >= nb || e >= ne)
                eng_note_off(id);
            else if (j < na)             /* its neighbour slides here */
                eng_note_move(id, id, b + IV[e], 0.8f, g, 0);
            else                         /* a new note, sliding in from the old chord's top */
                eng_note_glide(id, b + IV[e], 0.75f, na ? (float)ui.cue_pp[na - 1] + IV[e] : b + IV[e], g);
        }
    }
    for (j = 0; j < nb; j++)
        ui.cue_pp[j] = set.cue_p[c - 1][j];
    ui.cue_pn = (uint8_t)nb;
    ui.cue_cur = (uint8_t)c;
    ui.cue_at = plat_ms();
    ui.redraw = 1;
}

static void cue_store(void)              /* what sounds now (the keys', held or staying) into the slot picked */
{
    uint32_t k, n = 0, c = ui.cue_sel, i, j;
    uint8_t p[CUE_NOTES];
    char t[24];
    if (!c)                              /* none picked: the first empty one */
        for (c = 1; c <= NCUE && set.cue_n[c - 1]; c++) {
        }
    if (c > NCUE)
        c = NCUE;
    for (k = 0; k < NKEYS && n < CUE_NOTES; k++)
        if (ui.sounding >> k & 1u)
            p[n++] = (uint8_t)clamp((int32_t)ui.kp[k], 12, 120);
    for (i = 1; i < n; i++)              /* low to high */
        for (j = i; j > 0 && p[j - 1] > p[j]; j--) {
            uint8_t x = p[j];
            p[j] = p[j - 1];
            p[j - 1] = x;
        }
    set.cue_n[c - 1] = (uint8_t)n;
    for (i = 0; i < n; i++)
        set.cue_p[c - 1][i] = p[i];
    ui.cue_sel = (uint8_t)(c < NCUE ? c + 1u : c);   /* ready for the next */
    dirty();
    t[0] = 0;
    text_cat(t, "CUE ");
    int_text((int32_t)c, t + 4);
    if (n) {
        char x[8];
        int_text((int32_t)n, x);
        text_cat(x, " NOTES");
        app_say(t, x);
    } else
        app_say(t, "EMPTY");
}

static void cue_tick(uint32_t now)       /* AUTO: the next cue kept, after HOLD */
{
    uint32_t c, i;
    if (!set.cue_auto || !ui.cue_cur || now - ui.cue_at < (uint32_t)set.cue_hold * 1000u)
        return;
    for (i = 1; i <= NCUE; i++) {
        c = (ui.cue_cur - 1u + i) % NCUE + 1u;
        if (set.cue_n[c - 1]) {
            cue_play(c);
            ui.cue_sel = (uint8_t)c;
            return;
        }
    }
}

/* ------------------------------------------------------------------ the night --- */
/* STORY: a night told over 24 minutes, 19:00 to 07:00 (two minutes an hour): dusk, the night, rain, the storm at
 * one, the storm passing, dawn; then dusk again. RAIN is how wild that night gets at most. */
#define NIGHT_MS (24u * 60u * 1000u)
static uint32_t night_ms(void) { return ((uint32_t)((int32_t)plat_ms() + ui.story_off)) % NIGHT_MS; }
static int32_t night_min(void) { return (int32_t)(night_ms() / 2000u); }   /* 0..719: minutes since 19:00 */
static int32_t story_step(void) { return night_min() / 10; }
static void story_set(int32_t step)      /* the clock to step x 10 minutes after 19:00 */
{
    ui.story_off += (int32_t)((uint32_t)step * 20000u) - (int32_t)night_ms();
}
/* the weather of the night, 0..1, by the hour */
static float night_rain(void)
{
    static const float W[13] = {0.0f, 0.05f, 0.25f, 0.35f, 0.55f, 0.75f, 0.95f, 1.0f, 0.8f, 0.5f, 0.3f, 0.12f, 0.0f};
    int32_t m = night_min();
    float h = (float)m / 60.0f;
    int32_t i = (int32_t)h;
    float f = h - (float)i;
    if (i >= 12)
        return W[12];
    return W[i] + f * (W[i + 1] - W[i]);
}
static uint8_t rain_eff(void) { return set.story ? (uint8_t)((float)KM[3] * night_rain() + 0.5f) : KM[3]; }

static void sound(void)
{
    uint8_t m[4];
    m[0] = KM[0];
    m[1] = KM[1];
    m[2] = KM[2];
    m[3] = ui.rain_now = rain_eff();     /* RAIN as it plays: the knob, or with STORY the night's share of it */
    eng_sound(set.preset, m, (float)set.tone / 50.0f, (float)set.vib / 100.0f, set.press, (float)set.pamt / 100.0f);
}

static void weather(void)                /* the night moves on: the rain with it */
{
    if (rain_eff() != ui.rain_now)
        sound();
}

/* ------------------------------------------------------------------ pages --- */
/* the knobs of SPLIT and PRESSURE: a value, its range, its text */
static const char *const PAGE_NAME[NPAGE] = {"MAIN", "SPLIT", "PRESSURE", "GLIDE", "WORLD", "CUES"};
static const char *const PK_NAME[5][4] = {{"SPLIT", "POINT", "SCALE", "FOLLOW"},
                                          {"PRESSURE", "AMOUNT", "TONE", "VIBRATO"},
                                          {"LOW GLIDE", "LOW MODE", "GLIDE", "MODE"},
                                          {"CITY", "STORY", "LOGS", "TIME"},
                                          {"CUE", "FADE", "HOLD", "AUTO"}};
static void cue_play(uint32_t c);
static void world_level(void);
static void story_set(int32_t step);
static int32_t story_step(void);

static int32_t pk_get(int pg, int k)
{
    if (pg == PG_SPLIT)
        return k == 0 ? set.split_oct : k == 1 ? set.split_key : k == 2 ? set.scale : set.follow;
    if (pg == PG_GLIDE)
        return k == 0 ? set.glide_l : k == 1 ? set.mode_l : k == 2 ? set.glide_h : set.mode_h;
    if (pg == PG_WORLD)
        return k == 0 ? set.city : k == 1 ? set.story : k == 2 ? set.logs : story_step();
    if (pg == PG_CUES)
        return k == 0 ? ui.cue_sel : k == 1 ? set.cue_fade : k == 2 ? set.cue_hold : set.cue_auto;
    return k == 0 ? set.press : k == 1 ? set.pamt : k == 2 ? set.tone : set.vib;
}

static void pk_range(int pg, int k, int32_t *lo, int32_t *hi)
{
    static const int8_t LO[5][4] = {{0, 1, 0, 0}, {0, 0, -50, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 4, 0}};
    static const int8_t HI[5][4] = {{3, NKEYS - 1, NSCALE - 1, NFOLLOW - 1}, {NPRESS - 1, 100, 50, 100},
                                    {100, NGMODE - 1, 100, NGMODE - 1}, {100, 1, 1, 71}, {NCUE, 100, 60, 1}};
    *lo = LO[pg - 1][k];
    *hi = HI[pg - 1][k];
}

static void pk_text(int pg, int k, char *t)
{
    int32_t v = pk_get(pg, k);
    t[0] = 0;
    if (pg == PG_SPLIT) {
        if (k == 0) {
            if (!v)
                text_cat(t, "OFF");
            else {
                signed_text(-v, t);
                text_cat(t, " OCT");
            }
        } else if (k == 1)
            note_text(53 + v, t);
        else if (k == 2)
            text_cat(t, SCALES[v].name);
        else
            text_cat(t, FOLLOW_NAME[v]);
    } else if (pg == PG_WORLD) {
        if (k == 0) {
            int_text(v, t);
            text_cat(t, "%");
        } else if (k == 3) {             /* the night's clock, 10 minutes a step from 19:00 */
            int32_t h = (19 + v / 6) % 24, mi = (v % 6) * 10;
            t[0] = (char)('0' + h / 10);
            t[1] = (char)('0' + h % 10);
            t[2] = ':';
            t[3] = (char)('0' + mi / 10);
            t[4] = '0';
            t[5] = 0;
        } else
            text_cat(t, v ? "ON" : "OFF");
    } else if (pg == PG_CUES) {
        if (k == 0) {
            if (!v)
                text_cat(t, "STOP");
            else {
                text_cat(t, "CUE ");
                int_text(v, t + 4);
                if (!set.cue_n[v - 1])
                    text_cat(t, " -");
            }
        } else if (k == 1) {
            uint32_t ds = (uint32_t)(3.0f + (float)(v * v) * 0.0297f);   /* tenths: 0.3 .. 30 s */
            int_text((int32_t)(ds / 10u), t);
            if (ds < 100u) {
                char d[3] = {'.', (char)('0' + ds % 10u), 0};
                text_cat(t, d);
            }
            text_cat(t, " S");
        } else if (k == 2) {
            int_text(v, t);
            text_cat(t, " S");
        } else
            text_cat(t, v ? "ON" : "OFF");
    } else if (pg == PG_GLIDE) {
        if (k & 1)
            text_cat(t, GMODE_NAME[v]);
        else if (!v)
            text_cat(t, "OFF");
        else {
            uint32_t ms = (uint32_t)(gl_secs((uint32_t)v) * 1000.0f + 0.5f);
            if (ms < 1000u) {
                int_text((int32_t)ms, t);
                text_cat(t, " MS");
            } else {
                char d[4];
                int_text((int32_t)(ms / 1000u), t);
                text_cat(t, ".");
                d[0] = (char)('0' + ms / 100u % 10u);
                d[1] = 0;
                text_cat(t, d);
                text_cat(t, " S");
            }
        }
    } else {
        if (k == 0)
            text_cat(t, PRESS_NAME[v]);
        else if (k == 2)
            signed_text(v, t);
        else {
            int_text(v, t);
            text_cat(t, "%");
        }
    }
}

static void pk_set(int pg, int k, int32_t v)
{
    char t[16];
    if (pg == PG_SPLIT) {
        if (k == 0) {
            if (set.split_oct && !v)     /* the split off: the low part's hold goes */
                ui.lowhold = 0;
            set.split_oct = (uint8_t)v;
        } else if (k == 1)
            set.split_key = (uint8_t)v;
        else if (k == 2)
            set.scale = (uint8_t)v;
        else {
            set.follow = (uint8_t)v;
            if (v && !set.split_oct) {   /* FOLLOW needs the low split (its note is the root): on, an octave down */
                set.split_oct = 1;
                holds_changed();
            }
        }
        if (k <= 1)
            holds_changed();
    } else if (pg == PG_WORLD) {
        if (k == 0) {
            set.city = (uint8_t)v;
            world_level();
        } else if (k == 1) {
            set.story = (uint8_t)v;
            sound();
        }
        else if (k == 2)
            set.logs = (uint8_t)v;
        else {
            story_set(v);
            sound();
        }
    } else if (pg == PG_CUES) {
        if (k == 0) {
            ui.cue_sel = (uint8_t)v;
            cue_play((uint32_t)v);       /* the cue picked plays, sliding from the last (0: they stop) */
        } else if (k == 1)
            set.cue_fade = (uint8_t)v;
        else if (k == 2)
            set.cue_hold = (uint8_t)v;
        else {
            set.cue_auto = (uint8_t)v;
            if (v && !ui.cue_cur)
                cue_play(0xFFu);         /* AUTO: from the first cue there is */
        }
    } else if (pg == PG_GLIDE) {
        if (k == 0)
            set.glide_l = (uint8_t)v;
        else if (k == 1)
            set.mode_l = (uint8_t)v;
        else if (k == 2)
            set.glide_h = (uint8_t)v;
        else
            set.mode_h = (uint8_t)v;
        if (k & 1)
            ui.mono[k == 1 ? SIDE_L : SIDE_R] = 0;
    } else {
        if (k == 0)
            set.press = (uint8_t)v;
        else if (k == 1)
            set.pamt = (uint8_t)v;
        else if (k == 2)
            set.tone = (int8_t)v;
        else
            set.vib = (uint8_t)v;
        sound();
    }
    dirty();
    pk_text(pg, k, t);
    app_say(PK_NAME[pg - 1][k], t);
}

static void page_knob(int k, int32_t e)
{
    int pg = ui.page;
    int32_t lo, hi, v = pk_get(pg, k), list = (pg == PG_SPLIT && k != 1) || (pg == PG_PRESS && k == 0) || (pg == PG_GLIDE && (k & 1)) ||
                                                 (pg == PG_WORLD && (k == 1 || k == 2)) || (pg == PG_CUES && (k == 0 || k == 3));
    pk_range(pg, k, &lo, &hi);
    if (list) {                          /* a list: two detents a step */
        ui.enc_acc[k] += e;
        if (ui.enc_acc[k] > -2 && ui.enc_acc[k] < 2)
            return;
        e = ui.enc_acc[k] > 0 ? 1 : -1;
        ui.enc_acc[k] = 0;
    } else
        e = accel(EN_K1 + k, e, 2, 4);
    v = clamp(v + e, lo, hi);
    ui.knob_at[k] = plat_ms();
    if (v != pk_get(pg, k))
        pk_set(pg, k, v);
    ui.redraw = 1;
}

/* MIDI CC, the same scheme in every swtdr34mz FM-1 firmware: the four knobs of each page, in the pages' order on the
 * screen, from CC 20 up - MAIN's on 20-23, the next page's on 24-27 and so on; 0..127 spread over the knob's range.
 * PROGRAM CHANGE picks the preset. */
#define CC_FIRST 20
static void cc_in(uint32_t n, uint32_t v)
{
    int pg, k;
    if (n < CC_FIRST || n >= CC_FIRST + 4u * NPAGE)
        return;
    pg = (int)(n - CC_FIRST) / 4;
    k = (int)(n - CC_FIRST) % 4;
    if (pg == PG_MAIN) {                 /* the preset's macros */
        if (KM[k] == (uint8_t)v)
            return;
        KM[k] = (uint8_t)v;
        knob_pos[k] = pos_of_val(&MACROS[k], KM[k]);
        sound();
        dirty();
    } else {
        int32_t lo, hi, x;
        pk_range(pg, k, &lo, &hi);
        x = lo + ((int32_t)v * (hi - lo) + 63) / 127;
        if (x == pk_get(pg, k))
            return;
        pk_set(pg, k, x);
    }
    ui.knob_at[k] = plat_ms();
    ui.redraw = 1;
}

static void page_go(int pg)
{
    ui.page = (uint8_t)pg;
    ui.zone_until = 0;
    app_say(PAGE_NAME[pg], pg == PG_MAIN ? PR.name : "");
}

/* ------------------------------------------------------------------ knobs --- */
static void knob(int k, int32_t e)
{
    const macro_t *mc = &MACROS[k];
    int32_t p, v;
    int zb, za;
    if (ui.net_info && k == 0) {
        rec_list_scroll(&rec_flows, e);
        ui.net_info = 1;
        ui.knob_at[0] = plat_ms();
        ui.redraw = 1;
        return;
    }
    if (ui.page != PG_MAIN) {
        page_knob(k, e);
        return;
    }
    p = clamp(knob_pos[k] + accel(EN_K1 + k, e, 3, 6), 0, pos_max(mc));
    v = val_of_pos(mc, p);
    zb = zone_at(mc, KM[k]);
    za = zone_at(mc, v);
    knob_pos[k] = p;
    ui.knob_at[k] = plat_ms();
    ui.redraw = 1;
    if (v == KM[k])
        return;
    KM[k] = (uint8_t)v;
    sound();
    dirty();
    if (za >= 0 && za != zb) {
        ui.zone_k = (int8_t)k;
        ui.zone_z = (int8_t)za;
        ui.zone_until = plat_ms() + 700u;
        if (ann_on())
            ann_say(mc->zone[za], 0, ANN_NOW);
    }
}

static void preset_load(int32_t d)
{
    set.preset = (uint8_t)(((int32_t)set.preset + d % NPRESETS + NPRESETS) % NPRESETS);
    knobs_from_settings();
    sound();
    dirty();
    ui.zone_until = 0;
    app_say("PRESET", PR.name);
}

static void octave(int d)
{
    int32_t o = clamp(set.octave + d, -2, 1);
    char t[8];
    if (o == set.octave)
        return;
    set.octave = (int8_t)o;
    dirty();
    signed_text(o, t);
    app_say("OCTAVE", t);
    ui.head_redraw = 1;
}

static void pressure(void)               /* the held keys' pressure, to their notes (as it changes) */
{
    uint32_t k;
    if (set.press == PRESS_OFF)
        return;
    for (k = 0; k < NKEYS; k++) {
        uint8_t pr = (ui.keys >> k & 1u) && (ui.sounding >> k & 1u) ? touch_pressure(k) : 0u;
        int d = (int)pr - (int)ui.prs[k];
        if (d >= 3 || d <= -3 || (pr == 0u && ui.prs[k])) {
            float f = (float)pr / 127.0f;
            ui.prs[k] = pr;
            eng_press((int)k, f);
            eng_press(100 + (int)k, f);
            eng_press(200 + (int)k, f);
        }
    }
}

static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k, now = plat_ms(), down;
    int32_t e;
    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++)
        if (!(keys >> k & 1u) && (ui.keys >> k & 1u)) {
            ui.keys &= ~(1u << k);
            key_release(k);
        }
    down = ui.keys & keys;
    for (k = 0; k < NKEYS; k++) {        /* key 0 is F3 (MIDI 53) */
        uint32_t bit = 1u << k;
        if ((keys & bit) && !(ui.keys & bit)) {
            int v = touch_vel(k);
            if (v <= 0)
                v = 100;
            if (btn >> B_SEL & 1u) {     /* SEL held: the split here (this key the right's first) */
                if (k >= 1u) {
                    char t[8];
                    if (!set.split_oct)
                        set.split_oct = 1;
                    set.split_key = (uint8_t)k;
                    holds_changed();
                    dirty();
                    note_text(53 + (int32_t)k, t);
                    app_say("SPLIT", t);
                }
                ui.sel_used = 1;
            } else
                key_press(k, (uint8_t)v, down);
            down |= bit;
            if (ui.intro)
                ui.intro = 2;
        }
    }
    if (keys != ui.keys)
        ui.redraw = 1;
    ui.keys = keys;
    pressure();
    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if (!(btn & bit) || (ui.btn & bit))
            continue;
        if (ui.intro)
            ui.intro = 2;
        if (ui.sheet) {                  /* the controls on the screen: any button closes them */
            ui.sheet = 0;
            ui.redraw = ui.head_redraw = 1;
            continue;
        }
        if (k == B_PLAY) {
            ui.drone = (uint8_t)!ui.drone;
            holds_changed();
            app_say("DRONE", ui.drone ? "ON" : "OFF");
        } else if (k == B_SEQ) {
            ui.lowhold = (uint8_t)!ui.lowhold;
            if (ui.lowhold && !set.split_oct) {   /* LOW HOLD needs the split: on, an octave down */
                set.split_oct = 1;
                dirty();
            }
            holds_changed();
            app_say("LOW HOLD", ui.lowhold ? "ON" : "OFF");
        } else if (k == B_ARP) {
            set.epic = (uint8_t)!set.epic;
            dirty();
            app_say("EPIC", set.epic ? "ON" : "OFF");
            ui.head_redraw = 1;
        } else if (k == B_OCTDN || k == B_OCTUP)
            octave(k == B_OCTUP ? 1 : -1);
        else if (k == B_REC) {
            ui.rec_t = now;
            ui.enc_acc[0] = 0;
        }
        else if (k == B_SAVE)
            ui.save_t = now;
        else if (k == B_FX)
            page_go(ui.page == PG_WORLD ? PG_MAIN : PG_WORLD);
        else if (k == B_ENV)
            page_go(ui.page == PG_CUES ? PG_MAIN : PG_CUES);
        else if (k == B_LFO)
            app_say("LFO", "COMING SOON");
        else if (k == B_HOME) {
            if (now - ui.home_last < 400u) {   /* twice: the controls, drawn */
                ui.sheet = 1;
                ui.home_last = 0;
                ui.home_t = 0;
                continue;
            }
            ui.home_last = now;
            ui.home_t = now;
            if (ui.page != PG_MAIN)
                page_go(PG_MAIN);
        } else if (k == B_SEL) {
            ui.sel_t = now;
            ui.sel_used = 0;
        } else if (k == B_GLO)
            page_go(ui.page == PG_PRESS ? PG_MAIN : PG_PRESS);
        else if (k == B_EDIT)
            page_go(ui.page == PG_GLIDE ? PG_MAIN : PG_GLIDE);
    }
    if (ui.sel_t && !(btn >> B_SEL & 1u)) {   /* SEL let go: the SPLIT page (again: MAIN), unless it set the split */
        ui.sel_t = 0;
        if (!ui.sel_used)
            page_go(ui.page == PG_SPLIT ? PG_MAIN : PG_SPLIT);
    }
    if (ui.save_t) {                     /* SAVE: what sounds kept as a cue; held 1 s on CUES: every cue cleared */
        if (!(btn >> B_SAVE & 1u)) {
            ui.save_t = 0;
            cue_store();
        } else if (ui.page == PG_CUES && now - ui.save_t >= 1000u) {
            uint32_t c;
            ui.save_t = 0;
            for (c = 0; c < NCUE; c++)
                set.cue_n[c] = 0;
            cue_stop();
            ui.cue_sel = 0;
            dirty();
            app_say("CUES", "CLEARED");
        }
    }
    if (ui.rec_t) {
        if (!(btn >> B_REC & 1u)) {
            ui.rec_t = 0;
            ui.memory = 0;
            eng_memory(0);
            ui.net_info = ui.net_info ? 0u : 1u;
            ui.scene_at = 0;
            ui.redraw = 1;
        } else if (now - ui.rec_t >= 1000u) {
            ui.rec_t = 0;
            all_off();
            app_say("ALL NOTES", "OFF");
        }
    }
    if (ui.home_t) {
        if (!(btn >> B_HOME & 1u))
            ui.home_t = 0;
        else if (now - ui.home_t >= 1000u) {
            ui.home_t = 0;
            for (k = 0; k < 4u; k++)
                KM[k] = PR.m[k];
            knobs_from_settings();
            sound();
            dirty();
            app_say(PR.name, "RESET");
        }
    }
    for (k = 0; k < 4u; k++)
        if ((e = plat_enc(EN_K1 + (int)k)) != 0) {
            knob((int)k, e);
            if (ui.intro)
                ui.intro = 2;
        }
    if ((e = plat_enc(EN_SELECT)) != 0) {
        char t[8];
        set.tone = (int8_t)clamp((int32_t)set.tone + accel(EN_SELECT, e, 2, 4), -50, 50);
        sound();
        dirty();
        signed_text(set.tone, t);
        app_say("TONE", t);
    }
    if ((e = plat_enc(EN_ALGO)) != 0) {
        char t[8];
        set.vib = (uint8_t)clamp((int32_t)set.vib + accel(EN_ALGO, e, 2, 4), 0, 100);
        sound();
        dirty();
        int_text(set.vib, t);
        text_cat(t, "%");
        app_say("VIBRATO", t);
    }
    if ((e = plat_enc(EN_PRESET)) != 0)
        preset_load(e > 0 ? 1 : -1);
    if (btn != ui.btn)
        ui.redraw = 1;
    ui.btn = btn;
}

/* with FOLLOW: which keys play the scale's root (roots) and which another note of it (marks); else none */
static void scale_marks(uint32_t *roots, uint32_t *marks)
{
    uint32_t k;
    *roots = *marks = 0;
    if (split_on() && set.follow != FOLLOW_OFF) {
        const scale_t *sc = &SCALES[set.scale % NSCALE];
        for (k = set.split_key; k < NKEYS; k++) {
            float p;
            int32_t rel, i, in = 0;
            if (set.follow == FOLLOW_WHITE) {
                if (!key_pitch(k, &p))
                    continue;
            } else
                p = 53.0f + (float)k + 12.0f * (float)set.octave;
            rel = (((int32_t)p - (int32_t)ui.root) % 12 + 12) % 12;
            for (i = 0; i < sc->n; i++)
                if (sc->st[i] == rel)
                    in = 1;
            if (!in)
                continue;
            if (rel == 0)
                *roots |= 1u << k;
            else
                *marks |= 1u << k;
        }
    }
}

static void lights(void)
{
    uint32_t btn = 0, dimb;
    if (ui.drone)
        btn |= LED_PLAY_GREEN;
    if (ui.lowhold)
        btn |= 1u << B_SEQ;
    if (set.epic)
        btn |= 1u << B_ARP;
    if (ui.page == PG_SPLIT)
        btn |= 1u << B_SEL;
    if (ui.page == PG_PRESS)
        btn |= 1u << B_GLO;
    if (ui.page == PG_GLIDE)
        btn |= 1u << B_EDIT;
    if (ui.page == PG_WORLD)
        btn |= 1u << B_FX;
    if (ui.page == PG_CUES)
        btn |= 1u << B_ENV;
    if (ui.memory)
        btn |= 1u << B_REC;
    if (set.octave < 0)
        btn |= 1u << B_OCTDN;
    if (set.octave > 0)
        btn |= 1u << B_OCTUP;
    dimb = (1u << B_PLAY) | (1u << B_ARP) | (1u << B_SEQ) | (1u << B_SEL) | (1u << B_GLO) | (1u << B_EDIT) | (1u << B_FX) | (1u << B_ENV) | (1u << B_SAVE) | (1u << B_OCTDN) |
           (1u << B_OCTUP) | (1u << B_REC) | (1u << B_HOME);
    {
        /* the keys: what sounds bright; with FOLLOW the scale's keys half lit, its roots bright; the low split glowing */
        uint32_t lit = ui.sounding | ui.keys, mid = 0, dim = side_mask(SIDE_L);
        uint32_t roots, marks;
        scale_marks(&roots, &marks);
        lit |= roots;
        mid |= marks;
        plat_lights(btn | (ui.btn & ~(1u << B_PLAY)), lit, dimb, dim & ~lit, 1);
        plat_lights_mid(0, mid & ~lit);
    }
}

void app_input_only(void) { input(); }

/* ------------------------------------------------------------------ drawing --- */
static void ctext(int32_t cx, int32_t y, const felucca_font_t *f, const char *s, uint16_t c)
{
    cv_text(cx - text_w(f, s) / 2, y, f, s, c);
}

static uint16_t mix565(uint16_t a, uint16_t b, uint32_t t)   /* a .. b, t 0..256 */
{
    int32_t ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
    int32_t br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31, tt = (int32_t)(t > 256u ? 256u : t);
    return (uint16_t)((((ar + ((br - ar) * tt >> 8)) & 31) << 11) | (((ag + ((bg - ag) * tt >> 8)) & 63) << 5) |
                      ((ab + ((bb - ab) * tt >> 8)) & 31));
}

/* rain, in Japanese (a neon sign): 13 x 10 */
static const char *const KANJI_AME[10] = {
    "#############", "      #      ", "#############", "#     #     #", "#  #  #  #  #",
    "#   # #   # #", "#     #     #", "#  #  #  #  #", "#   # #   # #", "#     #   ###",
};
static void draw_kanji(int32_t x, int32_t y, int32_t sc, uint16_t c)
{
    int32_t r, i;
    for (r = 0; r < 10; r++)
        for (i = 0; i < 13; i++)
            if (KANJI_AME[r][i] == '#')
                cv_rect(x + i * sc, y + r * sc, sc, sc, c);
}

static void neon_text(int32_t cx, int32_t y, const felucca_font_t *f, const char *s, int lit)
{
    int32_t x = cx - text_w(f, s) / 2;
    if (!lit) {
        cv_text(x, y, f, s, RGB(30, 40, 60));
        return;
    }
    cv_text(x + 2, y + 2, f, s, RGB(120, 20, 90));
    cv_text(x - 1, y, f, s, RGB(20, 90, 120));
    cv_text(x, y, f, s, C_CYAN);
}

static void film_overlays(void);        /* (after the film: the notes' sign, the power line, the frame) */
#include "ui_gfx.h"                      /* the finer drawing: anti-aliasing, glow, arcs */
#include "film.c"                        /* the film: the scenes, the rain, the cuts */

static void world_level(void) { eng_world(film.scene, (float)set.city / 100.0f); }

/* ------------------------------------------------------------- the power cell --- */
/* plat_battery: 0..3 bars, 4 a USB host powers it, -1 not read (the browser: none). The percent from the cell's
 * voltage (plat_battery_raw: the bars at 531 / 561 / 591, a full cell about 615), held steady (2 points). */
static void batt_update(uint32_t now)
{
    int lvl, chg, pct = -1, low;
    int32_t raw;
    if (now - ui.batt_at < 500u && ui.batt_at)
        return;
    ui.batt_at = now;
    lvl = plat_battery();
    chg = plat_battery_charging();
    raw = plat_battery_raw();
#ifdef __EMSCRIPTEN__
    lvl = 3; chg = 0; raw = 620;         /* the browser has no cell: shown full (as the simulator), so it is seen */
#endif
#ifdef PLAT_HOST
    if (getenv("NETWATCH_BATT")) {       /* the host: "5" (percent), "C" charging, "U" on USB without a cell */
        const char *b = getenv("NETWATCH_BATT");
        if (b[0] == 'C') {
            lvl = 2; chg = 2; raw = 575;
        } else if (b[0] == 'U') {
            lvl = 4; chg = 1; raw = 0;
        } else {
            lvl = atoi(b) / 34; chg = 0; raw = 515 + atoi(b);
        }
    }
#endif
    if (raw > 0) {
        pct = (int)(raw - 515);
        pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    } else if (lvl >= 0)
        pct = lvl >= 4 ? 100 : lvl * 33;
    if (pct >= 0 && (ui.batt_pct < 0 || pct >= ui.batt_pct + 2 || pct <= ui.batt_pct - 2 || pct == 0 || pct == 100))
        ui.batt_pct = (int8_t)pct;
    if (chg == 2 && ui.batt_chg != 2) {  /* plugged in: the grid comes back */
        ui.pmsg = 2;
        ui.pmsg_at = now;
    }
    ui.batt_chg = (int8_t)chg;
    if (lvl != ui.batt_lvl)
        ui.head_redraw = 1;
    ui.batt_lvl = (int8_t)lvl;
    low = lvl >= 0 && lvl < 4 && chg != 2 && ui.batt_pct >= 0 && ui.batt_pct < 15;
    if (low && (!ui.grid_low || now - ui.pmsg_at > 60000u)) {   /* failing: said now, and every minute */
        ui.pmsg = 1;
        ui.pmsg_at = now;
    }
    ui.grid_low = (uint8_t)low;
}

/* the cell, 20 x 9 at x, y: three segments, cyan; amber at 1 bar, red and flickering nearly empty; green charging
 * (the segments filling, over and over); on USB without a cell: green and full, a spark beside it */
static void draw_cell(int32_t x, int32_t y, uint32_t now)
{
    int lvl = ui.batt_lvl, pct = ui.batt_pct, chg = ui.batt_chg == 2, usb = lvl >= 4 && !chg, n, i;
    uint16_t col;
    if (lvl < 0)
        return;                          /* (not read: nothing) */
    n = usb ? 3 : chg ? (int)((now / 400u) % 4u) : pct < 0 ? lvl : (pct + 32) / 33;
    if (n > 3)
        n = 3;
    col = (chg || usb) ? RGB(120, 255, 160) : pct >= 40 ? C_CYAN : pct >= 15 ? C_AMBER : RGB(255, 60, 60);
    if (!chg && !usb && pct < 15 && ((now / 300u) & 1u))
        col = RGB(110, 30, 30);          /* flickering */
    bloom((float)x + 9.0f, (float)y + 4.5f, 12.0f, c3(col), 0.18f);
    cv_rect(x, y, 18, 1, col);
    cv_rect(x, y + 8, 18, 1, col);
    cv_rect(x, y, 1, 9, col);
    cv_rect(x + 17, y, 1, 9, col);
    cv_rect(x + 18, y + 2, 2, 5, col);
    for (i = 0; i < 3; i++)
        cv_rect(x + 2 + i * 5, y + 2, 4, 5, i < n ? col : RGB(40, 40, 55));
    if (usb) {                           /* the grid's spark */
        aa_line((float)x - 3.0f, (float)y, (float)x - 5.0f, (float)y + 4.5f, c3(col), 1.0f);
        aa_line((float)x - 5.0f, (float)y + 4.5f, (float)x - 2.0f, (float)y + 4.5f, c3(col), 1.0f);
        aa_line((float)x - 2.0f, (float)y + 4.5f, (float)x - 4.0f, (float)y + 9.0f, c3(col), 1.0f);
    }
}

/* ------------------------------------------------------------- the notes' sign --- */
/* what sounds: the keys' notes (held or staying) and the cues', lowest first, each name once */
static uint32_t sounding_pitches(uint8_t *p, uint32_t max)
{
    uint32_t n = 0, k, i, j;
    for (k = 0; k < NKEYS && n < max; k++)
        if (ui.sounding >> k & 1u)
            p[n++] = (uint8_t)clamp((int32_t)(ui.kp[k] + 0.5f), 0, 127);
    for (i = 0; i < ui.cue_pn && n < max; i++)
        p[n++] = ui.cue_pp[i];
    for (i = 1; i < n; i++)              /* low to high */
        for (j = i; j > 0 && p[j - 1] > p[j]; j--) {
            uint8_t t = p[j];
            p[j] = p[j - 1];
            p[j - 1] = t;
        }
    return n;
}

/* the chord those notes make: its name ("Am", "Cmaj7", "Dsus4/A"), empty when they make none we name */
static void chord_name(const uint8_t *p, uint32_t n, char *out)
{
    static const struct { uint16_t mask; const char *suf; } CH[] = {
        {0x091, ""}, {0x089, "m"}, {0x049, "dim"}, {0x111, "aug"}, {0x085, "sus2"}, {0x0A1, "sus4"},
        {0x491, "7"}, {0x891, "maj7"}, {0x489, "m7"}, {0x449, "m7b5"}, {0x291, "6"}, {0x289, "m6"},
        {0x095, "add9"}, {0x08D, "madd9"}, {0x081, "5"}, {0x4A1, "7sus4"}, {0x495, "9"}, {0x48D, "m9"},
    };
    uint32_t set_ = 0, i, r, c;
    out[0] = 0;
    for (i = 0; i < n; i++)
        set_ |= 1u << (p[i] % 12u);
    if (n == 0 || !(set_ & (set_ - 1u)))
        return;                          /* one note: no chord */
    for (c = 0; c < sizeof CH / sizeof CH[0]; c++)
        for (r = 0; r < 12u; r++) {
            uint32_t rot = ((set_ >> r) | (set_ << (12u - r))) & 0xFFFu;
            if (rot == CH[c].mask) {
                text_cat(out, NOTE_NAME[r]);
                text_cat(out, CH[c].suf);
                if (p[0] % 12u != r) {   /* another note in the bass */
                    text_cat(out, "/");
                    text_cat(out, NOTE_NAME[p[0] % 12u]);
                }
                return;
            }
        }
}

/* the sign: the notes in magenta neon, the chord in cyan, the exact notes small; bottom left of the film */
static void note_sign(void)
{
    uint8_t p[12];
    uint32_t n = sounding_pitches(p, 12), i, shown = 0, seen = 0;
    char names[40], chord[16], exact[40];
    int32_t w;
    if (!n)
        return;
    names[0] = exact[0] = 0;
    for (i = 0; i < n; i++) {
        uint32_t pc = p[i] % 12u;
        char nt[6];
        if (shown < 5u && !(seen >> pc & 1u)) {   /* each name once (no libc on the device: a bit a name) */
            seen |= 1u << pc;
            if (names[0])
                text_cat(names, " ");
            text_cat(names, NOTE_NAME[pc]);
            shown++;
        }
        if (i < 4u) {
            note_text(p[i], nt);
            if (exact[0])
                text_cat(exact, " ");
            text_cat(exact, nt);
        } else if (i == 4u)
            text_cat(exact, " +");
    }
    chord_name(p, n, chord);
    w = text_w(&FONT_B, names);
    {
        int32_t w2 = text_w(&FONT_B, chord) + (chord[0] ? 8 : 0) + text_w(&FONT_XS, exact);
        if (w2 > w)
            w = w2;
    }
    w += 14;
    cv_rect(4, 77, w, 38, RGB(10, 4, 16));
    cv_rect(4, 77, w, 1, RGB(90, 30, 90));
    cv_rect(4, 114, w, 1, RGB(90, 30, 90));
    cv_rect(4, 77, 1, 38, RGB(90, 30, 90));
    cv_rect(3 + w, 77, 1, 38, RGB(90, 30, 90));
    bloom(24.0f, 88.0f, 22.0f, c3(C_MAG), 0.10f);
    text_glow(11, 79, &FONT_B, names, C_MAG, RGB(110, 20, 70));
    if (chord[0]) {
        text_glow(11, 96, &FONT_B, chord, C_CYAN, RGB(10, 70, 100));
        cv_text(19 + text_w(&FONT_B, chord), 99, &FONT_XS, exact, RGB(150, 140, 170));
    } else
        cv_text(11, 99, &FONT_XS, exact, RGB(150, 140, 170));
}

/* over the film: the notes' sign, the power line, the frame (dark corners, neon edges) */
static void film_overlays(void)
{
    uint32_t now = plat_ms(), x;
    int32_t y;
    note_sign();
    if (ui.pmsg && now - ui.pmsg_at < 7000u && film.frame - film.cut_frame > 80u) {
        const char *m = ui.pmsg == 1 ? "> GRID FAILING // CELL LOW" : "> CELL CHARGING // GRID LINKED";
        uint32_t n = (now - ui.pmsg_at) / 40u, k;
        char t[40];
        for (k = 0; k < 39u && m[k] && k < n; k++)
            t[k] = m[k];
        t[k] = 0;
        if (k) {
            cv_rect(3, 19, text_w(&FONT_XS, t) + 12, 14, ui.pmsg == 1 ? RGB(22, 4, 6) : RGB(4, 16, 10));
            text_glow(9, 20, &FONT_XS, t, ui.pmsg == 1 ? C_AMBER : RGB(120, 255, 160),
                      ui.pmsg == 1 ? RGB(90, 30, 10) : RGB(10, 70, 40));
        }
    }
    for (y = 0; y < 120; y++) {          /* the corners darker: an old screen's glass */
        int32_t e = y < 10 ? 10 - y : y > 109 ? y - 109 : 0;
        for (x = 0; x < 7u; x++) {
            float a = (float)(7u - x) * 0.07f + (float)e * 0.04f;
            px_blend((int32_t)x, y, rgb3(0, 0, 0), a > 0.6f ? 0.6f : a);
            px_blend(239 - (int32_t)x, y, rgb3(0, 0, 0), a > 0.6f ? 0.6f : a);
        }
    }
}

/* ------------------------------------------------------------------ the head --- */
static void head_chip(int32_t x, const char *s, int on)
{
    uint16_t c = on ? C_AMBER : RGB(70, 60, 80);
    cv_rect(x + 1, 6, 21, 12, on ? RGB(40, 24, 8) : RGB(12, 10, 18));
    cv_rect(x + 1, 6, 21, 1, c);
    cv_rect(x + 1, 17, 21, 1, c);
    cv_rect(x, 7, 1, 10, c);
    cv_rect(x + 22, 7, 1, 10, c);
    cv_text(x + 3, 6, &FONT_XS, s, c);
}

static void draw_head(void)
{
    char t[8];
    int lit = !(film.flicker && (film.frame & 4u));
    int32_t y;
    cv_begin(240, 24, C_BLACK);
    for (y = 0; y < 24; y++)             /* dark glass */
        cv_rect(0, y, 240, 1, RGB(6 + y / 2, 4 + y / 5, 16 + (y * 7) / 10));
    bloom(40.0f, 12.0f, 38.0f, c3(C_CYAN), 0.07f);
    text_glow(7, 4, &FONT_B, "NET", C_CYAN, RGB(10, 60, 110));
    if (lit)
        text_glow(7 + text_w(&FONT_B, "NET"), 4, &FONT_B, "WATCH", C_CYAN, RGB(10, 60, 110));
    else
        cv_text(7 + text_w(&FONT_B, "NET"), 4, &FONT_B, "WATCH", RGB(30, 50, 70));
    head_chip(100, "DRN", ui.drone);
    head_chip(126, "LOW", ui.lowhold);
    head_chip(152, "EPC", set.epic);
    signed_text(set.octave, t);
    cv_text(180, 6, &FONT_XS, t, RGB(150, 150, 170));
    draw_cell(212, 7, plat_ms());
    cv_rect(0, 23, 240, 1, RGB(70, 20, 70));
    cv_rect(0, 23, 60, 1, C_CYAN);
    cv_blit(0, 0);
}

/* ------------------------------------------------------------------ the panel --- */
/* a knob: a ring (270 degrees), lit to its value, cyan on a sweetspot, magenta between; its name, its value beside */
static void dial(int32_t i, float frac, int on, int hot, const char *name, const char *val, const macro_t *mc)
{
    float cx = 14.0f + (float)i * 60.0f, cy = 36.0f, a0 = -135.0f, a1 = 135.0f, av = a0 + (a1 - a0) * frac;
    uint16_t c = on ? C_CYAN : C_MAG;
    uint32_t z;
    ring_arc(cx, cy, 8.5f, 3.0f, a0, a1, rgb3(45, 30, 60), 1.0f, 0.0f);
    if (frac > 0.005f)
        ring_arc(cx, cy, 8.5f, 3.0f, a0, av, c3(c), 1.0f, hot ? 3.0f : 2.0f);
    if (mc)
        for (z = 0; z < mc->nzones; z++) {   /* the sweetspots: points outside the ring */
            float an = (a0 + (a1 - a0) * (float)mc->centre[z] / 127.0f) * 0.017453f;
            px_blend((int32_t)(cx + 13.0f * fm_sin_turns(an / FM_TWO_PI)),
                     (int32_t)(cy - 13.0f * fm_sin_turns(0.25f - an / FM_TWO_PI)), c3(RGB(140, 120, 160)), 1.0f);
        }
    cv_text((int32_t)cx + 13, 22, &FONT_XS, name, hot ? C_WHITE : RGB(150, 140, 170));
    cv_text((int32_t)cx + 13, 34, &FONT_XS, val, on ? C_CYAN : hot ? C_WHITE : C_AMBER);
}

/* the keyboard: the FM-1's 27 keys small; what sounds lit cyan, the low split amber, with FOLLOW the scale marked
 * (amber points, the root's magenta) and on a key that plays another note than its own, that note written on it */
#define KB_Y 57
static void draw_keyboard(void)
{
    static const uint8_t WKK[16] = PLAT_WHITE_KEYS, BKK[11] = PLAT_BLACK_KEYS;
    uint32_t i, roots, marks, on = ui.sounding | ui.keys, left = side_mask(SIDE_L);
    int white_mode = split_on() && set.follow == FOLLOW_WHITE;
    scale_marks(&roots, &marks);
    for (i = 0; i < 16u; i++) {
        uint32_t k = WKK[i];
        int32_t x = (int32_t)i * 15;
        uint16_t c = (left >> k & 1u) ? RGB(44, 30, 16) : RGB(26, 22, 34);
        if (on >> k & 1u)
            c = RGB(30, 150, 170);
        cv_rect(x + 1, KB_Y, 13, 38, c);
        cv_rect(x, KB_Y, 1, 38, RGB(60, 50, 74));
        if (on >> k & 1u)
            bloom((float)x + 7.5f, (float)KB_Y + 26.0f, 10.0f, c3(C_CYAN), 0.18f);
        if (roots >> k & 1u)
            cv_rect(x + 5, KB_Y + 33, 5, 3, C_MAG);
        else if (marks >> k & 1u)
            cv_rect(x + 6, KB_Y + 34, 3, 2, C_AMBER);
        if (follows(k) && (on >> k & 1u) && ui.kp[k] != (float)(53 + (int32_t)k + 12 * set.octave)) {
            const char *nm = NOTE_NAME[((int32_t)(ui.kp[k] + 0.5f)) % 12];
            cv_text(x + 8 - text_w(&FONT_XS, nm) / 2, KB_Y + 18, &FONT_XS, nm, RGB(4, 20, 26));
        }
    }
    cv_rect(239, KB_Y, 1, 38, RGB(60, 50, 74));
    for (i = 0; i < 11u; i++) {
        uint32_t k = BKK[i], w = 0, j;
        int32_t x;
        uint16_t c = (left >> k & 1u) ? RGB(30, 18, 8) : RGB(8, 6, 12);
        for (j = 0; j < 16u; j++)
            if (WKK[j] < k)
                w = j;
        x = (int32_t)(w + 1u) * 15 - 4;
        if (white_mode && k >= set.split_key)
            c = RGB(14, 12, 18);         /* resting in WHITE */
        if (on >> k & 1u)
            c = RGB(30, 150, 170);
        cv_rect(x, KB_Y, 9, 22, c);
        cv_rect(x, KB_Y + 21, 9, 1, RGB(60, 50, 74));
        if ((marks >> k & 1u) && !white_mode)
            cv_rect(x + 3, KB_Y + 16, 3, 2, C_AMBER);
        if (roots >> k & 1u)
            cv_rect(x + 2, KB_Y + 15, 5, 3, C_MAG);
        if (follows(k) && (on >> k & 1u) && ui.kp[k] != (float)(53 + (int32_t)k + 12 * set.octave)) {
            const char *nm = NOTE_NAME[((int32_t)(ui.kp[k] + 0.5f)) % 12];
            cv_text(x + 5 - text_w(&FONT_XS, nm) / 2, KB_Y + 3, &FONT_XS, nm, RGB(4, 20, 26));
        }
    }
}

static void draw_cues(void)              /* the CUES page: the eight cues, big, where the keyboard was */
{
    uint32_t c;
    char n[4];
    for (c = 0; c < NCUE; c++) {
        int32_t x = 3 + (int32_t)c * 29;
        uint16_t col = ui.cue_cur == c + 1u ? C_CYAN : set.cue_n[c] ? C_AMBER : RGB(40, 30, 50);
        if (ui.cue_sel == c + 1u)
            cv_rect(x - 1, KB_Y + 3, 28, 34, C_WHITE);
        cv_rect(x, KB_Y + 4, 26, 32, col);
        cv_rect(x + 1, KB_Y + 5, 24, 30, RGB(8, 6, 14));
        if (ui.cue_cur == c + 1u)
            bloom((float)x + 13.0f, (float)KB_Y + 20.0f, 16.0f, c3(C_CYAN), 0.2f);
        n[0] = (char)('1' + c);
        n[1] = 0;
        cv_text(x + 9, KB_Y + 8, &FONT_B, n, col);
        if (set.cue_n[c])
            cv_rect(x + 13 - (int32_t)set.cue_n[c] * 2, KB_Y + 28, (int32_t)set.cue_n[c] * 4, 3, col);
    }
}

static void draw_panel(void)
{
    uint32_t now = plat_ms(), i;
    int32_t y;
    char t[40];
    static const char *const MODE[NPAGE] = {"MAIN", "SPLIT", "PRESS", "GLIDE", "WORLD", "CUES"};
    cv_begin(240, 96, C_BLACK);
    for (y = 0; y < 96; y++)
        cv_rect(0, y, 240, 1, RGB(4 + y / 16, 3, 10 + y / 12));
    cv_rect(0, 0, 240, 1, RGB(70, 20, 70));
    cv_rect(180, 0, 60, 1, C_CYAN);
    if (now < ui.msg_until) {
        int32_t x = cv_text(6, 4, &FONT_B, ui.msg[0], C_WHITE);
        text_glow(x + 8, 4, &FONT_B, ui.msg[1], C_CYAN, RGB(10, 60, 100));
    } else {
        t[0] = '0' + (char)((set.preset + 1) / 10);
        t[1] = (char)('0' + (set.preset + 1) % 10);
        t[2] = 0;
        cv_rect(5, 4, 21, 15, C_MAG);
        cv_text(9, 5, &FONT_XS, t, RGB(20, 0, 15));
        text_glow(31, 3, &FONT_B, PR.name, C_AMBER, RGB(90, 40, 10));
        cv_text(234 - text_w(&FONT_XS, MODE[ui.page]), 5, &FONT_XS, MODE[ui.page], RGB(110, 90, 130));
    }
    if (ui.page == PG_MAIN && now < ui.zone_until && ui.zone_k >= 0) {   /* a sweetspot reached: its name, big */
        const macro_t *mc = &MACROS[ui.zone_k];
        cv_text(6, 30, &FONT_XS, mc->name, RGB(140, 140, 160));
        text_glow(120 - text_w(&FONT_M, mc->zone[ui.zone_z]) / 2, 25, &FONT_M, mc->zone[ui.zone_z], C_CYAN, RGB(10, 60, 100));
    } else
        for (i = 0; i < 4u; i++) {
            int hot = ui.knob_at[i] && now - ui.knob_at[i] < 600u;
            if (ui.page == PG_MAIN) {
                const macro_t *mc = &MACROS[i];
                int32_t v = KM[i];
                int_text(v, t);
                dial((int32_t)i, (float)v / 127.0f, zone_at(mc, v) >= 0, hot, mc->name, t, mc);
            } else {
                int32_t lo, hi, v = pk_get(ui.page, (int)i);
                char nm[12];
                uint32_t j;
                pk_range(ui.page, (int)i, &lo, &hi);
                pk_text(ui.page, (int)i, t);
                t[7] = 0;                /* (what fits beside the ring) */
                for (j = 0; j < 7u && PK_NAME[ui.page - 1][i][j]; j++)
                    nm[j] = PK_NAME[ui.page - 1][i][j];
                nm[j] = 0;
                dial((int32_t)i, (float)(v - lo) / (float)(hi - lo > 0 ? hi - lo : 1), hot, hot, nm, t, 0);
            }
        }
    if (ui.page == PG_CUES)
        draw_cues();
    else
        draw_keyboard();
    cv_blit(0, 144);
}

/* the controls, drawn: the FM-1 as a plan, every control named with what it does here, what is on lit */
static void sheet_btn(int32_t x, int32_t y, const char *name, const char *does, int on)
{
    uint16_t c = on ? C_CYAN : RGB(90, 70, 110);
    cv_rect(x, y, 56, 26, c);
    cv_rect(x + 1, y + 1, 54, 24, on ? RGB(10, 40, 50) : RGB(12, 8, 18));
    ctext(x + 28, y + 1, &FONT_XS, name, on ? C_WHITE : RGB(150, 140, 170));
    ctext(x + 28, y + 13, &FONT_XS, does, on ? C_CYAN : C_AMBER);
}

static void draw_sheet(void)
{
    static const char *const KN[NPAGE][4] = {
        {"SWELL", "DRIFT", "SPACE", "RAIN"},  {"SPLIT", "POINT", "SCALE", "FOLLOW"}, {"PRESS", "AMOUNT", "TONE", "VIB"},
        {"LO GLIDE", "LO MODE", "GLIDE", "MODE"}, {"CITY", "STORY", "LOGS", "TIME"},   {"CUE", "FADE", "HOLD", "AUTO"},
    };
    uint32_t i;
    cv_begin(240, 120, C_BLACK);
    cv_text(4, 2, &FONT_B, "// CONTROLS", C_MAG);
    cv_text(158, 6, &FONT_XS, "BUTTON: BACK", RGB(110, 100, 130));
    for (i = 0; i < 3u; i++) {           /* the three encoders */
        static const char *const EN[3] = {"SELECT", "ALGO", "PRESET"}, *const ED[3] = {"TONE", "VIBRATO", "PRESET"};
        int32_t x = 4 + (int32_t)i * 79;
        cv_rect(x, 21, 8, 8, RGB(70, 70, 90));
        cv_text(x + 11, 19, &FONT_XS, EN[i], RGB(150, 140, 170));
        cv_text(x + 11, 30, &FONT_XS, ED[i], C_AMBER);
    }
    for (i = 0; i < 4u; i++) {           /* the four knobs, as this page has them */
        char d[3] = {'K', (char)('1' + i), 0};
        int32_t x = 4 + (int32_t)i * 59;
        cv_rect(x, 46, 8, 8, C_MAG);
        cv_text(x + 11, 44, &FONT_XS, d, RGB(150, 140, 170));
        cv_text(x + 11, 54, &FONT_XS, KN[ui.page][i], C_CYAN);
    }
    cv_rect(0, 66, 240, 1, RGB(60, 20, 60));
    sheet_btn(4, 68, "FX", "WORLD", ui.page == PG_WORLD);
    sheet_btn(62, 68, "SEL", "SPLIT", ui.page == PG_SPLIT);
    sheet_btn(120, 68, "ENV", "CUES", ui.page == PG_CUES);
    sheet_btn(178, 68, "EDIT", "GLIDE", ui.page == PG_GLIDE);
    sheet_btn(4, 94, "GLO", "PRESSURE", ui.page == PG_PRESS);
    sheet_btn(62, 94, "HOME", "MAIN", ui.page == PG_MAIN);
    sheet_btn(120, 94, "SAVE", "KEEP CUE", 0);
    sheet_btn(178, 94, "LFO", "SOON", 0);
    cv_blit(0, 24);
    cv_begin(240, 96, C_BLACK);
    sheet_btn(4, 2, "PLAY", "DRONE", ui.drone);
    sheet_btn(62, 2, "SEQ", "LOW HOLD", ui.lowhold);
    sheet_btn(120, 2, "ARP", "EPIC", set.epic);
    sheet_btn(178, 2, "REC", "FLOWS", ui.net_info);
    sheet_btn(4, 30, "OCT-/+", "OCTAVE", set.octave != 0);
    sheet_btn(62, 30, "REC 1s", "ALL OFF", 0);
    sheet_btn(120, 30, "HOME 1s", "RESET", 0);
    sheet_btn(178, 30, "HOME 2x", "THIS", 1);
    for (i = 0; i < NKEYS; i++) {        /* the keys: the low split, the scale */
        int32_t x = 4 + (int32_t)i * 8;
        uint16_t c = (side_mask(SIDE_L) >> i & 1u) ? C_AMBER : RGB(70, 70, 90);
        if (ui.sounding >> i & 1u)
            c = C_CYAN;
        cv_rect(x, 64, 7, 22, is_white(i) ? c : mix565(c, C_BLACK, 120));
    }
    cv_text(4, 86, &FONT_XS, split_on() ? "LOW SPLIT" : "KEYS", C_AMBER);
    {
        char t[40], n[8];
        t[0] = 0;
        text_cat(t, "CPU ");
        int_text((int32_t)plat_cpu_pct(), n);
        text_cat(t, n);
        text_cat(t, "% XR ");
        int_text((int32_t)plat_xruns(), n);
        text_cat(t, n);
        if (ui.batt_pct >= 0) {
            text_cat(t, " CELL ");
            int_text(ui.batt_pct, n);
            text_cat(t, n);
            text_cat(t, "%");
        }
        cv_text(236 - text_w(&FONT_XS, t), 86, &FONT_XS, t, RGB(40, 140, 150));
    }
    cv_blit(0, 144);
}

/* the intro, 4 s: a terminal boots; the city rises out of the dark in the rain, searchlights sweep, a car crosses;
 * the title buzzes on letter by letter like neon tubes, rain in Japanese beside it; lightning; the name. Drawn in two
 * bands (the canvas holds 144 rows), each from the same picture in screen rows. */
#define INTRO_MS 4200u
static const char *const BOOT[4] = {"> POWER .......... OK", "> CITY GRID ...... ONLINE", "> WEATHER ........ RAIN",
                                    "> LINK ........... NETWATCH"};

static void intro_band(int32_t y0, int32_t h, uint32_t ms)
{
    uint32_t i, glow = ms < 600u ? 0u : ms > 1800u ? 256u : (ms - 600u) * 256u / 1200u;
    int32_t y, rise = ms < 500u ? 0 : ms > 1700u ? 100 : (int32_t)((ms - 500u) / 12u);
    uint16_t sky0 = mix565(C_BLACK, RGB(6, 4, 22), glow), sky1 = mix565(C_BLACK, RGB(150, 64, 36), glow);
    int flash = ms >= 3000u && ms < 3120u;
    cv_begin(240, (uint32_t)h, C_BLACK);
    for (y = 0; y < h; y++) {            /* the sky, the smog lit from below */
        int32_t sy = y0 + y;
        uint32_t t = sy < 200 ? (uint32_t)(sy * sy) * 256u / 40000u : 256u;
        uint16_t c = mix565(sky0, sky1, t);
        if (flash)
            c = mix565(c, RGB(200, 190, 240), 150);
        cv_rect(0, y, 240, 1, c);
    }
    if (ms > 900u)                       /* searchlights */
        for (i = 0; i < 2u; i++) {
            int32_t bx = 60 + (int32_t)i * 120, dx = (int32_t)(90.0f * fm_sin_turns((float)ms * 0.00012f + (float)i * 0.4f));
            uint16_t c = mix565(C_BLACK, RGB(50, 50, 80), glow);
            cv_line(bx, 240 - y0, bx + dx, 60 - y0, c);
            cv_line(bx + 1, 240 - y0, bx + dx + 4, 60 - y0, c);
        }
    for (i = 0; i < 60u; i++) {          /* the far towers, rising */
        uint32_t q = hsh(i, 777u);
        int32_t th = (int32_t)(20u + q % 60u) * rise / 100, x = (int32_t)i * 4;
        cv_rect(x, 240 - th - y0, 4, th, RGB(22, 16, 42));
        if (th > 10 && (q & 3u) == 0u && ms > 1500u)
            cv_rect(x + 1, 240 - th + 4 + (int32_t)((q >> 4) & 15u) - y0, 1, 1, RGB(140, 90, 50));
    }
    for (i = 0; i < 9u; i++) {           /* the near towers, rising later, their windows coming on */
        uint32_t q = hsh(i, 991u);
        int32_t w = 18 + (int32_t)(q % 14u), th = (int32_t)(50u + (q >> 5) % 70u) * (rise > 30 ? rise - 30 : 0) / 70,
                x = (int32_t)i * 27 - 4 + (int32_t)(q % 7u), wy, wx;
        cv_rect(x, 240 - th - y0, w, th, RGB(10, 10, 24));
        for (wy = 240 - th + 5; wy < 236; wy += 7)
            for (wx = x + 3; wx < x + w - 3; wx += 5)
                if (hsh(q, (uint32_t)(wy * 7 + wx)) % 5u == 0u && ms > 1900u + (uint32_t)(240 - wy) * 6u)
                    cv_rect(wx, wy - y0, 2, 2, RGB(255, 190, 90));
        if ((q >> 9) & 1u)
            cv_rect(x, 240 - th - y0, 1, th, (q >> 10) & 1u ? C_CYAN : C_MAG);
    }
    if (ms > 1300u && ms < 3600u) {      /* a car crossing */
        int32_t cx = (int32_t)((ms - 1300u) / 9u) - 10, cy = 132 - y0;
        for (i = 1; i < 7u; i++)
            cv_rect(cx - (int32_t)i * 4, cy + 1, 3, 1, mix565(C_BLACK, C_CYAN, 220u - i * 30u));
        cv_rect(cx - 3, cy, 7, 3, RGB(60, 60, 80));
        cv_rect(cx + 4, cy + 1, 2, 1, RGB(255, 255, 230));
    }
    if (ms > 700u)                       /* rain */
        for (i = 0; i < 70u; i++) {
            uint32_t q = hsh(i, 4242u);
            int32_t x = (int32_t)(q % 250u), sp = 5 + (int32_t)((q >> 8) % 4u),
                    yy = (int32_t)((q >> 12) % 240u + ms / 33u * (uint32_t)sp) % 260 - 10;
            x -= yy / 7;
            cv_line(x, yy - y0, x - 1, yy + 6 - y0, mix565(C_BLACK, C_RAIN, glow));
        }
    if (flash && y0 == 0) {              /* the bolt */
        int32_t bx = 186, by;
        for (by = 0; by < 120; by += 12) {
            int32_t nx = bx + (int32_t)(hsh((uint32_t)by, 5u) % 13u) - 6;
            cv_line(bx, by, nx, by + 12, RGB(240, 235, 255));
            bx = nx;
        }
    }
    if (y0 == 0) {
        /* the terminal booting */
        for (i = 0; i < 4u; i++) {
            uint32_t t0 = 80u + i * 260u, n;
            char t[32];
            uint32_t k;
            if (ms < t0)
                break;
            n = (ms - t0) / 14u;
            for (k = 0; k < 31u && BOOT[i][k] && k < n; k++)
                t[k] = BOOT[i][k];
            t[k] = 0;
            cv_text(4, 4 + (int32_t)i * 12, &FONT_XS, t,
                    ms > 1700u ? mix565(RGB(40, 140, 150), C_BLACK, (ms - 1700u) / 4u > 230u ? 230u : (ms - 1700u) / 4u)
                               : RGB(60, 210, 220));
        }
        /* the title: each letter buzzes on, then holds */
        if (ms > 1700u) {
            static const char *const T = "NETWATCH";
            const felucca_font_t *f = &APP_BIG_FONT;
            int32_t x = 120 - text_w(f, T) / 2;
            for (i = 0; T[i]; i++) {
                char c[2] = {T[i], 0};
                uint32_t on = 1700u + i * 110u, lit;
                lit = ms > on + 260u || (ms > on && ((ms / 40u + i * 7u) * 2654435761u >> 30) > 0u);
                if (ms > 3000u && ms < 3080u && i == 4u)
                    lit = 0;             /* one tube stutters in the lightning */
                if (lit) {
                    cv_text(x + 2, 72, f, c, RGB(120, 20, 90));
                    cv_text(x - 1, 70, f, c, RGB(20, 90, 120));
                    cv_text(x, 70, f, c, C_CYAN);
                } else if (ms > on)
                    cv_text(x, 70, f, c, RGB(30, 40, 60));
                x += text_w(f, c);
            }
            if (ms > 1700u && ms < 2400u) {   /* a scan passing over it */
                int32_t sy = 60 + (int32_t)((ms - 1700u) / 14u);
                cv_rect(0, sy, 240, 1, mix565(C_CYAN, C_BLACK, 120));
            }
        }
        if (ms > 2500u)                  /* the sign: rain */
            draw_kanji(200, 20, 2, ((ms / 60u) % 9u == 0u && ms < 3300u) ? RGB(80, 20, 60) : C_MAG);
        if (ms > 3150u) {
            const char *by = "by swtdr34mz";
            uint32_t n = (ms - 3150u) / 40u, k;
            char t[16];
            for (k = 0; k < 15u && by[k] && k < n; k++)
                t[k] = by[k];
            t[k] = 0;
            cv_text(120 - text_w(&FONT_XS, by) / 2, 108, &FONT_XS, t, RGB(170, 170, 190));
        }
    }
    for (y = (int32_t)((ms / 40u) & 3u); y < h; y += 4)   /* scanlines */
        px_dim_row(y);
    cv_blit(0, (uint32_t)y0);
}

static void ipv4_text(uint32_t ip, char *s)
{
    char octet[4];
    uint32_t i;
    s[0] = 0;
    for (i = 0; i < 4; i++) {
        int_text((int32_t)(ip >> (24u - 8u * i) & 255u), octet);
        if (i)
            text_cat(s, ".");
        text_cat(s, octet);
    }
}

static uint16_t ipv6_word(const uint8_t *ip, uint8_t index)
{
    return (uint16_t)((uint16_t)ip[2u * index] << 8 | ip[2u * index + 1u]);
}

static void ipv6_text(const uint8_t *ip, char *s)
{
    static const char hex[] = "0123456789ABCDEF";
    uint8_t i = 0, best = 8, longest = 0;
    s[0] = 0;
    while (i < 8u) {
        uint8_t start;
        if (ipv6_word(ip, i)) {
            i++;
            continue;
        }
        start = i;
        while (i < 8u && !ipv6_word(ip, i))
            i++;
        if (i - start > longest) {
            best = start;
            longest = (uint8_t)(i - start);
        }
    }
    for (i = 0; i < 8u; i++) {
        char word[5];
        uint8_t first = 0, n = 0;
        uint16_t value = ipv6_word(ip, i);
        if (i == best) {
            text_cat(s, "::");
            i = (uint8_t)(i + longest - 1u);
            continue;
        }
        if (i && i != best + longest)
            text_cat(s, ":");
        while (first < 3u && !(value & (uint16_t)(0xF000u >> (4u * first))))
            first++;
        while (first < 4u)
            word[n++] = hex[value >> (4u * (3u - first++)) & 15u];
        word[n] = 0;
        text_cat(s, word);
    }
}

static void peer_text(const rec_flow_t *f, char *s)
{
    if (f->ip_version != 6u) {
        ipv4_text(f->peer, s);
        return;
    }
    ipv6_text(f->peer_ipv6, s);
    if (text_w(&FONT_S, s) > 144) {
        char last[5];
        uint8_t i, start = 0, n = 0;
        for (i = 0; s[i]; i++) {
            if (s[i] == ':')
                start = (uint8_t)(i + 1u);
        }
        while (n < 4u && s[start + n]) {
            last[n] = s[start + n];
            n++;
        }
        last[n] = 0;
        for (i = 0; i < 4u && s[i] != ':'; i++)
            ;
        s[i] = 0;
        text_cat(s, ":...:");
        text_cat(s, last);
    }
}

static void draw_network(void)
{
    uint32_t i, view = rec_flows.top;
    char text[48], num[24];
    cv_begin(240, 144, C_BLACK);
    cv_rect(3, 3, 234, 18, RGB(4, 4, 12));
    cv_rect(3, 3, 2, 18, C_MAG);
    cv_text(9, 4, &FONT_S, "REC / FLOWS", C_CYAN);
    cv_text(232 - text_w(&FONT_T, "REC:BACK"), 7, &FONT_T, "REC:BACK", RGB(150, 140, 170));
    cv_text(7, 25, &FONT_T, "#", RGB(150, 140, 170));
    cv_text(23, 25, &FONT_T, "D", RGB(150, 140, 170));
    cv_text(35, 25, &FONT_T, "PEER", RGB(150, 140, 170));
    cv_text(231 - text_w(&FONT_T, "HITS"), 25, &FONT_T, "HITS", RGB(150, 140, 170));
    cv_rect(5, 36, 229, 1, RGB(50, 20, 65));
    for (i = 0; i < REC_VISIBLE && view + i < rec_flows.count; i++) {
        const rec_flow_t *f = &rec_flows.rows[view + i];
        int32_t y = 41 + (int32_t)i * 17;
        uint16_t color = view + i == rec_flows.selected ? C_WHITE : i & 1u ? RGB(170, 185, 205) : C_CYAN;
        if (view + i == rec_flows.selected)
            cv_rect(4, y - 2, 231, 18, RGB(12, 32, 45));
        int_text((int32_t)view + (int32_t)i + 1, num);
        cv_text(7, y, &FONT_T, num, RGB(150, 140, 170));
        static const char directions[] = "LOIX";
        text[0] = directions[f->direction];
        text[1] = 0;
        cv_text(23, y, &FONT_S, text, color);
        peer_text(f, text);
        cv_text(35, y, &FONT_S, text, color);
        uint32_text(f->hits, num);
        cv_text(231 - text_w(&FONT_S, num), y, &FONT_S, num, color);
    }
    if (!rec_flows.count)
        cv_text(9, 58, &FONT_S, "WAIT FOR NETFLOW V5 / V9", RGB(150, 140, 170));
    if (rec_flows.count > REC_VISIBLE) {
        int32_t h = 100, top = (int32_t)(h * rec_flows.top / rec_flows.count);
        int32_t size = h * REC_VISIBLE / (int32_t)rec_flows.count;
        if (size < 3)
            size = 3;
        cv_rect(237, 38, 2, h, RGB(50, 20, 65));
        cv_rect(237, 38 + top, 2, size, C_MAG);
    }
    cv_blit(0, 0);
    cv_begin(240, 32, C_BLACK);
    if (rec_flows.count) {
        const rec_flow_t *f = &rec_flows.rows[rec_flows.selected];
        char flags[3], direction[2];
        static const char hex[] = "0123456789ABCDEF";
        text[0] = 0;
        text_cat(text, rec_service(f));
        text_cat(text, " D");
        direction[0] = "LOIX"[f->direction];
        direction[1] = 0;
        text_cat(text, direction);
        text_cat(text, ":");
        int_text(f->peer_port, num);
        text_cat(text, num);
        cv_text(7, 2, &FONT_S, text, C_AMBER);
        uint32_text(f->bytes, num);
        text_cat(num, " B");
        cv_text(231 - text_w(&FONT_T, num), 4, &FONT_T, num, C_CYAN);
        flags[0] = hex[f->tcp_flags >> 4];
        flags[1] = hex[f->tcp_flags & 15u];
        flags[2] = 0;
        text[0] = 0;
        text_cat(text, "FLAGS ");
        text_cat(text, flags);
        text_cat(text, " / ");
        int_text(f->protocol, num);
        text_cat(text, num);
        cv_text(7, 20, &FONT_S, text, RGB(170, 185, 205));
        uint32_text(f->packets, num);
        text_cat(num, " P");
        cv_text(231 - text_w(&FONT_T, num), 22, &FONT_T, num, C_CYAN);
    }
    cv_blit(0, 144);
}

static void draw_intro(uint32_t ms)
{
    intro_band(0, 144, ms);
    intro_band(144, 96, ms);
}

/* ------------------------------------------------------------- the contract --- */
void app_init(void)
{
    eng_init();
    plat_cpu2_set(1);                    /* half the voices on the second core (one core still works) */
    settings_load();
    knobs_from_settings();
    sound();
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    eng_render(lr, n, (float)master_q12 * (1.0f / 4096.0f) * 8300000.0f);
}

void app_panic(void)
{
    eng_panic();
    nw.sounding = 0;
    nw.q.write_pos = nw.q.read_pos;
    ui.latched = ui.sounding = 0;
    ui.deep = 0.0f;
}

void app_overload(void) { eng_shed(); }

void app_splash(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_intro(INTRO_MS - 200u);
}

void app_ui_init(void)
{
    plat_wifi_on(1);
    touch_on(1);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.rnd = 0x51ED270Bu;
    ui.batt_lvl = ui.batt_pct = ui.batt_chg = -1;
    film_init();
    ui.zone_k = -1;
    ui.redraw = ui.head_redraw = 1;
    ui.intro = 1;
    ui.intro_t0 = plat_ms();
}

void app_redraw(void)
{
    ui.redraw = ui.head_redraw = 1;
    if (ui.net_info)
        ui.net_info = 1;
}

void app_frame(void)
{
    uint32_t now = plat_ms(), pkt, k;
    int port;
    input();
    netwatch_drain(now);
    lights();
    while (plat_midi_in(&pkt, &port)) {  /* MIDI in plays the brass (any channel) */
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu;
        int id = MIDI_ID + (int)d1;
        (void)port;
        if ((st & 0xF0u) == 0x90u && d2) {
            eng_note_on(id, (float)d1, (float)d2 / 127.0f);
            if (set.epic) {
                eng_note_on(id + 100, (float)d1 + 7.0f, (float)d2 / 127.0f * 0.85f);
                eng_note_on(id + 200, (float)d1 + 12.0f, (float)d2 / 127.0f * 0.8f);
            }
        } else if ((st & 0xF0u) == 0x80u || (st & 0xF0u) == 0x90u) {
            eng_note_off(id);
            eng_note_off(id + 100);
            eng_note_off(id + 200);
        } else if ((st & 0xF0u) == 0xA0u) {   /* polyphonic pressure: as the keys' */
            eng_press(id, (float)d2 / 127.0f);
            eng_press(id + 100, (float)d2 / 127.0f);
            eng_press(id + 200, (float)d2 / 127.0f);
        } else if ((st & 0xF0u) == 0xB0u && (d1 == 123u || d1 == 120u))
            eng_all_off();
        else if ((st & 0xF0u) == 0xB0u)  /* the knobs (CC 20 and up) */
            cc_in(d1, d2);
        else if ((st & 0xF0u) == 0xC0u)  /* PROGRAM CHANGE: the preset */
            preset_load((int32_t)(d1 % NPRESETS) - (int32_t)set.preset);
    }
    if (ann_on() && ann_where()) {
        char t[64] = "NETWATCH. ";
        text_cat(t, PR.name);
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(now);
    /* the settings to the flash: a write stops the sound for a moment (a click while it plays), so only in a quiet
     * moment (no note, no cue, no MEMORY), faded out first; the room and the rain come back a moment later */
    if (set_dirty && now - dirty_at > 3000u && eng_voices() == 0 && !ui.memory && !ui.cue_cur) {
        if (!ui.ducking) {
            eng_duck(1);
            ui.ducking = 1;
            ui.duck_t = now;
        } else if (eng_ducked() || now - ui.duck_t > 300u) {
            settings_save();
            eng_duck(0);
            ui.ducking = 0;
        }
    } else if (ui.ducking) {
        eng_duck(0);
        ui.ducking = 0;
    }
    if (ui.intro) {
        uint32_t ms = now - ui.intro_t0;
        if (ui.intro == 1 && ms < INTRO_MS) {
            if (now - ui.scene_at >= 33u) {
                ui.scene_at = now;
                draw_intro(ms);
            }
            return;
        }
        ui.intro = 0;
        lcd_fill(0, 0, 240, 240, C_BLACK);
        ui.redraw = ui.head_redraw = 1;
        film_cut(now);
    }
    if ((ui.msg_until && now >= ui.msg_until) || (ui.zone_until && now >= ui.zone_until)) {
        if (now >= ui.msg_until)
            ui.msg_until = 0;
        if (now >= ui.zone_until)
            ui.zone_until = 0;
        ui.redraw = 1;
    }
    cue_tick(now);
    batt_update(now);
    if ((ui.batt_chg == 2 || ui.grid_low) && (now / 150u) != (ui.batt_at / 150u))
        ui.head_redraw = 1;
    if ((now & 511u) < 20u)
        weather();
    if (ui.net_info) {
        if (rec_redraw || ui.net_info == 1u) {
            rec_redraw = 0;
            ui.scene_at = now;
            ui.net_info = 2;
            draw_network();
        }
        return;
    }
    if (ui.sheet) {                      /* the controls, drawn (a few times a second: what is on, live) */
        if (now - ui.scene_at >= 200u || ui.sheet == 1) {
            ui.scene_at = now;
            ui.sheet = 2;
            draw_sheet();
        }
        return;
    }
    if (now - ui.scene_at >= 40u) {      /* the film at 25 frames a second */
        uint8_t fl = film.flicker;
        ui.scene_at = now;
        for (k = 0; k < NKEYS; k++) {    /* the lights follow the notes, and fade */
            if (ui.sounding >> k & 1u)
                ui.win[k] = 255;
            else if (ui.win[k])
                ui.win[k] = (uint8_t)(ui.win[k] > 6u ? ui.win[k] - 6u : 0u);
        }
        film_frame(now);
        if (fl || film.flicker)
            ui.head_redraw = 1;
        if ((film.frame & 7u) == 0u)
            ui.redraw = 1;               /* the voices, the CPU */
    }
    if (ui.head_redraw) {
        ui.head_redraw = 0;
        draw_head();
    }
    if (ui.redraw) {
        ui.redraw = 0;
        draw_panel();
    }
}

/* ------------------------------------------------------------- backup ------ */
int app_backup_playing(void) { return ui.sounding != 0; }
void app_backup_flush(void)
{
    if (set_dirty)
        settings_save();
}
void app_backup_hold(int on) { (void)on; }
void app_backup_restored(void)
{
    settings_load();
    knobs_from_settings();
    sound();
    ui.redraw = ui.head_redraw = 1;
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strncmp(what, "netflow_", 8)) {
        const netflow_stats_t *s = netflow_stats(&netflow);
        if (!strcmp(what, "netflow_bind_sockets"))
            *got = (int)nf_host_bind_test;
        else if (!strcmp(what, "netflow_bind_failed"))
            *got = (int)nf_host_bind_failed;
        else if (!strcmp(what, "netflow_scope_failed"))
            *got = (int)nf_host_scope_failed;
        else if (!strcmp(what, "netflow_bind_capacity"))
            *got = WIFI_IP_PORTS;
        else if (!strcmp(what, "netflow_sysex_dropped"))
            *got = (int)nf_host_sysex_dropped;
        else if (!strcmp(what, "netflow_packets"))
            *got = (int)s->received_packets;
        else if (!strcmp(what, "netflow_parsed_packets"))
            *got = (int)s->parsed_packets;
        else if (!strcmp(what, "netflow_flow_records"))
            *got = (int)s->parsed_flow_records;
        else if (!strcmp(what, "netflow_v5_records"))
            *got = (int)s->v5_flow_records;
        else if (!strcmp(what, "netflow_v9_records"))
            *got = (int)s->v9_flow_records;
        else if (!strcmp(what, "netflow_templates"))
            *got = (int)s->template_records;
        else if (!strcmp(what, "netflow_unsupported"))
            *got = (int)s->unsupported_packets;
        else if (!strcmp(what, "netflow_unsupported_templates"))
            *got = (int)s->unsupported_templates;
        else if (!strcmp(what, "netflow_options"))
            *got = (int)s->options_flowsets;
        else if (!strcmp(what, "netflow_unknown_templates"))
            *got = (int)s->unknown_templates;
        else if (!strcmp(what, "netflow_malformed"))
            *got = (int)s->malformed_packets;
        else if (!strcmp(what, "netflow_truncated"))
            *got = (int)s->truncated_packets;
        else if (!strcmp(what, "netflow_dropped"))
            *got = (int)s->dropped_packets;
        else if (!strcmp(what, "netflow_last_version"))
            *got = s->last_version;
        else if (!strcmp(what, "netflow_exporter_ip"))
            *got = (int)s->exporter_ip;
        else if (!strcmp(what, "netflow_exporter_port"))
            *got = s->exporter_port;
        else if (!strcmp(what, "netflow_source_id"))
            *got = (int)s->source_id;
        else if (!strcmp(what, "netflow_last_result"))
            *got = s->last_result;
        else
            return 0;
        return 1;
    }
    if (!strncmp(what, "km", 2) && what[2] >= '0' && what[2] <= '3')
        *got = KM[what[2] - '0'];
    else if (!strcmp(what, "preset"))
        *got = set.preset;
    else if (!strcmp(what, "drone"))
        *got = ui.drone;
    else if (!strcmp(what, "lowhold"))
        *got = ui.lowhold;
    else if (!strcmp(what, "epic"))
        *got = set.epic;
    else if (!strcmp(what, "octave"))
        *got = set.octave;
    else if (!strcmp(what, "tone"))
        *got = set.tone;
    else if (!strcmp(what, "vib"))
        *got = set.vib;
    else if (!strcmp(what, "page"))
        *got = ui.page;
    else if (!strcmp(what, "split"))
        *got = set.split_oct ? set.split_key : 0;
    else if (!strcmp(what, "split_oct"))
        *got = set.split_oct;
    else if (!strcmp(what, "scale"))
        *got = set.scale;
    else if (!strcmp(what, "follow"))
        *got = set.follow;
    else if (!strcmp(what, "root"))
        *got = ui.root;
    else if (!strcmp(what, "glide_h"))
        *got = set.glide_h;
    else if (!strcmp(what, "mode_h"))
        *got = set.mode_h;
    else if (!strcmp(what, "mono"))
        *got = ui.mono[SIDE_R];
    else if (!strcmp(what, "cue"))
        *got = ui.cue_cur;
    else if (!strcmp(what, "memory"))
        *got = ui.memory;
    else if (!strcmp(what, "net_screen"))
        *got = ui.net_info != 0;
    else if (!strcmp(what, "net_log_count"))
        *got = (int)nw.log_count;
    else if (!strncmp(what, "net_ip", 6) && what[6] >= '0' && what[6] <= '2' && !what[7])
        *got = (int)nw.log[what[6] - '0'].src_ip;
    else if (!strncmp(what, "net_len", 7) && what[7] >= '0' && what[7] <= '2' && !what[8])
        *got = nw.log[what[7] - '0'].payload_len;
    else if (!strncmp(what, "net_kind", 8) && what[8] >= '0' && what[8] <= '2' && !what[9])
        *got = nw.log[what[8] - '0'].kind;
    else if (!strncmp(what, "net_detail", 10) && what[10] >= '0' && what[10] <= '2' && !what[11])
        *got = nw.log[what[10] - '0'].detail;
    else if (!strcmp(what, "net_last_kind"))
        *got = nw.note_kind;
    else if (!strcmp(what, "net_last_detail"))
        *got = nw.note_detail;
    else if (!strcmp(what, "net_sounding"))
        *got = nw.sounding;
    else if (!strcmp(what, "net_pairwise") || !strcmp(what, "net_group") ||
             (!strncmp(what, "net_mac", 7) && what[7] >= '0' && what[7] <= '5' && !what[8])) {
        struct plat_wifi_sta_info st;
        if (!plat_wifi_sta_info(&st))
            *got = -1;
        else if (what[4] == 'p')
            *got = st.pairwise;
        else if (what[4] == 'g')
            *got = st.group;
        else
            *got = st.mac[what[7] - '0'];
    }
    else if (!strcmp(what, "sheet"))
        *got = ui.sheet;
    else if (!strcmp(what, "story"))
        *got = set.story;
    else if (!strcmp(what, "press"))
        *got = set.press;
    else if (!strcmp(what, "pamt"))
        *got = set.pamt;
    else if (!strncmp(what, "kp", 2) && what[2])   /* kp0..kp26: the pitch a key started at */
        *got = (int)ui.kp[atoi(what + 2) % NKEYS];
    else if (!strncmp(what, "prs", 3) && what[3])
        *got = ui.prs[atoi(what + 3) % NKEYS];
    else if (!strcmp(what, "voices"))
        *got = eng_voices();
    else if (!strcmp(what, "notes"))
        *got = (int)eng_notes();
    else if (!strcmp(what, "thunder"))
        *got = (int)eng_thunder();
    else if (!strcmp(what, "latched"))
        *got = (int)ui.latched;
    else if (!strcmp(what, "sounding"))
        *got = (int)ui.sounding;
    else if (!strcmp(what, "deep"))
        *got = (int)ui.deep;
    else if (!strcmp(what, "intro"))
        *got = ui.intro;
    else if (!strcmp(what, "scene"))
        *got = film.scene;
    else if (!strcmp(what, "dirty"))
        *got = set_dirty;
    else if (what[0] == 'm' && what[1] >= '1' && what[1] <= '4' && !what[2])
        *got = KM[what[1] - '1'];
    else if (!strncmp(what, "zone", 4) && what[4] >= '1' && what[4] <= '4')
        *got = zone_at(&MACROS[what[4] - '1'], KM[what[4] - '1']);
    else if (!strcmp(what, "rec_count"))
        *got = (int)rec_flows.count;
    else if (!strncmp(what, "rec_d", 5) && what[5] >= '0' && what[5] <= '3' && !what[6]) {
        uint8_t direction = (uint8_t)(what[5] - '0');
        uint32_t i, n = 0;
        for (i = 0; i < rec_flows.count; i++)
            n += rec_flows.rows[i].direction == direction;
        *got = (int)n;
    }
    else if (!strcmp(what, "rec_total"))
        *got = (int)rec_flows.total_flows;
    else if (!strcmp(what, "rec_evicted"))
        *got = (int)rec_flows.evicted;
    else if (!strcmp(what, "rec_selected"))
        *got = (int)rec_flows.selected;
    else if (!strcmp(what, "rec_top"))
        *got = (int)rec_flows.top;
    else if (!strcmp(what, "rec_identity"))
        *got = (int)rec_flows.rows[rec_flows.selected].identity;
    else if (!strcmp(what, "rec_cuts"))
        *got = (int)cv_cuts;
    else if (!strncmp(what, "rec_hits", 8) && what[8] >= '0' && what[8] <= '9')
        *got = (int)rec_flows.rows[what[8] - '0'].hits;
    else if (!strncmp(what, "rec_peer", 8) && what[8] >= '0' && what[8] <= '9')
        *got = (int)rec_flows.rows[what[8] - '0'].peer;
    else if (!strncmp(what, "rec_port", 8) && what[8] >= '0' && what[8] <= '9')
        *got = rec_flows.rows[what[8] - '0'].peer_port;
    else if (!strncmp(what, "rec_bytes", 9) && what[9] >= '0' && what[9] <= '9')
        *got = (int)rec_flows.rows[what[9] - '0'].bytes;
    else if (!strcmp(what, "net_played"))
        *got = (int)nw.played;
    else if (!strcmp(what, "net_dropped"))
        *got = (int)nw.q.dropped;
    else if (!strcmp(what, "net_note"))
        *got = (int)nw.last_note;
    else if (!strcmp(what, "net_gate"))
        *got = nw.sounding;
    else if (!strcmp(what, "net_payload"))
        *got = (int)nw.last_len;
    else if (!strcmp(what, "net_queue"))
        *got = (int)(nw.q.write_pos - nw.q.read_pos);
    else
        return 0;
    return 1;
}
void app_host_ms(void) { netwatch_drain(plat_ms()); }
#endif
