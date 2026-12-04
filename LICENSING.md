# Licensing

OpenPawTrack is split into parts with different licenses. Each folder has its
own `LICENSE` file, and source files carry an `SPDX-License-Identifier`.

| Part | Folder | License |
|---|---|---|
| Tracker and receiver firmware | `firmware/`, `receiver/` | [Apache-2.0](firmware/LICENSE) |
| Server software (core, bridge, web UI, HA add-on) | `server/` | [AGPL-3.0-only](server/LICENSE) |
| Hardware designs (schematics, PCB, enclosure, dock, holder) | `hardware/` | [CERN-OHL-S-2.0](hardware/LICENSE) |
| Documentation and test vectors | `docs/`, top-level `*.md` | [CC BY-SA 4.0](docs/LICENSE) |

Why the split (decision D-20): the firmware stays compatible with Zephyr and
the Nordic SDK, which are Apache-2.0 or vendor-licensed. The server and the
hardware stay open, so nobody can turn them into a closed subscription product.

Third-party code keeps its own license. For example, parts of the nRF Connect
SDK are under `LicenseRef-Nordic-5-Clause`, which allows use on Nordic devices
only.
