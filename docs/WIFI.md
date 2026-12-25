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

Thus, `wifi found`'s secured/non-open display alone is not evidence of a compatible BSSID. The next diagnostic lines expose the selected AP's exact captured beacon/probe-response RSN information element and the station request's RSN for direct comparison, still with no SSID or key. `candidate` is `candidate INDEX RSSI len SSID_LENGTH sec SECURITY BSSID`; `candidate_rsn` retains that particular BSSID's bounded raw information element with byte offsets, so a multi-BSSID same-name scan is not reduced to one aggregate security flag. Never infer an association between an IE and a network from two unlabelled lines. `security` is 0 for unsupported security, 1 for WPA2-PSK with CCMP group and pairwise suites and non-required PMF, and 2 for open. `rsn_size` is the advertised element length plus tag and length bytes; `rsn_len` is the retained raw prefix, capped at 64 bytes. The `rsn` lines concatenate to the selected AP's raw prefix exactly as captured, including element tag and length. `req_len` and the `req` line expose the exact station IE bytes. A typed-password manual request now selects the strongest compatible PSK candidate only; the strongest open/unsupported same-name BSSID is not a candidate. Saved/no-password joins retain their previous behavior.

The platform dependency moved from OFFWORLD's original `b0c384b` to fm1-base `6701f09` for a specific technical reason: the original pin contains neither `wifi/wifi_ip.c` and `wifi/wifi_ip.h` nor `device/wifi_own.c`, so it provides no fm1-own IPv4, WPA2 station or DHCP path to extend. Netwatch retains the selected migration, with its required BSP support, instead of recreating an entire independent Wi-Fi stack. Its ICMP validation, mapping, bounded queue and ordinary-UI behavior are tested both with the platform's host network and the original application scenarios.

### Resource strategy

Poll each IP service from the device main loop, enforce the IPv4 header limit and frame maximum before assembling a reply, and route station replies through the protected unicast sender. The final diagnostic firmware application is 238536 bytes and reports RAM code 4032/32768 bytes, RAM data+BSS 67588/98304 bytes and pool use 318368/344064 bytes; the installable package is 616895 bytes. The current maximum ICMP message is 512 bytes (504 data bytes), fitting its 576-byte frame buffer with the 32-byte 802.11/LLC and 20-byte IPv4 overhead. Host fixtures may synthesize equivalent local Wi-Fi frames; do not route them to a physical WLAN. No packet path allocates memory dynamically.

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

Hardware checks must be reported separately from host tests. An initial hardware attempt used the stock application updater and existing USB remote successfully. It sent 18 Association Requests and received one matching Association Response: `assoc 5a044fb0e4e2 sent 18 rx 1 status 41 parser 2`; `wifi status` remained `failed - 0.0.0.0`. Status 41 means invalid group cipher, before EAPOL or DHCP, so that response could not indicate a wrong passphrase. However, its `wifi found` security aggregate did not prove the selected BSSID's compatibility: the old manual request path could choose a same-SSID open or unsupported-security advertisement, even when another scan record classified the network as PSK. The initial result therefore could not establish that the selected AP's raw RSN matched the hard-coded station request, and no station-side root cause could be ruled out from it.

A subsequent stock-app diagnostic run with the compatible-only password selection ended at `failed - 0.0.0.0 ... not found`, without an Association Request. Its retained scan mapped the target record at index 1, RSSI -55 dBm, channel 10, to RSN IE `30180100000fac020200000fac02000fac040100000fac020000`. This is RSN version 1, group cipher TKIP (`00:0f:ac:02`), pairwise TKIP and CCMP (`02`, `04`), PSK authentication and zero capability bits. Other records in that same capture advertised CCMP groups, so this is not a blanket decoding failure. No retained target BSSID offered a CCMP group cipher, and the filtered join correctly did not mistake the secured/non-open display flag for compatibility. The initial status 41 cannot retrospectively prove the earlier BSSID's raw IE, but Invalid Group Cipher is consistent with this demonstrated target security mismatch. The station's unchanged request is CCMP group and pairwise with PSK: `30140100000fac040100000fac040100000fac020000`. No TKIP, PMF or association behavior was changed on conjecture. Consequently physical DHCP, real ICMP Echo Replies, notes and release could not be exercised on this network; host results do not establish them.

A follow-up intended to test a WPA2-CCMP-only configuration first appeared to revive the compatible BSSID. Parsing the RSN alone was not enough: the diagnostic's `candidate` line had used the buffer start instead of the advanced output pointer when adding a separator, deleting its label and index. Raw SysEx captures isolated that formatting defect; a CCMP IE immediately before the truncated RSSI line did not prove that it belonged to the target. The corrected line identifies every BSSID with its parsed security and SSID length. Repeating fresh scans after the 2026-12-25 setting choice gave the target's BSSID `5a044fb0e4e2`, SSID length 9, parsed security 0, RSSI -57 dBm (later -56), and the same raw RSN `30180100000fac020200000fac02000fac040100000fac020000`. A nearby CCMP-only BSSID `58044fb2e4e2` had SSID length 6 and was not the target. Three typed-password request sweeps found the supplied name one, two and three times, with zero compatible matches each time. It reached no BSSID selection, authentication, association or EAPOL step: status was `failed - 0.0.0.0 ... not found`. This is the planned CCMP-only selection rejecting a still-incompatible group cipher, not a password failure.

The CCMP-only switch was initially not observed on the target during the preceding measurements, so fresh beacon inspection was required rather than assuming the setting had propagated. Those measurements also established a firmware diagnostic defect, since fixed: the diagnostic's `candidate` line had used the buffer start instead of the advanced output pointer when adding a separator, deleting its label and index. Raw SysEx captures isolated that formatting defect; a CCMP IE immediately before the truncated RSSI line did not prove that it belonged to the target. The corrected diagnostics restore the `candidate INDEX OFFSET` layout and identify every BSSID with its parsed security and SSID length. Temporary scan-request counters were removed after the measurement. This follow-up did not broaden cipher or PMF selection behavior.

### Fresh CCMP measurement and remaining reachability blocker

On 2026-12-25 a `wifi saved` query returned no profiles, so there were no profile indices to delete and no NVS erase was performed. A radio `off`/`on` cycle was followed by a fresh `scan` with 4200 ms collection time and `diag`, resetting the previous candidate state. The target then independently identified itself as BSSID `5a044fb0e4e2`, SSID length 9, `sec 1`, RSSI -53 dBm, with raw RSN `30140100000fac040100000fac040100000fac020000`: RSN version 1, CCMP group and pairwise suites, PSK and non-required PMF. This is a newly measured target-specific result, not an inference from the nearby `58044fb2e4e2` BSSID, whose SSID length is 6. The previous TKIP-only conclusion stopped applying after this fresh scan; the invalid-group-cipher association result cannot be generalized to this later exchange.

The next typed-password join had exactly one Association Request, one matching response, literal status 0 and parser result 1. The raw station request was 22 bytes and exactly matched the target's CCMP/PSK RSN advertisement. Reaching `connected` requires the station's four-way key exchange to have succeeded before `wl_start()` begins DHCP, so the nonzero DHCP address and subsequent saved-profile response are evidence of completed WPA2/EAPOL, not an assertion based on a beacon alone. The assigned address was `192.168.1.14`, with documented RSSI samples from -51 through -54 dBm. `wifi saved` then returned the target slot. The same application package was installed again through the stock application updater as the controlled restart; the radio then automatically reconnected using the saved PMK without a retyped password, restoring the same address and connected state. The bootloader, recovery and partition images and unrelated NVS data were not touched.

After DHCP, the host had route `192.168.1.14 dev wlp3s0 src 192.168.1.17`; each size 56, 63, 64, 192 and 504 was sent as ten pings with `-i 0.30 -W 2`, including the initial confirmation run. Each run reported 10 transmitted, 0 received and 100% loss, with `Destination Host Unreachable` and `ip neigh` `INCOMPLETE` or `FAILED`, so no Echo Reply RTT exists to report and none of these requests can be claimed as an ICMP-triggered sound. Three separate pings to gateway `192.168.1.1` received replies in 3.65, 4.91 and 18.0 ms; that is host/gateway connectivity only, not FM-1 acceptance. The FM-1 remained associated to the same target with nonzero address and approximately -51 to -54 dBm receive RSSI during and after these attempts. Read-only `tcpdump`, `wpa_cli` and supplicant D-Bus access were denied for this unprivileged account; no sudo or network reconfiguration was used. These observations establish an unresolved ARP/host-to-FM-1 reachability blocker, consistent with WLAN client isolation or different access-point paths, but do not by themselves prove which network component rejects the traffic. Consequently the actual ICMP-driven burst, bounded physical drops, 220 ms gate/release and no-panic checks remain unperformed. One bounded retest after the saved reconnect sent another five payload-56 requests: all five were lost and ARP was `FAILED`, for 55 total requests and zero Echo Replies in this session. A subsequent 10-second FM-1 quality sample was `q -53 dBm 2000k tx 6 retried 1 lost 0 rxover 0`, with connection RSSI -51/-52 dBm; the aggregate TX counter does not identify any packet as an Echo Reply.

A request for 48000 Hz USB capture returned ALSA `Rate doesn't match (requested 48000Hz, get 44100Hz)`; the device's native stereo S16 capture was therefore opened and measured at 44100 Hz, not misreported as native 48-kHz capture. A separate USB-MIDI control measurement, not an ICMP test, produced two tones with dominant DFT estimates 130.7 Hz for C3 and 155.1 Hz for Eb3, near their 130.81 and 155.56 Hz nominal pitches, with different MIDI bucket inputs and a returning envelope. The baseline includes the application's rain/noise, so nonzero late samples are not silence or stuck-voice evidence. HOME, PRESET increment/decrement, USB keyboard-note messages, `release-all`, screen-reader responses and restoration of `OFFWORLD BRASS` responded on hardware. Digital USB PCM cannot confirm physical speaker audibility. The installed crash-history feature was not enabled in `fm1.toml`, and its query returned no response, so absence of crashes cannot be inferred from that query.

When host-to-FM-1 reachability is available, complete several payload sizes against the table, audible release, absence of stuck voices under a practical ping burst and actual panic/control evidence. Use USB PCM's actual native rate; do not substitute an unsupported resampling rate for it. NetFlow remains out of scope. These Ravenclaw attempts are historical and are superseded for physical acceptance by the Portal measurements below.

### Portal physical acceptance

Portal was tested without repeating the failed Ravenclaw probing. Fresh target-specific RSN inspection selected BSSID `58044fb2e4e2` with security 1 and the 22-byte CCMP group/pairwise, PSK, non-required-PMF request exactly matching the station's RSN. Association succeeded with status 0 and a valid AID. The subsequent DHCP address was `192.168.1.14`; measured RSSI was -51 to -56 dBm. A 10-second post-update quality sample was `q -54 dBm 2000k tx 26 retried 3 lost 0 rxover 0`.

`wifi saved` listed Portal; the unrelated existing profile was retained. Only then was the temporary local credential file unlinked. A stock application-only update restarted the FM-1, and automatic saved-profile reconnection restored Portal and the same nonzero DHCP address without any password in the command, repository or log. Association can remain visibly `joining` while retries are in progress; a status query must wait for the connected state instead of treating an early `on - 0.0.0.0` response as a completed reconnect. No bootloader, recovery or partition image was targeted and no host network reconfiguration or privilege escalation was used.

The independently sent eight-request checks received 8/8 replies for every payload 56, 63, 64, 192 and 504, with zero loss. A separate native-PCM trial sent ten requests per size, also all replied with zero loss:

| ICMP data bytes | Mapped note | RTT min/avg/max (ms), 10 replies |
|---:|---|---|
| 56 | C3 | 2.468 / 6.630 / 30.114 |
| 63 | C3 | 2.693 / 4.021 / 9.353 |
| 64 | Eb3 | 2.253 / 6.353 / 20.350 |
| 192 | G3 | 3.294 / 5.221 / 15.989 |
| 504 | Bb4 | 4.589 / 8.080 / 26.179 |

The PCM capture was native 44100 Hz stereo S16, not a requested 48000 Hz stream. Its pre-ping RMS was 107.145; sustain RMS was 589.182 for 56 bytes and 595.347 for 64 bytes. Strongest narrowband components measured 130.8 and 133.1 Hz for the two C3 runs, 155.4 Hz for Eb3, 196.1 Hz for G3 and 468.0 Hz for Bb4, against nominal 130.81, 155.56, 196.00 and 466.16 Hz. The sustained FM timbre and modulation mean that this is an observed spectral component, not a precision tuning measurement. Payload 504 maps to bucket 7, Bb4, and was deliberately not mislabeled Eb3. These actual ICMP-driven tones are distinct from the earlier USB-MIDI control tones.

A follow-up 80-request, 504-byte burst at 20 ms spacing received 80/80 Echo Replies with 0% loss and RTT min/avg/max 4.479/9.718/33.237 ms. Bounded repeated PCM bursts returned to the application's background/noise floor; the app's rain means silence or an RMS of exactly zero is not expected. There is no physical drop-counter query that would attribute each dropped sound event without adding new diagnostics: the exact 32 queued/68 dropped result belongs to the host model. Physical ping statistics describe replies, not the number of notes synthesized.

Holding the existing REC button for over one second produced the screen-reader announcement `ALL NOTES OFF` while the ICMP queue was active. In the synchronized PCM trial the queued-burst window at 2.3–3.2 s had RMS 469.426, the 4.5–4.9 s post-all-off window 128.943 and the 7.0–7.9 s final background window 62.202 (pre-ping baseline 74.912); existing keyboard input and HOME/PRESET controls then still responded. The PCM establishes a returning envelope, not cycle-exact hardware timing of the 220-ms gate. This exercises `all_off()`, which clears the network voice and pending queue together with the ordinary voices, rather than treating MIDI CC123 as proof of Netwatch panic clearing. `app_panic()` retains its reset as well. The five original OFFWORLD host scenarios still pass. Absence of a response from the optional disabled crash-history facility is not treated as proof that no crash ever occurred.

An initialized final diagnostic sample after the traffic reported `protected=625`, `ARP parsed=17`, `target=16`, `built=16`, `tx_call=16`, `tx_ok=16`, `tx_err=0`. These are real radio/protected-receive and ARP build/send counters, not Echo Reply counters. During diagnosis, a transient diagnostic-build error initialized the reporting array before its source structure and yielded meaningless values; those values were discarded, the ordering corrected and the stock app rebuilt/reinstalled before recording this sample. The corrected STA FromDS Echo Reply destination is the original sender MAC in Address 3, while Address 2 remains the AP BSSID; ARP already used its payload sender MAC. The successful protected Echo traffic therefore exercises the corrected STA direction rather than a speculative guest-isolation workaround. Diagnostics contain no passphrase, PMK, CCMP key or decoded packet payload.

The final 616895-byte `netwatch.fwsc` has SHA-256 `3789cb60493f47ecdc0d602e4243b690f135e1e9ebacb18411c5e9ab46f90a60`; the 238536-byte application binary has SHA-256 `1b86db27386cf4d0e5bfc6136dece869b7675d8cf863332032f291ae7407988f`. Digital USB PCM verifies the generated waveform and returning envelope, not acoustic audibility from an external speaker or headphones.

## Opt-in RSN TKIP

This branch adds station-side **WPA2/RSN TKIP**, not WPA1, WPA enterprise, SAE, WEP or a mixed hardware/software TKIP datapath. It accepts exactly a TKIP group with either TKIP or CCMP pairwise encryption, and ordinary CCMP group/pairwise. CCMP is preferred when an AP offers it and remains the default when it does not. TKIP pairwise with a CCMP group, unsupported AKMs or ciphers, required management-frame protection, truncated suite lists, oversized RSN elements and malformed embedded messages are rejected rather than downgraded. The full AP RSN IE is retained for Message 3 verification; the Association Request advertises only the selected policy. Hardware replay filtering, including broadcast CCMP counter windows and TKIP TSC behavior, has not been exercised by these tests. No claim is made about discarding large-CCMP-IV or duplicate-TKIP-IV MPDUs; those require target-level verification, not a host model of register writes.

### Requesting one session

Enable it explicitly while Wi-Fi is fully off, then turn the radio on and use the normal join procedure:

```sh
fm1-base/tools/fm1_remote.py wifi security tkip on
fm1-base/tools/fm1_remote.py wifi on
fm1-base/tools/fm1_remote.py wifi join "$SSID" "$PASSWORD"
```

The armed policy covers this join cycle, so rejoining the same network does not change key derivation mid-attempt. The next different join, radio-off operation or cancellation returns to CCMP-only selection. On/off changes are refused while a radio session or join is live; this keeps an established session from silently switching parsers or MIC algorithms. `wifi security tkip off` clears an unused armed request while off and does not cancel a live session. The flag is not persisted and the stored WPA2 PMK/schema/code superblock has not changed. Existing CCMP saved-profile and automatic-join behavior stays unchanged until an explicit request is made.

### Handshake and records

`wifi_tkip.c` implements HMAC-MD5 EAPOL authentication, ARC4 with the initial 256 bytes discarded for RSN key streams, and Michael with distinct TKIP MSDU and EAPOL inputs; the TKIP handshake uses the existing bounded SHA-1 PRF for its 64-byte PTK. TKIP uses the original RSN descriptor (`0x02`), descriptor version 1, and RC4-encrypted Key Data. CCMP-pairwise/TKIP-group uses version 2, HMAC-SHA1, and AES key unwrap for its GTK. Frame bounds and suite selection precede MIC checks, key unwrapping, nonce/replay checks and hardware access. Accepted Message 3 data contains the complete, matching captured RSN IE before a valid GTK KDE. RSN alignment padding may begin with `0xDD`, followed only by zero bytes; existing all-zero padding remains accepted. A genuine trailing TLV between the GTK KDE and alignment padding retains bounds-checked parsing.

The pairwise PTK layout is KCK, KEK, TK, TX MIC and RX MIC (64 bytes). A GTK is 32 bytes. Hardware entries store the 16-byte TK followed by the TX and RX Michael keys, rather than repeating or reversing them. Pairwise and shared keys have separate tables, TSC registers and mode bits. Directional row construction follows the vendor driver’s `AsicAddSharedKeyEntry` and STA pairwise paths ([RT3070 ASIC reference](https://github.com/merces/rt3070-linux3/blob/master/common/cmm_asic.c#L2086-L2166)); the 32-byte helper writes exactly eight words and does not change the legacy CCMP helper. Shared IV/EIV registers use the hardware key-ID mapping in the Linux [rt2800 key sequence](https://github.com/torvalds/linux/blob/master/drivers/net/wireless/ralink/rt2x00/rt2800lib.c#L1710-L1757). The shared-key cipher mode uses only the established TKIP encoding. There is no speculative shared-cipher write at `0x6B00`.

Group rekey leaves pairwise key material and TSC state installed. Replay of the same authenticated Message 3 or group message resends the expected response without reinstalling key material or resetting IV state. Replay counters must never decrease; a replay with changed key material is rejected. M3 is classified by Pairwise Key Type, not by the Encrypted flag. Group Key Data must be encrypted and its response has zero Key Data and secure group flags, not M2/M4 pairwise semantics. Version, MIC, body length, ANonce, suite selection, key-ID/KDE format and protocol padding are validated before installing or changing key state. A malformed initial negotiation cannot write the key table; an initial handshake failure or session teardown clears its sensitive state, whereas an invalid message on a connected session is ignored without replacing valid keys.

### Validation and limits

Published vectors cover MD5, long-key HMAC-MD5, ARC4/drop-256, Michael including successive-input chaining and fragment-vs-MSDU inputs. Independent station fixtures cover both accepted policies, PTK/MIC formats, GTK unwrap, replay-safe rekey, malformed input, exact directional register writes and limited teardown. Strict RSN parser tests exercise list counts, truncation, OUI/cipher/AKM mutations, PMF, incomplete IE retention, reject-before-fallback and CCMP preference. Lifecycle and real remote-parser tests cover explicit on/off and one-join-cycle consumption. Sanitized host tests and simulator register tracing are **not proof of radio encryption, MIC offload, reassembly/replay behavior or coexistence with Bluetooth**. The fake radio does not encrypt/decrypt TKIP data frames or supply ring0 block replay offload.

Host validation covers the complete `tests/wifi/run.sh` suite, all 196786 existing Netwatch mapper checks, the host network scenario and the original OFFWORLD scenarios. The application host build, target compile, static register-access checks and installable package build succeed. These are reproducible build/protocol checks, not an on-device regression or proof of data encryption.

All previous CCMP/Portal physical measurements before this paragraph describe earlier CCMP builds; they do not themselves validate this TKIP work. A post-build regression of the 243552-byte application binary (`3e2e0e79b7e996150742fee57e868e0821e7d03e7323ac76bed12739fe860efc`), packaged as the 616895-byte `netwatch.fwsc` (`a052a36ad2c2f90504d07a8fd40fe441ec6465b98673ee9e8356a5cfcaa00755`), used the stock application-only updater over a temporary raw-MIDI transport adapter. The device reported `FM-1_57600` running after the update. The existing saved Portal profile then rejoined automatically without enabling TKIP or changing credentials. Its advertised and request RSN IEs were both the normal 22-byte CCMP group/pairwise/PSK descriptor, at RSSI about -54 dBm.

Two independent four-ping, 56-byte-data runs each received 4/4 Echo Replies with 0% loss. The first run had min/avg/max RTT 2.670/868.408/2178.201 ms, after closely spaced live and host traffic; the normal-interval follow-up measured 3.027/3.661/4.917 ms with 0 retried and 0 lost in its 10-second device sample. In that sample the device reported `data 123 protected 123 kept 22`; ARP reported `target 1 built 1 tx_call 1 tx_ok 1 tx_err 0`. These are measured physical CCMP association/DHCP/protected-receive/Echo/ARP checks, not host-simulation proof. No TKIP radio operation or TKIP data frame was attempted, and no physical mixed-AP group rekey or IV-walk test has been performed.

Host validation of this update covers all 25 `tests/wifi/run.sh` checks, all 196786 existing Netwatch mapper checks, the host network scenario and the original OFFWORLD scenarios. Runtime reproduction is recorded in `build/tests/tkip-final-suite.out`, `build/tests/tkip-ccmp-install.log`, `build/tests/tkip-ccmp-status.log`, `build/tests/tkip-ccmp-ping.log` and `build/tests/tkip-ccmp-steady-ping.log` (local ignored artifacts). The `itype/clflash` M-Flasher path is preserved. A coordinator-authorized mixed-AP run remains necessary, with a TKIP-capable reference peer or equivalent radio-level observations to prove encrypted traffic after EAPOL and group rekey, retransmission/rejoin and IV-walk behavior. No secrets, PMKs or live session keys belong in logs, source or this document.

## Live Portal Auto result — initial M2→M3 observation (25 December 2026)

Portal BSSID `58:04:4f:b2:e4:e2` was observed with the existing saved profile and radio-safe scans. Its RSN IE `30180100000fac020200000fac02000fac040100000fac020000` is RSN OUI `00:0f:ac`, PSK AKM, group TKIP and pairwise CCMP/TKIP—**not WPA1**. The default remains CCMP when both pairwise ciphers are available. An opted-in association request selected CCMP pairwise/TKIP group; an ordinary request after disabling TKIP used CCMP/CCMP. No AP setting, credential, PMK, PTK/GTK, nonce or saved-profile layout was read, printed or changed.

The opted-in mixed attempt in this earlier run associated, then received three M1 retransmissions and generated three M2 responses. No M3 arrived in that run. Final counters: `m1rx=3`, `m2gen=3`, `m3rx=0`, `m4gen=0`, group RX/TX=0, replay seq=3, reject=0. Safe key metadata reported a 64-byte PTK derivation, but only the PTK component-presence flag was set. No actual key material was emitted. The 32-byte pairwise table entry at 16416 had attributes=0; SKEY=0, group mode=0, and pairwise/group IV/EIV=0. There was **no installed GTK/active PKEY/SKEY, secure data session, DHCP address or protected RX/TX**.

The three M2 EAPOL DMA calls returned success with length153; DMA acceptance alone does not prove over-air reception, 802.11 ACK or AP acceptance. Likewise, `wrong password?` in this failed state is not a PMK-verification result. Association, received M1 and generated M2 do not establish a physical TKIP pass. Music was correctly not run.

With TKIP disabled after a radio-off cycle, a clean saved-profile CCMP rejoin also stalled at three M1/M2 attempts with no M3 and the same absent secure-key/protected-data evidence. Thus **current Portal Auto also fails the CCMP compatibility check**; no new CCMP ICMP or RTT result exists. The eight prior pre-Auto CCMP Echo Replies and their RTT measurements above remain valid only for that earlier AP state. No cause was assigned to the AP or driver without air evidence.

A TKIP enable attempt while the radio was on was refused as `wifi_on`. Radio-off enable succeeded as a non-persistent one-join setting; after testing, radio-off `wifi security tkip off` succeeded and the final observed state is radio OFF. `wifi on` after this restores the original non-TKIP policy. No saved network was created or removed.

Independent review found and host vectors fixed an erroneous missing MIC in TKIP M4/group-M2 construction. These later responses now carry descriptor version plus SECURE+MIC: `0x0301` (version 1) or `0x0302` (version 2), without ACK, Pairwise or key data. M2 carries version + Pairwise + MIC (`0x0109` for v1, `0x0102` for v2); its independently copied synthetic vector is `0x0108`, never SECURE/ACK. M4 is never reached in the physical blocker above, so this correction did not resolve that boundary. Public hostap constants and independently recomputed RFC-HMAC fixtures—not echoed implementation output—bind the exact frame/MIC checks. All 25 `tests/wifi/run.sh` checks passed with these changes and safe rejection/DMA instrumentation.

The stock app-only updater completed for application `244180` bytes, SHA256 `9fb44b479e302f5e43ce1d8d1e5d5655c8d91c84c909da1da6d12c9d76319a28`, package `616895` bytes, SHA256 `889859fbe2f5cb80eb14d94fbe713bb9b2ef4ce6471a2a52e82e68332e83ec58`; root-relative `sha256sum -c` verified both after installation. FM-1 reported `FM-1_57600` restarted. The applicable physical evidence is ignored `build/tests/tkip-live-m2-dma.log`, `tkip-live-gates-off.log`, `tkip-ccmp-clean-rejoin.log`, `tkip-final-off.log`, `tkip-reject-suite.out` and `tkip-reject-install.log`. These are failed EAPOL/lifecycle observations, **not mixed TKIP data-plane validation**.

No full Pirates 28-note acceptance, ICMP timing, PCM capture or live GTK/rekey/IV-walk result was produced under the failed conditions. No GTK rotation was implied from the guard value. At this earlier stage, the requested Portal-side capture of M1/M2/M3 presence/retries, 802.11 ACK/retry outcomes and any deauthentication reason was unavailable. Diagnostics continued without tcpdump; the later device-side result below subsequently supersedes the initial `m3_seen=0`-only observation. No keys or nonces were emitted.

## Current-Portal A/B with the recorded CCMP application

The unchanged, previously accepted application in `Netwatch-netwatch-icmp/build/netwatch.bin` (SHA256 `1b86db27386cf4d0e5bfc6136dece869b7675d8cf863332032f291ae7407988f`) and its package `3789cb60493f47ecdc0d602e4243b690f135e1e9ebacb18411c5e9ab46f90a60` supplied a concrete A/B against current Portal Auto. This uses the recorded accepted artifacts and their documented pre-Auto success; it is not a claim of a newly verified reproducible source build. With the saved profile, the CCMP-only requester sent 18 Association Requests and received an Association Response with status **41, invalid group cipher**. It did not reach EAPOL, M2, DHCP or protected data. The logs are `build/tests/tkip-ab-ccmp-initial.log`, `tkip-ab-ccmp-join.log` and `tkip-ab-ccmp-install.log`.

Thus the two present failures in the A/B attempt have different local boundaries: **CCMP-only is refused at association; the TKIP-capable mixed request associates and sends M2 but had no observed M3 in that run**. The later staged diagnostic attempt below did observe an M3-shaped candidate, rejected in GTK parsing. The former observation cannot provide an M2 ACK comparison and neither proves an over-air transmission loss. The previously accepted CCMP application's pre-Auto protected-ping result is not claimed against the current AP configuration. After the comparison, the stock updater restored the exact previously installed TKIP artifact `9fb44b479e302f5e43ce1d8d1e5d5655c8d91c84c909da1da6d12c9d76319a28` from package `889859fbe2f5cb80eb14d94fbe713bb9b2ef4ce6471a2a52e82e68332e83ec58` (`tkip-ab-restore-install.log`). Its EAPOL blocker above remains unchanged. Portal was not changed and has **not** been confirmed to be TKIP-only.

## M3 reception and GTK-parser rejection (25 December 2026)

A bounded follow-up was installed with the stock updater as application `244512` bytes, SHA256 `0058bde46ede4a2bab98024f7424a509ad40aa67cf474d231aaa6e9811b5a024`, package `616895` bytes, SHA256 `548b21f85c79133f184328f2095fcff655654ca9e7ba3b67da402663a8bc7321`. Its deterministic rebuild gave identical hashes. All 25 Wi-Fi checks, the Netwatch host network scenario, the simulated stock-updater checks and the package's pinned flash/OTA comparison passed. The local diagnostic-only fm1-base revisions are `c140df68a990798bd599b82d001747dedb3e5b4e` and `d51e9da1724e5f0c200afc04094c5769b63cc7ae`; no security, EAPOL, association, credential or radio timing changes are attributed to these two amendments. Only bounded MIDI formatting and diagnostic counter ownership/collection changed.

The settled saved-Portal TKIP attempt associated and generated M2, as before, but this time reported **one M3-shaped candidate (`m3_seen=1`), zero accepted M3 (`m3rx=0`), and `reject_bits=64`**, the GTK-parser rejection bit (not a MIC rejection). The non-secret packet metadata is `last_info=5066` (`0x13CA`), `last_body=179`, `last_data=80`.

The next diagnostic-only application (SHA256 `7b83df9f2044887f5f73a86cdf39161fd6357c6246d8b2d89941ffd73cea0fe7`, package `90f0eb07fa2c2f1395b49b7981e55130cb8f7d91f43be39da4a3de398336aee7`) separated the rejection into AES unwrap return/length, initial AP RSN IE length/match, and GTK KDE/padding categories. Its physical result was **stage 5, padding, with wrapped/unwrapped lengths 80/72**. Successful AES unwrap and complete matching AP RSN IE therefore preceded the GTK-alignment failure; no decrypted bytes, key material or wrapped payload was exposed. Official hostap `src/ap/wpa_auth.c` constructs AES alignment padding as `0xDD` followed by zero bytes, independently identifying this local strict-all-zero check as the concrete defect. No M3 semantics were relaxed for this measurement, and the old acceptance rule produced no M4, active GTK, DHCP or protected traffic. The confirming logs are ignored `build/tests/tkip-gtk-stage-live.log`, `tkip-gtk-stage-suite.out`, `tkip-gtk-stage-host.log` and `tkip-gtk-stage-install.log`. Radio and TKIP opt-in were OFF after that attempt.

Two consecutive clear-on-read MAC windows reported respectively `tx_ack_now=12`, `tx_rety_now=0`, `tx_lost_now=0`, `rxover_now=39`, then `0,0,0,67`. These are real radio-wide aggregate reads outside the joined-link quality sampler, not per-M2 ACK/AP-acceptance counters, and their time windows include other association/EAPOL transmissions and receive handling. They cannot be used to infer M2 delivery. Values changed because each accepted read clears the registers.

No M4 was generated, GTK was not installed, DHCP stayed at `0.0.0.0`, and protected RX/TX remained zero. The `wrong password?` status label still does not establish actual PMK rejection. Consequently no protected TKIP session, live ICMP or RTT, GTK rotation, IV walk or Pirates acceptance was run or claimed. The diagnostics now preserve all reject labels across bounded MIDI text frames rather than truncating them. Evidence is in ignored `build/tests/tkip-air-second-live.log`, `tkip-air-final-install.log`, `tkip-air-firmware-final.sha256`, `tkip-air-final-suite.out`, `tkip-air-host-final.txt.log`, `tkip-air-install-test.log` and `tkip-air-package-check.txt`. Final cleanup is recorded in `tkip-air-second-off.log`: radio **OFF**, the TKIP one-join opt-in **OFF**, and enabling it while previously on was refused as `wifi_on`. No AP, saved-profile or credential setting was changed, and Portal has not been confirmed TKIP-only.

## M4 correction, protected Portal result and bounded Ravenclaw regression (25 December 2026)

The controlled final candidate is commit `4fa7513e8774d674e2067401449bda77c284df4a` on the [netwatch/tkip checkpoint branch](https://github.com/riverwolfrocks/Netwatch/tree/netwatch/tkip/Netwatch-netwatch-tkip), with fm1-base `ce2f3a5ef3b15317e8fabee0e94589de1fd0641f`. The 245816-byte application has SHA-256 `3aa92d82f0fe709874a10c927ab65eb14e5e7dae0cd1758f17d3eaf719972dcb`; the 616895-byte installable package is `111411501990685b1f062da54873c9a61cacc3aca515cf665cba9b059346e54c`, and the unchanged loader OTA image is `abc0d7e0c7a8db08bfa27aa72cbcf57209dbfb07e6341270e0b84be085c238bc`. All three local hashes were checked against `build/tests/tkip-hw12-keyinfo-hashes.log`.

The RSN response changes were validated independently, not inferred from successful DMA: M2 is MIC+Pairwise without Secure; pairwise M4 carries M3's MIC version, MIC+Secure+Pairwise and zero RSN Key Length; a group response carries M1's MIC version, MIC+Secure without Pairwise and zero RSN Key Length. Public-parser fixtures cover both GTK IDs, TKIP/CCMP wrapping, replay-safe retransmission, changed-key replay rejection and malformed messages. The latest fixture additionally checks preservation of the other shared-key mode and the authenticated replay counter in the group response. This is structural host evidence, not a physical group-rekey observation.

With the existing Portal profile and the explicitly opted-in CCMP-pairwise/TKIP-group mode, the final image received and accepted M3 and generated M4 with Key Info `0x030A` and Key Length zero. `m4 generated=1`, `tx_call=1` and `tx_dma_ok=1` establish M4 construction and DMA submission only; they do **not** establish a MAC-layer ACK or AP acceptance. Functional acceptance instead came after key installation and link readiness: DHCP assigned `192.168.1.6`, all four protected-peer pings replied with min/avg/max RTT `0.746/6.167/17.737 ms`, and targeted ARP was `1/1` with `tx_call=1`, `tx_ok=1`, `tx_err=0`. The earlier received reason-15 frame is not attributed to M4 formatting without air evidence. Evidence is `build/tests/tkip-hw12-keyinfo-protected.log`; no TKIP opt-in or AP setting was changed for the separate Ravenclaw test.

The same final image also completed the existing `Pirates 2: Medley` physical ICMP-event run: 28 responses for 28 flash packets, in the requested motif order, with every response before `ALL NOTES OFF`. The control sequence waited 400 ms before that all-off request. The corresponding USB PCM capture was zero at native 44100 Hz, so this is event/response/control evidence and **not** a claim of audible output or acoustic speaker validation. Pings supplied genuine peer traffic only after the connected/DHCP/protected-link gates. The raw captures and analyzers remain local under `build/tests/tkip_music/`.

A final normal `wifi join Ravenclaw` used only the existing stored profile and no password. Association returned status 0, and the captured AP RSN offered a TKIP group with TKIP/CCMP pairwise while the station requested CCMP/CCMP. One M1/M2/M3/M4 sequence was observed, M4 again reported `0x030A`, zero Key Length and successful DMA submission. After the bounded normal wait there was no fresh GTK, `gtkid=0`, `skey_addr=0`, group mode 0, link-ready state or DHCP address. No pings, ARP probes, music or other destination traffic were sent. This neither proves CCMP/CCMP operation nor identifies a confirmed credential, AP or M4-delivery root cause; the `wrong password?` general status label is not such proof. See `build/tests/tkip-hw13-ravenclaw-final.log`.

No AP-supplied group rekey, pairwise-TKIP data session, hardware Michael verification, IV/TSC rotation, hardware replay-window behavior, deauthentication/rejoin matrix or physical M4 ACK measurement was obtained. In particular, a stale diagnostic receive count and host fixture success must not be presented as live GTK rotation. The Ravenclaw cleanup and independent follow-up both reported radio **OFF**. All 25 `tests/wifi/run.sh` checks, including the strengthened rekey fixture and both host network tests, pass; the output is retained in `build/tests/tkip-hw13-complete-suite2.out`.

## Licensing

OFFWORLD and fm1-base retain their MPL-2.0 attribution and notices. Their upstream repositories and credits remain in the project documentation. Netwatch changes follow those notices; no third-party license or attribution is removed.
