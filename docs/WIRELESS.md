# Android Auto without a cable

A build of its own: `python build.py car <XX> wireless`. **It has not worked in a car yet.** In a car the phone asks for it, the hotspot goes on and the phone is told its name and password; no phone has got from there to a picture. It passes its tests on a PC, against a made-up car and phone.

Since 3.8.5 it goes the way that another developer's program for the same units went in a car, from the phone to pictures and sound, as they describe it. That developer calls it working "with care", not finished.

## What you do
Once:
1. Pair the phone with the car's Bluetooth, for calls. A phone that was paired *before* this build was installed may not look for the new service: remove the car in the phone's Bluetooth settings and pair it anew.
2. Turn on **Bluetooth tethering** on the phone. The car then uses the phone's internet while the hotspot is on; the service chooses that by itself and gives the car its own choice back afterwards.
3. Type in the **address of the car's hotspot**: *Settings*, *Hotspot address*. Without it, it depends on the phone (below).

From then on: leave the phone's Wi-Fi on, and get in. No menu, no app to open. It takes about a minute, as the car's own business with the phone goes first.

While a phone is connected the car's Wi-Fi is a hotspot, so the car is not in another Wi-Fi network. It goes back two minutes after the phone has gone.

### The button "Force Wi-Fi"
On the app's first page while nothing is connected, for tests. One tap has it tried now: what was given up, closed or turned off on this drive is forgotten, the hotspot goes on and the car's internet is put to the phone without waiting for the phone to ask, and the phone is asked over Bluetooth to look for the service. Three things stay as they are:
- a phone on the cable goes first, and nothing is done while Android Auto runs;
- the phone has to be in the car's Bluetooth. If it is not, the page says so, and it is tried if one comes within two minutes;
- a phone is left alone for its first 15 seconds in the car's Bluetooth, and is asked once in 20 seconds at most, however often the button is tapped.

If no phone comes, the car gets back what it had after two minutes. In the log: `[wireless] to be tried now, by hand`, with the reason behind it if it is not done.

### Who starts the service
The unit starts `AAProdigyWireless.exe` with the car. If it does not (Homebrew takes that away from an app after a bad start), the app does: 20 seconds after it was opened, 100 seconds after the start of the unit at the earliest, or sooner by the button; three times at most in one run of the app. The unit can end only what it has started itself, and a program that runs would keep its files from being replaced at an update. So a service that the app has started, which it knows by having no arguments, ends within a second or so of the app, and gives way to one that the unit starts (`AAProdigy_yield`). Installing the app again has the unit start it as before. In the log of the app: `the unit has not started the service that meets phones: started here`.

### Where the address comes from
It is the BSSID of the car's hotspot: six pairs such as `00:10:02:1A:2B:40`. Turn the hotspot on in the car, then either
- look for the hotspot's name in a Wi-Fi analyser app on any phone, or
- join it with a computer: `netsh wlan show interfaces` on Windows shows it as *BSSID*; on a Mac hold Option and click the Wi-Fi sign.

It belongs to the car and stays the same. It is kept in `data\settings.txt` (`hotspot_address`), and in no log. An address that a phone shows as its own (*MAC address* in its Wi-Fi settings) is another one.

## What happens
This is how cars from the factory do it; only the parts are Volvo's.

0. `AAProdigyWireless.exe` starts with the car, because the unit starts such programs only then, but does nothing until a phone is connected to the car's Bluetooth. The unit's own program BT.exe tells it (`SubscribeConnectDeviceStatus`), also of a phone that was there first. Once all of the below has worked on a unit (`data\wireless.ok`) it is ready from the start on, so that the phone finds the service at once.
1. Once the car is done with connecting to a phone, the service puts Android Auto's service (`4de17a00-52cb-11e6-bdf4-0800200c9a66`) into the car's Bluetooth, through `btapi4.dll`, and takes it back when the phone has gone. Done is: the car has its internet from the phone; or BT.exe has told nothing new of the phone for eight seconds, twenty after it came at the earliest; or half a minute. Shown earlier, in the other developer's car the phone opened it at once, and the car never got to the phone's calls and internet. A phone that has looked already is asked once to look again, half a minute after it came, by a short connection as a headset makes it.
2. The phone opens the service. Only then the car's hotspot is turned on (see 4), and only once it is on is the car's internet looked at: if its choice reads 1, it is set to 3, Bluetooth (request 0x30f to Telematics); any other choice stays. If nothing has come six seconds later the car is asked to connect (`RequestDataProfileConnect(2)`), three times at most. BT.exe's answer (event 0x114a, the result behind its ten bytes of header) goes to the log.
   A new choice may take the hotspot away for a moment. For 20 seconds that is not taken for somebody turning it off; if it does not come back, it is turned on again.
   1 is not "none": a car that read 1 was online over Wi-Fi, and 3.8.5, which chose 3 as soon as it saw a phone, ended that.
3. The phone opens the service and is told where the app listens: **the unit's address on the side its internet comes from**, port 5288. While there is none it is held, for 40 seconds in all; then it is told the unit's address on the car's own network, so that it joins at least. If the internet comes later, it is let go, comes again, and is told the right one.
4. The car's hotspot is turned on, by the same request to the program Telematics as the switch on the car's own page, and its name and password are asked for.
5. The unit's way back to the hotspot's guests (`192.168.55.0/28` through `198.18.32.1`) is there by itself while it has a phone's internet; if not, it is added.
6. The app is opened if it is not, and listens. Its firewall rules, for what comes to that port and what goes out from it, are there as long as it runs, whoever the car says is calling: it puts its own address in place of the phone's.
7. The phone is told the hotspot's name, password and address. It joins and connects. From there on all is as on the cable.

What was changed, the Wi-Fi's mode and the choice of the internet, is noted in `data\wireless.was` and given back two minutes after the phone has gone, when the unit asks the service to leave (whenever the car is turned off), or two minutes into the next drive if the power went before that.

Before it ends, the service gives back what it changed, closes the talk with the phone, takes its record back and signs off from the Bluetooth library (`BTRF_DeregisterService`, `BTRF_DeregisterUser`). A crash leaves the record in the car's Bluetooth until the unit restarts, and phones then fail at it. So its number is noted in `data\wireless.rec` and the next start takes that record away, but only within the same run of the unit.

Then it ends itself with TerminateProcess. Bluetooth's library keeps threads of its own; with a plain return the process stayed (seen in a car), and the one that the unit started when the car woke found the name taken and left.

## Why the car needs the phone's internet
The module that makes the hotspot drops what a guest sends to the unit's address on the car's own network (`198.18.x.x`). That is where versions up to 3.8.1 sent the phone, and why it joined and then nothing came. Only while the unit gets its internet from elsewhere does the module pass its guests on to it, and then only to the address the unit has there. The unit's CommManager.exe adds the way and translates the addresses.

A stick or another phone on the cable that gives the car its internet is as good. The phone that is to run Android Auto cannot be the one on the cable.

## A phone on the cable is told as well
With the hotspot's address typed in, a phone that runs Android Auto on the cable is offered the hotspot (channel 14) with its name and password, and the car's address in Bluetooth. It then knows this car as one it can come to without a cable.

## The address of the hotspot
The phone wants the address of the hotspot's radio (the BSSID). **No program of the unit knows it, and the module that makes the hotspot does not tell it.**
The unit's files of an IHU 3.2 were read for this once more on 2026-12-28, all of the program Telematics and of UGW.exe:

- Every answer about the Wi-Fi has the name, the password, the band, a state, the number of guests, the devices' names or the networks around, and no address: `WLANAPStatusSettings` (0x40b, 112 bytes: state at 0, name at 4, password at 0x25, number of guests at 0x68, band at 0x6c, as WLAN.exe writes them to its log. Up to 3.8.6 the number of guests was read as the band), `WLANAPConnDev`, `WLANChannelFreqInfo`, `WLANSTAStatus`, `WLANSTARememberedNetwks`, `WLANMode`.
- The module's identification (`TEMIdentification`, 56 bytes) is three pieces of text of 15, 11 to 23 and 15 letters: numbers of the module and its SIM, not of the radio.
- The connection for diagnosis at `198.18.32.1:13400` was tried in a car on 2026-12-27: the module closes it at once when the app opens one beside the unit's own. That search is taken out of this build.
- Guessing it from the module's address on the car's network did not work: that one is not the radio maker's.

So it is typed in, once. **With it, any phone should do, at 2.4 GHz too, and the band is left alone.**

Without it there are two switches in Android Auto itself, as read out of version 18.2 on 2026-12-27. Both are Google's to turn on, per phone, and off unless its server says otherwise:

| Switch | With it on | What the car does for it |
|---|---|---|
| `retry_network_request_on_bssid_mismatch` | Seven seconds after it was told, the phone looks around. If it sees the name with another address, it takes that one and tries again. **Only at 5 GHz** | The hotspot is put to 5 GHz, and the phone is told a made-up address, the same in every car |
| `omit_bssid_in_network_request` | A phone that is told no address joins by the name alone, on any band | The phone is told the network without the address |

The car cannot see which of the two a phone has. So the two take turns: the first try with the made-up address, the next with none, and so on. The way that worked is kept (`data\wireless.way`) and is the first from then on.

If the phone does not find the hotspot four times, two of each, it is given up until the next drive: the band is put back, and the car goes back to its own Wi-Fi. On the next drives there is one try of each. Once it works, that is forgotten.

**A phone that has neither switch cannot be brought to the car's hotspot by anything the car says.** In the one car where the first way was tried (2026-12-27), the phone did not find the hotspot. The second way has not been in a car. What works for such a phone is the other direction: the car in the phone's hotspot, and *Start head unit server* on the phone.

In the other developer's car a phone that was told no address refused the hotspot altogether. So do not expect much without it.

## Safety
- **A cable goes first.** While one is in use, the service is taken back from the car's Bluetooth, and a phone that asks all the same is sent away. Up to 3.8.17 it stayed there: a phone on the cable then asked every 5 seconds, and in one log lost the car's Bluetooth, calls included, after five times. Whether that was the reason is not proven.
- **If you close the app during a drive**, it stays closed until you open it, or until the next drive.
- **If you turn the hotspot off** on the car's page, it stays off for ten minutes or until the car has been parked.
- **A service that crashes would take the unit down again and again.** It cannot know that a crash was its own. Before something risky it writes a note (`data\wireless.try`), and takes it back when that has gone well. A note that is still there at the next start counts as a bad end.
  Three things are counted apart, one digit each: the start (well after half a minute), the Bluetooth library (the same), and a phone's visit (well once Android Auto has run for half a minute, the phone has been gone that long, or nothing new was done for two minutes).
  After three in a row of one kind nothing is done, and the app says so. Opening the app by hand gives one more try at the next start.
- What this does not see: a crash later than that, and one in the few lines before the first note. And it cannot tell a crash from a car that is turned off within those times: three such drives in a row turn it off for nothing.
- `wireless = 0` in `settings.txt` turns it off. Taking the app out takes everything with it; nothing of the car's system is changed.

## The log
`service.log` in `\HDD3\homebrew\logs\AAProdigy`, the folder all apps share, has the service's side, `view.log` beside it the rest. (The app's own folder has it too, as `logs\view-service.log`, but that goes when the app is removed.) No name, password or address is written.

| Line | Meaning |
|---|---|
| `[wireless] a phone is connected to the car's Bluetooth` | the unit has told it; only now Bluetooth is touched |
| `[wireless] three times in a row it did not end well` | it is off, see Safety |
| `[internet] the car has it from a phone, over Bluetooth` | the car can be reached by a guest of its hotspot |
| `[internet] the car's choice is set to Bluetooth ...` / `to what it was before` | changed for the phone, and given back |
| `[internet] none from the phone in 40 s; chosen in the car: ...` | Bluetooth tethering is off on the phone, or the car does not connect to it. The unit's networks are listed below it |
| `[hotspot] its address is not typed in` | type it in: most phones do not join without it |
| `[phone] what the car is connected to it for: ...` | BT.exe's number for calls, music and so on; it changes while the car connects. `calls: yes` if the lowest bit is there, which is taken to be calls |
| `[calls] ...` | the car's address in Bluetooth is known (never written), and a call's sound comes or goes. See [Telephone calls](DETAILS.md#telephone-calls) |
| `[internet] the car's answer to being asked for the phone's: 0` | good. Another number: refused, mostly as Bluetooth tethering is off on the phone |
| `[hotspot] devices on it, as the module counts them: ...` | 1 or more: a phone has really joined |
| `[bluetooth] an earlier start has left its service behind` | that one crashed; its record is taken away |
| `[bluetooth] the service is shown to phones: 0` / `taken back` | phones can see it, or no longer |
| `[phone] it has not looked for the service: it is asked to, once` | half a minute after it came |
| `[phone] the one that is connected has not asked in 90 s` | it looked before the service was there: turn its Bluetooth off and on |
| `[phone] one has opened the service` | the phone has come |
| `[phone] it is told where the app listens: ... internet comes from` | the address that works |
| `... on the car's own network, as it has no other` | no internet from the phone: it joins, but is not likely to get through |
| `[hotspot] it is at 5 GHz, after ... ms` | the band has been changed; only without a typed address |
| `[hotspot] it stays at 2.4 GHz` | the module did not do it |
| `[phone] it is told the hotspot, ..., with the address that was typed in` | the good case |
| `... with a made-up address` / `with no address` | none is typed in: which of the two ways this try is |
| `[phone] on the hotspot: -11` | the phone did not find it: the address is wrong, or it does not have the switch for this way |
| `[phone] it does not find the hotspot, neither with a made-up address nor with none ...: given up` | four times so, see above: the phone has neither switch |
| `[phone] on the hotspot: 0` | it has joined |
| `[phone] it has found the hotspot by its name alone` / `with a made-up address` | the way that worked, kept for the next time |
| `[hotspot] a guest answers an echo of the unit` | the module lets the two speak |
| `... no connection of its has begun Android Auto in 45 s: 0 have come` | the module does not let it through |
| `[net] a phone has connected by itself` (the app's log) | it is through |

## Where this is from
That the module needs the unit to have another internet, which address to tell, when to show the service, the one short connection and the way of the hand-over on the cable are from a description and the program of another developer of apps for these units, seen by them in their car. It was read for how it is done; none of its code is here.

The unit's side was read out of the unit's own files (3.0 and 3.2). The phone's side is from public projects, of which no code was taken: [openauto](https://github.com/f1xpl/openauto),
[WirelessAndroidAutoDongle](https://github.com/nisargjhaveri/WirelessAndroidAutoDongle), [aa-proxy-rs](https://github.com/aa-proxy/aa-proxy-rs) and others that speak the same few messages.
