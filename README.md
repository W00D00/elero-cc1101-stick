# elero-cc1101-stick

Drop-in replacement for the discontinued **Elero Centero Transmitter Stick**
(art. 221250001), built from an **ESP32** and a cheap **CC1101** radio module.

**New here? Read the step-by-step guide:** [English](docs/GUIDE.md) ·
[Magyar](docs/UTMUTATO.md). It covers the shopping list, wiring, flashing,
teaching the blinds, Home Assistant setup and every command.

The firmware speaks the original stick's USB serial protocol (38400 8N1,
Easy Check / Easy Send / Easy Info). Existing integrations such as the Home
Assistant Elero integration, the openHAB `elerotransmitterstick` binding,
FHEM, ioBroker or Homebridge work with it **unchanged**: just point them at
the new serial port.

On the radio side it uses the Elero Proline2 bidirectional protocol (868 MHz
band, 76.8 kBaud GFSK), so it receives the blinds' status replies, not only
sends commands.

> Status: **early, being tested on hardware.** The protocol core is unit
> tested, and its encryption matches reference vectors of
> [manuschillerdev/esphome-elero](https://github.com/manuschillerdev/esphome-elero),
> which is used with real motors. `$PAIR` is experimental. See
> [What still needs verifying](#what-still-needs-verifying).

## Features

- Emulates the stick's serial protocol, 15 channels, group channels (up to 4
  blinds per channel).
- Four ways to set it up: clone the old stick (`$LEARN`), clone a hand remote,
  pair as a new transmitter (`$PAIR`), or enter addresses (`$CH`).
- Listen before talk with back-off retries (10/20/40 ms, last one forced).
- No answer: resend after 0.5 s, status query after 1 s, answer the host
  after 1.5 s (the HA integration waits 2 s).
- Status polling every 2 s while a blind moves; late "moving" echoes after
  STOP are ignored.
- Receiver watchdog: every 5 s checks the CC1101 and restarts or
  reconfigures it if it stopped listening.
- Settings in flash; text console (`$...`) on the same port, silent unless
  asked.

## Hardware and wiring (short version)

| CC1101 | ESP32-S3 DevKitC-1 (recommended) | Classic ESP32 DevKit |
|---|---|---|
| VCC (3.3 V only!) | 3V3 | 3V3 |
| GND | GND | GND |
| SCK | 12 | 18 |
| MOSI (SI) | 11 | 23 |
| MISO (SO) | 13 | 19 |
| CSN | 10 | 5 |
| GDO0 | 9 | 26 |
| GDO2 | n.c. | n.c. |

Use an **868 MHz** CC1101 module; 433 MHz-tuned boards work only over 1-2 m.
On the ESP32-S3 use the **`USB`** port (native USB, `/dev/ttyACM0`). Pins can
be changed in `platformio.ini` (`-DPIN_...`). Details and pictures:
[guide, section 3](docs/GUIDE.md#3-wiring).

## Build and flash

Ready-made images (including a single `-FULL.bin` to flash at `0x0`) are
attached to every CI run under **Actions → CI → Artifacts**. Or build:

```
pip install platformio
pio run -e esp32s3 -t upload        # or -e esp32
pio test -e native                  # host unit tests, no hardware needed
```

## Console commands

| Command | Meaning |
|---|---|
| `$HELP` | list commands |
| `$INFO` | version, address, counter, frequency, sniff/learn/poll/pair flags |
| `$RADIO` | CC1101 detected? watchdog recoveries/resets, busy count |
| `$LIST` | channel table |
| `$ADDR <hex6>` | own radio address (normally learned from the old stick) |
| `$CH <n> <dst>[,<dst>...] [RF=n] [SRC=hex6] [PI1=hh] [PI2=hh] [HOP=hh] [P1=hh] [P2=hh]` | set channel *n* (1-15) |
| `$DEL <n>` | delete channel |
| `$LEARN <src-hex6>\|ANY\|OFF` | learn channels from sniffed commands of a stick or remote |
| `$PAIR <n>\|UP\|DOWN\|OFF` | pair channel *n* with a motor in learn mode (experimental) |
| `$SNIFF ON\|OFF` | print every received / sent packet |
| `$POLL ON\|OFF` | status polling while a blind moves (default on) |
| `$FREQ <f2> <f1> <f0>` | CC1101 FREQ registers (default `21 71 7A`). Some modules need e.g. `21 71 C0` |
| `$SEND <n> UP\|DOWN\|STOP\|TILT\|INT\|CHECK` | send a command, prints the blind's status |
| `$FACTORY` | erase all settings |

`tools/stick_cli.py <port> console` gives a live console; `check`, `info`,
`send` talk the binary protocol to the old or the new stick.

## Serial protocol (what the integrations send)

```
Easy Check   AA 02 4A cs             -> AA 04 4B hi lo cs        learned channel mask
Easy Send    AA 05 4C hi lo cmd cs   -> AA 05 4D hi lo st cs     status after the command
Easy Info    AA 04 4E hi lo cs       -> AA 05 4D hi lo st cs     current status
cs = (0x100 - sum of all previous bytes) & 0xFF
mask: bit (n-1) = channel n; commands 10 stop, 20 up, 24 tilt, 40 down, 44 intermediate
```

## Home Assistant

Tested against the protocol code of both
[home-assistant-elero](https://github.com/W00D00/home-assistant-elero) and
[home-assistant-elero-async](https://github.com/W00D00/home-assistant-elero-async):
same frames, checksums, channel bitmap and status codes; both send one channel
per request and read a fixed 6/7 byte answer, which is what this firmware sends.

The one difference: the integrations auto-discover the original stick by its
FTDI USB ID (`0403:6001`, manufacturer "elero"). The ESP32 has a different USB
ID, so add it by hand: choose "Elero" in *Add integration* and enter the serial
port (e.g. `/dev/serial/by-id/usb-Espressif_..._ACM0` or `/dev/ttyACM0`).
Step by step: [guide, section 7](docs/GUIDE.md#7-home-assistant-and-other-systems).

## What still needs verifying

These were not checked against an original stick or real motors yet.
`tools/stick_cli.py` prints every answer with its timing, so running the same
commands against the old and the new stick shows any difference:

- What the original stick answers when a blind does not reply (now: after
  1.5 s, with the last known status or `00`).
- Multi-channel masks: the original stick moved only the highest channel of
  the mask and sent no answer (tested by the HA integration's author); this
  firmware sends one packet per channel and answers each.
- That the radio channel byte the old stick sends equals its stick channel
  number (`$LEARN` assumes so; otherwise use `$CH` with `RF=`).
- `$PAIR` acceptance by motors, and whether blinds answer button-style (`0x44`)
  channels with a status.
- Listen-before-talk threshold of the CC1101 in a real home (`$RADIO` shows
  `busy=`).
- The exact frequency of your module (`$FREQ`).

## Credits

- Payload encryption reverse engineered by
  [QuadCorei8085/elero_protocol](https://github.com/QuadCorei8085/elero_protocol) (MIT).
- CC1101 register settings and packet layout as proven by
  [andyboeh/esphome-elero](https://github.com/andyboeh/esphome-elero) and
  [stanleypa/eleropy](https://github.com/stanleypa/eleropy).
- Reference encryption vectors, and the ideas behind the watchdog, back-off,
  movement polling, `PKTCTRL1` setting and pairing packets:
  [manuschillerdev/esphome-elero](https://github.com/manuschillerdev/esphome-elero)
  (MIT, Copyright (c) 2024 pfriedrich84).
- Elero "Proline2" radio specification (FCC filing).

All code in this repository is an independent implementation; the reference
vectors are data copied with attribution.

## License

MIT
