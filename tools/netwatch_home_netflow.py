#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Netwatch contributors
import argparse
import ipaddress
import json
import random
import socket
import struct
import time
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

PORT = 2055
SOURCE_ID = 1
TICK_MS = 900000
MAX_DATAGRAM = 640
TABLE = ((8, 4), (12, 4), (4, 1), (7, 2), (11, 2), (5, 1), (6, 1),
         (1, 4), (2, 4), (152, 8), (153, 8), (21, 4), (22, 4), (160, 4), (61, 1), (9, 2))
HEADER = struct.Struct(">HHIIII")
RECORD = struct.Struct(">4s4sBHHBBIIQQIIIBH")


@dataclass(frozen=True)
class Flow:
    at: float
    label: str
    src: str
    dst: str
    src_port: int
    dst_port: int
    protocol: int
    packets: int
    octets: int
    duration: float = 0.15
    tos: int = 0
    flags: int = 0


@dataclass(frozen=True)
class Packet:
    at: float
    body: bytes
    flows: tuple
    sequence: int


def address(value):
    return ipaddress.IPv4Address(value).packed


def shuffle(items, rng):
    result = list(items)
    rng.shuffle(result)
    return result


def browsing(flows, at, name, server, rng, proto=6, port=443, streams=3):
    for i in range(streams):
        client = f"192.168.1.{40 + i % 3}"
        sport = 32000 + i * 37 + rng.randrange(1500)
        stamp = at + i * 0.13
        protocol_name = "QUIC" if proto == 17 else "HTTPS"
        if proto == 6:
            for label, src, dst, a, b, octets in (
                (f"{name} {protocol_name} request {i + 1}", client, server, sport, port, 780),
                (f"{name} {protocol_name} response {i + 1}", server, client, port, sport, 23500 + i * 5170),
            ):
                flows.append(Flow(stamp, label, src, dst, a, b, proto, 2 if src == client else 19,
                                  octets, 0.20 + i * 0.1, 0 if src == client else 32, 24))
        else:
            flows.append(Flow(stamp, f"{name} {protocol_name} media {i + 1}", server, client,
                              port, sport, proto, 154 + i * 23, 204000 + i * 65000,
                              1.25 + i * 0.6, 32))
            flows.append(Flow(stamp + 0.04, f"{name} QUIC feedback {i + 1}", client, server,
                              sport, port, proto, 25, 1400, 1.3 + i * 0.6))


def dns(flows, at, name, rng):
    sport = 33000 + rng.randrange(9000)
    flows.append(Flow(at, f"{name} DNS query", "192.168.1.40", "192.168.1.1", sport, 53, 17, 1, 74))
    flows.append(Flow(at + 0.02, f"{name} DNS reply", "192.168.1.1", "192.168.1.40", 53, sport, 17, 1, 156))


def download(flows, at, name, server, megabytes, rng, port=443):
    sport = 33000 + rng.randrange(9000)
    octets = int(megabytes * 1000000)
    flows.append(Flow(at, f"{name} file request", "192.168.1.40", server, sport, port, 6, 4, 1120, 0.6, 0, 24))
    flows.append(Flow(at + 0.03, f"{name} download", server, "192.168.1.40", port, sport, 6,
                      max(8, octets // 1400), octets, 9.5, 32, 24))


def torrents(flows, at, rng):
    peers = ("198.51.100.52", "203.0.113.84", "192.0.2.151", "198.51.100.181")
    for i, peer in enumerate(peers):
        proto = 6 if i < 3 else 17
        client_port = 51413
        remote_port = 6881 + i if i < 3 else 51413
        outbound = i % 2 == 1
        flows.append(Flow(at + i * 1.4, f"BitTorrent peer {i + 1} pieces",
                          "192.168.1.40" if outbound else peer,
                          peer if outbound else "192.168.1.40",
                          client_port if outbound else remote_port,
                          remote_port if outbound else client_port,
                          proto, 87 + i * 31, 112000 + i * 47000, 7.5 + i, 32,
                          24 if proto == 6 else 0))
    flows.append(Flow(at + 0.1, "BitTorrent DHT", "192.168.1.40", "192.168.1.255", 51413, 51413,
                      17, 5, 580, 1.2))
    flows.append(Flow(at + 0.3, "BitTorrent tracker via HTTPS", "192.168.1.40", "203.0.113.43",
                      32000 + rng.randrange(500), 443, 6, 11, 5400, 1.2, 0, 24))


def make_flows(seed):
    rng = random.Random(seed)
    flows = [
        Flow(0.0, "DHCP renewal", "192.168.1.40", "192.168.1.1", 68, 67, 17, 1, 308),
        Flow(0.4, "mDNS service query", "192.168.1.48", "224.0.0.251", 5353, 5353, 17, 2, 194, 0.3),
        Flow(0.9, "Router NTP", "192.168.1.1", "162.159.200.1", 123, 123, 17, 1, 90),
    ]
    dns(flows, 1.5, "Wikipedia", rng)
    browsing(flows, 2.0, "Wikipedia article", "185.15.59.224", rng, streams=2)
    browsing(flows, 2.8, "Wikipedia media", "185.15.59.240", rng, streams=1)
    dns(flows, 6.4, "GitHub", rng)
    browsing(flows, 7.0, "GitHub documentation", "140.82.121.4", rng, streams=2)
    browsing(flows, 7.7, "Documentation static assets", "185.199.108.185", rng, streams=1)
    dns(flows, 12.0, "Gmail", rng)
    browsing(flows, 12.6, "Gmail web", "142.250.72.101", rng, streams=2)
    flows.append(Flow(14.1, "Gmail IMAP idle and sync", "142.250.27.109", "192.168.1.44",
                      993, 45000 + rng.randrange(1000), 6, 96, 163000, 12.8, 32, 24))
    flows.append(Flow(14.5, "Gmail SMTP submission", "192.168.1.44", "142.250.27.108",
                      45000 + rng.randrange(1000), 587, 6, 24, 42200, 1.2, 0, 24))
    flows += [Flow(18.5, "Home gateway SSDP announce", "192.168.1.1", "239.255.255.250", 1900, 1900, 17, 2, 690, 0.5),
              Flow(19.0, "mDNS printer response", "192.168.1.61", "224.0.0.251", 5353, 5353, 17, 1, 227),
              Flow(19.4, "IGMP membership", "192.168.1.40", "224.0.0.22", 0, 0, 2, 2, 128, 0.4)]
    dns(flows, 20.2, "YouTube", rng)
    browsing(flows, 20.8, "YouTube page", "142.250.191.14", rng, streams=1)
    browsing(flows, 21.5, "YouTube", "142.250.191.46", rng, proto=17, streams=2)
    dns(flows, 28.0, "Instagram", rng)
    browsing(flows, 28.6, "Instagram", "157.240.22.174", rng, streams=2)
    browsing(flows, 29.2, "Instagram media", "157.240.22.52", rng, proto=17, streams=1)
    download(flows, 34.0, "Linux distribution mirror", "198.51.100.35", 14.6, rng, port=80)
    torrents(flows, 35.2, rng)
    test_servers = ("192.168.1.1", "1.1.1.1", "192.0.2.1", "203.0.113.1")
    for i, server in enumerate(test_servers):
        flows.append(Flow(36.0 + i * 1.1, f"ICMP ping {i + 1}", "192.168.1.40", server,
                          0, 0, 1, 1, 64 + i * 32))
    browsing(flows, 44.0, "Weather page", "151.101.129.91", rng, streams=1)
    browsing(flows, 45.0, "Online shop", "146.75.78.133", rng, streams=2)
    browsing(flows, 48.5, "Ambilight and office sync", "142.250.74.170", rng, streams=1)
    flows += [Flow(51.0, "Phone network change NTP", "192.168.1.48", "162.159.200.1", 123, 123, 17, 1, 90),
              Flow(52.0, "Printer scan job", "192.168.1.61", "192.168.1.44", 9100, 51000, 6, 47, 62000, 2.4, 32, 24),
              Flow(53.0, "Smart TV video keepalive", "192.168.1.51", "192.168.1.40", 8008, 47000, 6, 8, 840, 1.0, 0, 24),
              Flow(54.0, "Windows time check", "192.168.1.44", "13.107.246.10", 50000, 123, 17, 1, 90),
              Flow(55.0, "mDNS periodic discovery", "192.168.1.40", "224.0.0.251", 5353, 5353, 17, 2, 190, 0.5),
              Flow(56.0, "SSDP search and response", "192.168.1.1", "239.255.255.250", 1900, 1900, 17, 2, 630, 0.5),
              Flow(57.0, "Router IPv4 housekeeping", "192.168.1.1", "192.168.1.40", 0, 0, 0, 1, 42),
              Flow(57.3, "Link-local multicast diagnostics", "192.168.1.44", "224.0.0.1", 0, 0, 2, 1, 60)]
    return sorted(flows, key=lambda flow: (flow.at, flow.label))


def flowset(identifier, payload):
    padding = (-4 - len(payload)) % 4
    return struct.pack(">HH", identifier, len(payload) + padding + 4) + payload + bytes(padding)


def template_flowset():
    return flowset(0, struct.pack(">HH", 256, len(TABLE)) + b"".join(struct.pack(">HH", *field) for field in TABLE))


def options_flowsets():
    definition = struct.pack(">HHHHHHH", 257, 4, 4, 1, 4, 36, 2)
    return (flowset(1, definition),)


def datagram(sequence, when, payload, epoch=1800000000):
    milliseconds = TICK_MS + round(when * 1000)
    return HEADER.pack(9, payload[0], milliseconds, epoch + int(when), sequence, SOURCE_ID) + payload[1]


def build_packet(at, flows, sequence=0, templates=False, options=False, epoch=1800000000):
    sets = []
    if templates:
        sets.append(template_flowset())
    if options:
        sets.extend(options_flowsets())
    count = len(sets) + len(flows)  # Each template set above has exactly one definition.
    if flows:
        encoded = []
        for flow in flows:
            first = max(0, TICK_MS + round((flow.at - flow.duration) * 1000))
            last = TICK_MS + round(flow.at * 1000)
            encoded.append(RECORD.pack(address(flow.src), address(flow.dst), flow.protocol,
                                       flow.src_port, flow.dst_port, flow.tos, flow.flags,
                                       flow.octets, flow.packets, first * 1000, last * 1000,
                                       max(0, TICK_MS + round(flow.at * 1000) - round(flow.duration * 1000)),
                                       last, last, 0, 1))
        sets.append(flowset(256, b"".join(encoded)))
    return datagram(sequence, at, (count, b"".join(sets)), epoch)


def scenario(seed=42, epoch=1800000000):
    flows = make_flows(seed)
    packets = []
    last_template = -1000
    for start in range(0, 60, 4):
        selected = [flow for flow in flows if start <= flow.at < start + 4]
        for offset in range(0, len(selected), 6):
            group = tuple(selected[offset:offset + 6])
            at = max(flow.at for flow in group)
            refresh = at - last_template >= 20
            if refresh:
                last_template = at
            packets.append(Packet(at, build_packet(at, group, len(packets), refresh,
                                                     not packets, epoch), group, len(packets)))
    return dict(format="netwatch-home-netflow-v9-1", synthetic=True, seed=seed, epoch=epoch,
                duration=60.0, udp_port=PORT, source_id=SOURCE_ID,
                fields=[{"type": field, "length": length} for field, length in TABLE],
                flows=[dict(at=flow.at, service=flow.label, src=flow.src, dst=flow.dst,
                            src_port=flow.src_port, dst_port=flow.dst_port, protocol=flow.protocol,
                            packets=flow.packets, octets=flow.octets, duration=flow.duration,
                            tos=flow.tos, tcp_flags=flow.flags) for flow in flows],
                packets=[{"at": packet.at, "sequence": packet.sequence, "size": len(packet.body),
                          "hex": packet.body.hex(), "services": [flow.label for flow in packet.flows]}
                         for packet in packets])


def host_commands(document):
    yield "wifi_net Netwatch-test test-password 6"
    yield "wait 4000"
    yield "wifi join Netwatch-test test-password"
    yield "wait 8000"
    yield "expect wifi_state 5"
    yield "tap REC"
    yield "wait 100"
    previous = 0.0
    sequence = 0
    for packet in document["packets"]:
        yield f"wait {max(1, round((packet['at'] - previous) * 1000))}"
        previous = packet["at"]
        payload = bytes.fromhex(packet["hex"])[20:]
        templates = []
        records = []
        while payload:
            identifier, length = struct.unpack_from(">HH", payload)
            set_bytes = payload[:length]
            if identifier in (0, 1):
                templates.append(set_bytes)
            elif identifier == 256:
                for offset in range(4, length - RECORD.size + 1, RECORD.size):
                    records.append(payload[offset:offset + RECORD.size])
            payload = payload[length:]
        if templates:
            yield f"air_udp_hex {PORT} {datagram(sequence, packet['at'], (len(templates), b''.join(templates)), document['epoch']).hex()}"
            sequence += 1
        for record in records:
            yield f"air_udp_hex {PORT} {datagram(sequence, packet['at'], (1, flowset(256, record)), document['epoch']).hex()}"
            sequence += 1
    yield "wait 2700"
    yield "netflow"


def transmit(document, host, duration, speed, output, clock=time.monotonic, delay=time.sleep, send=None):
    if not 0 < duration <= 600 or not 0 < speed <= 10000 or document["duration"] / speed > duration:
        raise ValueError("duration and speed must fit within a bounded ten-minute run")
    if document["packets"][-1]["at"] / speed > duration:
        raise ValueError("the last packet falls outside the requested window")
    target = str(ipaddress.IPv4Address(host))
    packets = document["packets"]
    start = clock()
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM) if send is None else None
    try:
        for index, packet in enumerate(packets):
            target_at = (packet["at"] - packets[0]["at"]) / speed
            delay(max(0, start + target_at - clock()))
            body = bytes.fromhex(packet["hex"])
            if send is None:
                sock.sendto(body, (target, PORT))
            else:
                send(body, target, PORT)
            output(f"{clock() - start:6.2f}s  {packet['at']:5.1f}s  {len(body):3d} B  "
                   f"{', '.join(packet['services']) or 'template refresh'}")
        remainder = duration - (clock() - start)
        delay(max(0, remainder))
    finally:
        if sock is not None:
            sock.close()
    output(f"Sent {len(packets)} UDP/{PORT} v9 datagrams to {target}; "
           f"{len(document['flows'])} synthetic flow records in {duration:g}s.")


def load_replay(path):
    document = json.loads(path.read_text(encoding="utf-8"))
    packets = document["packets"]
    flows = document["flows"]
    if document["synthetic"] is not True or not 0 < document["duration"] <= 600:
        raise ValueError("manifest must describe a bounded synthetic NetFlow v9 scenario")
    if document["udp_port"] != PORT or len(flows) > 4096 or len(packets) > 4096 or not packets:
        raise ValueError("manifest port or packet count is invalid")
    if document["fields"] != [dict(type=field, length=length) for field, length in TABLE]:
        raise ValueError("manifest template differs from the exporter")
    if set(document) != {"format", "synthetic", "seed", "epoch", "duration", "udp_port", "source_id", "fields", "flows", "packets"}:
        raise ValueError("manifest shape is not supported")
    previous = 0.0
    total_records = 0
    for sequence, packet in enumerate(packets):
        body = bytes.fromhex(packet["hex"])
        if len(body) < HEADER.size or packet["size"] != len(body) or len(body) > MAX_DATAGRAM:
            raise ValueError("manifest packet size is invalid")
        version, count, uptime, unix, stored_sequence, source = HEADER.unpack_from(body)
        if (version != 9 or stored_sequence != sequence or packet["sequence"] != sequence or
                source != document["source_id"] or unix != document["epoch"] + int(packet["at"]) or
                uptime != TICK_MS + round(packet["at"] * 1000)):
            raise ValueError("manifest packet header is invalid")
        if packet["size"] != len(body) or not 20 < len(body) <= MAX_DATAGRAM or not 0 <= packet["at"] < document["duration"] or packet["at"] < previous:
            raise ValueError("manifest packet size or ordering is invalid")
        payload = body[20:]
        records = 0
        definitions = 0
        while payload:
            if len(payload) < 4:
                raise ValueError("truncated manifest flowset")
            identifier, length = struct.unpack_from(">HH", payload)
            if length < 4 or length > len(payload):
                raise ValueError("manifest flowset length is invalid")
            if identifier not in (0, 1, 256):
                raise ValueError("unsupported flowset in the replay")
            if identifier == 256:
                if length < 4 + RECORD.size or (length - 4) % RECORD.size > 3:
                    raise ValueError("manifest record length is invalid")
                records += (length - 4) // RECORD.size
            else:
                expected = template_flowset() if identifier == 0 else options_flowsets()[0]
                if payload[:length] != expected:
                    raise ValueError("manifest template does not match the exporter")
                definitions += 1
            payload = payload[length:]
        if records != len(packet["services"]) or count != records + definitions:
            raise ValueError("manifest flow counts do not match")
        if not count:
            raise ValueError("manifest contains no flowsets")
        previous = packet["at"]
        total_records += records
    if total_records != len(flows) or total_records == 0:
        raise ValueError("manifest must contain flow records")
    return document


def main(argv=None):
    parser = argparse.ArgumentParser(description="One minute of sparse synthetic home traffic to Netwatch on FM-1")
    parser.add_argument("--host", help="the explicit FM-1 IPv4 address; UDP is sent only with this option")
    parser.add_argument("--dump", type=Path, help="write the exact packet set and scenario manifest without networking")
    parser.add_argument("--script", type=Path, help="write byte-equivalent bounded Wi-Fi host commands and parser assertions")
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--replay", type=Path)
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--duration", type=float, default=60.0)
    parser.add_argument("--speed", type=float, default=1.0)
    args = parser.parse_args(argv)
    if args.replay:
        try:
            document = load_replay(args.replay)
        except (OSError, ValueError, KeyError, TypeError, struct.error) as error:
            parser.error(f"cannot replay {args.replay}: {error}")
    else:
        document = scenario(args.seed)
    if args.script:
        args.script.parent.mkdir(parents=True, exist_ok=True)
        checks = [
            "expect netflow_packets 77", "expect netflow_parsed_packets 77",
            "expect netflow_flow_records 74", "expect netflow_v9_records 74",
            "expect netflow_templates 3", "expect netflow_options 1",
            "expect netflow_unknown_templates 0", "expect netflow_dropped 0",
            "expect netflow_malformed 0", "expect netflow_truncated 0",
        ]
        args.script.write_text("\n".join([*host_commands(document), *checks]) + "\n", encoding="ascii")
    if args.dump or args.dry_run:
        if args.dump:
            args.dump.parent.mkdir(parents=True, exist_ok=True)
            args.dump.write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8")
        kind = Counter(flow["protocol"] for flow in document["flows"])
        names = {0: "ARP/IPv4", 1: "ICMP", 2: "IGMP", 6: "TCP", 17: "UDP"}
        print(f"NetFlow v9: {len(document['packets'])} datagrams, {len(document['flows'])} flow records; "
              f"{', '.join(f'{names[proto]}={count}' for proto, count in sorted(kind.items()))}")
        print(f"Manifest: {args.dump if args.dump else 'not written'}; maximum datagram: {max(len(bytes.fromhex(p['hex'])) for p in document['packets'])} bytes")
        for packet in document["packets"]:
            print(f"{packet['at']:5.1f}s  " + (', '.join(packet["services"]) or "v9 template refresh"))
        return 0
    if args.script and not args.host:
        return 0
    if not args.host:
        parser.error("pass --host to send, or --dry-run to inspect the packet sequence without networking")
    try:
        transmit(document, args.host, args.duration, args.speed, print)
    except (ValueError, OSError) as error:
        parser.exit(2, f"NetFlow export stopped: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
