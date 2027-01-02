# Android Auto+ (compact)

> [!IMPORTANT]
> **This is an unofficial, modified copy of [Android Auto+ by aaayd](https://github.com/aaayd/SensusAndroidAutoPlus)**, not made or
> supported by its author. First changed on 29 December 2026, now on top of version 3.8.34: on the driver display the song below the live map takes about 15%
> of the height that is seen instead of 37%, with a smaller cover and slightly smaller letters, in the middle of its band. The small
> window is different too, see below. Everything else is as in 3.8.34. The changes are the commits of the `compact` branch that are not in `beta`.
>
> **3.8.3-compact.2-diag1** (30 December 2026) is the same with more lines in the log: every press of a media button, what the app did with it,
> and whether the app was on the screen and had the car's sound. It is for finding out why the buttons on the steering wheel sometimes do
> nothing. What happens on a press is unchanged. To go back: **Apps**, **Manage**, **Versions**, `3.8.3-compact.2`.
>
> **3.8.3-compact.3** (31 December 2026): the live map on the driver display changes between day and night while the phone is connected, as the
> main screen does. Until now it kept the theme it had when the phone connected. Tried in a car. It has the lines in the log of
> `3.8.3-compact.2-diag1` too.
>
> **3.8.34-compact.1** (2 January 2027): the small window on the home screen looks more like Volvo's own tiles. A tap on the cover opens full
> screen, and the settings button is in Android Auto's own bar at the bottom instead of on the map. The button for the sound of the
> phone or the radio is a setting now (*Radio button* on the Advanced screen), off at first. It also has everything that came with the original's
> 3.8.34. Tried in an emulator with the software of an IHU 3.2, not in a car yet. To go back: **Apps**, **Manage**, **Versions**, `3.8.3-compact.3`.
>
> For a problem with this copy, please don't ask the author of the original. To have the original, use aaayd's repository.

In Homebrew: **Repositories**, **Add repository**, `rtaylorgraham/aaplus`. `python build.py package` makes the app; `spappstore.json` and `packages/` are what Homebrew reads.

The README of the original:

## Android Auto+

> [!NOTE]
> Yes, this is almost entirely written by an LLM. Do with that what you will.

Android Auto on the full screen of Volvo Sensus head units with software 3.0, 3.1 or 3.2, by cable or Wi-Fi, with picture, touch, music and spoken directions,
and the song or the next turn on the driver display.
It is an app of its own and changes nothing in the car's system.

> [!CAUTION]
> **Installing unofficial software can permanently damage your car's head unit.** This software is provided as is, with no warranty. You use it entirely at your own risk, and the authors accept no responsibility for any damage.
>
> **It supports the IHU 3.0, 3.1 and 3.2.** [About the 3.0 and 3.1](docs/DETAILS.md#the-ihu-30-and-31)
>
> Apps have full access to the head unit. Only install apps from people you trust.

> [!IMPORTANT]
> **This project is not affiliated with Volvo or Google in any way**, and **no Volvo VBF files or firmware are included or will be provided.** "Android Auto" is a trademark of Google.

## How to connect

You need a Sensus **IHU 3.0, 3.1 or 3.2** that has the car's own Android Auto, and an Android phone with Android Auto set up.

1. Install Android Auto+ with [Homebrew](https://github.com/aaayd/SPAppstore).
2. Turn off auto-launch of the car's own Android Auto. On an IHU 3.0 there is [a build that does without this](docs/DETAILS.md#beside-the-cars-own-android-auto).

**By cable:** plug the phone in with a data cable, in the socket that the car's own Android Auto uses, unlock it, and open Android Auto+. If nothing happens, try the car's other USB socket. Accept what the phone asks the first time.

**By Wi-Fi:** let the car join the phone's hotspot, tap *Start head unit server* in the phone's Android Auto settings, and open Android Auto+. That menu item
has to be [unlocked once](docs/DETAILS.md#wi-fi-once-on-the-phone).

## CarLife phone link (Xiaomi CarWith, Baidu CarLife+)

On a phone without Google services, or where Android Auto is not available, the app can talk to a phone's CarLife instead: Xiaomi CarWith, OPPO Car+, vivo Jovi InCar or Baidu CarLife+. This is a second protocol beside Android Auto, written from scratch for this unit (`core/carlife.c`, `src/carlife_session.c`); Android Auto itself is unchanged.

1. On the app's first page, tap **How to connect** and choose **CarLife** there.
2. Put the car and the phone in the same Wi-Fi network: the car joins the phone's hotspot, or the phone joins the car's. The phone's hotspot is the usual way.
3. On the phone open CarLife+ (or the CarLife plugin in CarWith) and start the wireless connection to this car. The head unit looks for port 7240 on the network, then connects to the seven CarLife ports.

What works: picture, touch, the car's keys, music and directions, and the song title and artist on the driver display. It has been tried in a car with a **Xiaomi phone (CarWith) and a Volvo V60 T5 of 2020**; other phones, CarWith versions and cars have not been verified.

Limits: CarLife sends a single video stream, so the driver display shows the song title and artist only, without a map or turn card (that would need a different driver-display pipeline). An upright 768x1024 picture needs the phone to lay itself out upright: CarWith has a portrait switch for the car; Baidu CarLife+ does not. CarLife has no message for "the car is driving", so the phone is not told; the car's speed is only reported on request (`0x1800F`), which this app does not send.

Settings, logs, the certificate and building it yourself: [docs/DETAILS.md](docs/DETAILS.md).

## Thank you

A big thank you to **Joker**, for his IHU 3.0 and 3.1 implementation and for bringing maps to the driver display (DIM).

## Credits

- [OpenAuto Prodigy](https://github.com/mrmees/openauto-prodigy) and [open-android-auto](https://github.com/mrmees/open-android-auto) by mrmees, which this app is made after, and whose head unit certificate it reuses
- [aasdk](https://github.com/opencardev/aasdk) and [openauto](https://github.com/opencardev/openauto) by opencardev
- [OpenIHU](https://github.com/x119/OpenIHU) by X119 and [sensus-sdk](https://github.com/sls13n/sensus-sdk) by sls13n
- [FFmpeg](https://ffmpeg.org) by its developers: the decoder of the map, and the tables for the music
- [BearSSL](https://bearssl.org) by Thomas Pornin, and Google's [Material Symbols](https://github.com/google/material-design-icons)
- [carone](https://github.com/taksssss/carone) by taksssss and [QPlay](https://github.com/deku772/QPlay) by deku772: the CarLife message numbers and handshake order were read from them, no code of theirs is used

Everything in full, with licences: [THIRD-PARTY.md](THIRD-PARTY.md). Android Auto+ is under the [GPL 3.0](LICENSE).
