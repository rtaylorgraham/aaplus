# Android Auto+ in detail

## The IHU 3.0 and 3.1
The 3.2 decodes the phone's video with `libomxr_core.dll` and the app draws the pictures itself. The 3.0 does not have that library. There the app joins two parts
of the unit itself, its H.264 decoder filter and its video renderer, and the renderer draws on the unit's video plane, under the app's window, which is left
see-through there (`src/graph30.c`). The phone is asked for 1920x1080 at 30 and uses the middle 960 columns, or for 1280x720 and the middle 640, shown as 748x840.

**Seen in a car (one S90 of 2018 with an IHU 3.0, by cable, December 2026), with this code on top of 1.2.1-beta:** the picture sharp and in full screen, the
finger where the picture is, music, back to the tile and to full screen again, a phone that was plugged in before the app was there, and
the [live map](#the-driver-display) on the driver display at the same time, also with the app closed to its tile. The app was a media app there (`Category = 1`, as in every build from 2.4.0-beta on but the tests 3.8.9 and 3.8.10), and so
in the car's media place. The longest look at the log was three minutes with a phone: 4849 pictures came and 4848 were drawn.
The small view does not show Android Auto on a 3.0 yet, but the page: the unit's video plane has only been tried in full screen. `portrait`, `fps` and `resolution` do
nothing there. Its settings page offers 1080p, as it comes, and 720p (`resolution_30`). If the unit's filters fail twice, or a run ended while they were starting, it goes back to 720 by itself. 1080p was seen in one car, for 19 minutes. How even the pictures are, and how long a finger waits for its answer, is in the log under `[pace]`. While a car was driven, five to seven pictures stood inside the decoder all the time, 200 to 330 ms, as the renderer takes one in the same 33 ms in which the phone makes one. So a decoded picture is passed over now and then, one in eight at most and never the newest, until no more than one waits, and while a finger is on the screen until none does. What a 3.1 has inside is not known.

The app does without the leave that the car's own program asks the car for before it decodes. Instead it opens nothing while the display says that a picture of the
car's is up, while the car's decoder is at work, or after a program has ended with the decoder open. If the filters do not join, everything is let go, it is tried
again, three times at most, and then the page says so. While the car has something else on the screen (the camera, the parking sensors) they are gone, and they are made anew before the picture comes back.

**The reversing camera on an IHU 3.0.** The car tells its own Android Auto when something covers the screen: in one car, 0 came each time R was chosen, and the display changed for the
camera 0.5 to 0.7 seconds later. The app reads that word along, as it does for the [voice button](#the-voice-button), and takes its picture away at once. When the camera has gone, seen
by the display's mode, the picture comes back. The mode is still watched by itself, for a word that does not come. A word that is not followed by a change of the display holds for two
seconds at most. In the log: `[graph] the car says 0`, then `the display went to mode 6` with the time between them.

**Tested on a PC:** `tests/graph30.py` runs `graph30.c` against stand-ins for the filters and the display, and stories 101 to 114 of `tests/emulate.py` the whole app
on a 3.0. The stand-ins do what was read out of the unit's files; a car may do something else.

`src/vdp.c` is a second way for the 3.0, straight to its second processor through the drivers `VDP1:` and `CPM1:`, tested on a PC only (`tests/vdp_same.py`). It
is used only with `decoder_30 = 1` in the [settings](#settings-from-a-stick), never by itself.

Only one program at a time can use the 3.0's decoder. While Android Auto+ shows the phone, the car cannot play a film from a stick, and the other way round.

**If you try it:** Homebrew offers the app for the 3.0, 3.1 and 3.2. Parked, with the engine on. Send the [log](#logs) in an [issue](https://github.com/aaayd/SensusAndroidAutoPlus/issues), whether it works or not: the
lines with `[graph]` and `[video]` tell what the unit's filters and its display said. If the unit restarts while the decoder starts, the app leaves it alone the next time and says so.

## Wi-Fi: once, on the phone
Open Android Auto's settings, tap *Version* ten times and accept the developer mode. After that the menu at the top right has *Start head unit server*.

If the phone takes the connection but does not answer, stop its head unit server in the same menu and start it again.

**The network.** The car and the phone have to share one Wi-Fi network. The simplest way is to make a hotspot on the phone and join the car to it (the car's *Wi-Fi* settings); the phone is then the network's gateway, and the app looks for the head unit server there. The unit reaches that gateway through its connectivity module, so its own gateway in `GetAdaptersInfo` is the module, not the phone. When the module is in the way the app finds the phone by itself — it is the unit's second hop to the internet, so a short traceroute (an echo towards 8.8.8.8 that ends at the second hop) names it, and failing that it tries, one in each round of a few seconds, the addresses an Android hotspot hands out (`192.168.43.1`, then `.44.1`, `.45.1`). You should not need to set anything; but if your phone cannot be found this way, put its address in `phone_address` (see [below](#settings-from-a-stick)), which you can read by joining the phone's hotspot with a laptop and looking at its gateway (`ip route`).

**The sound.** Over Wi-Fi the phone is asked for its music as AAC instead of plain samples, which is much smaller, and the app keeps 0.6 s of it in hand (0.2 s of speech), so that a short hold-up
makes no hole. The app decodes it itself (`core/aac.c`). A phone that does not send usable AAC is asked once more, for plain samples, and `wifi_aac` goes to 0 by itself. On the cable nothing has
changed. In the log, `[sound]` lines count the holes and say how long the decoding took.

## How the phone is found on the cable
On an IHU 3.1 or 3.2 the app looks for the phone while its page is still loading, and has it switch to Android Auto as soon as the page is there. Up to 3.8.3 it gave the car's own Android Auto four seconds to do that first; in the logs of
143 starts of one car it never did, as it does not hear of the phone while this app is open. A phone that the car's own Android Auto has already is reset once, and put on the driver's list again right away, as that app empties the list. An IHU 3.0 keeps
the waits it was tried with. In the log: `[usb] found before the page is up`, `[usb] try 1`, `the phone is an accessory now, after ... ms`. If the first try fails often in your car, please send that log.

A wireless adapter stays in the socket when its phone leaves, and answers every new session with a status such as -3 until it has the phone again. One that has worked for more than a minute is asked again after 10, 20 and 40 seconds and then once a minute, as long as the connection to it holds. One that has not worked yet, or has dropped out since, is asked seven times more, which takes four to five minutes. So is a phone that has worked and then fails without such a status; if it says nothing, that takes up to eight minutes. One that ends the session itself is not asked again. *Try again* asks at once.

## Beside the car's own Android Auto
While Android Auto+ is open, the car's own Android Auto is kept off the phone. To use that one again, close the app and plug the phone in anew.

**On an IHU 3.1 or 3.2** its auto-launch has to be off, because the unit closes this app when the car's own one comes to the screen.

**On an IHU 3.0** the same holds for the package that everyone gets. There is a build for the 3.0 only (`python build.py car <XX> 3.0`, see `app-3.0.conf`), which
comes with a small service (`service/service.c`) that the unit starts with the car, long before the tile is opened. It is a build of its own because a
service that crashes would take the unit down at every start, and it has run in one car only. The car's
own Android Auto begins when the USB driver tells it of a phone; the service hears that in its place, as the app does while it is open. So the car's own
one never has the phone, and it asks for the screen only once it has one: its auto-launch can stay on. A phone that it got first, because it was plugged
in while the car started, is reset once, which to the car's own Android Auto is a phone being unplugged. The phone then waits until you open
Android Auto+; the app does not open by itself.

Nothing of the car is changed and no program is ended. To have the car's own Android Auto back on a 3.0, set `from_car_start = 2`
([settings from a stick](#settings-from-a-stick)) or uninstall the app. On a 3.2 that build's service does nothing.

**Seen in one car:** with auto-launch left on, a phone that was in before the service began was reset once and then came to this app, without a restart of the unit.
If the car's own Android Auto comes to the screen all the same, turn its auto-launch off and send the [log](#logs) with `view-service.log`: it says what the service did.

## The voice button
Hold the voice button on the steering wheel for about a second, and the phone's assistant listens, as with the car's own Android Auto. A short press is
still the car's own voice control. This does not work in every car yet. In the log, `[wheel]` lines say whether the button was noticed, and `[aa]` lines after it
whether the phone listened.

## The microphone
*Settings, Advanced, Mic channel: Car's own* (`mic_claim = 1`) asks the car for its microphone and its noise canceler before it is opened, as the unit's Qt does for an app. While an app has it, the car refuses a telephone call its sound, so it is given back as soon as the assistant's conversation is over or the car takes its sound from the app, and after 12 seconds in any case. A call that comes in while the assistant listens may still be refused in that moment; the phone goes on hearing. *Shared* (`mic_claim = 0`, as it comes) only opens it, as the car's own Android Auto does and as 3.8.2 to 3.8.15 did. 3.8.16 and 3.8.17 came with *Car's own*; 3.8.18 sets it back once, for the sake of calls. If the car refuses it or takes it back, it is only opened as well. An IHU 3.0 has none of this. With *Voice channel: Car's own* the car's second output is asked for beside its source for directions, and its muting switched off. None of it has been tried in a car.

## A car that starts with the phone's sound
A car that is shut off while Android Auto plays starts with this app as its source and opens it. From 3.8.32 that is left so, with either *Car audio* setting: the app keeps whether it was the source when it last looked (`source_ours` in the settings file, written by the app), and when the first source it sees in a run is its own and it was so before, nothing is given back. The phone plays as soon as it is there. Before that (3.8.21 to 3.8.31) the app took this for the radio having been ended by its being opened, and asked for the source it remembered, so the radio of an earlier drive played until the phone came: seen in a car's log at every start. A car that is shut off with the radio starts with the radio, and an app that is opened over the radio gives the sound back as before.

## Turn by turn on the live map
*Settings, Driver display, Turn by turn* (`map_card`): *App* (1, as it comes) is the navigation app's own card, drawn by the phone into the map; *Ours* (0) is the app's card over the map's upper edge; *Off* (2, from 3.8.31) is neither. For *Ours* and *Off* the phone is told that the car shows the turns (UI element 5 of the display), which makes it leave its card out; for *App* it is not told so. From 3.8.23 to 3.8.30 it was told so always, as every phone got protocol 4.3 then, and the app's own card was probably gone: not seen in a car, read from the phone's app.

## The first page
From 3.8.27: the app's logo in a ring of seven parts, one for each step of the connection (`qml/Ring.qml`, the parts are pictures in `qml/icons/seg-*.png`). They fill in the logo's purple as the phone connects, the one under way pulses, a step that failed is red, and when all are done the ring turns green, a wave goes out from it once, and Android Auto's picture comes. From 3.8.28 the pages' colours are the logo's purple family instead of blue. From 3.8.29: how to connect is behind a link of that name, not a paragraph on the page; the way back to Android Auto is a quiet green button, and a tap on the ring does the same; and the small view has the ring and the switch for the sound too. Below it what is going on, the switch for whose sound plays (*Car audio* or *AA*, there when *Car audio* is not *Stops* and the car's source is known), and the buttons.

## Telephone calls
The sound of a call goes from the phone to the car over Bluetooth, in both directions, also while Android Auto runs on the cable. The car's own Android Auto tells the phone the car's address in Bluetooth. A phone that knows it connects for calls, connects again when that is lost, and sends calls there (Android Auto 18.2, read). A phone that is not told sends a call where it can at that moment, which may be its own loudspeaker and microphone. Up to 3.8.17 the app never told it.

From 3.8.19 the app asks the car for the address (`src/calls.c`), with the question the car's own Android Auto uses, and tells the phone. From 3.8.20 an IHU 3.0 is asked too: its own Android Auto asks the identical way through the same library, and its Bluetooth program runs the same pairing sequence (read from the firmware; not yet seen in a 3.0 car). That is one question to the car's Bluetooth program. No hotspot, no connection and no other program is started for it. The address is kept in `data\calls.car` for the next start, as the first phone is often there before the car answers. On an IHU 3.0 nothing is asked, as nobody has seen how it answers. In the build with wireless the service asks as well, and its answer goes first. A phone that asks before any phone has been in the car's Bluetooth is told to wait: one that the car does not know would try to pair again and again. The phone still has to be paired with the car. While it uses the car for calls it does not send music over Bluetooth, as with the car's own Android Auto. `bluetooth_address = off` in `settings.txt` leaves all of it out; an address there is told in place of the car's. Not tried in a car.

The car's library has room for one listener in a program. *Voice channel: Car's own* needs it as well, and has it if it was chosen before the app started. Chosen while the app runs, it begins with the app's next start, and the button says so. If two runs in a row end while the car is being asked, it is left alone until the app is updated.

The log: `[calls] ...` for the question and the answer, `[net] calls: ...` as the phone connects, `[aa] the phone asks for the car's Bluetooth` when it does, and with wireless in `service.log` `[calls] ...` (the state of a call's sound as the car tells it) and `calls: yes` or `no` in the line `[phone] what the car is connected to it for`. No address is written.

From 3.8.22 the app warns when a phone has been on the cable for twenty seconds and the car's Bluetooth does not have it for calls: a strip above the phone's picture, in full screen and in the small view, into the rest of which the phone fits itself. *OK* sends it away until the next phone comes, *Don't show again* for good (`calls_quiet = 1`), and *Settings, Advanced, Call warning* brings it back. The app knows it from the car's Bluetooth program, which names the phone that is connected for calls, and from the phone, which names itself as it asks for the car's Bluetooth; neither address is kept or logged. It looks every thirty seconds while a phone is plugged in. Not on an IHU 3.0 in full screen, whose picture is drawn another way. From 3.8.23 the phone is told protocol version 4.3 again, whatever the turn card: only then does the phone's Android Auto show its own button for leaving, the arrow down on its bar, which opens the app's pages (`protocol_plain = 1` in `settings.txt`: 1.x as from 3.5.0 to 3.8.22). The button on the full picture of 3.8.22 is gone again.

## The radio beside Android Auto
*Car audio: Car's own* (`keep_radio = 2`, as it comes on an IHU 3.1 and 3.2 from 3.8.21) follows the car's own Android Auto, as read in its program: the radio plays on until the phone asks for the sound, then the car is asked to change to this app (`DirectSourceChange`, up to 15 s); when another source is chosen in the car the phone is told so; and when this app's sound is chosen again and music played when it was taken, the phone gets a press of *play*. Speech is played with the music; while another source has the car's sound, the car is asked for it, so that a direction is heard. (3.8.21 to 3.8.23 set *Voice channel: Car's own* with it. In a car the assistant and the navigation's alerts were then not heard, so 3.8.24 sets it back once.) The app cannot be the car's source "Android Auto" itself (0x86): the car's own program holds that. It stays the source of the apps (0x92). Not tried in a car.

The car's home screen has four places: navigation, media, telephone and other. The app is in the media place, which is the radio's own (`Category = 1` in `app.conf`), so the
two take turns there. Only the tests 3.8.9 and 3.8.10 were in the place for other apps. The unit remembers which app was open in each place: an update that changes the place makes the home screen wait for an app that never comes, so remove the app and restart the unit before such a one.

- The car gives an app like this one the sound when the app starts, without being asked, so opening it stops the radio once. Choose the radio again then, or set *Car audio: Stays on* (`keep_radio`, see below).
- When the radio is chosen, the phone is told that the sound is gone, and stops its music. Directions are still spoken, on the car's second output (`guidance_over_radio`).
- An app can neither ask for the sound later nor give it back: `RequestAudioOutputEntertainment` sends nothing, it only tells what the car's library knows. After the radio, the car decides when the app gets
  the sound again. How that goes has not been seen in a car yet; a restart of the unit brings it back in any case. The log says it: `[sound] asked the car for its sound: 1, it is another's`. Only with `keep_radio` the app asks the unit's audio manager itself.

## The driver display
The display in front of the driver shows the song with its cover, and while the phone guides (Google Maps, Waze), the next turn in the
cover's place: its sign as the picture, and the turn in words, the distance and the road as text ("Left, 350 m"). With `protocol = 7` in `settings.txt` (see below) the phone
also tells the lanes at a junction: they are drawn below the sign (in the live map: at the right of our card), those to take in white (easy to read up to about eight; not with `driver_display_map = 2`, whose map has that place).
The lanes are an experiment. At a roundabout the exit is told as well ("Roundabout, exit 2, 350 m"), if the phone says it. When the phone does not say which turn it is, there is no arrow.
In the settings file: `driver_display` 0 nothing, 1 the song, 2 the song and the turns (as it comes);
it changes at once.

The app hands four lines and a picture to the car through the call meant for that, `RequestSetNowPlayingInfo`. The car picks what to show by the source of the
sound, so with the radio on it probably shows the radio. An **8-inch driver display** shows the text only: there the car leaves out the picture of every app. An IHU 3.0 takes the lines but no picture. In the log, lines with `[dim]` say what was given, whether the car took it, and whose sound it was.

*Settings* has a page for each display. *Map* switched off there gives the driver display back to the car, at once: it shows what it would without this app, which with this app's sound is the song with its cover (from 3.8.34; before that a song shown below the map stayed there alone, drawn by the app. That is still to be had: switch *Music* on while *Map* is off). On that of the driver display, *Map* is the turns and the live map (`driver_display = 2`, `driver_display_map = 3`), and *Music* the song: below the map, with the map kept 96 points off the gauges at each side, or, with the map off, alone in the middle (`song_alone = 1`; the phone goes on drawing its map, which is painted over). Alone on an IHU 3.0 it also shows how far it is and how long, with a bar, as far as the phone says so. There *Background* chooses what it stands on: *Plain*, light or dark as the theme is, or *Cover* (`song_cover = 1`), its own cover over all of the display, blurred and dark enough for white letters. The phone sends the cover up to five seconds after the title: until then the last one's stays, and a song without a cover is on plain ground. Below the map the song is on light or dark as the theme is. With both off the display is the car's. How large the live map is and how roundabouts are drawn is under *Advanced*. On an IHU 3.1 or 3.2 it is on from the start, on a 3.0 off, where it warns first that the hardware is weak for it. What was saved before stays as it was. The still map below is only in the settings file.

**The still map** (`driver_display_map` 1 or 2): a small map from the phone takes the place of the cover, as a still every 2.5 seconds. 1: only while the phone does not guide, then the turn's sign is there as before. 2: also during a route, instead of the sign; the turn stays there in words. It is no moving map:
the car shrinks every picture there to 100 x 100 points and takes them one by one. Android Auto has a second, small screen for driver displays, and the app offers the phone that
screen with the next connection after it is switched on. Its pictures are decoded on the processor (FFmpeg's decoder, `src/clusterdec.c`), so the big picture's decoder is not touched; the phone is held to 2.5 a second,
or fewer on a slow unit. Off, the phone is not told of it and nothing of it runs. If the phone draws nothing there, the cover or the sign stays. `map_dpi` in the settings file (120 to 480, usually 240)
makes things on it larger or smaller. In the log: `[map]`.

**The live map** (*Settings, Driver display, Map*, `driver_display_map = 3`): **an experiment.** A 3.0 goes another way, see below. On a 3.2 it has run for minutes in a car, but once the head unit restarted a few seconds after it began, and whether the live map was the reason is not known. Switch it off if that happens to you; the still map does not use this way. For the 12.3-inch driver display. The phone's second picture is drawn as a moving
map, 640x480, on the plane that the unit's own navigation uses for that display (`src/plane.c`; how it is reached was read in the code of a 3.2). It is decoded on the processor
(FFmpeg's decoder with its ARM code, since 2.5.0; before, a plain one that needed five times the work in the emulator) and turned into colours sixteen points at a time (`src/convert.c`). The phone sends up to 30 a second; each is
answered as soon as it is decoded, and if several wait, only the newest is drawn, so that the map does not fall behind. Every five seconds the log says how many came and were shown and how long they took (`[map] last ...`). How many a second the unit manages in the car is not known yet. Anything unexpected (another kind of display, another size, other addresses) and the small still map is shown
instead, when no route runs. If the app ends while the live map is starting, it is left alone until the switch is turned off and on. What to know:
- The map has two buffers of its own, and while it is live the display reads those instead of the navigation's (two addresses in the display's registers). The navigation goes on drawing into its own, unseen, so the two no longer
  take turns as in 2.0.0. This way has run in a car (2.4.0-beta). It writes only after it has found the car's own addresses in those registers; if the car or another program changes them, it says so in the log (`[plane]`) or gives up. On an IHU 3.0 a map that moves took 40 to 50 ms to paint, nearly all of it in writing to the display's memory. There two threads paint it, points that differ by three steps of 256 or less from what is on the display are left.
- **A smoother map on an IHU 3.0**, as it comes (*Map motion: Off* on the Advanced screen, or `map_smooth = 0`, brings back the drawing as it was before): one thread decodes and two others paint, with six pictures
  between them (`src/ring.c`) and a third buffer, and writes four points at a time where that turns out quicker. Each picture is shown at the phone's own time stamp and a delay that adapts,
  at most 160 ms above the quickest picture, and not made shorter again below 140; one that would come too late is passed over. No picture is seen for a single refresh only to make up for a late one: the next keeps its two, and what that adds up to is given back by passing one over. While a painted picture waits for its time, the next is painted into the third buffer. When the decoder gets no processor for a moment, two parts are answered ahead, so that the phone goes on sending. If the stamps make no sense, a picture is shown no sooner than a thirtieth of a second after the last.
  Rows 0-31 and 416-479, under the car's frame, are painted every eighth time while the map moves much, and always on a calm one and when the song is alone. Without memory or a thread for it, the map goes on as before. The third buffer is in `data\plane.own3`. Every five seconds `[map way]` in
  the log says how many pictures a second there were, how far their steps were off the phone's clock and how long they took from the phone to the display.
  The driver says which of its two buffers each plane shows, and the navigation goes on flipping its own under our map: from these changes `beat.c` finds the display's refreshes, and each picture is then held for whole ones (`[refresh]` in the log). Not found, or lost again: as without it. In a car they came 59.93 a second, and 74 of them lay on one grid for five minutes. The period is kept in `data\refresh.known`, so that a later run needs only a few flips. The log says how many steps were not as long as the phone's, and how many it would have been without this. While the map stands, all that is not
  the very same is written: its buffers are shown in turns, and small differences between them flickered like stitches.
- The addresses are put back when the map ends, by the crash handler if the program crashes, and at the next start if it was killed (`data\plane.own` is the note of it). Until then a killed app leaves its last picture there.
- **It only shows if you change the driver display application to Map** in the car. The app reads that choice every two seconds (`[car] the driver display is set to view ...`) and changes its hint in the settings if it is not 2. That 2 is the map was read from the order of the car's menu and is not proven, so nothing else hangs on it: the map goes on.
- If the unit says that its driver display is the 8-inch one (`[car] the driver display is of kind ...`: 1 is the 8-inch one, 2 the 12.3-inch one; the car's own program for that display takes its size from this number), the phone is not asked for a map at all, live or still, as that display shows no picture of an app. The number is read every two seconds and believed when it was 1 twice in a row; if it changes later, the map is asked for again. Any other number leaves all as it was. Not on an IHU 3.0: nothing of this is asked there.
- When the phone draws nothing, the live map is switched off or the phone is gone, the navigation's map is back at once.
- A picture counts as drawn when 2 % of it is lit, and the live map stays until less than 1 % is, so a dark map near that mark does not close and open it. If the car sets its own addresses again, the map takes the display once more; only more than ten times in a row, each within a minute of the last, end it for the connection. A unit that does not say its display's kind is waited for once, 3 s, not at every start of the map.

**The live map on an IHU 3.0** goes another way, and has been seen in a car. Before it had memory of its own, the navigation's map flickered in. If the display's registers do not hold the car's own addresses, nothing is written there: the map then shares the car's two buffers as before (`src/clusterout.c`), the log says so (`[cluster] the map shares ...`), and the unit's graphics library is kept once as `data\graphicslib.mem`, to find out why. The picture is decoded by FFmpeg's H.264 decoder (`src/clusterdec.c`), with its ARM code,
and drawn in memory of its own, as on a 3.2 (`src/plane.c`), by a thread that everything else goes before. Up to 3.0.0 that made about 12 pictures a second in the car, 53 to 91 ms each.
Since 3.1.0 the colours are worked out sixteen points at a time here too (`src/convert.c`), the phone has its answer as soon as a picture is decoded, and what is late is not drawn. How many a second that makes in the car is not known yet:
the log says it every five seconds (`[cluster] last ...`), and how often somebody else, such as the car's navigation, drew on the same surface (`[surface] the last 300 pictures ...`). The
phone is told which part the gauges cover. The app asks it for protocol version 4.3, the lowest from which on the phone leaves its large card with the next turn out
of the map when it is told so; sign, distance and street are drawn by the app instead, small, over the upper edge (`src/strip.c`). A street in Japanese is written with the letters of `letters-ja.bin` in the app's folder (kana and the kanji of Shift JIS, from Noto Sans JP; `tools/make-letters-ja.py`); a letter that neither has is a question mark. If the phone refuses 4.3, or with
`map_card = 1`, 1.6 is asked for and the phone draws its card. **A 3.1 and a 3.2 have the same look**: the same is asked of the phone, and `src/plane.c` lays our card, with the car's own arrows from the unit's file `DIMTbT.symb` where they can be read, into the
picture as it paints it. That was tried on a PC only. If the map cannot be shown, the log says why in lines with `[cluster]` and `[surface]`, and the rest goes on without it.
**Writing that our own letters lack** (Arabic, Hebrew, Thai, Chinese ...), in a street, a distance or a song on the live map, is drawn by the unit's own Qt in Volvo's font (`src/words.c`), on the page's thread, and laid in with the next
picture of the map. A unit that cannot do that shows question marks, and the log has a line with `[words]`. It was tried on a PC only, with a real Qt 5.1.

## Day and night in Google Maps
Choose **Settings → Theme → Auto** (`night = 0`) in Android Auto+. Leave the phone's Android Auto theme on automatic if it offers that choice.
**Light** and **Dark** override the car. These choices apply to the phone's picture. The Android Auto+ settings page itself stays dark.

The app checks the [live Sensus signal](https://github.com/aaayd/SensusAndroidAutoPlus/commit/1aa1eefaf265552aacd42a66f8fc667acb4510c7) every two seconds.
The first reading counts at once. After that it follows the car's switch to night or day, also in a tunnel, once the change has lasted 10 seconds, so a bridge does not switch the theme. The stored `GetNightMode` value can stay on day after dark.
It is used until the first live reading or if the live interface is absent. A temporary unknown reading then leaves the last live state in place.

To check a transition, look in the [log](#logs) for `[car] night (signal 2, stored 0), mode 0`. This means Sensus reported night while the stored value
still said day and **Auto** was selected. Signal 1 means day and 0 means unknown. `[aa] sensor 10 wanted` means the phone subscribed.
The outgoing `sensor values (8003)` lines show `10:{1:1}` for night and `10:{1:0}` for day. If Maps stays fixed, try **Dark** and **Light** while parked,
then restore **Auto**. If the outgoing values change but the map does not, check for a forced theme on the phone.

## The car's position
With **Advanced → Position → Car** (`car_position = 1`; as it comes it is **Phone**, and the car is not asked) the phone is offered, on an IHU 3.2, the position from the car's own GPS (`QVICIFLocation`): latitude and longitude, about once a second. Whether it uses them is up to the phone. Speed, direction and
how exact the position is are not told yet. The log says that a position came (`[car] the first position has come`), never where.

## The head-up display
With **Settings → Driver display → Head-up display** (`hud_guidance = 1`; as it comes it is off, and then nothing below happens) the next turn of the phone's route is shown on the windscreen and in the driver display's own guidance:
the sign, the distance, the road and the lanes, drawn by the car. Before #56 the library never started in a car. It was tested on a PC with the car's own `DIMManager.exe` of an IHU 3.2 and of an IHU 3.0.

It works by putting a small library of ours, `AAProdigyHud.dll`, into the memory of the car's `DIMManager.exe`, and by giving one object there a copy of its table of functions that starts the library on the way (by elliotnash, #56; seen in a 3.2 car by the author, not on a 3.0). Nothing of the car's own code is changed, and all is gone after a restart of the unit. For that reason it is careful:
- Nothing is written if the whole code of `DIMManager.exe` is not, to the last byte, that of one of the two programs that were read, or if the object has a table that is not known. `tests/dimmanager.py` has the way in run on a PC.
- The car is first asked for its head-up display. Without one (or with a kind that is not known) `DIMManager.exe` is not touched.
- The library is loaded only when the phone guides for the first time, and it calls the car's functions only if the program is, byte for byte, one of the two that are known. With any other software version it does nothing.
- If the app ends or falls silent, the turn is taken away after about three seconds. A fault inside the library is caught, and it then does nothing until the unit is restarted.
- If the unit or the app stops while the library is being started, the file `hud.try` stays in the data folder, and the next run leaves it alone until the setting is chosen anew.

Switching it off takes the turn away at once; the library itself stays in memory, idle, until the unit restarts. A roundabout has an arrow only when the phone gives its exit angle. While the car's own navigation guides too, both write to the same place, so use one of them.
In the [log](#logs) look for `[hud]`: it says whether the car has a head-up display, whether the software was recognised, and what went wrong.

## The small view
Above the phone's picture, where the car itself takes the touches, stands the next turn while the phone guides (sign, distance, road), otherwise the song with its cover, otherwise the name of the app. It looks as the unit's own tiles do.

Made small, the app goes on showing Android Auto over the whole width, at the same scale as in full screen, and it takes touches there too. That is also the scale of the car's own Android Auto.
A tap on the picture at the left end of that strip (the cover, the sign of the turn or the app's logo, with a small sign on it) makes it full screen. The car takes that tap too, but it tells the app of it (`notifyImageOperationOnTile`) once the app has called `requestSwitchImageOperationOnTile(false)`:
true keeps it from the app, whatever the name says. Measured on an IHU 3.2, in an emulator: the upper 160 points of the picture count, below them and beside the picture a tap closes the tile. The app asks for it only while the tile is open. With it the picture of the *closed* tile would not open the tile any more. In the log: `a tap on the picture above is ours`, `the picture above is touched`.
A button at the right end of the phone's own bar, over its clock, signal and battery, opens the settings (*Open Android Auto* leads back). Its number of notifications stays free. Where the strip is missing, or the car does not tell of the tap, a second button beside it makes the app full screen. When the picture is so low that the phone puts its bar at the left
(under the warning about calls, for example), the buttons are round and stand at the top right of the picture. The phone is asked to lay itself out for the smaller place; one that does not do it shows the upper part of its picture there. In the log, `[session] small view` says which. Google Maps on some phones now and then loses its map over that and shows black; two seconds after a change the picture is looked at, and if it has turned black, or a broad black strip has come across it, the phone is made to draw it anew, twice at most (the log: `of the picture is black after the change of the view`). When the app is not on the screen at all, the phone stops sending pictures.

Closed to its tile, the app says there what plays: the title, and below it who plays it. With no song it is the app's name. The picture is always the app's own.

**Full screen by itself** (*Settings*, on by default): the app goes to full screen a second after it is opened. When the car starts it, the unit puts it on the home screen collapsed and may take
full screen back while it is still starting, in some cars for a minute or two; so the app asks for it during two minutes, until it stays or you touch something in the small view. Once it has been large and is made small while the car drives, it stays small, whoever made it so. Off, it opens as the car opens it.

## The certificate
A phone only talks to a car that shows a head unit certificate signed for Android Auto. Android Auto+ ships with the public one
reused from [OpenAuto Prodigy](https://github.com/mrmees/openauto-prodigy) (`assets/default-cert.pem` and `default-key.pem`). So out of the box you bring nothing, and the phone that accepted it in testing was an ordinary one.

It is shared, so Google could in principle revoke it one day. To use your own instead, put a matching `headunit.crt` and `headunit.key` on a USB stick in a
folder named `AAProdigy`; the app takes them over and they override the built-in one.

## Settings from a stick
`AAProdigy/settings.txt`, lines `name = value`; what is not in it stays as it is: `resolution_30` 720/1080 and `map_smooth` 0/1 (an IHU 3.0 only), `resolution` 480/720/1080, `portrait` 0/1 (1: the phone is asked for 720x1280, of which
720x824 is shown instead of 628x720; also *Portrait* under Resolution on the settings page; a phone with Android Auto 18.2 does it, no car's decoder has been tried; if it fails the app goes back to 0 by itself), `exact` 0/1 (1: with `resolution` 1080 the phone lays itself out on 748x856, as many points as full screen has, so that nothing is scaled; tried in one car, a V60 of 2020 with an IHU 3.2), `fps` 30/60, `size` 60-180, `dpi` 60-400 (instead of `size`; 0: by `size`), `wireless` 0/1, `wifi_aac` 0/1 (1: over Wi-Fi the music comes as AAC), `driver_display` 0/1/2, `driver_display_map` 0/1/2/3, `hotspot_address` (the address of the car's own hotspot, for [phones without a cable](WIRELESS.md); on the settings page too), `phone_address` (rarely needed: the phone's address, for a
phone the app cannot find on its own — not the network's gateway, not a usual Android hotspot one, and not reached by the traceroute), `night` 0 car/1 day/2 night (0: a change of the car's signal is told to the phone once it has lasted 10 s, so a bridge or a short tunnel does not switch the theme), `microphone` 0/1 (0: the phone gets silence; its switch, and that of `wireless`, is on the settings page only while it is off; it does not work with a unit that has none),
`take_over` 0/1/2 (0: never switch the phone over ourselves, 2: dare it once more after a take-over from the car's own Android Auto went wrong; take the stick out afterwards), `guidance_over_radio` 0/1, `guidance_source` 0/1 (*Voice channel*. 1: directions and the assistant on the car's own source for them, which has its own volume; the dial sets it while somebody speaks. If the car takes the sound and plays nothing for a second, or has no such output, speech is mixed into the music again until the setting is chosen anew. Not on an IHU 3.0),
`keep_radio` 0/1 (1: a phone that connects does not silence the car's radio; also *Car audio: Stays on* on the Advanced screen, see below; not on an IHU 3.0), `radio_button` 0/1 (1: the small view has one more button, for whose sound plays; also *Radio button* on the Advanced screen; only with `keep_radio`),
`from_car_start` 0/1/2 (only the [build for the 3.0](#beside-the-cars-own-android-auto): the service that keeps the car's own Android Auto from the phone while the app is closed. 0: on an IHU 3.0 only, 1: on, 2: off),
`pictures_ahead` 1-10, `decoder_30` 0/1 (an IHU 3.0; 1: the test decoder `vdp.c`), `protocol` 1-7 (version 1.x; with the live map see above), `map_card` 0/1 (1: the phone draws the next turn into the live map itself), `card_transparency` 0-100 (percent, of our card there; also *Transparency* on the settings page), `song_alone` 0/1 (1: with `map_song`, the song without the map), `song_cover` 0/1 (an IHU 3.0; 1: that song on its own cover, blurred), `map_song` 0/1 (1: the song with its cover below the live map; also *Music* on the settings page. With the next connection the phone keeps its map above it. Until the phone names a song the map has the whole height; a song that is paused stays there. If `live_map_edge_top` and `live_map_edge_bottom` leave no room for it, it is not shown, and the log says so),
`live_map_dpi` 80-240 (how large the phone draws things on the live map, 140 unless set; smaller is smaller, with more road on the map; also *Map zoom* on the settings page, where 140 is 100%; our card with the turn keeps its size), `live_map_touch` 0/1 (1: a test. The phone is told that the driver display takes fingers, and *Map zoom* has the buttons − and + that send it a pinch at once; whether a phone's map answers is not known), `map_theme` 0/1/2 (the driver display's map by day and night as the car, always light, always dark; seen to work with a Pixel 10, other phones have not been tried),
`carlife` 0/1 (1: the phone link is CarLife+ (CarWith, Car+, CarLife+) over Wi-Fi instead of Android Auto; also the choice under *How to connect* on the first page, see the README), `carlife_nonce` 0/1 (0: the seed is sent as 32 hex digits, as Car+ and CarWith take it; 1: as the clock, `2.0;yyyy-MM-dd-HH-mm-ss`, as some CarLife+ phones want), `language` (such as `pl`, `en` for English, `auto`: by itself; see below), `hide_clock` 0/1, `right_hand_drive` 0/1, `bluetooth_address` (the car's, told to the phone for calls in place of what the car says; `off`: none is told), `keep_pictures` 0/1, `full_screen` 0/1, `small_layout` 0/1 (0: the phone is not asked to fit into the small view)

With `keep_radio = 1` (*Car audio: Stays on*) a phone that wants to play gets the car's sound only if somebody has just asked for it in the car: within the last 10 seconds a finger touched the phone's picture, a play, next or previous button was pressed,
the voice button was held, or the phone listened to the microphone. Or if play was pressed on the phone itself, which the app concludes from this: the phone has said that its music stands still, for 3 seconds at least, the connection is up for 20 seconds,
and the car did not take the sound within the last 5 (the log: `play was pressed on it`). Otherwise it is refused, and what plays in the car goes on. While the sound is the phone's, the next song comes as ever; the same holds after a telephone call, if the car gives the sound back.
The unit also gives its sound to a media app that it opens, and the radio is silent before there is a phone. The app (`src/radio.c`) reads which source the car plays, and when the sound comes to it because it was opened - within 20 seconds after its start, or 5 after it came back to the screen - it asks the unit's audio manager for the source that played before (the log: `what played before goes on`). At most three times a minute.
When somebody asks for the phone's music after the radio was chosen, the app asks for its own source in the same way: no function for apps does that. The method is SensusCarPlay's, where it works in cars; here it has not been tried in one. It is used only if the car's program that knows the source is the very one that was looked at; else the app changes no source (the log: `it is left alone`).
With the setting on there is a choice of whose sound plays, so that the car's own page for the radio or a USB stick, which takes this app's place on the screen, need not be opened: *Sound: Car audio, Phone* on the app's page in full screen, and with `radio_button = 1` one more button on the small view. The car's is the source that played last.
Later on, sound that comes unasked is taken for the user's choice of this app as the source, and the phone plays. With *Voice channel: Car's own* spoken directions are allowed while the radio plays, on the car's own source for them. An IHU 3.0 has none of this. `last_source` in the settings is the number of the source that played last; the app keeps it itself.
Its limits: play pressed on the phone right after the connection, or right after the radio was chosen, is refused; press it again, or in the car. An app on the phone that starts to play by itself later on gets the sound. A phone that does not tell whether it plays has to be started in the car. The app cannot know whether the radio plays, so without a radio the phone's music does not go on by itself either. And any touch of the phone's picture counts, whatever it was for,
so a phone that starts its music by itself within 10 seconds of one gets the sound. 0, as it comes: the phone gets it whenever it asks.

## Other languages
The app is there in English, Lithuanian and Polish: its pages, what it says while it connects, and the words of the turns on the driver display and the head-up display
("Right", "Roundabout, exit 2"). Streets and distances come from the phone, in its language. The log is always in English.

Each language is one file, `lang/<id>.txt`, UTF-8, with lines `English = translation`. To add one, copy `lang/pl.txt` to a file with the two letters of the new language and
translate what is right of the `=`; nothing else has to be changed. `%d` and `%s` stand for a number and a word and have to stay, in their order. What is missing stays
English. `python tests/lang.py pt` then looks at every page in that language, and names each text that is missing or too long for its place; its pictures are in
`build/page/`. With an exit, "Roundabout" and "Merge" have to fit into 31 letters (`CPU=A15 python tests/emulate.py 261`).

Which one is used: `language` in `settings.txt`, else the one chosen in Homebrew's settings, else the one the unit reports. **Not tried in a car yet**: whether what the
unit reports follows the language in the car's own menu is not known; the log says what was found, in the line `[lang]`. A change shows when the app is opened the next time.

## Logs
`\HDD3\homebrew\logs\AAProdigy\view.log`, the folder all homebrew apps share. Nothing is written to a USB stick. The service writes a few lines per drive to
`view-service.log` in the app's own folder. No names, numbers, titles, streets, addresses or positions are in them.

For a connection that breaks off: `[link]` tells every five seconds how the cable is doing, and every second how a phone that has gone quiet looks to the car's driver; `[box]` lists the last 96
transfers before the end (time, size and first bytes, which are encrypted); `[aa] at the end` says when each kind of message was last seen; `[car] processors busy` how busy the unit is.

## Names
Up to 0.1.3 this app was called AAProdigy, and its files and folders still are. OpenAuto Prodigy itself is made for a Raspberry Pi with Qt 6; the unit has
Windows CE 7 and Qt 5.1, so its protocol and pages are written anew here.

## Building and testing
`python build.py car <XX>` makes `build/car/*.vbf`, `python build.py car <XX> 3.0` the 3.0 build in `build/car-3.0`, `python build.py car <XX> wireless` the one for [phones without a cable](WIRELESS.md) in `build/car-wireless`. `python tests/run.py` runs every test (`tests/vdp_same.py` only with a ROM image of your own, see there; needs `pip install "unicorn>=2" pillow PySide6-Essentials ziglang`, and OpenSSL).

`core/` is the protocol and has nothing of the unit in it; `src/usb.c` and `src/net.c` are the two links, `video.c`, `graph30.c` (the 3.0's picture), `vdp.c` and `screen.c` the picture, `cluster.c` the map on the driver display, `sound.c` and `mic.c`
the sound, `car.c` driving and night, `wheel.c` the voice button, `shell.cpp` the window. `service/service.c` is the second program of the 3.0 build, there from the start of the car; with `service/wireless.c` it is that of the wireless build, and `core/join.c` is what is said over Bluetooth.
