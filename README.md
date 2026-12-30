# Wireless Android Auto for VW MIB2 "Discover Media" (Delphi) — without a dongle

> Alle Dateien liegen im Hauptverzeichnis (flache Struktur).

Native wireless Android Auto on the **Delphi** Discover Media head unit (MST2_EU_VW, QNX 6.5 / ARMv7),
using the unit's **own** MirrorLink/projection path. No adapter, no external hardware. The unit can
do it on its own — the wireless-projection path is already in the firmware, it just isn't wired up.

Reference unit: VW Touran, head unit `3Q0035846`, train `MST2_EU_VW_P0231D`, MU0633.

> **This repository contains source only — no VW files.** No firmware, no stock binaries, no dumps.
> The three bridges are our own code; the PhoneServer change is published as a *patch definition*
> (offset + bytes) that everyone applies to **their own** stock file. See `PATCH.md`.

## How it works

The idea is to not rebuild anything, but feed the radio a **virtual Wi-Fi device** through its own
projection logic. Three small libraries are injected with `LD_PRELOAD`:

- **`waa_aa7.c`** (in `AndroidAuto`): TCP listener on the unit's Wi-Fi (port 5288), registers the
  virtual device, starts the projection, switches to AOA ("like a cable").
- **`waa_ml2.c`** (in `MirrorLinkApp`): answers the two device-config questions the MediaHandler
  can't answer for a Wi-Fi device, keeps the device list, and triggers the connect itself through a
  small "reserve" thread (the HMI never auto-connects a new device).
- **`devctl_spp9.c`** (in `PhoneServer`): the Bluetooth → Wi-Fi handover. Tells the phone over BT
  "wireless AA is available" and hands over the hotspot details.

Plus an **8-byte patch** to the stock PhoneServer that enables the SPP Bluetooth profile the handover
needs (`PATCH.md`).

## Requirements

- Discover Media, **nav version**, **Delphi** board (part number ends in `D`)
- Unlocked beforehand with the Congo activator (otherwise the unit won't run SD-card scripts)
- Android phone with wireless Android Auto
- Wired Android Auto already working

## Biggest practical gotcha: Bluetooth pairing

Clear the old "VW…" entries on the phone (or wipe the Bluetooth storage + reboot the phone), make the
radio visible, delete old entries there, then pair fresh. With a clean pairing it comes up wirelessly
on its own — no cable needed.

## Build

See `build.sh`. You cross-compile the three `.c` files for QNX 6.5 / ARMv7 against a sysroot
taken from **your own** unit (its `libc.so.3` etc.). That sysroot is **not** included here — it is
VW/QNX material; extract it from your own device.

## Install / recovery

- `delphi.sh` — self-contained installer. Backs up the stock `AndroidAuto`, `MirrorLinkApp`
  and `PhoneServer` **before** touching anything, installs the launchers last, sets permanent mode.
- `delphi_notaus.sh` — kill switch: restores everything to stock in one go.
- Self-heal: 3 failed starts in a row → the original is restored (no boot loop).
- The installer was abort-tested across hundreds of points (no power-loss moment leaves it bricked).

## Two data files are NOT included (produce them yourself)

The installer also expects two small binary templates that are **not** shipped (to keep this repo
free of anything device-derived):

- `ml_phone_def.bin` — a device-definition blob. Build it for your own phone.
- `ev_4df.bin` — an AOA/USB handshake template, captured once over cable on your own unit
  (`waa_aa7.c` records it in its passive phase — run the test mode once with a cable attached).

## Porting to another firmware

The bridges hook **exported symbols by name** (GalReceiver / MirrorLink / PhoneServer device-control),
so those port fairly directly. The firmware-specific parts are the **patch offset** (`PATCH.md`) and a
handful of addresses in the comments. Work them out from a read-only dump of your own stock binaries.

## License

GPL-3.0. See `LICENSE`. This is hobbyist interoperability work on your own device; it ships no
manufacturer code.
