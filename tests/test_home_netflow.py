# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Netwatch contributors
import ctypes
import struct
import subprocess
import tempfile
import unittest
import unittest.mock
from pathlib import Path

from tools import fm1_netflow, netwatch_home_netflow as home


class Stats(ctypes.Structure):
    _fields_ = [("received_packets", ctypes.c_uint32),
                ("parsed_packets", ctypes.c_uint32),
                ("parsed_flow_records", ctypes.c_uint32),
                ("v5_flow_records", ctypes.c_uint32),
                ("v9_flow_records", ctypes.c_uint32),
                ("template_records", ctypes.c_uint32),
                ("unsupported_packets", ctypes.c_uint32),
                ("unsupported_templates", ctypes.c_uint32),
                ("options_flowsets", ctypes.c_uint32),
                ("unknown_templates", ctypes.c_uint32),
                ("malformed_packets", ctypes.c_uint32),
                ("truncated_packets", ctypes.c_uint32),
                ("dropped_packets", ctypes.c_uint32),
                ("exporter_ip", ctypes.c_uint32),
                ("source_id", ctypes.c_uint32),
                ("last_sequence", ctypes.c_uint32),
                ("last_flow_records", ctypes.c_uint32),
                ("exporter_port", ctypes.c_uint16),
                ("last_version", ctypes.c_uint16),
                ("last_result", ctypes.c_uint16),
                ("reserved", ctypes.c_uint16)]


class HomeNetFlowTests(unittest.TestCase):
    def test_preview_is_default_and_replay_preserves_exact_bytes(self):
        with tempfile.TemporaryDirectory(prefix="netwatch-home-cli-") as directory:
            manifest = Path(directory) / "home.json"
            with unittest.mock.patch("socket.socket") as network:
                self.assertEqual(home.main(["--dump", str(manifest)]), 0)
                network.assert_not_called()
            expected = home.scenario()
            self.assertEqual(home.load_replay(manifest), expected)
            clock = [0.0]
            sent = []
            home.transmit(home.load_replay(manifest), "192.168.1.13", 1, 60, lambda line: None,
                          clock=lambda: clock[0], delay=lambda seconds: clock.__setitem__(0, clock[0] + seconds),
                          send=lambda body, host, port: sent.append((body, host, port)))
            self.assertEqual([bytes.fromhex(p["hex"]) for p in expected["packets"]], [item[0] for item in sent])
            malformed = home.scenario()
            malformed["packets"][0]["hex"] = "00"
            manifest.write_text(home.json.dumps(malformed))
            with self.assertRaises(ValueError):
                home.load_replay(manifest)

    def test_dry_run_does_not_open_a_socket(self):
        with unittest.mock.patch("socket.socket") as network:
            self.assertEqual(home.main(["--dry-run"]), 0)
            network.assert_not_called()

    @classmethod
    def setUpClass(cls):
        cls.root = Path(__file__).resolve().parents[1]
        cls.temp = tempfile.TemporaryDirectory(prefix="netwatch-home-netflow-")
        cls.addClassCleanup(cls.temp.cleanup)
        shared = Path(cls.temp.name) / "netflow.so"
        subprocess.run(["cc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", "-pedantic", "-shared",
                        "-fPIC", str(cls.root / "netflow.c"), "-o", str(shared)],
                       cwd=cls.root, check=True)
        cls.parser = ctypes.CDLL(str(shared))
        cls.parser.netflow_init.argtypes = [ctypes.c_void_p]
        cls.parser.netflow_datagram.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint16,
                                                   ctypes.c_void_p, ctypes.c_uint32]
        cls.parser.netflow_datagram.restype = ctypes.c_int
        cls.parser.netflow_stats.argtypes = [ctypes.c_void_p]
        cls.parser.netflow_stats.restype = ctypes.POINTER(Stats)

    def test_wire_headers_and_record_boundaries(self):
        document = home.scenario()
        # Independent RFC 3954 header checks, without invoking the C parser.
        for packet in document["packets"]:
            data = bytes.fromhex(packet["hex"])
            version, count, uptime, unix = struct.unpack_from(">HHII", data)
            expected = len(packet["services"])
            offset = 20
            while offset < len(data):
                kind, length = struct.unpack_from(">HH", data, offset)
                self.assertGreaterEqual(length, 4)
                expected += kind in (0, 1)  # One definition per template set here.
                offset += length
            self.assertEqual(offset, len(data))
            self.assertEqual((version, count), (9, expected))
            self.assertEqual(uptime, 900000 + round(packet["at"] * 1000))
            self.assertEqual(unix, document["epoch"] + int(packet["at"]))
        self.assertEqual(struct.unpack_from(">H", fm1_netflow.v9_data(), 2)[0], 3)

    def test_replay_rejects_wrong_header(self):
        document = home.scenario()
        for offset in (3, 7, 11):
            manifest = Path(self.temp.name) / "wrong-header.json"
            packet = document["packets"][0]
            data = bytearray.fromhex(packet["hex"])
            data[offset] ^= 1
            packet["hex"] = data.hex()
            manifest.write_text(home.json.dumps(document))
            with self.assertRaises(ValueError):
                home.load_replay(manifest)
            data[offset] ^= 1
            packet["hex"] = data.hex()

    def test_default_scenario_is_varied_and_bounded(self):
        document = home.scenario()
        labels = "\n".join(flow["service"] for flow in document["flows"])
        for name in ("Wikipedia", "GitHub", "Gmail", "YouTube", "Instagram", "BitTorrent", "ICMP", "mDNS", "SSDP", "IGMP", "NTP", "DHCP"):
            self.assertIn(name, labels)
        self.assertGreaterEqual(len(document["flows"]), 65)
        self.assertEqual(sum(flow["service"].startswith("ICMP ping") for flow in document["flows"]), 4)
        self.assertLessEqual(max(packet["size"] for packet in document["packets"]), home.MAX_DATAGRAM)
        self.assertEqual(max(packet["at"] for packet in document["packets"]), 57.3)
        self.assertEqual(all(packet["size"] == len(bytes.fromhex(packet["hex"])) for packet in document["packets"]), True)
        self.assertEqual(home.RECORD.size, sum(length for _, length in home.TABLE))

    def test_generation_is_repeatable(self):
        self.assertEqual(home.scenario(), home.scenario())
        other = home.scenario(43)
        first = home.scenario(43)
        self.assertEqual(other["packets"], first["packets"])
        self.assertNotEqual(home.scenario()["packets"], other["packets"])

    def test_all_bytes_pass_the_committed_fm1_parser(self):
        document = home.scenario()
        collector = ctypes.create_string_buffer(2048)
        self.parser.netflow_init(collector)
        for index, packet in enumerate(document["packets"]):
            payload = bytes.fromhex(packet["hex"])
            raw = ctypes.create_string_buffer(payload, len(payload))
            result = self.parser.netflow_datagram(collector, 0xC0A80103, 40000, raw, len(payload))
            stats = self.parser.netflow_stats(collector).contents
            self.assertEqual(result, 0, packet["services"])
            self.assertEqual(stats.last_version, 9)
            self.assertEqual(stats.last_sequence, index)
            self.assertEqual(stats.source_id, home.SOURCE_ID)
            self.assertEqual(stats.exporter_ip, 0xC0A80103)
            self.assertEqual(stats.last_flow_records, len(packet["services"]))
        stats = self.parser.netflow_stats(collector).contents
        self.assertEqual(stats.received_packets, len(document["packets"]))
        self.assertEqual(stats.parsed_packets, len(document["packets"]))
        self.assertEqual(stats.parsed_flow_records, len(document["flows"]))
        self.assertEqual(stats.v9_flow_records, len(document["flows"]))
        self.assertEqual(stats.v5_flow_records, 0)
        self.assertEqual(stats.template_records, 3)
        self.assertEqual(stats.options_flowsets, 1)
        self.assertEqual(stats.unsupported_packets, 0)
        self.assertEqual(stats.unsupported_templates, 0)
        self.assertEqual(stats.unknown_templates, 0)
        self.assertEqual(stats.malformed_packets, 0)
        self.assertEqual(stats.truncated_packets, 0)
        self.assertEqual(stats.dropped_packets, 0)

    def test_transmission_targets_only_the_selected_address_once_per_export(self):
        document = home.scenario()
        now = [0.0]
        sent = []
        lines = []

        def sleep(seconds):
            now[0] += seconds

        def send(body, host, port):
            self.assertGreaterEqual(len(body), home.RECORD.size)
            sent.append((body, host, port, now[0]))

        home.transmit(document, "192.168.1.14", 60, 1, lines.append,
                      clock=lambda: now[0], delay=sleep, send=send)
        self.assertEqual(now[0], 60)
        self.assertEqual(len(sent), len(document["packets"]))
        self.assertEqual({(host, port) for _, host, port, _ in sent}, {("192.168.1.14", 2055)})
        self.assertLessEqual(max(second - first for (_, _, _, first), (_, _, _, second) in zip(sent, sent[1:])), 8)
        self.assertEqual(len(lines), len(document["packets"]) + 1)

    def test_fast_run_and_invalid_duration_are_explicit(self):
        document = home.scenario()
        now = [0.0]
        home.transmit(document, "192.168.1.14", 1, 60, lambda line: None,
                      clock=lambda: now[0], delay=lambda seconds: now.__setitem__(0, now[0] + seconds),
                      send=lambda body, host, port: None)
        self.assertEqual(now[0], 1)
        for duration, speed in ((0, 1), (59, 1), (1, 1 / 30), (601, 1), (60, 0)):
            with self.assertRaises(ValueError):
                home.transmit(document, "192.168.1.14", duration, speed, lambda line: None,
                              clock=lambda: now[0], delay=lambda seconds: None,
                              send=lambda body, host, port: None)

    def test_invalid_host_is_rejected_before_creating_udp_traffic(self):
        with self.assertRaises(ValueError):
            home.transmit(home.scenario(), "not-an-ip", 60, 1, lambda line: None,
                          send=lambda body, host, port: None)
    def test_host_injections_fit_the_host_token_limit(self):
        commands = list(home.host_commands(home.scenario()))
        for command in commands:
            words = command.split()
            self.assertLess(len(words[0]), 32)
            for word in words[1:3]:
                self.assertLess(len(word), 256)
        injections = [line for line in commands if line.startswith("air_udp_hex ")]
        self.assertEqual(len(injections), 77)  # 3 template packets, 74 data packets, no padding-only packets
        self.assertTrue(any(command.startswith("wifi_net ") for command in commands))


if __name__ == "__main__":
    unittest.main()
