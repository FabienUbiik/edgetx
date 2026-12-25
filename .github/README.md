<p align="center">
  <a href="https://tytolink.com/tyto-control">
    <picture>
      <source media="(prefers-color-scheme: dark)" srcset="tytolink/tytolink-white.png">
      <img src="tytolink/tytolink-ink.png" alt="TytoLink" width="320">
    </picture>
  </a>
</p>

# TytoLink TL-850 firmware

A custom branch of EdgeTX v2.12.6 for the TytoLink TL-850, a drone handset with
built-in [Tyto Control](https://tytolink.com/tyto-control).

Tyto Control carries the pilot's commands to the aircraft and brings telemetry
back on one resilient radio link. With it built in, the TL-850 needs no separate
radio module.

**[Get a TL-850](https://tytolink.com/#get-started)** ·
**[Download firmware](https://github.com/FabienUbiik/edgetx/releases)** ·
**[Discover Tyto Control](https://tytolink.com/tyto-control)** ·
**[Watch the swarm flight test](https://tytolink.com/tyto-control#fleet-control)**

## Why Tyto Control

- **Built for interference.** The PlatinumWave™ waveform combines spread
  spectrum with frequency hopping across three bands, from 660 to 2700 MHz.
- **Quick to respond.** One-way radio latency is under 15 ms.
- **Control and telemetry together.** With the MAVLink option, the same link
  also serves your ground station.
- **Works with your flight controller.** ArduPilot, PX4 and Betaflight connect
  over CRSF. We are an [ArduPilot](https://ardupilot.org) partner.

See the [full specifications](https://tytolink.com/tyto-control).

## Swarm: one pilot, one radio, up to 14 aircraft

<p align="center">
  <a href="https://tytolink.com/tyto-control#fleet-control"><img src="tytolink/swarm-flight-test.jpg" alt="Watch the flight test of 22 December 2026: one pilot, three drones" width="600"></a>
  <br>
  <em>Flight test with the TL-850, 22 December 2026 (3-minute video)</em>
</p>

With the Swarm option of Tyto Control, the pilot can:

- **See the whole fleet.** Flight mode, link quality and arming status of every
  aircraft are on the handset's screen.
- **Hand over the sticks safely.** Preview the next aircraft while still flying
  the current one. A handover that fails its checks is refused, and the screen
  shows why.
- **Fly in formation.** The pilot flies the leader, and each follower's own
  autopilot keeps its place.
- **Reach further.** A relay extends the link to aircraft beyond direct range.

Every aircraft remains a separate MAVLink vehicle in your ground station.

## What this branch adds to EdgeTX

| Area | Changes |
| --- | --- |
| TL-850 hardware | Support for its touch screen. The built-in radio has power from the moment the handset starts. |
| Telemetry | Bursts of CRSF frames are received without loss. |
| Flight safety | Fixes for a lockup of the mixer, the part that turns stick movements into commands. |
| SD card | Recovers from read errors. A full card no longer costs you your radio settings. |
| Lua widgets | Faster, with limits that stop a faulty script before it can crash the handset. |

Everything else works as in EdgeTX, so the
[EdgeTX manual](https://manual.edgetx.org/color-radios) applies. We offer the
fixes that help other radios
[back to EdgeTX](https://github.com/EdgeTX/edgetx/pulls?q=is%3Apr+author%3AFabienUbiik).

## Install or update

> [!IMPORTANT]
> This firmware is only for the TL-850. Do not install the standard EdgeTX file
> for the TX16S on a TL-850 either: the handset accepts it, but it lacks the
> TL-850 options.

Keep the aircraft unpowered while you update the handset.

1. Download the `.bin` file from
   [Releases](https://github.com/FabienUbiik/edgetx/releases). If no release is
   listed yet, [contact us](https://tytolink.com/#get-started).
2. Connect the handset to a computer by USB, choose **USB Storage**, and back up
   the SD card.
3. Copy the `.bin` file to the `FIRMWARE` folder of the SD card, then disconnect
   the cable and switch the handset off.
4. Hold both horizontal trim switches inward, towards each other, and press the
   power button.
5. Choose **Write Firmware**, select the file, and hold the enter key to start.
6. Choose **Exit** when it has finished. The startup screen shows the new
   version, for example `2.12.6 TL2`.

A version ends in `TL` and a number, which goes up with every TL-850 release.

## Build it yourself

You need Docker.

```sh
git clone --recursive -b ubiik/2.12.6 https://github.com/FabienUbiik/edgetx.git
cd edgetx
tools/build-tx16s-tl.sh
```

The firmware is written to `build-tx16s-tl/arm-none-eabi/firmware.bin`. Treat
what you build from this branch as a development build until the same version is
listed under Releases.

The `main` branch is an unchanged copy of EdgeTX.

## Help

For the TL-850 and Tyto Control, [contact TytoLink](https://tytolink.com/#get-started).
For news, follow [TytoLink on LinkedIn](https://www.linkedin.com/company/tytolink/).

Please do not report problems with this firmware to the EdgeTX project unless
they also happen with standard EdgeTX on a radio it supports.

You are responsible for following the radio regulations that apply where you fly.

## Credits and license

This firmware is built on [EdgeTX](https://edgetx.org), made by its community of
volunteers. If you use it, consider
[supporting them](https://opencollective.com/edgetx). TytoLink is a brand of
[Ubiik](https://www.ubiik.com/). It is not part of the EdgeTX project, which
does not support or endorse this branch.

The source code is available under the [GNU GPL v2](../LICENSE), as EdgeTX is.
The TytoLink name and logo are not covered by that license.
