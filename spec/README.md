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
