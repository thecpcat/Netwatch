#!/usr/bin/env python3
import argparse
import socket
import struct
import sys
from pathlib import Path

NAMES = ("packets", "parsed", "flows", "v5", "v9", "templates", "unsupported", "templates_unsupported",
         "options", "unknown", "malformed", "truncated", "dropped", "exporter", "source", "version", "port", "result")


def v5():
    data = bytearray(72)
    struct.pack_into(">HHIII", data, 0, 5, 1, 0, 1000, 0)
    struct.pack_into(">I", data, 16, 1)
    struct.pack_into(">III", data, 24, 0xC0A80102, 0xC0A80164, 0)
    struct.pack_into(">HHIIIIHH", data, 36, 1, 2, 64, 0, 1000, 2000, 0, 0)
    return bytes(data)


def v9_template():
    data = bytearray(40)
    struct.pack_into(">HHIIII", data, 0, 9, 1, 2, 1000, 1, 0)
    struct.pack_into(">HHHHHHHHHH", data, 20, 0, 20, 256, 3, 8, 4, 12, 4, 1, 4)
    return bytes(data)


def v9_data():
    data = bytearray(60)
    struct.pack_into(">HHIIIIHH", data, 0, 9, 1, 3, 1000, 2, 0, 256, 40)
    struct.pack_into(">III", data, 24, 100, 9000, 64)
    struct.pack_into(">III", data, 36, 10, 8080, 32)
    struct.pack_into(">III", data, 48, 1, 443, 16)
    return bytes(data)


def packet_data(version):
    return (v5(),) if version == 5 else (v9_template(), v9_data())


def main():
    parser = argparse.ArgumentParser(description="Send synthetic NetFlow or query one Netwatch statistics snapshot")
    parser.add_argument("mode", choices=("export", "query", "packets"))
    parser.add_argument("--port", default="Netwatch")
    parser.add_argument("--host")
    parser.add_argument("--version", type=int, choices=(5, 9), default=9)
    parser.add_argument("--timeout", type=float, default=2.0)
    args = parser.parse_args()
    if args.mode == "packets":
        for packet in packet_data(args.version):
            print(packet.hex())
        return 0
    if args.mode == "export":
        if not args.host:
            parser.error("export requires --host IPv4")
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            for packet in packet_data(args.version):
                sock.sendto(packet, (args.host, 2055))
        print("sent", len(packet_data(args.version)), "v", args.version, "datagrams")
        return 0
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "fm1-base/tools"))
    from fm1_remote import FM1
    radio = FM1(args.port)
    for _ in radio.inp.iter_pending():
        pass
    radio.sysex([0x7D, 0x4E, 0x46, 1])
    replies = radio.frames([0x7D, 0x4E, 0x46], args.timeout)
    if len(replies) != 1 or len(replies[0]) != 91 or replies[0][0] != 1:
        print("no single valid NetFlow version-1 response", flush=True)
        return 1
    data = replies[0][1:]
    values = [sum(data[i * 5 + j] << (7 * j) for j in range(5)) for i in range(18)]
    print(" ".join(f"{name} {value}" for name, value in zip(NAMES, values)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
