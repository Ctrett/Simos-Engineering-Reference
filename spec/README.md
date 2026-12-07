# Halo system spec (v2)

"Halo" is the working codename for the gauge ecosystem (a trademark search is still needed before any public name).
These files are the contract between the firmware and the phone app: **change the spec first, then the code.**

| File | What it defines |
|---|---|
| [architecture.md](architecture.md) | Devices, who talks to whom, roles, data flow |
| [channels.yaml](channels.yaml) | Every value the system knows (id, unit, range). Source of truth for firmware and app |
| [cars/simos18.yaml](cars/simos18.yaml) | How to read each channel from a Simos 18 ECU (UDS 0x22) |
| [protocol.md](protocol.md) | ESP-NOW radio protocol between hub and gauges, and the BLE service the phone uses |
| [layout.md](layout.md) | JSON format of a gauge screen (what the app's editor produces and the gauge draws) |
| [layouts/](layouts/) | Built-in screens, in that format |

`tools/gen_channels.py` turns `channels.yaml` + a car file into `channels_gen.h` (firmware) and
`channels_gen.dart` (app). Never edit the generated files by hand.

## Open issues (to fix in the next spec revision)

1. **BLE has no authentication.** Anyone in range can change settings or push firmware (sha256 only proves integrity). Plan: bonding with passkey shown on the gauge, and signed firmware images. **Must fix before beta.**
2. `cmd` responses are not fragmented; values larger than MTU−3 (long `alerts` lists, big `LIST`s) are cut off. Add a "more follows" flag or move large replies to `bulk`.
3. No pairing acknowledgement: a gauge only knows it joined when it hears the hub's HELLO with the new network id.
4. OTA/bulk loss recovery is implicit (device ignores out-of-order chunks; app resends from the last flow-control offset). Write it down.
5. "Release the bus" (architecture.md) has no BLE op yet.
6. SUBSCRIBE `rate_hz`: 0 = car default rate, 255 = as fast as possible. Make this explicit.
7. Firmware rollback: hub uses the IDF bootloader (rolls back after one unconfirmed boot); gauge uses its own 3-try counter. Pick one behaviour.
8. Gauge still hand-codes derived channels; switch it to the generated `DERIVED[]` table.
9. READ: the `cmd` response can arrive before the last `bulk` chunks on Android; the app waits for the byte count. Put the byte count in the response.
10. CRC is CRC-32/ISO-HDLC (zlib). Write it down.
11. Layout min/max/warn/crit are in display units, so a psi layout misreads in bar. Move to base units (like alerts).
12. Theme colour RGB values aren't in the spec (firmware and app differ slightly). Define them.
13. Log CSV: `utc` format (gauge writes seconds of day), the `#` first line may break Datazap/MegaLogViewer import - test.
14. Firmware manifest schema: app accepts `{"images":[{kind, board, version, sha256, url}]}` - adopt it.
