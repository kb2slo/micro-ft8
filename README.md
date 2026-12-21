# micro-FT8

[![CI](https://github.com/kb2slo/micro-ft8/actions/workflows/ci.yml/badge.svg)](https://github.com/kb2slo/micro-ft8/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![Status: beta](https://img.shields.io/badge/status-beta-yellow.svg)

**A headless FT8 and FT4 station for the QRP Labs QMX or a Hermes-Lite 2 that keeps working when you put your phone away.**

micro-FT8 is firmware for two small ESP32 boards that sit beside the radio. The main board decodes,
calls CQ, works the stations that answer and keeps the log. A sidekick runs its own WiFi network and
serves a web app, so any phone, tablet or laptop browser is the remote. There is nothing to install,
and nothing in the field needs internet.

<img src="webapp/img/p4-sidekick-scale.jpeg" alt="PoE-P4 and AtomS3 Lite on a scale reading 34.9 grams, with a US quarter for size" width="320">

**Operating a station?** The site is for you: what it does, screenshots, getting started and downloads
are at **[micro-ft8.kalikstein.com](https://micro-ft8.kalikstein.com/)**. This README is for people who
want to build, change or contribute to it.

## Status

**Beta.** It has completed FT8 and FT4 QSOs on the air with a QMX and with a Hermes-Lite 2, and tagged
releases are published for testers. What it does is on [the site](https://micro-ft8.kalikstein.com). It still changes fast: until 1.0,
an update may not keep a station's settings or log, and nothing in the code is carried forward from an older
state. What has and has not been checked on hardware is in [docs/TEST_PLAN.md](docs/TEST_PLAN.md).

## Hardware

| Part | Role |
|---|---|
| [M5Stack Unit PoE-P4](https://shop.m5stack.com/products/unit-poe-with-esp32-p4) (ESP32-P4) | Main board: USB host to the radio, decode, transmit, sequencing, log |
| [M5Stack AtomS3 Lite](https://shop.m5stack.com/products/atoms3-lite-esp32s3-dev-kit) (ESP32-S3) | Sidekick: WiFi access point, web server, the app |
| Grove cable (ships with the PoE-P4) | The link between the two boards |
| QRP Labs QMX (validated on firmware 1_04_010) | A radio, over one USB-C cable (I/Q and CAT) |
| Hermes-Lite 2 with the N2ADR filter board (gateware 74.2) | The other radio, over one Ethernet cable to the main board ([docs/architecture/hl2.md](docs/architecture/hl2.md)) |

## How it works

The phone is the only screen, the sidekick is a peripheral, and the main board is the station. The
main board talks to the radio, a QMX over USB (I/Q in, CAT control and tones out) or a Hermes-Lite 2 over
Ethernet (I/Q both ways), and runs everything that keys the transmitter. The sidekick talks to the main board over a serial link on the Grove cable, and serves the web app and its API to the browser over its own access point or your home WiFi.
The browser reaches the internet for optional extras (QRZ lookups, band conditions, POTA/SOTA spots,
PSKReporter) and the station never needs it.

```mermaid
flowchart LR
    phone["Phone browser<br/>the web app"] -- WiFi --> sk["Sidekick<br/>AtomS3 Lite"]
    sk -- "Grove serial (Port A)" --> p4["Main board<br/>PoE-P4"]
    p4 -- "USB: I/Q + CAT" --> radio["QMX"]
    p4 -- "Ethernet: I/Q" --> hl2["Hermes-Lite 2"]
```

The full picture, and the rules about who may key the transmitter:
[docs/architecture/system.md](docs/architecture/system.md).

## Repository layout

| Path | What is there |
|---|---|
| [`poe_p4/`](poe_p4/README.md) | Main board firmware (ESP-IDF, target `esp32p4`) |
| [`sidekick/`](sidekick/README.md) | Sidekick firmware (ESP-IDF, target `esp32s3`) |
| `components/` | Shared, mostly host-testable logic: sequencing, decode pipeline, logging, radio control, the board-to-board protocol. `ft8_lib` is a submodule |
| `webapp/` | The browser app (`webapp/app/`) and the public site |
| `host_mock/`, `tests/` | Host tests that run the firmware's logic without hardware |
| `test_apps/` | Benchmarks with a host half and a half for a board on USB ([docs/TEST_PLAN.md](docs/TEST_PLAN.md), **Automated**) |
| `tools/` | `check.sh` and the checks it runs, release and flashing helpers |
| [`docs/`](docs/README.md) | Architecture, roadmap and its epics, style guide, test plan |

## Build and test

```bash
git clone --recurse-submodules https://github.com/kb2slo/micro-ft8.git
cd micro-ft8
tools/check.sh
```

`tools/check.sh` runs every check CI runs: the host tests, the web app's build and tests, decode recall
and the docs. `tools/check.sh --changed` runs only the checks your change can affect. The firmware needs
ESP-IDF v5.5.6; without `idf.py` on the PATH the two firmware builds report **SKIP**. The sidekick's image
carries the web app, so its build runs the web app's too ([CONTRIBUTING.md](CONTRIBUTING.md), **Setup**).
Building and flashing each board: [poe_p4/README.md](poe_p4/README.md) and
[sidekick/README.md](sidekick/README.md).

Prebuilt images of the newest build of `main` are on the site's
[downloads page](https://micro-ft8.kalikstein.com/downloads.html), and are flashed at
`0x0`. How releases are made: [docs/RELEASE_PROCESS.md](docs/RELEASE_PROCESS.md).

## Contributing

Contributions are welcome, and you do not need the hardware to make a useful one: much of the logic in
`components/` and the web app is covered by host tests. [CONTRIBUTING.md](CONTRIBUTING.md) is the whole
path from setup to a merged pull request. In short:

- **Bug fixes** can go straight to a pull request.
- **Features and behaviour changes** start as an issue, so we can agree on what and why before you build.
  [docs/ROADMAP.md](docs/ROADMAP.md) is the plan.
- **Field reports** are as valuable as code. If you own a PoE-P4, an AtomS3 Lite and a QMX or a Hermes-Lite 2,
  the **Pending** checks in [docs/TEST_PLAN.md](docs/TEST_PLAN.md) are written to be run step by step.
- **AI coding agents are welcome.** [AGENTS.md](AGENTS.md) is the working agreement, and most agents read
  it on their own.

Everyone taking part follows the [code of conduct](CODE_OF_CONDUCT.md), and a vulnerability is reported
privately ([SECURITY.md](SECURITY.md)). C and C++ follow
[docs/STYLE.md](docs/STYLE.md). How things work, area by area:
[docs/architecture/](docs/architecture/system.md).

## Acknowledgements

The app's **Settings › Help & about** credits these too, and its **Licences** page carries the notice of every
project either firmware image links ([`tools/licences.py`](tools/licences.py) checks the list against each build).

- **[Mini-FT8](https://github.com/wcheng95/Mini-FT8)**, by Wei Cheng AG6AQ, with Zhenxing N6HAN.
  micro-FT8 began as a fork of Mini-FT8, which ran on the M5Stack Cardputer ADV. The sequencer, ADIF
  logging and ft8_lib integration here grew from that code. Mini-FT8 was itself inspired by
  [DX FT8](https://github.com/WB2CBA/DX-FT8-FT8-MULTIBAND-TABLET-TRANSCEIVER) (Barb WB2CBA, Charley
  W5BAA and Paul G8KIG).
- **[ft8_lib](https://github.com/kgoba/ft8_lib)**, by Karlis Goba, encodes and decodes every message, with
  non-standard callsign support from Shawn Rutledge.
- **[WSJT-X](https://wsjt.sourceforge.io/wsjtx.html)**, by Joe Taylor K1JT and the WSJT Development Group,
  is the on-air standard micro-FT8 follows. Its source was the reference for message sequencing and the
  signal-report scale.
- **[esp-usb](https://github.com/espressif/esp-usb)**, by Espressif Systems, is the P4's USB host stack. Its
  `usb` component is vendored in `components/usb` (Apache-2.0), unmodified.
- **[cJSON](https://github.com/DaveGamble/cJSON)**, by Dave Gamble and cJSON contributors (MIT), reads and
  writes the station's settings file. It is vendored in `components/cjson`, unmodified.
- **[qmx-panadapter](https://github.com/SteffenLav/qmx-panadapter)**, by SteffenLav, showed that an
  ESP32-P4 can run FT8 with a live QMX, and was the working reference for driving the QMX over USB audio
  and CAT.
- **[solar.w5mmw.net](https://solar.w5mmw.net/)**, by Matt Manjos W5MMW, serves the band conditions the app's
  Tools tab shows: the per-band verdicts of N0NBH's [hamqsl.com](https://www.hamqsl.com/solar.html),
  with solar indices from NOAA SWPC. He opened the file to the app at our asking.
- **[Inter](https://github.com/rsms/inter)**, by Rasmus Andersson and the Inter Project Authors (SIL Open Font
  License 1.1), sets the app's wordmark; `webapp/app/wordmark.css` embeds two weights cut down to its letters.
- **[Hermes-Lite 2](https://github.com/softerhardware/Hermes-Lite2)**, by Steve Haynal KF7O and contributors.
  Its gateware was the reference for the HL2's Protocol 1 fields in `components/hl2_proto`, and for how its
  transmit buffer keys and unkeys the radio (`components/hl2_tx`).
- **[Quisk](https://github.com/jimahlstrom/quisk)**, by James Ahlstrom N2ADR, who also designed the HL2's
  filter board, is the reference for how a client drives the HL2. The filter board's power-meter
  calibration in `components/hl2_proto` is his measurements, as Quisk publishes them.

WSJT-X and qmx-panadapter are GPL-3.0 projects, Quisk is GPL, and parts of the Hermes-Lite 2 gateware are
GPL; all four were read as references. No code from any of them is in this repository.

## License

MIT: see [LICENSE](LICENSE). The `ft8_lib` submodule carries its own license.
