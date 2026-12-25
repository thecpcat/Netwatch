# Netwatch Wi-Fi and ICMP notes

Netwatch is a full OFFWORLD fork. City/film, the keyboard, MIDI, settings, the sound engine and its controls remain in the build. There is no NetFlow listener, TCP/IP stack or new network UI in this prototype.

## Transport and timing

`fm1-base` uses its own STA Wi-Fi stack, WPA2 and DHCP, polled from the device main loop without a periodic OS network task. At start-up Netwatch enables the radio in automatic mode and joins a stored network once one has been configured. The receive path validates the CCMP-protected 802.11 frame before decoding IP. Accepted packets must have a unicast destination equal to the address assigned by DHCP, a valid IPv4 version, header length, total length, header checksum and reassembly state, and a complete code-0 ICMP Echo Request with a valid ICMP checksum. Ethernet padding, IPv4 options and a zero-length payload are supported. Fragmented, truncated, wrongly addressed, non-request and checksum-invalid packets never emit an event. A truncated length cannot read beyond the frame or the receive buffer.

Both STA and AP use the same reply builder. The reply swaps the IP endpoints, copies the ICMP identifier, sequence and payload, and recomputes both checksums. A reply is never sonified. Received IPv4 packets are capped by the current driver/IP limits; a request that cannot fit the `wifi_ip` transmit buffer returns no reply instead of overflowing it. The AP-only early filter was widened to accept incoming ICMP requests.

## Event seam

A validated request calls the `echo_rx` callback with source address, ICMP payload length, sequence and timestamp synchronously after constructing the reply. The callback performs no allocation, DSP call or blocking operation. Netwatch copies the fixed-size event into a 32-entry single-producer/single-consumer ring. A full queue drops the new event and increments a saturating 32-bit dropped counter. Recovery after draining is automatic. All note operations run on the main thread, outside the audio ISR. A subsequent datagram scheme can use the same bounded seam without adding an IP/TCP framework.

The source address is diagnostic only. It does not affect pitch. `payload_len` means the ICMP data only, not the eight-byte ICMP header or the IP header. The table is deterministic C-minor pentatonic:

| ICMP data bytes | MIDI note | Nominal pitch |
|---|---:|---|
| 0–63 | 48 | C3 |
| 64–127 | 51 | Eb3 |
| 128–191 | 53 | F3 |
| 192–255 | 55 | G3 |
| 256–319 | 58 | Bb3 |
| 320–383 | 60 | C4 |
| 384–447 | 63 | Eb4 |
| 448–511 | 65 | F4 |
| 512–575 | 67 | G4 |
| 576–639 | 70 | Bb4 |
| 640–703 | 72 | C5 |
| 704–767 | 75 | Eb5 |
| 768–831 | 77 | F5 |
| 832–895 | 79 | G5 |
| 896 and above | 82 | Bb5 |

The mapper clamps before using an integer bucket, including the 16-bit maximum payload length. Netwatch uses a dedicated existing sound-engine voice. A queued event starts only when that voice's gate is closed, so simultaneous events wait in order in the bounded queue instead of allocating extra voices. The gate closes after 220 ms, letting the existing envelope release. `panic` also clears the network voice. Key, MIDI, film and story voices are unchanged. Reception and mapping are proof of event delivery only; the host cannot prove audibility on hardware.

## Configure STA without committing secrets

Use fm1-base's existing **USB-MIDI Wi-Fi remote** in `tools/fm1_remote.py`; the full OFFWORLD screen has no Wi-Fi password-entry page. From the repository root, with the normal FM-1 MIDI dependencies installed, scan and inspect the available networks:

```sh
fm1-base/tools/fm1_remote.py wifi scan wait 4000 wifi found
```

Then use `wifi join SSID PASSWORD` for the intended WPA2 access point, supplying the password only in the local setup session. Use `wifi join SSID` for an already saved or open network. To avoid putting secrets in source files or shell history, read them interactively in a local shell and clear them afterward:

```sh
read -r SSID
read -rs PASSWORD
fm1-base/tools/fm1_remote.py wifi join "$SSID" "$PASSWORD"
unset SSID PASSWORD
```

The optional `--port NAME` selects the FM-1's MIDI port. Saved credentials stay in the on-device CRC-protected Wi-Fi store, as a WPA2 derived key rather than the typed password. No credentials belong in `fm1.toml`, source, test scripts, documentation or bug reports. Netwatch enables radio automatic-join mode during its screen initialization.

After joining, query `fm1-base/tools/fm1_remote.py wifi status`; it reports connection state, the assigned IPv4 address, RSSI and receive statistics. The address is the station address, not a stand-alone access point. A host can also use `arp -a`, `ip neigh` or the router's DHCP-client list. Client isolation on the WLAN can prevent a computer from reaching the instrument even when DHCP succeeds.

With `HOST` set to the displayed IPv4 address, common ping commands for selected data lengths are:

```sh
ping "$HOST"
ping -s 56 "$HOST"
ping -s 56 -c 4 "$HOST"
```

Linux `ping -s`, macOS/BSD `ping -s` and BusyBox `ping -s` specify ICMP data bytes. Windows PowerShell/CMD uses `ping -l 56 "$env:HOST"`. Termux uses the Linux syntax. Omit `-s`/`-l` for the normal OS default, which is not necessarily zero. Do not infer pitch from IPv4 header size, packet text or source address.

After an association attempt, `fm1-base/tools/fm1_remote.py wifi diag` reports `assoc <12-hex-digit-BSSID> sent N rx R status S parser P`, without revealing the SSID, passphrase or derived keys. `N` counts Association Requests across all attempts, including retries. `R=1` means that a candidate Association Response was received and the remaining fields describe the last candidate. `status=65535` means that no fixed-parameter status was available; otherwise it is the literal little-endian IEEE 802.11 status code from the response. Parser results are 0=no candidate, 1=accepted with a valid AID, 2=non-success AP status, 3=truncated response and 4=response-address mismatch. Together with `wifi status`, these distinguish a silent association exchange from explicit AP rejection and local parsing/address rejection. They do not change the WPA2 exchange.

The platform dependency moved from OFFWORLD's original `b0c384b` to fm1-base `6701f09` for a specific technical reason: the original pin contains neither `wifi/wifi_ip.c` and `wifi/wifi_ip.h` nor `device/wifi_own.c`, so it provides no fm1-own IPv4, WPA2 station or DHCP path to extend. Netwatch retains the selected migration, with its required BSP support, instead of recreating an entire independent Wi-Fi stack. Its ICMP validation, mapping, bounded queue and ordinary-UI behavior are tested both with the platform's host network and the original application scenarios.

### Resource strategy

Poll each IP service from the device main loop, enforce the IPv4 header limit and frame maximum before assembling a reply, and route station replies through the protected unicast sender. The diagnostic firmware application is 236072 bytes and reports RAM code 4032/32768 bytes, RAM data+BSS 66676/98304 bytes and pool use 318368/344064 bytes; the installable package is 616895 bytes. The current maximum ICMP message is 512 bytes (504 data bytes), fitting its 576-byte frame buffer with the 32-byte 802.11/LLC and 20-byte IPv4 overhead. Host fixtures may synthesize equivalent local Wi-Fi frames; do not route them to a physical WLAN. No packet path allocates memory dynamically.

### Mapping and release

Feed ICMP data length, not IP fields, into a 15-note C-minor-pentatonic mapper (`bucket = payload / 64`, saturated at 14): 48, 51, 53, 55, 58, 60, 63, 65, 67, 70, 72, 75, 77, 79, 82. Preserve source and sequence for diagnostics only. A single outstanding gate runs 220 ms; drain the oldest waiting event when it releases and use existing engine note-off for envelope release. Reset the network voice and queue in panic/all-off paths without changing ordinary voices.

## Why the choices hold

The seam carries exactly four scalars, so synthesizers can map them without knowing ARP, DHCP or encryption. Payload-only mapping ensures identical data sizes create identical pitches across source addresses, sequence numbers and arrival times. MIDI output and visual feedback remain derived reactions; synthesis, randomness and look are not network-dependent. Host throughput is a logic check, not a hardware audio benchmark.

Hardest effect: receive traffic at or above the queue capacity. Force producer and consumer into the same millisecond, verify accepted sequence numbers and ICMP source/checksums, and ensure drop accounting saturates while no new pitch is accepted past the limit. Do not use oversized-input failures as permission to weaken protocol validation.

## Exposure risks

The simulator cannot establish WPA2 radio coexistence with Bluetooth, retransmission timing, dynamic DHCP addresses, RF loss, true speaker release or musical audibility. The event is synchronous and nonblocking, but actual interrupt/main-thread ordering on device must be checked. Failing early filter and full parser differ: negative protocol tests should assert the parser result, not just acceptance for later rejection. Public host logs must not include Wi-Fi passwords, and port discovery never authorizes mass erase. USB identification alone does not demonstrate firmware installation, a MIDI/control channel or Wi-Fi operation.

## Tests and hardware

Run from the repository root with the local fm1-base toolchain installed:

```sh
mkdir -p build/tests
gcc -std=c11 -Wall -Wextra -Werror -pedantic -DFM1B_WIFI=1 -I. -Ifm1-base/include tests/netwatch_unit.c -o build/tests/netwatch_unit
build/tests/netwatch_unit
sh fm1-base/tests/wifi/run.sh
X0X_FONTSET=terminus fm1-base/.venv/bin/python fm1-base/tools/build.py . --host
X0X_FONTSET=terminus fm1-base/.venv/bin/python fm1-base/tools/build.py .
build/host/netwatch_host tests/netwatch_host.txt build/host
```

The mapper passes 196786 checks over every possible 16-bit payload length, table boundaries, source independence, full queue, recovery, wrapping and invalid arguments. Sanitized Wi-Fi tests cover both STA and AP replies, addressing, identifiers, payload copying, header options, padding, truncation, bad length/checksums, fragments, wrong ICMP types, non-unicast destinations and transmit capacity. The host scenario sends actual ICMP requests through the simulated WPA2/DHCP network and validates four correct Echo Replies, no malformed replies, the event-to-note/release pipeline, a 32-entry full queue, 68 dropped events and recovery after draining. The five original OFFWORLD host scenarios—basic, split, glide, world and MIDI—also pass. These are host results, not radio or audible-hardware results.

Hardware checks must be reported separately from host tests. On the tested FM-1, the stock application updater installed the diagnostic image successfully and the existing USB remote worked. The selected AP advertised WPA2-PSK with CCMP for both group and pairwise ciphers, no required PMF, channel 10 and RSSI -53 dBm. The bounded join sent 18 Association Requests over its retries and received a matching Association Response: `wifi diag` returned `assoc 5a044fb0e4e2 sent 18 rx 1 status 41 parser 2`; `wifi status` remained `failed - 0.0.0.0`. Status 41 means invalid group cipher. The scan security parser accepts only CCMP group and pairwise suites with PSK and non-required PMF, matching the station's association RSN element; no cipher or association change was made on the basis of this contradictory AP response. EAPOL and DHCP were never reached, and a wrong passphrase was not the cause of this rejection. Real ICMP replies, payload-dependent audible notes and release remain unverified until an association succeeds.

When an AP accepts the station, verify WLAN setup and DHCP, several payload sizes against the table, audible release, absence of stuck voices under a practical ping burst, normal keyboard/preset/city/film controls and reboot with saved settings. A practical soak should exercise the real network and DSP together; a host flood counter does not establish that hardware sounds correct. Update only through M-Flasher's ordinary application-firmware mechanism. Do not mass-erase or write its bootloader, recovery or partition regions.

## Licensing

OFFWORLD and fm1-base retain their MPL-2.0 attribution and notices. Their upstream repositories and credits remain in the project documentation. Netwatch changes follow those notices; no third-party license or attribution is removed.
