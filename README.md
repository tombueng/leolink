# leolink

A native Linux client for Reolink cameras. Qt 6, C++20, libmpv.

Talks to cameras over their own protocols — the HTTP API, RTSP, ONVIF and
Reolink's Baichuan on the local network — so nothing has to be installed on the
camera and no vendor software is involved. See
[what each feature needs](#what-each-feature-needs).

> Not affiliated with, endorsed by or supported by Reolink.

---

## What it does

- **Several cameras at once** in a grid you arrange yourself. A camera can cover
  more than one cell (2×1, 1×2, 2×2 …), or be placed automatically. Or one
  camera at a time, chosen from a list at the side.
- **Volume and mute per camera**, because eight rooms at once is not a feature.
- **Motion alerts** either from the camera, over ONVIF or Baichuan, or worked
  out here from the picture — for cameras that report nothing. The local
  detector takes drawable zones, so a tree in the wind or a neighbour's door can
  be left out.
- **Sound detection** with a threshold in dBFS, for what the picture misses.
- **Records to your own disk** — on motion or at the press of a button. Works
  on cameras with no SD card, because the recording happens here. A separate
  ffmpeg process copies the stream through without re-encoding, so quality is
  untouched and the processor stays idle.
- **Zooms into the picture**: drag a rectangle over it, or use the wheel. A
  zoomed tile switches to the camera's main stream for the detail.
- **Turns the camera**: buttons over the picture pan and tilt it for as long
  as they are held, and zoom it where it has a zoom lens. Saves positions and
  returns to them, and sets the camera's home position. Offered only on a
  camera that says it has a motor.
- **Speaks through the camera's speaker**: your microphone, or any sound
  file, over the camera's ONVIF audio backchannel. Offered only on a camera
  that has one.
- **Changes settings on the camera**: resolution, frame rate, bit rate, H.264
  profile and the picture controls. Every choice offered is one the camera
  itself reported, so no model is shown an option it cannot do. Also the
  camera's own detection area drawn on a live picture, its weekly schedules for
  detection and recording, sensitivity by time of day, privacy areas it blanks
  before anything leaves the device, users, Wi-Fi, firmware and a restart.
- **Reacts to events**: run a command, call an HTTP endpoint, publish MQTT.
  Configure it once globally or per camera.
- **Event log** with the still and recording captured at the time, filterable
  per camera, and from each event to its place in the recordings.
- **Notifications** of events, a click away from their recording, and of cameras
  that cannot be reached.
- **Finds cameras** on the network by ONVIF discovery.
- **NVRs**: testing the connection to a recorder notices what it is and offers
  its cameras by name, so eight of them are added in one go. Each one is then
  an ordinary camera in the grid, with its own settings, detection and
  recording — the recorder is only how it is reached.
- **Fits the desktop**: follows the system light/dark palette, tray icon,
  hideable menu bar and window decoration for wall displays.
- **Watching recordings**, leolink's own and those on a camera's SD card: a
  calendar, a timeline of the day, skipping, speed from ¼ to 16×, saving a part;
  download from the card.
- **Any RTSP source**, not only Reolink — the custom-URL transport takes
  anything libmpv can open.
- **Four ways to get the picture**: RTSP, HTTP-FLV, the camera's own Baichuan
  protocol, or a URL of your own. Baichuan is the answer for cameras that keep
  RTSP switched off, and it does not consume one of the camera's few web
  sessions.
- **Passwords where you want them**: in the configuration file, in the system
  keyring, or read from a command such as `pass` or `secret-tool` — chosen per
  camera, because a wall display that starts on its own cannot unlock a keyring.
- **Diagnostics that can be handed to somebody else.** Errors and warnings are
  always recorded; switching on detailed logging adds the whole conversation
  with the camera. Help ▸ Diagnostics shows it, filters it, and copies a report
  with the machine's details attached — **passwords, session tokens and public
  addresses removed before anything is written**, so it can be pasted into a bug
  report as it stands.
- **Pre-recording and round-the-clock recording.** A motion recording can
  contain the seconds *before* the trigger, and a camera can record without
  stopping into a rolling window that always holds the last day — or week.
- **Twelve languages.** Arabic, Chinese, English, French, German, Hindi,
  Italian, Japanese, Portuguese, Russian, Spanish and Turkish — right-to-left
  layout included.

## What it looks like

Real screenshots of the application running. The camera tiles play freely
licensed photographs rather than anybody's front door — see
[docs/screenshots/CREDITS.md](docs/screenshots/CREDITS.md) for where those come
from and what was blurred.

![Four cameras in a grid](docs/screenshots/01-grid.png)

### Settings

| | |
|---|---|
| ![Cameras](docs/screenshots/settings-01-cameras.png) | ![Layout](docs/screenshots/settings-02-layout.png) |
| **Cameras** — address, credentials, stream and transport | **Layout** — the grid, and which cell a camera occupies |
| ![On motion](docs/screenshots/preferences-02-on-motion.png) | ![Reactions](docs/screenshots/preferences-03-reactions.png) |
| **Settings → On motion** — what the window does when a camera sees something | **Settings → Reactions** — a command, a webhook, an MQTT message |

### Camera settings

Everything here is built from what the camera itself reports, so a model that
cannot do something simply does not show it.

| | |
|---|---|
| ![Video](docs/screenshots/camera-01-video.png) | ![Picture](docs/screenshots/camera-02-picture.png) |
| **Video** — resolution, rate, bitrate, profile, microphone | **Picture** — brightness, contrast, day/night, infrared |
| ![Overlay](docs/screenshots/camera-03-overlay.png) | ![Detection](docs/screenshots/camera-04-detection.png) |
| **Overlay** — on-screen text, and the privacy areas the camera blanks | **Detection** — where it looks, when it reports, how readily it triggers |
| ![Recording](docs/screenshots/camera-05-recording.png) | ![Alerts](docs/screenshots/camera-06-alerts.png) |
| **Recording** — to the camera's own card, and when | **Alerts** — e-mail, FTP, push, siren and spotlight where fitted |
| ![Time](docs/screenshots/camera-07-time.png) | ![Users](docs/screenshots/camera-08-users.png) |
| **Time** — clock, time zone, NTP | **Users** — add, remove, change passwords |
| ![Network](docs/screenshots/camera-09-network.png) | ![Mobile data](docs/screenshots/camera-10-mobile-data.png) |
| **Network** — link, addresses, ports, Wi-Fi | **Mobile data** — SIM and modem, on cameras that have one |
| ![Maintenance](docs/screenshots/camera-11-maintenance.png) | |
| **Maintenance** — condition, firmware, storage, and what this camera supports | |


## Requirements

Qt 6.4 or newer and libmpv. `ffmpeg` on PATH is needed for recording — without
it everything else still works and recording reports that it is unavailable.
Fedora's own `ffmpeg-free` can't decode H.265, so leolink's motion detection
fails on an H.265 stream there; `ffmpeg` from RPM Fusion can.

A graphics stack with VA-API or VDPAU is optional but worth having for
main-stream resolutions.

## Building

```bash
# Debian, Ubuntu
sudo apt install cmake ninja-build qt6-base-dev qt6-svg-dev qt6-tools-dev \
                 qt6-tools-dev-tools libmpv-dev qtkeychain-qt6-dev

# Fedora
sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel qt6-qtsvg-devel \
                 qt6-qttools-devel mpv-devel qtkeychain-qt6-devel

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/leolink
```

To tell a build of your own apart from a release, name it with
`-DLEOLINK_BUILD_TAG=mytest`: About, `leolink --version` and the log then say
`0.4.0+mytest`.

Install system-wide, with the desktop entry and AppStream metadata:

```bash
sudo cmake --install build
```

Build a `.deb`:

```bash
cd build && cpack
```

### Tests

```bash
ctest --test-dir build --output-on-failure
```

No camera is needed. `tests/FakeCamera` plays the camera's side of Baichuan on
the loopback interface: the login handshake, AES and XOR as the firmware does
them, answers from captures of four real cameras in `tests/fixtures`, alarms
pushed as an E1 pushes them, and video laid out as an E1 lays it out. The
captures have everything identifying replaced. Nothing is sent beyond the
machine's loopback interface. The tests cover:

- **the login:** asking for AES first, sending the credentials under XOR, and
  following a camera that grants only XOR
- **the cipher:** checked against the FIPS-197 and SP 800-38A vectors
- **messages:** the extension and body are encrypted separately, and alarms
  arriving in between are stepped over
- **reading the cameras' XML:** one helper for every protocol, which finds an
  element whatever its namespace prefix and attributes, and never one whose
  name merely starts the same way
- **matching the HTTP API:** for the two cameras that have both, every
  settings answer agrees with what that camera's own HTTP API said, field by
  field
- **writing back:** for every write, sending a section back unchanged leaves
  the camera's document exactly as it was, and changing one field changes that
  field and nothing else
- **choosing how to reach a camera:** the probe's verdict on each model, and
  which protocol each feature then takes, all from one table that the table
  below, of what each feature needs, is checked against
- **video tables:** the transport-stream tables Baichuan video is wrapped in,
  checked by a parser of their own
- **sharing the video:** two readers arriving together both served from one
  camera connection, one leaving without disturbing the other, a late one
  starting on the last key frame, and a stream whose camera has gone replaced
- **turning the camera:** over Baichuan, each movement and a preset reaching
  the camera as the messages it expects, a word it does not know refused
  before it is sent, and whether there is a motor read from what each model
  says at login. Over the HTTP API, the same as `PtzCtrl`, and which cameras
  `GetAbility` says can turn and zoom. The buttons themselves: a press sends
  the direction, the release sends Stop, and zoom only where there is a lens.
  Saved positions and the home position: saved, renamed, gone to and deleted
  through the menu, over Baichuan and the HTTP API, and a refusal said
- **adding a camera:** the camera list driven as a person would. That covers
  add, remove, test connection and save, and the saved file read back on the
  next start, including files written by older versions.
- **a camera's settings dialog:** opened on an E1 Pro over Baichuan, every
  page filled, Apply with nothing changed leaving the camera untouched, and
  one edit reaching the camera alone
- **the HTTP API:** one login however many requests are waiting, a lapsed
  session renewed, a busy camera asked again, HTTPS where that is all there
  is, and no HTTP at all for a camera with no web server. A command that no
  protocol on the camera carries is turned down without asking anyone. A
  fake web server plays the camera.
- **discovery:** real ONVIF replies, including an E1 Zoom's, which never
  mentions Reolink
- **motion from the camera:** the ONVIF subscription and long poll against an
  E1 Zoom's real replies. That includes the WS-Security digest, each kind of
  event kept apart, and a recorder's events sent to the right channel. Over
  Baichuan, for a camera without ONVIF: the alarms read, and carried on the
  settings session, an alarm that arrives mid-request included. Over either,
  a connection lost in the middle of motion ends the motion, and the
  subscription comes back by itself.
- **events:** placeholders, the command, the webhook, MQTT against a broker of
  its own, and the event log
- **the log:** passwords, tokens and public addresses kept out of the log
  and out of the diagnostics report
- **installing firmware:** a package checked against the camera before it is
  sent, sent in pieces to an E1 and an E1 Pro as each expects, a refused piece
  stopping it, and the camera followed through its restart. One missed poll is
  not taken for a restart.
- **the handbook:** both pages shipped in the program, and every link in them
  leading to a page, a heading or a file that exists
- **the program itself:** `--version` and `--help`

Building them needs Qt Test, which comes with `qt6-base-dev`. To leave them out,
configure with `-DLEOLINK_BUILD_TESTS=OFF`.

## Configuration

Settings live in `~/.config/leolink/config.json`, mode 600. A file that can't be
read is kept as `config.json.broken-<time>`, and leolink starts without it. Where
each camera's password lives is per camera, under **Password kept in**:

- **This configuration file** — in clear text, readable only by you. The
  default, and the only one that works on a machine which starts unattended.
- **A command** — leolink runs it and reads the secret from its output, so the
  password never enters the file:

  ```
  pass show reolink/hall
  secret-tool lookup service reolink host 192.168.1.10
  ```

- **The system keyring** — the desktop's own secret service, which is what
  GNOME Keyring and KWallet both answer to. Type the password once and it moves
  there when you save. Needs `qtkeychain` at build time; without it the choice
  is not offered.

A keyring is normally locked until somebody logs in, so a wall display that
boots straight into leolink with nobody at the keyboard is better served by the
file or by a command. That is why the file remains the default.

Recordings and event stills go to `~/Videos/leolink` unless told otherwise.
The event log is `~/.local/share/leolink/events.jsonl`, one JSON object per
line, and is pruned to 90 days on start.

## Keyboard

| | |
|---|---|
| `Ctrl+K` | cameras — the list, the grid, and the way into each one |
| `Ctrl+,` | settings |
| `Ctrl+G` | the grid, or one camera and a list of the others |
| `Ctrl+M` | menu bar on/off |
| `Ctrl+Shift+D` | window decoration on/off |
| `Ctrl+S` | snapshot every camera |
| `Ctrl+R` | start/stop recording every camera |
| `Ctrl+L` | event log |
| `Ctrl+P` | recordings |
| `Ctrl+D` | diagnostics |
| `F1` | the handbook, the copy that came with this version |
| `F11` | full screen — the whole grid, every bar hidden |
| `Esc` | leave full screen |
| double-click a tile | that camera alone fills the screen, again to go back |
| right-click | menu — also the way back when everything else is hidden |

In full screen the controls under each camera withdraw a few seconds after the
pointer stops, and the pointer goes with them; moving it brings both back.

With the decoration hidden, drag the strip beneath any camera to move the
window.

## Event placeholders

Available in commands, webhook bodies, MQTT topics and payloads:

| | |
|---|---|
| `%n` | camera name |
| `%i` | camera id |
| `%h` | host |
| `%t` | ISO 8601 timestamp |
| `%e` | `motion` or `sound` |
| `%s` | `on` / `off` |
| `%f` | recording file, if one was started |
| `%p` | still image file |

In a command, values reach the shell as quoted variables, so a camera name can't
run as code.

With no webhook body or MQTT payload given, a small JSON document describing the
event is sent instead.

## Protocols

The reverse engineering behind this is written up in
[docs/protocol.md](docs/protocol.md): the HTTP CGI API and its error codes, the
streaming paths, ONVIF's two firmware quirks, and the Baichuan protocol on port
9000 including its four-message login handshake.

Baichuan is not needed for ordinary viewing of a wired camera. It matters for
battery models that keep RTSP switched off, for cameras with no web server at
all (an E1 Pro has none, and an E1 can have it switched off), and for
installing firmware from a .pak file. Sound to the camera's speaker goes over
RTSP.

### What each feature needs

At startup leolink asks every camera which of these it offers. It tries each
port, giving any that did not answer a second try, and over Baichuan reads the
camera's own list of which services are switched on. A port that is closed, or
that the camera's list says is off, counts as off. ONVIF counts whenever the
camera says it is on, since losing it would end motion events, and RTMP rests on
the list, since it lives behind the web server. After that a feature uses
what is there and leaves alone what is not, so a camera without a web server
is never asked to log in to one. The camera dialog's **About** page shows what
was found. Which protocol each feature takes is one table in
[src/Protocols.cpp](src/Protocols.cpp), and a test fails if this one says
otherwise.

| | HTTP API<br>80 / 443 | HTTP-FLV<br>80 / 443 + RTMP | RTSP<br>554 | ONVIF<br>8000 | Baichuan<br>9000 |
|---|:-:|:-:|:-:|:-:|:-:|
| Live video | | 1st choice | 2nd | | 3rd |
| Camera settings | ✓ | | | | when there is no web server ¹ |
| About page: model, hardware, firmware, serial | ✓ | | | | ✓ |
| Still for drawing the detection area | ✓ | | | | — |
| Motion alerts from the camera | | | | ✓ | when there is no ONVIF |
| What the camera recognised: person, vehicle, animal … | | | | ✓ | when there is no ONVIF |
| Motion and sound detected here | | ✓ | ✓ | | motion ² |
| Recording to disk, pre-roll, round the clock | | ✓ | ✓ | | ✓ ² |
| Turning and zooming the camera | ✓ | | | | when there is no web server |
| Saved positions and the home position | ✓ | | | | when there is no web server ⁵ |
| Whether a card is fitted, for the clock button on the tile | ✓ | | | | when there is no web server |
| Recordings on the SD card: search, play, download | ✓ | | | | when there is no web server |
| Wi-Fi strength on the tile | ✓ | | | | — |
| Firmware update, downloaded by the camera | ✓ | | | | — |
| Firmware update from a .pak file ³ | | | | | ✓ |
| Finding cameras on the network | | | | ✓ discovery | |
| Reaching a camera by UID (P2P) | | | | | probe only ⁴ |
| Sending sound to the camera's speaker | | | ✓ ONVIF backchannel | | — |

✓ is the protocol a feature uses, and — means it is not available over that
protocol yet. An empty cell means the feature never uses that protocol.

With the transport set to **Automatic**, live video takes the first of
HTTP-FLV, RTSP and Baichuan that the camera offers. They are ranked by what
they cost this machine. HTTP-FLV is a single HTTP connection. RTSP adds a
session and RTP reassembly. Baichuan is done entirely by leolink: login,
decryption, unpacking the camera's container and repackaging it as MPEG-TS for
the player. If a transport fails, the next one is tried. Choosing a transport
by hand overrides all of this. Cameras that never answered the probe, or not
within six seconds, are treated as offering everything, which is how leolink
behaved before it asked; their video then goes over RTSP.

¹ Over Baichuan the settings dialog has video, picture, on-screen text, privacy
mask (on and off, but not drawing areas), detection area, sensitivity and AI
detection types, the recording and alert schedules, the e-mail, FTP, push and
siren switches, network ports, Wi-Fi, time zone and clock, infrared and status
lights, storage, and restart. Wi-Fi is shown and scanned, but joining a
network needs the web server. It does not have user accounts, e-mail and FTP
server details, daylight saving and NTP, the camera checking Reolink for an
update, formatting the card, or snapshots. Those panels say so instead of
failing. The message numbers and the mapping of each field are in
[docs/protocol.md](docs/protocol.md#settings).

² Baichuan video is re-served on a loopback port, which the tile, the recorder
and motion detection all open: the camera gives one session to all of them. So
a camera that offers nothing but Baichuan, such as an E1 with its web server
and RTSP switched off, can be recorded and watched for motion like any other.
Sound detection is not available that way, since what is re-served is the
picture alone.

³ For a camera that cannot reach Reolink itself, or has no web server. Unzip
the download from Reolink's download centre, then **Maintenance → Install from
file…** sends the `.pak` over port 9000. leolink sends a package only to the
board in its name (`IPC_566SD54MP.5112_….pak` goes only to a camera that
reports board `IPC_566SD54MP`), only when its build is newer than the one
installed, and only when it starts the way a Reolink package does. Once the
file is sent, the panel follows the camera through its restart and says when it
is back on the new build, or that it came back on the old one. From the
terminal, `leolink --baichuan-firmware <host> <file.pak>` runs the same checks,
and with `--yes` installs and waits for the camera to come back on the new
build.

⁴ Only the first step of the lookup exists, as `leolink --baichuan-p2p <UID>`,
and it has never met a P2P-capable camera. leolink cannot yet reach a camera by
its UID; the UID field is kept for when it can.

⁵ Everything but changing a position's name alone, which needs the web server.
Without one, save the position again under the new name.

Watching recordings that leolink made itself needs no protocol at all: they are
files on this computer. So the clock button is on the tile of any camera that
leolink records or has recorded, whatever its make, and otherwise only where the
camera has a card.

Inside, each protocol is spoken in one place, and the features above it do
not know which one they are using. The HTTP API's commands — settings, PTZ,
the SD card, the camera's own firmware check — go through a *link*:
`HttpApiLink` sends them to the web server, `BaichuanLink` to the camera's
Baichuan session, where `src/BaichuanCommands.cpp` answers them in the HTTP
API's own shape. A camera's motion events come from a *source*, `OnvifEvents`
or `BaichuanEvents`. Video goes to the player as a URL, or through the
Baichuan relay. The queue, the retries and the messages in `ReolinkClient`,
and the motion state in `MotionWatcher`, are the same whichever protocol is
underneath, so giving a feature another protocol is one implementation and one
line in the table.

## Status

Developed against an **RLC-410W**. Other Reolink models speak the same
protocols, and leolink asks each camera what it supports rather than assuming.

Also run against these, with every protocol each one offers:

| Camera | Firmware | Offers | Video (automatic) | Settings over | Recordings on the card |
|---|---|---|---|---|---|
| Video Doorbell WiFi | v3.0.0.6460, then 7106 | HTTP, HTTPS, RTMP, RTSP, ONVIF, Baichuan | HTTP-FLV | HTTP API | HTTP API, fetched whole |
| E1 Zoom | v3.1.0.4417 | HTTPS, RTMP, RTSP, ONVIF, Baichuan | HTTP-FLV over HTTPS | HTTP API | HTTP API, played as it comes |
| E1 Pro | v3.1.0.3149 | RTSP, ONVIF, Baichuan | RTSP | Baichuan | Baichuan, fetched whole |
| E1, web server and RTSP off | v3.1.0.1643 | Baichuan | Baichuan | Baichuan | Baichuan, fetched whole |

The E1 Zoom answers both ways, so the Baichuan settings were checked against
its HTTP API field by field. Writes over Baichuan were then tested on the E1
and an E1 Pro by changing each setting, reading it back and restoring it. The
camera's own settings document was identical afterwards.

Verified against real hardware: the HTTP API, RTSP and HTTP-FLV streaming,
snapshots, ONVIF discovery and motion push, and Baichuan — login *and* video.
The Baichuan container was worked out from a capture rather than from the
published notes, which have the block magics byte-reversed; see
[docs/protocol.md](docs/protocol.md). Measured on the sub stream: 150 frames in
ten seconds, 640x352 High profile, no decode errors.

Writing settings was tested by round trip — read a section, write it back
unchanged, confirm the camera accepts it. That is what caught `SetAlarm`
refusing the very value `GetAlarm` had just returned; the detection area, the
schedules and the sensitivity bands were then verified by editing one, reading
it back changed, and restoring it.

Packaging: `.deb`, `.rpm`, AppImage and Flatpak all build. The Flatpak
compiles libplacebo, libass and libmpv from source against the KDE runtime and
picks libmpv's LGPL configuration, so the bundle does not impose GPL terms.

The local motion detector was checked against both a busy scene and a still
one: traffic footage changed 6.3% of watched pixels on average, a static camera
0.00% with a peak of 0.03%. The default threshold of 15‰ sits between the two
with room to spare.

**Recordings on the SD card** were found, played and fetched on an E1 Zoom and a
Video Doorbell, and over Baichuan on an E1 and an E1 Pro. Not yet verified, because no camera here can: **mobile data** (none
has a modem). It is implemented from the documented protocol and reports what the
camera actually said rather than guessing, so a first run on real hardware should
show plainly where reality differs. **P2P** is not implemented: only
the first lookup step exists, as a command-line probe, and it has never met a
P2P-capable camera, so leolink cannot reach a camera by its UID.

If you have such a camera, two things would genuinely help: the output of
`leolink --baichuan-p2p <UID>`, and — for an LTE model — the list from
**Maintenance ▸ What this camera supports**, which asks the camera which
commands its firmware actually has. Guessing at command names from here is the
only reason the mobile-data screen is marked untested.

One thing that could not be established from here: **which weekday the camera's
168-character schedule starts on.** It is 7×24 and Monday-first is the ISO
convention, so that is what the editor labels. A schedule cannot be read back in
a form that reveals the order, and this camera's web interface has no schedule
screen to compare against. If your recordings land a day out, say so — it is one
constant in `CameraSettingsDialog.cpp`.

The screenshots in `docs/screenshots` show freely licensed photographs through
the custom-URL transport, never a real camera.

Sound to the camera over Baichuan is not implemented: it goes over the ONVIF
backchannel, inside RTSP, so a camera without RTSP gets no speak button.
Baichuan carries it and the transport is in place, so it is the obvious next
thing.

## Credit

The Baichuan protocol was originally reverse engineered by
[thirtythreeforty/neolink](https://github.com/thirtythreeforty/neolink), now
maintained at
[QuantumEntangledAndy/neolink](https://github.com/QuantumEntangledAndy/neolink).
Their Wireshark dissector made the port-9000 work here a matter of hours rather
than weeks. neolink is AGPL-3.0, and none of its code is in leolink. It was
read for protocol facts only.

The AES login and the Baichuan settings messages follow
[starkillerOG/reolink_aio](https://github.com/starkillerOG/reolink_aio), the
library behind Home Assistant's Reolink integration: its message numbers, the
XML it reads and writes, and its AES-128-CFB scheme. reolink_aio is MIT,
Copyright (c) 2023 starkillerOG. Its licence asks for its notice to be included
with substantial portions of it, so the notice is reproduced in
[LICENSE](LICENSE), and the files that use it say so where they do.

The AES cipher in `src/Aes128.cpp` is written from NIST's FIPS-197, which is in
the public domain.

## Licence

MIT. See [LICENSE](LICENSE) — which also spells out what the Qt and libmpv
licences mean for redistributed binaries.


---

<!-- disclaimer-notice:v1 -->
## ⚖️ Haftungsausschluss / Disclaimer

> **Deutsch**
>
> Diese Software bzw. dieses Hardware-Design wird **unentgeltlich** und **„wie besehen" (as is)**
> bereitgestellt — ohne jede ausdrückliche oder stillschweigende Gewährleistung. Insbesondere
> werden **keine Eigenschaften zugesichert** und **keine Garantie** für Mängelfreiheit, Richtigkeit,
> Vollständigkeit, Aktualität, Verfügbarkeit, handelsübliche Qualität, Eignung für einen bestimmten
> Zweck oder die Nichtverletzung von Rechten Dritter übernommen. Die Nutzung erfolgt **auf eigenes
> Risiko**; die Eignung für den konkreten Einsatz ist vor der Verwendung eigenverantwortlich zu prüfen
> — das gilt besonders beim Ansteuern realer Hardware sowie in sicherheits- oder betriebskritischen
> Umgebungen.
>
> Eine Haftung des Autors für Schäden gleich welcher Art, die aus der Nutzung oder Nichtnutzbarkeit
> entstehen, ist — soweit gesetzlich zulässig — ausgeschlossen.
>
> **Unberührt** bleibt die zwingende gesetzliche Haftung: für Vorsatz und grobe Fahrlässigkeit, für
> die schuldhafte Verletzung von Leben, Körper oder Gesundheit, nach dem Produkthaftungsgesetz sowie
> aus einer ausdrücklich übernommenen Garantie. Ergänzend gelten die Haftungserleichterungen der
> §§ 521, 523, 524 BGB für die unentgeltliche Überlassung.
>
> Dies ist Freizeit-/Open-Source-Arbeit; es besteht **kein Anspruch auf Support, Wartung oder
> Weiterentwicklung**, und das Projekt kann jederzeit geändert oder eingestellt werden. Genannte
> Produkt- und Markennamen gehören ihren jeweiligen Inhabern; es besteht **keine Verbindung zu,
> Billigung durch oder Partnerschaft mit** diesen Unternehmen.

> **English**
>
> This software / hardware design is provided **free of charge** and **"as is"**, without warranty of
> any kind, express or implied. In particular, **no warranties and no guaranteed characteristics** are
> given — including, without limitation, merchantability, fitness for a particular purpose, correctness,
> accuracy, completeness, availability, or non-infringement. **Use is at your own risk**; you are
> responsible for verifying suitability for your intended use before relying on it, especially when
> driving real hardware or in safety- or mission-critical environments.
>
> To the maximum extent permitted by applicable law, the author shall **not be liable** for any damages
> whatsoever arising from the use of, or inability to use, this work.
>
> Mandatory statutory liability remains **unaffected** (under German law: liability for intent and gross
> negligence, for culpable injury to life, body or health, under the Product Liability Act, and from any
> expressly given guarantee).
>
> This is a hobby / open-source project with **no obligation of support, maintenance or further
> development**, and it may be changed or discontinued at any time. All product and brand names are the
> property of their respective owners; this project is **not affiliated with, endorsed, or sponsored by**
> them.

The applicable open-source license (see [`LICENSE`](./LICENSE)) governs use, reproduction and
distribution. In case of any conflict between this notice and the `LICENSE`, the `LICENSE` prevails.
