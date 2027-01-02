# Whose work this is

Android Auto+ (AAProdigy until 0.1.3) is under the GPL 3.0 (`LICENSE`), the licence of OpenAuto Prodigy, which it is made after.

| Part | By | Licence |
|---|---|---|
| Look and colours of the pages (`qml/`), the order and content of the messages in `core/aa.c` | [OpenAuto Prodigy](https://github.com/mrmees/openauto-prodigy) and [open-android-auto](https://github.com/mrmees/open-android-auto) (mrmees). Its C++ and Qt 6 cannot run on this unit, so this is written anew in C for it | GPL 3.0 |
| Also compared with | [aasdk](https://github.com/opencardev/aasdk) and [openauto](https://github.com/opencardev/openauto) (GPL 3.0), [Hyundai-Gen15-AA-Mod](https://github.com/kvonloraque/Hyundai-Gen15-AA-Mod) (GPL 3.0), [open-headunit](https://github.com/andreknieriem/open-headunit) | no code of theirs |
| `core/`, `src/`, `tests/`: the protocol core and everything that deals with the unit | SensusAuto, SensusMirror, RemoteLogger and Homebrew (aaayd); the HMI sequence follows sls13n's [sensus-sdk](https://github.com/sls13n/sensus-sdk) | here GPL 3.0 |
| `src/radio.c`: how the car is asked for another source of sound, and where the one that plays is read | after `src/route.h` and `src/quiet.h` of [SensusCarPlay](https://github.com/klusekP/SensusCarPlay-Source) (klusekP; the sum of the car's program there is by nis057489), which does it in cars. Written anew in C | GPL 3.0 |
| The app's icon (`tools/icon.*`, and made from it `assets/*.png` but the turns, `qml/icons/app.png`) | after the logo of Android Auto, in other colours and with a plus. Google's logo is its trademark; this app is not Google's | |
| `qml/icons/`, except `app.png` | drawn from Google's [Material Symbols](https://github.com/google/material-design-icons) | Apache 2.0 |
| `src/letters.h` | pictures of letters from Google's [Roboto](https://github.com/googlefonts/roboto-2) Medium, and the signs of `qml/icons/` | Apache 2.0 |
| `assets/letters-ja.bin` | pictures of the Japanese letters (kana, the kanji of Shift JIS) from [Noto Sans JP](https://github.com/notofonts/noto-cjk) Medium (Adobe and Google), made by `tools/make-letters-ja.py` | SIL Open Font License 1.1, see `third_party/noto-sans-jp/OFL.txt` |
| `assets/default-cert.pem`, `assets/default-key.pem` | reused from the [OpenAuto Prodigy](https://github.com/mrmees/openauto-prodigy) project: its publicly available head unit certificate. The app shows it so a phone will connect; a user can override it with their own | GPL 3.0, as OpenAuto Prodigy |
| `third_party/bearssl/` | [BearSSL](https://bearssl.org) (Thomas Pornin), unmodified | MIT, see `third_party/bearssl/LICENSE.txt` |
| `third_party/ffmpeg/` | [FFmpeg](https://ffmpeg.org) 7.1.6 (the FFmpeg developers, see `third_party/ffmpeg/CREDITS`): its H.264 decoder, unmodified files. `ihu/h264/`, which puts it into the program, is ours | LGPL 2.1 or later, see `third_party/ffmpeg/COPYING.LGPLv2.1` |
| `core/aac_tables.h` | the code books and bands of AAC, taken from `libavcodec/aactab.c` of the same FFmpeg 7.1.6 (Oded Shimon, Maxim Gavrilov) and put into another form. The decoder that uses them, `core/aac.c`, is ours | LGPL 2.1 or later, see `third_party/ffmpeg/COPYING.LGPLv2.1` |
| `ihu/openihu/` | [OpenIHU](https://github.com/x119/OpenIHU) (X119) | MIT, see `ihu/openihu/LICENSE` |
| `core/carlife.c`, `core/carlife.h`, `core/carlife_key.h`, `src/carlife_session.c`, `tests/carlife_probe.py`: the head unit's side of Baidu CarLife+ | the message numbers, the handshake order and the field layouts were read from [taksssss/carone](https://github.com/taksssss/carone) (GPL 3.0); its Kotlin code is not used, these files are written anew in C / Python for this unit. Facts about the wireless discovery were compared with [deku772/QPlay](https://github.com/deku772/QPlay) (AGPL 3.0), no code of it is used | here GPL 3.0 |

The one bundled certificate is the public, shared head unit certificate reused from OpenAuto Prodigy (above), not a secret and not taken from Volvo. No Volvo file or key, and no
private key of the car owner, is in it. "Android Auto" is a trademark of Google.
This project is not affiliated with any of them.
