---
title: leolink handbook
description: Watching and recording Reolink cameras on Linux
---

# leolink handbook

leolink shows the live picture from Reolink cameras on Linux and reacts when
they see something. It speaks the camera's own protocols directly, so nothing
needs installing on the camera itself.

This is the help that **Help → Handbook** (F1) opens. It comes with leolink, so
it describes the version you have and needs no internet; **View on the web**
shows the same page on GitHub, as it was for that version.

---

## Adding a camera

**File → Cameras…**, then either **Add** and type the address, or
**Scan network…** to let leolink ask.

The scan sends one ONVIF discovery probe by multicast. Cameras answer only if
ONVIF is switched on — it is on by default on Reolink firmware, but the probe
does not cross routers or most VPNs. If nothing turns up, the camera is
probably still fine; just type its address.

**Test connection** logs in and reports the model and firmware. If it fails,
the message says why rather than "error":

| What you see | What it means |
|---|---|
| Wrong user name or password | exactly that |
| No free connections | the camera allows only a handful of sessions; close other viewers |
| This firmware does not support that command | older firmware, the feature is hidden |
| Not permitted — this model lacks the hardware | e.g. asking a fixed camera to pan |
| Subsystem unavailable | usually no SD card fitted |

### Which stream

**Sub stream** is roughly 640×360 and costs almost nothing. Use it for a wall of
cameras. **Main stream** is the full sensor resolution — 2560×1440 on an
RLC-410W — and is what you want full-screen or for recording.

### Which transport

**Automatic** is what a new camera gets. When leolink starts, it asks each
camera which services it offers: it tries each port, and over Baichuan reads
the camera's own list of what is switched on. Video then takes the first of
HTTP-FLV, RTSP and Baichuan the camera has, cheapest for this computer first.
If one shows no picture after three tries, the next is used for the rest of the
session. Choosing a transport by hand overrides all of this, and cameras added
before Automatic existed keep the one they had.

A camera that stays away, switched off or cut from the network, is not reloaded
for ever. After about a minute of quick tries its tile says **unreachable**,
with the time of the next try, and leolink knocks on its port after 30 seconds,
one, two and then every five minutes. A custom address whose device did not
answer when leolink started is asked again every two minutes.

**RTSP** works everywhere. **HTTP-FLV** is the path the camera's own web
interface uses: slightly lower latency, and it only needs port 80, which helps
when RTSP is filtered.

**Baichuan** is Reolink's own protocol on port 9000 — what their app speaks.
Reach for it when RTSP gives you nothing: battery-powered models keep it
switched off to save power, and some firmware disables it by default. It also
leaves the camera's small pool of web sessions alone, which matters on a device
that only allows a handful at once. leolink speaks the protocol itself and hands
the player a plain video stream on a loopback port. It carries no sound, so a
camera watched over Baichuan has picture only.
Recording and motion detection open the same port, so one connection to the
camera serves the tile and everything else that reads it — and a camera that
offers nothing but Baichuan can be recorded and watched like any other.

A camera with no web server — an E1 Pro has none, and an E1 can have it
switched off — is configured over Baichuan instead, with no setting to change.
**Camera settings** shows the same panels; the few the protocol does not carry
yet, such as user accounts and formatting the card, say so. The dialog opens on
**About**, which lists the model, hardware, firmware, serial, UID and MAC, and
which services leolink found and uses for that camera.

### Keeping the password out of the file

`~/.config/leolink/config.json` is mode 600, but by default the password is in
it as clear text. **Password kept in** offers two other places: a **command**
whose output is the password, or the **system keyring**. Both leave the file
with no secret in it.

```
pass show reolink/hall
secret-tool lookup service reolink host 192.168.1.10
```

See [Where passwords are kept](#where-passwords-are-kept) for what each costs —
in particular why a machine that starts unattended should stay with the file.

---

## Arranging the grid

**Cameras… → Layout.**

Left on *automatic*, cameras fill the grid in order and the grid sizes itself:
one camera 1×1, two 2×1, three or four 2×2, up to nine 3×3.

To place cameras yourself, set **Row** and **Column** per camera. **Row span**
and **Column span** let one camera cover several cells — a 2×2 driveway
surrounded by 1×1 tiles, for instance. The preview on the right shows the result
as you type; the selected camera is highlighted.

A placement that would fall outside the grid widens the grid rather than hiding
the camera.

### One camera, the others in a list

**List the cameras at the side**, on the same page, in the toolbar and in the
**View** menu (`Ctrl+G`), shows one camera in place of the grid, with its
buttons under it. The others are names at the side: click one, or use the arrow
keys, to show it instead. The list says when a camera notices something or
cannot be reached.

The cameras that are not shown stay connected, so events, their pictures and
recordings go on as in the grid, and changing between them does not wait. A
double-click fills the screen with the camera, as it does from the grid. With
**Bring the window up when motion is detected** on, the camera it is about is
shown, unless you are speaking through another one or turning it. The list is off
unless you turn it on.

---

## Zooming in

Drag a rectangle over a picture and that part fills the tile. The mouse wheel
zooms in and out at the pointer. Drag a zoomed picture to move it. The button in
the top right corner shows the zoom and goes back to the whole picture.

A zoomed tile plays the camera's main stream, which has the detail the sub
stream lacks. It goes back to the sub stream ten seconds after zooming out. A
tile set to the main stream, or to a URL of your own, stays as it is. If the
main stream shows nothing within 15 seconds, the zoom stays on the sub stream.

The zoom is the picture's, not the camera's: recordings and motion detection
are not affected. For the lens of a camera that has one, see below.

## Volume

The speaker button in a camera's strip mutes it. Its volume slider comes out when
the pointer is on the button, or the keyboard, by Tab; the mouse wheel on the
button turns it too. In full screen the slider is in the strip.

## Turning the camera

A camera with a motor — an E1, E1 Pro or E1 Zoom — gets a **Turn the camera**
button in its tile's strip. Press it and arrows appear over the picture, in its lower right corner,
with **+** and **−** for the zoom on a camera that has one. The camera turns for
as long as an arrow is held and stops when it is let go, so it can be aimed
while watching what it sees.

The **★** in the middle is for positions the camera remembers. It lists them;
pick one and the camera goes there. The same menu saves where the camera points
now under a name, renames or deletes a position, and, on a camera that has one,
sets its **home position**: one to go to at a press, or by itself some time
after the camera was turned. They are kept in the camera, so Reolink's own app
shows the same ones. A camera without a web server
cannot change the name alone: save the position again under the new one, and
delete the old.

The button appears only on a camera that says it has a motor: over the HTTP API
where it has one, otherwise from what it reports over Baichuan when leolink logs
in. Either way the same commands go to the camera.

## Speaking through the camera

A camera with a speaker gets a **Speak through the camera** button in its tile's
strip. Press it and choose what to send:

- **Microphone** — what you say comes out of the camera until you press the
  button again. Recording starts once the camera is listening: then a red
  **MIC ON** stands beside the button, which turns red too. It uses the default input of the system's sound
  settings. The camera's own sound is muted meanwhile, because out of your
  speakers it would go back into the microphone; with headphones, the mute
  button turns it on again. Hiding the window in the tray ends it.
- **Sound file…** — WAV, MP3, Ogg, Opus, FLAC or M4A. It plays to its end;
  press the button again to stop early.

leolink converts the sound with ffmpeg and sends it over the camera's ONVIF audio backchannel, inside an RTSP connection,
so it needs RTSP, whichever way the picture comes.

The button appears only on a camera that says it has a backchannel. leolink asks
each camera over RTSP, one at a time and a few seconds after the pictures have
started, so a camera without RTSP never shows it. Sound over Baichuan is not
supported yet.

---

## Events

**Cameras… → pick a camera → Settings for this camera…**, then *Detection by
leolink* and *Reactions*.

Every setting in this section belongs to the camera you picked, not to all of
them — which is the whole reason it lives in that camera's own window. What
happens on screen once an event arrives, on the other hand, is the same
whichever camera raised it, and is under **Settings… → On motion**.

### Who notices the motion

*The camera reports it* uses ONVIF and costs nothing — the camera was watching
anyway. This is right for any Reolink with motion detection switched on. A
camera with no ONVIF — an E1 with its web server and RTSP switched off — is heard
over Baichuan instead, on the connection leolink keeps for its settings, so it
costs no extra session either.

*leolink watches the picture* analyses the video here instead. Use it for
cameras that report nothing: older firmware, other makers, or a camera whose
own detection is off. It opens a second connection to the sub stream — over
Baichuan, it shares the one the tile has — and compares successive frames at
160x90 — small enough to watch many cameras at
once, and quite enough to notice a person. On Fedora, `ffmpeg-free` can't decode
H.265; for an H.265 stream, install `ffmpeg` from RPM Fusion.

*Either of the two* accepts whichever speaks first.

**Motion zones** apply to the local detector. Drag over the picture to choose
what is watched; darkened areas are ignored. Worth doing for a road at the edge
of view, a tree that moves in the wind, or a neighbour's doorway — those are
what produce alerts nobody wants at three in the morning.

**Sensitivity** is how much a spot must change to count at all.
**Minimum area** is how much of the watched picture must change before it is
called motion; 20‰ is two percent, roughly a person at middle distance. For
reference, a still camera measures around 0.3‰ from sensor noise alone, and
busy traffic around 60‰.

**When detection restarts** — after its settings are changed, or how video is
decoded (hardware decoding, low latency) —
motion that is still going on simply carries on: no "ended" and no second
event. What ended in the meantime is reported as ended once detection is back,
and anything not heard of again within half a minute is ended then. To have
every restart end the event and report it afresh, tick **Report an event again
when detection restarts** under Preferences ▸ On motion.

### Sound

A camera with a microphone can raise events on noise. The threshold is in dBFS:
-60 dB is close to silence, -35 dB the default, -20 dB a raised voice nearby.
*Hold for* keeps the event up after the noise stops so one bark is not reported
four times. Not available for a camera watched over Baichuan, which carries the
picture alone.

### Recording

**Record while motion lasts** writes the stream to disk *here*. The camera is
not involved beyond sending video, which is why this works on cameras with no SD
card in them.

The stream is muxed, not re-encoded: the recording is bit-identical to what the
camera sent, and the processor stays nearly idle. Files are Matroska, which
survives an abrupt end far better than MP4. A file is named after the camera,
a few characters of its id and the local time, so two cameras with the same
name keep their recordings apart.

**Keep recording after** adds a tail so an event does not stop mid-scene.
Motion that resumes during that tail continues the same file instead of starting
a second one.

**Include before** puts the seconds *leading up to* the trigger into the file —
usually the part that shows how someone got there. The past cannot be recorded
after the fact, so anything above zero keeps the stream running into a buffer of
short segments on disk; when the event ends, the file is cut out of them without
re-encoding. It costs one more connection to the camera and a little disk, and
it is bounded by how long leolink has been running: ask for thirty seconds
twenty seconds after starting and you get twenty.

The cut lands on a key frame, so you may get a second or two *more* lead-in than
asked for, never less.

### Round the clock

Recording without stopping keeps a rolling window — the last day, the last
week — under `<recordings folder>/continuous/<camera>/`.

It is a run of files rather than one, because a file cannot be trimmed at the
front: keeping a day in a single file would mean rewriting tens of gigabytes
every time a minute expires. Dropping a whole file costs one `unlink`. **One
file per** sets how long each is — shorter finds a moment more precisely,
longer leaves fewer to scroll past — and **Keep the last** how far back the
archive reaches. Older files are deleted as new ones arrive.

Switch this on together with a pre-recording and one buffer serves both: the
recording of an event is cut out of the archive, so nothing extra is opened to
the camera.

Plan for the disk. The dialog estimates it from the bit rate the camera reports
for the stream leolink is opening — at 4 Mbit/s, a day is about 43 GB per
camera.

### Reacting

Three reactions, each optional, set globally or per camera:

- **Run command** — any shell command
- **Call an HTTP endpoint** — GET, POST or PUT
- **Publish MQTT** — QoS 0 to any broker

Per camera you either follow the global set or replace it entirely. There is no
partial inheritance, because "why did that not fire" is hard enough already.

Placeholders work in every template:

| | |
|---|---|
| `%n` | camera name |
| `%i` | camera id |
| `%h` | host |
| `%t` | ISO 8601 timestamp |
| `%e` | `motion` or `sound` |
| `%s` | `on` or `off` |
| `%f` | recording file, if one was started |
| `%p` | still image |
| `%o` | what the camera recognised: `person`, `vehicle`, `animal`, `face`, `package` or `visitor` (a doorbell pressed, from cameras that report it over ONVIF), several separated by commas; empty for plain motion |

A camera often reports motion first and what moved a moment later. The event in
the log is brought up to date then. Actions run once, when the event begins, so
`%o` may still be empty; tick **Act again when the camera recognises something
more** to have them run again each time it does.

Examples:

```sh
notify-send "Motion at %n" "%t"
curl -X POST https://home.example/hook -d "camera=%n"
```

In a command, values reach the shell as quoted variables (`$LEOLINK_CAMERA`,
`$LEOLINK_TIME` …), so a camera name can't run as code.

With no webhook body or MQTT payload given, leolink sends JSON:

```json
{"camera":"Hall","cameraId":"a1b2c3d4","host":"192.168.1.10",
 "event":"motion","state":"on","time":"2026-07-26T21:42:06",
 "recording":"/home/you/Videos/leolink/Hall-20260726-214206.mkv"}
```

MQTT is a fire-and-forget publisher: connect, publish, disconnect. No TLS — use
it on a trusted network or point it at a local broker that bridges onward.

---

## Watching recordings

The clock button in a camera's strip, or **Recordings** in the toolbar, in the menu
of the right mouse button, or in the File menu (`Ctrl+P`). The clock is there for a
camera that has a card, or that leolink records or has recorded. A card put in
while leolink runs is noticed the next time it starts.

It opens at the camera's latest recording, with its picture and at rest: press
**Play**. If this computer has none of that camera, from this month or the last,
it goes to the camera's SD card. One window for what was recorded, wherever it is
stored:

- **This computer** — the round-the-clock archive, and the recordings of single
  events where the archive has nothing.
- **The camera's SD card** — what the camera recorded on its own, from either
  of its streams. Asked for through the camera's web server or, where it has
  none, over Baichuan.

Days with recordings are bold and underlined in the calendar. The chosen day is
a list and a timeline, footage filled in and gaps left empty. Click or drag on
the timeline, use the arrow keys and Page Up and Page Down on it, or press Enter
on a recording in the list, and it plays from there: on to the next recording by
itself, over gaps, and on to the next day. The buttons skip ten seconds or a
whole recording, and the speed goes from a quarter to sixteen times.

What the event log says of that day is there too, wherever the footage comes
from: a row above the timeline for each sort of event, by name, and in the list
what was seen during each recording. The two arrows go to the next and the
previous event that there is footage of, from three seconds before it.
**Events** narrows all of this down to one sort: only people, for instance.

**Download…** saves a recording from the card as the camera wrote it. Without a
web server, the camera sends the pictures and sound rather than its file, and
leolink saves them as an MPEG transport stream (`.ts`), nothing re-encoded. Such
a camera, and a Video Doorbell, can only send a recording whole, so there leolink
fetches it first and then plays it. It keeps one such copy at a time, and none once the window is
closed. A download goes on while you look at another day or camera.

To save only a part, go to where it is to start and press **Clip begins here**
(`Ctrl+B`), then to where it is to end and press **Clip ends here** (`Ctrl+E`).
**Save clip…** (`Ctrl+S`) writes one file, sound included, from this computer's
recordings or from the card. Nothing is re-encoded, so it is quick and as sharp
as the recording; it starts at the key frame before the chosen moment, a second
or two early. Time nothing was recorded in is left out. The file gets its name
once it is complete: a failure or **Cancel** leaves nothing behind, and an older
file of that name as it was. This needs `ffmpeg`.

If a card's every day says the subsystem is unavailable, the camera has no card
in it — that is what its error -17 means.

## The event log

**File → Event log…** (`Ctrl+L`)

Every event with the still captured at that moment and the recording if there
was one. Filter by camera, or show only events that produced a recording.
**Show in Recordings**, or a double-click, plays what was recorded at that
moment, by leolink or on the camera's card; **Open recording** opens the file in
the desktop's own player. A camera that could not be reached is listed too, with
the time it was away.

Clearing the log removes the history, not the recordings.

The log is `~/.local/share/leolink/events.jsonl` — one JSON object per line, so
anything can read it. It is pruned to 90 days at start-up.

---

## Window and desktop

**Settings… → Window.**

Menu bar, toolbar, status bar and the window decoration can each be hidden, for
a wall display that should show cameras and nothing else.

### Full screen

`F11` puts the grid over the whole screen with every bar hidden. A
double-click on a camera gives that one camera the screen to itself; another
double-click goes back to the grid, and `Esc` leaves full screen altogether —
the bars come back exactly as they were configured.

A double-click on a camera in an ordinary window takes the short way and does
both at once: that camera, full screen. `Esc` then returns to the window.

The controls under each camera stay out of the way while nothing is happening:
a few seconds after the pointer stops they withdraw, and the pointer is hidden
with them, leaving nothing but the picture. Any movement brings them back.

**If you have hidden everything and cannot find your way back:**

- `Ctrl+M` brings the menu bar back
- `Ctrl+Shift+D` brings the window frame back
- **right-click anywhere** — the context menu always has these
- with no frame, **drag the strip beneath any camera** to move the window

### Where passwords are kept

Each camera says for itself, under **Password kept in**:

**This configuration file** holds it in clear text in
`~/.config/leolink/config.json`, mode 600 — readable by you and by root, and by
anything running as you. It is the default because it is the only one that
needs nothing else to be running.

**A command** is run and its output used as the password: `pass show
reolink/hall`, `secret-tool lookup service reolink host 192.168.1.10`, or
anything else that prints a secret and exits. Nothing is stored in the file.

**The system keyring** stores it in the desktop's secret service. Type the
password once, choose the keyring, and it moves there when you press Save — the
file then holds only the fact that the keyring has it. Removing the camera,
or choosing somewhere else for its password, takes its entry with it — also
when you press Save, not before, so Cancel leaves the keyring as it was.
Moving a password from the keyring back to the file brings it with it.

The catch is worth stating plainly: a keyring is usually locked until somebody
logs in, and a machine that boots straight into leolink to show cameras on a
wall has nobody to unlock it. Such a machine wants the file, or a command that
reads from somewhere already unlocked. leolink says so rather than failing
quietly — if the keyring will not answer when the password is wanted, the log
says which camera and why.

#### What the rest of the computer can see

Wherever the password is kept, leolink has to hand it to the camera, and on the
way some of it is visible to other users of the same computer:

- **The log does not hold it.** Passwords and session tokens are blanked out
  of every line, wherever they came from, before anything is written. A
  password shorter than four characters is the exception: blanking it would
  blank ordinary words too.
- **The pictures on screen do not expose it.** The player runs inside leolink,
  and a camera on Baichuan is re-served to it on `127.0.0.1` with no password
  at all. That relay asks for none either, so another user of the computer who
  finds its port can watch the picture, though not learn the password.
- **No command line holds it.** Any user of a computer can read another's
  command lines, with `ps` for instance, so no camera address goes on one.
  Recording, the recording buffer and motion and sound detection run `ffmpeg`,
  which reads the address, password and all, from leolink through a pipe.
  A recording from the camera's card plays inside leolink, which keeps the
  address and its session token to itself.

An `ffmpeg` older than 5.0 cannot be told how to read an address it gets this
way, so leolink passes its connection to the camera through `127.0.0.1` itself.
That door asks for no password and adds none: another user who finds it still
has to sign in to the camera.

A command you set yourself, under Events or as a password source, is run as you
wrote it: a password written into it is on its command line.

#### Encrypted, but not verified

A camera reached over HTTPS — the E1 Zoom, for one — is talked to over an
encrypted connection, but its certificate is not checked. Reolink cameras ship
a self-signed certificate, the same generic one on every camera, so there is
nothing to check it against. The encryption keeps someone listening on the
network from reading the traffic. It does not stop someone on the network who
can pretend to be the camera: leolink would sign in to them instead, and so
hand them the password. Keep cameras on a network you trust — a separate VLAN
is the usual way.

### Tray

The tray icon is optional, and closing or minimising can hide the window to it
rather than quitting. Cameras keep recording while hidden.

**Closing the window hides it instead of quitting** (Settings) is on by
default, so closing the window (its ✕) does not
quit: leolink keeps watching and recording, and its icon in the top bar or
system tray is the way back. The dock or task bar shows nothing running while
the window is hidden. The first times you close it, leolink says so and offers
**Keep running** or **Quit leolink**; tick **Don't show this again** once you
know. To quit, use **File → Quit** or **Quit** in the tray icon's menu; to
have the window's ✕ quit too, turn that setting off.

Starting leolink while it is already running — from the menu, with its window
hidden — brings that window back instead of starting a second copy, which
would log in to every camera again. A copy with a different `LEOLINK_CONFIG`
is separate and runs beside it.

**Bring the window up when motion is detected** either restores the previous
size or takes over the screen, whichever you pick.

### Alerts

**Settings… → On motion.**

A red flash over the tile for a moment, and optionally a sound. Both are
adjustable; the sound falls back to the desktop's own notification sound if no
file is given. The same page decides whether the window comes to the front.

An event is also a desktop notification while the main window is hidden or
minimised, even if the recordings are open;
or, if you choose so, whenever another program is in front; or never. Clicking
it plays the recording of that moment. There is at most one a minute for each
camera, in the place of the one before, unless the camera recognises something
new, such as a person.

Another notification says when cameras cannot be reached, and when they are
back: all in one, since a network that fails takes all of them along. A camera
that keeps coming and going is mentioned at most every ten minutes. This does not
appear while you have leolink in front of you, where the tiles say it.

Which cameras raise an event at all is not here — that is per camera, under
Cameras… → Settings for this camera… → Detection by leolink.

### Language

**Settings… → General.**

Twelve languages — Arabic, Chinese, English, French, German, Hindi, Italian,
Japanese, Portuguese, Russian, Spanish and Turkish — or whatever the system asks
for. Takes effect on restart. Arabic mirrors the whole interface.

The interface follows the desktop's light or dark palette. The video area stays
near-black in both — dark scenes and letterbox bars read correctly against it,
and a bright surround glares at night.

---

## Updating a camera's firmware

**Camera settings ▸ Maintenance** offers two ways.

**Check for updates**, then **Install update**, has the camera ask Reolink
itself and download what it finds. It needs the camera's web server and a way
out to the internet.

**Install from file…** is for a camera that has neither: one kept off the
internet, or an E1 Pro, which has no web server. Download the firmware from
Reolink's download centre, unzip it, and pick the `.pak` inside. leolink sends
it from this computer over port 9000. Before anything is sent it checks that:

- the package is named for the board the camera reports — a file called
  `IPC_566SD54MP.5112_….pak` goes only to a camera on board `IPC_566SD54MP`,
  which the **About** page shows as its hardware
- its build is newer than the one installed: leolink does not downgrade
- the file starts the way a Reolink package does

Sending takes a minute or two. The camera then installs the package and
restarts, and is unreachable for several minutes. The panel follows it and says
when it is back on the new build, or that it came back on the old one, which
means the camera refused the update. The window can be closed meanwhile; the
camera finishes on its own. **Do not cut its power** while it installs.

## Command line

```
leolink                                    normal start
leolink --baichuan-test <host> --user u --password p
leolink --baichuan-video <host> --user u --password p --out /tmp/x.h264
leolink --baichuan-api <host> <command> ['<json parameters>']
leolink --baichuan-firmware <host> <file.pak> [--yes]
leolink --baichuan-p2p <UID>               UNTESTED, see below
```

The Baichuan probes print what the camera's proprietary protocol on port 9000
replies. Useful when reporting a problem with an unusual model. The video probe
also reports what the media container held — frame counts, codec, anything it
did not recognise — and writes the stream out so `ffprobe` can confirm it.

`--baichuan-api` answers one HTTP API command over Baichuan, the way the
settings dialog does for a camera without a web server, and prints the reply:
`leolink --baichuan-api 192.168.1.20 GetEnc`. It uses the password saved for
that camera unless `--password` is given, so nothing secret needs to go on the
command line.

`--baichuan-firmware` runs the checks above against the camera and says what it
would do. With `--yes` it sends the package, then waits for the camera to come
back and reports which build it is running.

| Variable | What it does |
|---|---|
| `LEOLINK_DEBUG=1` | Detailed logging for one run, without touching the settings. Use it when the problem stops leolink from starting far enough to reach a dialog. |
| `LEOLINK_CONFIG=<path>` | Use a different configuration file. A second set of cameras, a kiosk profile, or trying a setting without disturbing one that works. Each configuration file runs once: starting it again brings up the copy already running. |
| `LEOLINK_MPV_DEBUG=1` | libmpv's own log, for a tile that stays black. |

---

## When something goes wrong

A configuration file that can't be read is kept as
`~/.config/leolink/config.json.broken-<time>`, and leolink starts without it. Fix
it and rename it back.

**Help ▸ Diagnostics** (Ctrl+D) is the first place to look. It shows what
leolink and the cameras have actually been doing, filtered by area — video, the
camera's API, ONVIF events, detection — and by severity.

Errors and warnings are recorded always. **Detailed logging**, the checkbox in
that window, adds every request to the camera, every decoder decision and every
reconnect. Leave it off day to day; switch it on when something is wrong,
reproduce the problem, then press **Copy report**.

The report carries the log together with what the machine is: distribution,
Qt version, session type, graphics driver, which decoder mpv actually chose,
whether ffmpeg is installed. That last group answers most reports on its own.

**It is safe to share.** Passwords, session tokens and public addresses are
removed before anything reaches the file — not on the way out, but at the point
of writing, so a log that was never meant to be sent is clean too. That covers
addresses written as numbers, IPv4 and IPv6, and the names of cameras, brokers
and web addresses outside your network. Addresses inside your own network are
kept: the private IPv4 ranges, IPv6 unique-local and link-local addresses, and
names ending in `.local` or `.home.arpa`. They identify nothing outside the
house and are usually the first clue. Any other name, a bare one such as
`camera` included, is hidden.

The log lives at `~/.local/share/leolink/leolink.log`, rotated at 2 MB (8 MB
with detailed logging on), one previous file kept. If the window can't be used,
start leolink as `LEOLINK_DEBUG=1 leolink` for detailed logging and send that
file.

### If the picture works but the processor is busy

Look for `Decoder in use:` in the log. `vaapi` or `nvdec` means the graphics
card is doing the work; `no` means the processor is, and on a 2560×1440 stream
that costs a core and a half for a picture that looks identical.

The usual cause is the camera's **H.264 profile set to “Base”**. Graphics
drivers implement *Constrained* Baseline, Main and High — not plain Baseline —
so the driver refuses the stream and mpv quietly falls back. Measured on an
RLC-410W with an AMD RX 6400:

```
profile Base (0x42)  →  "Hardware decoding of this stream is unsupported"  →  software
profile High (0x64)  →  "Using hardware decoding (vaapi)"                  →  vaapi
```

Camera settings ▸ Video ▸ profile ▸ **High** fixes it. The picture is the same;
High is a superset of Baseline and every decoder made this century handles it.

leolink says this in the log when it happens, so it need not be worked out
twice.

If hardware decoding misbehaves on your driver, `QT_XCB_GL_INTEGRATION=xcb_glx`
puts Qt back on GLX — VA-API decoding then cannot work at all, but nor can it
cause trouble.

### If the whole window is black

On X11 and XWayland leolink asks Qt for EGL, which VA-API decoding needs. When
NVIDIA's own driver runs the main graphics card, it leaves Qt on GLX instead:
EGL there can turn the entire window black, menus and settings included. The log
names the driver in `Primary GPU driver:`. To try the other way, start leolink
with `QT_XCB_GL_INTEGRATION=xcb_glx` or `QT_XCB_GL_INTEGRATION=xcb_egl`.

### If a setting seems to be missing

Reolink firmware differs enormously between models. **Camera settings ▸
Maintenance ▸ What this camera supports** asks the camera which commands it
actually has and lists the answer. If your camera clearly does something leolink
does not offer, that list in an
[issue](https://github.com/tombueng/leolink/issues) is what makes it possible to
add — particularly for hardware nobody here owns, such as an LTE model.

---

## Known limits

**P2P access by UID** does not exist yet: leolink cannot reach a camera by its
UID. Only the first lookup step does, written from the protocol description, as
`leolink --baichuan-p2p <UID>`, and it has never run against a P2P-capable
camera. If you have such a camera, that output attached to an
[issue](https://github.com/tombueng/leolink/issues) would be very welcome.

**Sound to the camera over Baichuan** is not implemented. leolink sends sound
over the ONVIF backchannel, inside RTSP, so a camera without RTSP gets no speak
button. The vendor's SDK can do it over Baichuan, and the Baichuan transport is
in place, but nobody has worked out the messages yet.

**Mobile data** — SIM, APN, signal — is implemented from the protocol and has
never run against a camera with a modem. Nothing there can do damage: a command
the camera does not know is simply refused. But it may equally show an empty
screen. The capability list described above is what would let it be finished.

**Camera certificates** are not verified over HTTPS — see
[Encrypted, but not verified](#encrypted-but-not-verified).

**Weekly schedules** are 7×24 and the editor labels the first row Monday. Which
weekday the camera itself counts from could not be established here: the value
cannot be read back in a form that reveals it, and this camera's web interface
has no schedule screen to compare against. If recordings land a day out, that is
where to look.

---

## Why the picture is dark on a Wayland session

leolink asks Qt for the xcb platform when a Wayland session is detected, because
libmpv renders into a native window handle and that only works under X11.
XWayland bridges it. Setting `QT_QPA_PLATFORM` yourself overrides this.
