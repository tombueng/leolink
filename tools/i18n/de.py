"""German. See tools/fill_translations.py for how this is applied."""

from __future__ import annotations

# Source string -> German. Plain text, no XML escaping: that is applied on write.
STRINGS: dict[str, str] = {
    "List the cameras at the side": "Kameras an der Seite auflisten",
    "Shows the camera chosen in the list instead of the grid.": "Zeigt statt des Rasters die in der Liste gewählte Kamera.",
    "&List the cameras at the side": "Kameras an der Seite auf&listen",
    "not reachable": "nicht erreichbar",
    "motion": "Bewegung",
    "sound": "Geräusch",
    # ── recordings, clips, events, saved positions ──
    "Cannot be reached": "Nicht erreichbar",
    "Cancelled.": "Abgebrochen.",
    "The camera sent nothing of this recording.": "Die Kamera hat von dieser Aufnahme nichts gesendet.",
    "Saving a clip needs ffmpeg, which could not be started.":
        "Zum Speichern eines Ausschnitts wird ffmpeg gebraucht; es ließ sich nicht starten.",
    "Nothing was recorded in that time.": "In dieser Zeit wurde nichts aufgenommen.",
    "The recordings in it differ in format (%1) and cannot be joined.":
        "Die Aufnahmen darin haben verschiedene Formate (%1) und lassen sich nicht verbinden.",
    "Camera not reachable": "Kamera nicht erreichbar",
    "Show in Recordings": "In den Aufnahmen zeigen",
    "What was recorded at that moment, by leolink or on the camera's card":
        "Was in diesem Moment aufgenommen wurde, von leolink oder auf der Karte der Kamera",
    "This recording is no longer there.": "Diese Aufnahme ist nicht mehr da.",
    "The camera cannot be reached": "Die Kamera ist nicht erreichbar",
    "Can be reached again": "Wieder erreichbar",
    "Can be reached again: %1": "Wieder erreichbar: %1",
    "Recor&dings…": "Aufna&hmen…",
    "Watch what leolink recorded, or what is on a camera's own SD card.":
        "Ansehen, was leolink aufgenommen hat oder was auf der SD-Karte einer Kamera liegt.",
    "Open": "Öffnen",
    "Saving": "Speichern",
    "Cancel": "Abbrechen",
    "This computer": "Dieser Computer",
    "The camera's SD card": "SD-Karte der Kamera",
    "Stored on": "Gespeichert auf",
    "Previous recording": "Vorige Aufnahme",
    "Back 10 seconds": "10 Sekunden zurück",
    "Forward 10 seconds": "10 Sekunden vor",
    "Next recording": "Nächste Aufnahme",
    "Previous event": "Voriges Ereignis",
    "Next event": "Nächstes Ereignis",
    "Speed": "Geschwindigkeit",
    "Clip begins here": "Ausschnitt beginnt hier",
    "Clip ends here": "Ausschnitt endet hier",
    "Save clip…": "Ausschnitt speichern…",
    "This computer has no recording of that moment, and the camera's card cannot be read: %1":
        "Dieser Computer hat keine Aufnahme von diesem Moment, und die Karte der Kamera lässt sich nicht lesen: %1",
    "There is no recording of that moment.": "Von diesem Moment gibt es keine Aufnahme.",
    "Has recordings": "Hat Aufnahmen",
    "Looking for recordings…": "Aufnahmen werden gesucht…",
    "Nothing was recorded on this day.": "An diesem Tag wurde nichts aufgenommen.",
    "Nothing was recorded after that.": "Danach wurde nichts aufgenommen.",
    "Loading…": "Wird geladen…",
    "This recording cannot be played: %1": "Diese Aufnahme lässt sich nicht abspielen: %1",
    "No later event on this day.": "Kein späteres Ereignis an diesem Tag.",
    "No earlier event on this day.": "Kein früheres Ereignis an diesem Tag.",
    "Pause": "Pause",
    "Saving…": "Wird gespeichert…",
    "Save clip": "Ausschnitt speichern",
    "Videos (*.mkv *.mp4)": "Videos (*.mkv *.mp4)",
    "Not saved: %1": "Nicht gespeichert: %1",
    "While the window is hidden or minimised": "Während das Fenster ausgeblendet oder minimiert ist",
    "Whenever leolink is not in front": "Immer wenn leolink nicht im Vordergrund ist",
    "At most one a minute for each camera, unless it recognises something new. A click shows the recording of that moment.":
        "Höchstens eine pro Minute und Kamera, außer sie erkennt etwas Neues. Ein Klick zeigt die Aufnahme dieses Moments.",
    "Notify when a camera cannot be reached, and when it is back":
        "Benachrichtigen, wenn eine Kamera nicht erreichbar ist und wenn sie wieder da ist",
    "Notification": "Benachrichtigung",
    "Its settings have changed meanwhile.": "Ihre Einstellungen haben sich inzwischen geändert.",
    "The camera was turned before it could be done.": "Die Kamera wurde vorher schon bewegt.",
    "It has no room for another position.": "Sie hat keinen Platz für eine weitere Position.",
    "No saved positions": "Keine gespeicherten Positionen",
    "Save this position…": "Diese Position speichern…",
    "Rename": "Umbenennen",
    "Go to the home position": "Zur Ausgangsposition fahren",
    "Make this the home position": "Als Ausgangsposition festlegen",
    "%1: this is the home position now.": "%1: Dies ist jetzt die Ausgangsposition.",
    "Go home by itself": "Von selbst zurückkehren",
    "After %1 min": "Nach %1 min",
    "After %1 s": "Nach %1 s",
    "%1: saved.": "%1: gespeichert.",
    "%1: not done. %2": "%1: nicht ausgeführt. %2",
    "Name:": "Name:",
    "Save this position": "Diese Position speichern",
    "%1: position “%2” saved.": "%1: Position „%2“ gespeichert.",
    "Rename position": "Position umbenennen",
    "Delete position": "Position löschen",
    "Delete the position “%1”?": "Die Position „%1“ löschen?",
    "%1: position “%2” deleted.": "%1: Position „%2“ gelöscht.",
    "Saved positions": "Gespeicherte Positionen",
    "Time of day": "Uhrzeit",
    # ── closing to the tray (A9) ──
    "Closing the window keeps leolink running in the tray, so cameras go on recording and events still reach you.":
        "Wenn Sie das Fenster schließen, läuft leolink im Systemabschnitt weiter: Die Kameras nehmen weiter auf, und Ereignisse erreichen Sie weiterhin.",
    "Its icon in the top bar or system tray brings the window back; Quit there ends leolink. To quit whenever the window closes, turn off “Closing the window hides it instead of quitting” in Settings.":
        "Das Symbol in der oberen Leiste oder im Systemabschnitt holt das Fenster zurück; „Beenden“ dort beendet leolink. Damit leolink beim Schließen des Fensters immer beendet wird, schalten Sie in den Einstellungen „Schließen blendet das Fenster aus, statt zu beenden“ aus.",
    "Keep running":
        "Weiterlaufen lassen",
    "Quit leolink":
        "leolink beenden",
    "Don't show this again":
        "Nicht mehr anzeigen",
    "Show the whole picture": "Ganzes Bild zeigen",
    "Configuration not readable": "Konfiguration nicht lesbar",
    "%1 could not be read. It was kept as %2, and leolink started without it.":
        "%1 konnte nicht gelesen werden. Die Datei wurde als %2 aufbewahrt, und leolink wurde ohne sie gestartet.",
    # ── diagnostics and logging ──
    "Diagnostics": "Diagnose",
    "&Diagnostics…": "&Diagnose…",
    "What leolink and the cameras have been doing — and a report to attach to a "
    "bug report.":
        "Was leolink und die Kameras getan haben — und ein Bericht zum Anhängen "
        "an eine Fehlermeldung.",
    "Errors only": "Nur Fehler",
    "Warnings and errors": "Warnungen und Fehler",
    "Normal activity": "Normaler Betrieb",
    "Everything": "Alles",
    "All areas": "Alle Bereiche",
    "Search…": "Suchen…",
    "Show": "Zeigen",
    "Detailed logging": "Ausführliche Protokollierung",
    "Records every request to the camera, every decoder decision and every "
    "reconnect. Leave it off for everyday use — switch it on when something is "
    "wrong, reproduce the problem, then send the report.":
        "Zeichnet jede Anfrage an die Kamera auf, jede Decoder-Entscheidung und "
        "jeden Neuaufbau. Im Alltag ausgelassen — bei einem Problem einschalten, "
        "den Fehler erneut auslösen, dann den Bericht schicken.",
    "Records every request to the camera, every decoder decision and every "
    "reconnect, in ~/.local/share/leolink/leolink.log.":
        "Zeichnet jede Anfrage an die Kamera auf, jede Decoder-Entscheidung und "
        "jeden Neuaufbau, in ~/.local/share/leolink/leolink.log.",
    "Errors and warnings are always recorded. Detailed logging adds the "
    "conversation with the camera — switch it on when something is wrong, "
    "reproduce it, then send the report from Help ▸ Diagnostics. Passwords and "
    "tokens are removed before anything is written.":
        "Fehler und Warnungen werden immer aufgezeichnet. Die ausführliche "
        "Protokollierung ergänzt den Dialog mit der Kamera — bei einem Problem "
        "einschalten, den Fehler erneut auslösen, dann unter Hilfe ▸ Diagnose "
        "den Bericht schicken. Passwörter und Sitzungsschlüssel werden vorher "
        "entfernt.",
    "Open diagnostics…": "Diagnose öffnen…",
    "Open diagnostics": "Diagnose öffnen",
    "Follow new lines": "Neuen Zeilen folgen",
    "Copy report": "Bericht kopieren",
    "System details and the log, ready to paste into a bug report.":
        "Systemangaben und Protokoll, fertig zum Einfügen in eine Fehlermeldung.",
    "Report copied.": "Bericht kopiert.",
    "Save report…": "Bericht speichern…",
    "Save report": "Bericht speichern",
    "Text files (*.txt)": "Textdateien (*.txt)",
    "Could not write %1.": "%1 ließ sich nicht schreiben.",
    "Open log folder": "Protokollordner öffnen",
    "Passwords, session tokens and internet addresses are removed before "
    "anything is written, so this can be shared as it is. Addresses inside your "
    "own network are kept — they are usually the first clue.":
        "Passwörter, Sitzungsschlüssel und Internetadressen werden vor dem "
        "Schreiben entfernt; der Bericht kann also so weitergegeben werden. "
        "Adressen aus dem eigenen Netz bleiben stehen — sie sind meist der erste "
        "Anhaltspunkt.",
    "%1 of %2 lines": "%1 von %2 Zeilen",
    "Report a problem": "Ein Problem melden",
    "<b>Attach a diagnostics report</b>": "<b>Diagnosebericht anhängen</b>",
    "It records what your machine is, what the cameras answered and where "
    "things went wrong — with passwords and addresses already removed. Without "
    "it, most reports cannot be followed up.\n\nIf the problem is one you can "
    "trigger, switch on detailed logging in the diagnostics window first, make "
    "it happen again, then copy the report.":
        "Er hält fest, was für ein Rechner das ist, was die Kameras geantwortet "
        "haben und wo es schiefging — Passwörter und Adressen sind bereits "
        "entfernt. Ohne ihn lassen sich die meisten Meldungen nicht "
        "weiterverfolgen.\n\nLässt sich das Problem gezielt auslösen, vorher im "
        "Diagnosefenster die ausführliche Protokollierung einschalten, den "
        "Fehler erneut herbeiführen und dann den Bericht kopieren.",
    "Go to the issue tracker": "Zur Fehlerverwaltung",

    # ── log categories ──
    "Application": "Anwendung",
    "Camera API": "Kamera-Schnittstelle",
    "ONVIF events": "ONVIF-Ereignisse",
    "Event actions": "Ereignisaktionen",
    "Baichuan": "Baichuan",
    "User interface": "Benutzeroberfläche",
    "Qt": "Qt",

    # ── Wi-Fi scan ──
    "strong": "stark",
    "good": "gut",
    "fair": "mittel",
    "weak": "schwach",
    "unknown": "unbekannt",
    "%1 — %2 (%3/4)": "%1 — %2 (%3/4)",
    "Signal as the camera hears it: %1 of 4":
        "Signal, wie die Kamera es empfängt: %1 von 4",
    "Encryption: %1": "Verschlüsselung: %1",
    "Some names were heard from several access points — that is a mesh. The "
    "camera joins the name, not a particular node; the mesh decides which one "
    "it talks to and hands it over as needed. To find the best spot, move the "
    "camera and watch “Wi-Fi signal” above: that is the link it actually has.":
        "Einige Namen kamen von mehreren Zugangspunkten — das ist ein "
        "Mesh-Netz. Die Kamera verbindet sich mit dem Namen, nicht mit einem "
        "bestimmten Knoten; welcher das ist, handeln Kamera und Mesh unter sich "
        "aus und wechseln bei Bedarf. Für den besten Platz die Kamera "
        "verschieben und oben „WLAN-Signal“ beobachten: das ist die Verbindung, "
        "die sie tatsächlich hat.",

    # ── capability probe ──
    "What this camera supports": "Was diese Kamera unterstützt",
    "Reolink firmware differs enormously between models, and the only reliable "
    "way to know what a camera can do is to ask it. If something is missing "
    "from leolink that your camera clearly has, this list in a bug report is "
    "what makes it possible to add.":
        "Die Reolink-Firmware unterscheidet sich stark zwischen den Modellen; "
        "zuverlässig lässt sich nur durch Nachfragen klären, was eine Kamera "
        "kann. Fehlt in leolink etwas, das die Kamera offensichtlich beherrscht, "
        "macht genau diese Liste in einer Fehlermeldung das Nachrüsten möglich.",
    "Ask the camera": "Kamera fragen",
    "Copy the list": "Liste kopieren",
    "Copied.": "Kopiert.",
    "<b>Supported (%1):</b> %2<br><br><b>Not supported (%3):</b> %4":
        "<b>Unterstützt (%1):</b> %2<br><br><b>Nicht unterstützt (%3):</b> %4",

    # ── privacy areas ──
    "Privacy": "Privatsphäre",
    "Privacy areas…": "Privatzonen…",
    "Parts of the view the camera blanks before anything leaves it.":
        "Bildbereiche, die die Kamera schwärzt, bevor irgendetwas sie verlässt.",
    "Blanked in the camera itself, so the covered part is missing from every "
    "viewer and every recording — a neighbour's window, or a desk that should "
    "not be on film.":
        "In der Kamera selbst geschwärzt: der abgedeckte Teil fehlt in jedem "
        "Betrachter und jeder Aufnahme — das Fenster der Nachbarn etwa, oder ein "
        "Schreibtisch, der nicht auf Video gehört.",
    "%1 — privacy areas": "%1 — Privatzonen",
    "Drag out the parts of the view the camera should blank. It blacks them out "
    "before anything leaves the device, so they are missing from the live "
    "picture, from recordings and from every other client — including the "
    "manufacturer's app.":
        "Die Bereiche aufziehen, die die Kamera schwärzen soll. Sie schwärzt sie, "
        "bevor etwas das Gerät verlässt — sie fehlen also im Livebild, in "
        "Aufnahmen und in jedem anderen Programm, auch in der App des "
        "Herstellers.",
    "Remove the last": "Letzte entfernen",
    "Remove all": "Alle entfernen",
    "No picture: %1 — the areas can still be drawn.":
        "Kein Bild: %1 — die Bereiche lassen sich trotzdem einzeichnen.",
    "%1 of %2 areas": "%1 von %2 Bereichen",
    "nothing blanked": "nichts geschwärzt",

    # ── detection area and schedules ──
    "Detection area…": "Erfassungsbereich…",
    "Which parts of the picture the camera watches. Everything outside the area "
    "is ignored — a road at the edge of view, a tree in the wind, a neighbour's "
    "door.":
        "Welche Bildteile die Kamera überwacht. Alles außerhalb wird ignoriert — "
        "eine Straße am Bildrand, ein Baum im Wind, die Tür der Nachbarn.",
    "%1 — the camera's detection area": "%1 — Erfassungsbereich der Kamera",
    "Drag over the picture to choose what the camera watches. Darkened areas "
    "are ignored. This is the camera's own grid, %1 by %2, so it is finer than "
    "leolink's own.":
        "Über das Bild ziehen, um festzulegen, was die Kamera überwacht. "
        "Abgedunkelte Bereiche werden ignoriert. Das ist das Raster der Kamera "
        "selbst, %1 mal %2, also feiner als das von leolink.",
    "When to watch…": "Wann überwachen…",
    "Hours of the week the camera raises motion events at all.":
        "Stunden der Woche, in denen die Kamera überhaupt Bewegungsereignisse "
        "meldet.",
    "%1 — when to watch": "%1 — wann überwachen",
    "Hours in which the camera raises motion events. Outside them it still "
    "sees, but says nothing.":
        "Stunden, in denen die Kamera Bewegungsereignisse meldet. Außerhalb "
        "sieht sie weiterhin, sagt aber nichts.",
    "When to record…": "Wann aufnehmen…",
    "Hours of the week the camera records to its card by itself.":
        "Stunden der Woche, in denen die Kamera von sich aus auf ihre Karte "
        "aufnimmt.",
    "%1 — when to record": "%1 — wann aufnehmen",
    "Hours in which the camera records to its own card. This needs a card "
    "fitted; recording to this computer is set under In leolink → Recording "
    "and works without one.":
        "Stunden, in denen die Kamera auf ihre eigene Karte aufnimmt. Dafür muss "
        "eine Karte eingesetzt sein; die Aufnahme auf diesen Rechner wird unter "
        "In leolink → Aufnahme eingestellt und kommt ohne Karte aus.",
    "Area, times and sensitivity": "Bereich, Zeiten und Empfindlichkeit",
    "To": "Bis",
    "Cameras allow a different sensitivity at different times of day, which is "
    "how you stop headlights at night triggering everything without going deaf "
    "during the day.":
        "Kameras erlauben je nach Tageszeit eine andere Empfindlichkeit — so "
        "lösen Scheinwerfer nachts nicht mehr alles aus, ohne dass die Kamera "
        "tagsüber blind wird.",

    # ── weekly schedule editor ──
    "All week": "Ganze Woche",
    "Never": "Nie",
    "Nights": "Nachts",
    "Working hours": "Arbeitszeit",
    "Weekends": "Wochenende",
    "22:00 to 06:00, every day.": "22:00 bis 06:00, täglich.",
    "08:00 to 17:00, Monday to Friday.": "08:00 bis 17:00, Montag bis Freitag.",
    "Nothing is selected — this will never run.":
        "Nichts ausgewählt — das läuft dann nie.",
    "Always on.": "Immer aktiv.",

    # ── mobile data ──
    "Mobile data": "Mobilfunk",
    "SIM card": "SIM-Karte",
    "PIN": "PIN",
    "Only needed if the card asks for one. Three wrong tries lock the card and "
    "it then needs a PUK, which only your operator has.":
        "Nur nötig, wenn die Karte danach fragt. Nach drei Fehlversuchen ist die "
        "Karte gesperrt und braucht eine PUK, die nur der Anbieter hat.",
    "Access point (APN)": "Zugangspunkt (APN)",
    "Authentication": "Anmeldeverfahren",
    "Use mobile data": "Mobilfunk verwenden",
    "Modem": "Modem",
    "Card": "Karte",
    "Type": "Art",
    "Signal": "Signal",
    "IMEI": "IMEI",
    "Card number": "Kartennummer",
    "Mobile connection": "Mobilfunkverbindung",
    "Data used": "Verbrauchtes Datenvolumen",
    "Monthly limit": "Monatsgrenze",
    "<b>Not tested on real hardware.</b> Nobody involved in leolink owns a "
    "camera with a modem, so this was written from the protocol alone. It "
    "cannot damage anything — a command the camera does not know is simply "
    "refused — but it may equally show nothing at all.\n\nIf your camera has a "
    "SIM, “What this camera supports” under Maintenance lists the commands its "
    "firmware actually has. That list, in a bug report, is what would let this "
    "be finished properly.":
        "<b>Nicht an echter Hardware getestet.</b> Niemand an leolink Beteiligter "
        "besitzt eine Kamera mit Modem; das hier entstand allein anhand des "
        "Protokolls. Kaputtgehen kann nichts — einen unbekannten Befehl weist "
        "die Kamera einfach ab — genauso gut kann aber gar nichts erscheinen."
        "\n\nHat Ihre Kamera eine SIM-Karte, listet „Was diese Kamera "
        "unterstützt“ unter Wartung die Befehle auf, die die Firmware "
        "tatsächlich kennt. Diese Liste in einer Fehlermeldung wäre das, was den "
        "Ausbau möglich macht.",

    # ── Baichuan transport ──
    "Baichuan (the camera's own protocol)":
        "Baichuan (das eigene Protokoll der Kamera)",
    "RTSP suits most cameras and is what to try first.\n\nHTTP-FLV needs only "
    "port 80, which helps where RTSP is blocked.\n\nBaichuan is what Reolink's "
    "own app speaks. It is the answer for cameras that keep RTSP switched off — "
    "battery models do — and it does not use the camera's small pool of web "
    "sessions. Video only: sound still comes over RTSP.":
        "RTSP passt zu den meisten Kameras und ist der erste Versuch."
        "\n\nHTTP-FLV braucht nur Port 80, was hilft, wo RTSP gesperrt ist."
        "\n\nBaichuan spricht Reolinks eigene App. Es ist die Antwort für "
        "Kameras, die RTSP abgeschaltet lassen — Akkumodelle tun das — und es "
        "belegt keine der wenigen Websitzungen der Kamera. Nur Video: der Ton "
        "kommt weiterhin über RTSP.",
    "unreachable since %1 · next try %2": "nicht erreichbar seit %1 · nächster Versuch %2",
    "connecting over Baichuan…": "verbinde über Baichuan…",
    "Cannot open a local port: %1": "Lokaler Port ließ sich nicht öffnen: %1",
    "Baichuan login failed: %1": "Baichuan-Anmeldung fehlgeschlagen: %1",
    "The camera refused to send video: %1":
        "Die Kamera verweigerte die Videoübertragung: %1",
    "The player did not connect.": "Der Player hat sich nicht verbunden.",
    "The camera stopped sending.": "Die Kamera sendet nicht mehr.",

    # ── talking back through the camera ──
    "custom stream": "eigener Stream",
    "Speak through the camera": "Über die Kamera sprechen",
    "Microphone": "Mikrofon",
    "Sound file…": "Tondatei…",
    "Microphone on: speaking through %1": "Mikrofon an: Sie sprechen über %1",
    "No sound from the microphone. Is one connected and chosen in the system's sound settings?":
        "Kein Ton vom Mikrofon. Ist eines angeschlossen und in den Klangeinstellungen des Systems ausgewählt?",
    "Stop speaking": "Sprechen beenden",
    "Play through %1": "Über %1 abspielen",
    "Sound files (*.wav *.mp3 *.ogg *.opus *.flac *.m4a);;All files (*)":
        "Audiodateien (*.wav *.mp3 *.ogg *.opus *.flac *.m4a);;Alle Dateien (*)",
    "Speaking through the camera…": "Sprechen über die Kamera…",
    "Finished.": "Fertig.",
    "Cannot reach the camera: %1": "Kamera nicht erreichbar: %1",
    "The camera did not answer on the RTSP port.":
        "Die Kamera antwortet auf dem RTSP-Port nicht.",
    "ffmpeg is needed to send sound and could not be started.":
        "Zum Senden von Ton wird ffmpeg gebraucht, es ließ sich nicht starten.",
    "The camera rejected the user name or password.":
        "Die Kamera hat Benutzername oder Passwort abgelehnt.",
    "The camera refused: %1": "Die Kamera hat abgelehnt: %1",
    "This camera does not offer a speaker.":
        "Diese Kamera bietet keinen Lautsprecher an.",

    # ── the microphone, which lives in the encoder settings ──
    "Sound": "Ton",
    "Send sound": "Ton übertragen",
    "The camera's microphone. With this off it still puts an audio track in the "
    "stream — an entirely silent one, which is much harder to recognise than no "
    "track at all.":
        "Das Mikrofon der Kamera. Ist das aus, legt sie trotzdem eine Tonspur in "
        "den Stream — eine völlig stumme, was sehr viel schwerer zu erkennen ist "
        "als gar keine Spur.",

    # ── what newer cameras can tell apart ──
    "What it recognises": "Was sie erkennt",
    "People": "Personen",
    "Vehicles": "Fahrzeuge",
    "Animals": "Tiere",
    "Faces": "Gesichter",
    "Any movement": "Jede Bewegung",
    "Continuous": "Durchgehend",
    "This camera keeps a separate week for each kind of event. Which one?":
        "Diese Kamera führt für jede Ereignisart eine eigene Woche. Welche?",
    "Push notifications": "Push-Benachrichtigungen",
    "Folder": "Ordner",
    "The camera is not answering requests just now. It does this when it has "
    "had too many at once; it recovers on its own after a moment.":
        "Die Kamera beantwortet gerade keine Anfragen. Das macht sie, wenn sie "
        "zu viele auf einmal bekommen hat; nach einem Moment geht es von selbst "
        "wieder.",

    # ── detection, plainly separated ──
    "Camera-side detection": "Erkennung in der Kamera",
    "Where it looks": "Wo sie hinschaut",
    "Choose the area…": "Bereich wählen…",
    "When it reports at all": "Wann sie überhaupt meldet",
    "Choose the hours…": "Stunden wählen…",
    "A week of hours: in the ones you tick, the camera reports motion; in the "
    "rest it stays quiet. Nothing to do with how sensitive it is — that is set "
    "below.":
        "Eine Woche in Stunden: in den angehakten meldet die Kamera Bewegung, "
        "in den übrigen schweigt sie. Hat nichts damit zu tun, wie empfindlich "
        "sie ist — das steht darunter.",
    "How readily it triggers": "Wie leicht sie anspricht",
    "Within a day the camera can be more or less easily triggered. This is how "
    "you stop headlights at night setting everything off without making it deaf "
    "by day. The camera fixes how many periods there are; their times and "
    "sensitivities are yours.":
        "Innerhalb eines Tages kann die Kamera leichter oder schwerer "
        "ansprechen. So lösen Scheinwerfer nachts nicht mehr alles aus, ohne "
        "dass sie tagsüber blind wird. Wie viele Abschnitte es gibt, gibt die "
        "Kamera vor; deren Zeiten und Empfindlichkeiten gehören Ihnen.",

    # ── siren and spotlight ──
    "Siren": "Sirene",
    "Sound on an alarm": "Bei Alarm auslösen",
    "Times": "Zeiten",
    "Spotlight": "Scheinwerfer",
    "On": "An",

    # ── zone tools ──
    "Draw": "Zeichnen",
    "Watch a rectangle": "Rechteck überwachen",
    "Ignore a rectangle": "Rechteck ignorieren",
    "Drag over single cells.": "Über einzelne Felder ziehen.",
    "Drag out a rectangle to watch. Shift and drag does the same without "
    "changing tool.":
        "Ein Rechteck aufziehen, das überwacht wird. Umschalt und ziehen macht "
        "dasselbe, ohne das Werkzeug zu wechseln.",
    "Drag out a rectangle to ignore. Ctrl and drag does the same without "
    "changing tool.":
        "Ein Rechteck aufziehen, das ignoriert wird. Strg und ziehen macht "
        "dasselbe, ohne das Werkzeug zu wechseln.",

    # ── discovery ──
    "  · already added": "  · schon eingetragen",

    # ── condition readout ──
    "Processor load %1 %": "Prozessorlast %1 %",
    "Encoder output %1 kbit/s": "Encoder-Datenrate %1 kbit/s",
    "Supported (%1):\n%2\n\nNot supported (%3):\n%4":
        "Unterstützt (%1):\n%2\n\nNicht unterstützt (%3):\n%4",

    # ── firmware and read-out failures ──
    "The camera asks Reolink, not this computer — so it needs a way out to the "
    "internet of its own.":
        "Die Kamera fragt bei Reolink an, nicht dieser Rechner — sie braucht "
        "also einen eigenen Weg ins Internet.",
    "Part of the camera did not answer. Depending on what was asked, that means "
    "no SD card is fitted, or the camera has no way out to the internet.":
        "Ein Teil der Kamera hat nicht geantwortet. Je nachdem, wonach gefragt "
        "wurde, heißt das: keine SD-Karte eingesetzt, oder die Kamera kommt "
        "nicht ins Internet.",

    # ── maintenance ──
    "Factory reset is not offered here. It clears the network settings too, and "
    "a camera that has forgotten its Wi-Fi has to be taken down and reached by "
    "cable — use the camera's own web interface if you really want that.":
        "Das Zurücksetzen auf Werkseinstellungen gibt es hier nicht. Es löscht "
        "auch die Netzwerkeinstellungen, und eine Kamera, die ihr WLAN vergessen "
        "hat, muss abgenommen und per Kabel erreicht werden — wer das wirklich "
        "will, nimmt die Weboberfläche der Kamera.",
    "The camera has no free sessions. It allows only a handful at once, shared "
    "with the phone app and its web page. Close those, or wait a minute for the "
    "old ones to lapse.":
        "Die Kamera hat keine freien Sitzungen. Sie erlaubt nur eine Handvoll "
        "gleichzeitig, geteilt mit der Handy-App und ihrer Webseite. Diese "
        "schließen oder eine Minute warten, bis die alten ablaufen.",

    # ── menus ──
    "&File": "&Datei",
    "&View": "&Ansicht",
    "&Help": "&Hilfe",
    "&Cameras…": "&Kameras…",
    "&Save snapshots…": "&Standbilder speichern…",
    "&Event log…": "&Ereignisprotokoll…",
    "Open &recordings folder": "&Aufnahmeordner öffnen",
    "&Quit": "&Beenden",
    "&Full screen": "&Vollbild",
    "Leave full screen": "Vollbild verlassen",
    "Show &menu bar": "&Menüleiste anzeigen",
    "Show &toolbar": "&Werkzeugleiste anzeigen",
    "Show status &bar": "&Statusleiste anzeigen",
    "Hide window &decoration": "Fenster&rahmen ausblenden",
    "&Online handbook": "&Online-Handbuch",
    "&Protocol notes": "&Protokollnotizen",
    "&Report a problem": "&Problem melden",
    "&About leolink": "Ü&ber leolink",
    "Main": "Haupt",

    # ── main window ──
    "Ready": "Bereit",
    "Grid view": "Gitteransicht",
    "No cameras configured": "Keine Kameras eingerichtet",
    "Nothing to capture": "Nichts aufzunehmen",
    "Save snapshots to": "Standbilder speichern unter",
    "Esc leaves full screen": "Esc verlässt das Vollbild",
    "Esc leaves full screen · double-click a camera to fill the screen":
        "Esc verlässt das Vollbild · Doppelklick auf eine Kamera füllt den "
        "Bildschirm",
    "Double-click for the grid · Esc leaves full screen":
        "Doppelklick für das Gitter · Esc verlässt das Vollbild",
    "Cannot save": "Speichern nicht möglich",
    "Settings could not be written to %1.":
        "Die Einstellungen konnten nicht nach %1 geschrieben werden.",
    "Cannot create %1": "%1 kann nicht angelegt werden",
    "Recording %1": "Nimmt auf: %1",
    "Saved %1": "Gespeichert: %1",
    "Motion at %1": "Bewegung bei %1",
    "Motion detected": "Bewegung erkannt",
    "Could not run the motion command for %1":
        "Der Bewegungsbefehl für %1 ließ sich nicht ausführen",
    "leolink is still running": "leolink läuft weiter",
    "Show window": "Fenster anzeigen",
    "Cameras…": "Kameras…",
    "Quit": "Beenden",
    "Welcome to leolink": "Willkommen bei leolink",
    "<b>No cameras are configured yet.</b>":
        "<b>Es ist noch keine Kamera eingerichtet.</b>",
    "Add a camera with its address, user name and password. leolink talks to "
    "the camera directly on your network — no cloud account is involved."
    "<p>The handbook covers what each option does.":
        "Legen Sie eine Kamera mit Adresse, Benutzername und Passwort an. "
        "leolink spricht direkt im eigenen Netz mit der Kamera — ohne "
        "Cloud-Konto.<p>Was die einzelnen Optionen tun, steht im Handbuch.",
    "Add camera…": "Kamera hinzufügen…",
    "Open handbook": "Handbuch öffnen",
    "About leolink": "Über leolink",
    "<b>%1</b>": "<b>%1</b>",
    "<h3>leolink %1</h3><p>A native Linux client for Reolink cameras.</p>"
    "<p>Speaks the camera's own protocols directly: HTTP API, RTSP and ONVIF "
    "on the local network, and Reolink's P2P service when you want to reach a "
    "camera from elsewhere.</p>"
    "<p><a href=\"%2\">Handbook</a> · "
    "<a href=\"https://github.com/tombueng/leolink\">Source</a></p>"
    "<p>Not affiliated with or endorsed by Reolink.</p>":
        "<h3>leolink %1</h3><p>Ein nativer Linux-Client für Reolink-Kameras.</p>"
        "<p>Spricht direkt die Protokolle der Kamera: HTTP-API, RTSP und ONVIF "
        "im lokalen Netz, und Reolinks P2P-Dienst, wenn eine Kamera von "
        "auswärts erreichbar sein soll.</p>"
        "<p><a href=\"%2\">Handbuch</a> · "
        "<a href=\"https://github.com/tombueng/leolink\">Quelltext</a></p>"
        "<p>Nicht mit Reolink verbunden und nicht von Reolink unterstützt.</p>",
    "No cameras configured yet.\n\nUse “Cameras…” to add one.":
        "Noch keine Kamera eingerichtet.\n\nÜber „Kameras…“ eine anlegen.",

    # ── tile ──
    "connecting…": "verbinde…",
    "main stream": "Hauptstream",
    "sub stream": "Substream",
    "no host configured": "keine Adresse eingetragen",
    "cannot open stream": "Stream lässt sich nicht öffnen",
    "libmpv unavailable": "libmpv nicht verfügbar",
    "player init failed": "Wiedergabe ließ sich nicht starten",
    "MOTION": "BEWEGUNG",
    "MIC ON": "MIKRO AN",
    "Mute this camera": "Diese Kamera stummschalten",
    "Unmute this camera": "Stummschaltung aufheben",
    "Volume": "Lautstärke",
    "Camera settings": "Kameraeinstellungen",

    # ── settings: general ──
    "Settings": "Einstellungen",
    "Cameras": "Kameras",
    "Layout": "Anordnung",
    "Events": "Ereignisse",
    "Window": "Fenster",
    "Add": "Hinzufügen",
    "Remove": "Entfernen",
    "Remove camera": "Kamera entfernen",
    "Remove “%1” from the list?": "„%1“ aus der Liste entfernen?",
    "New camera": "Neue Kamera",
    "Name": "Name",
    "Host": "Adresse",
    "User": "Benutzer",
    "Password": "Passwort",
    "Password command": "Passwortbefehl",
    "UID": "UID",
    "Stream": "Stream",
    "Transport": "Übertragung",
    "192.168.1.10 or camera.lan": "192.168.1.10 oder kamera.lan",
    "optional, for P2P access": "optional, für P2P-Zugriff",
    "optional: pass show reolink/hall": "optional: pass show reolink/flur",
    "If set, this command runs and its output is used as the password. Keeps "
    "the secret out of the configuration file.":
        "Ist das gesetzt, wird dieser Befehl ausgeführt und seine Ausgabe als "
        "Passwort verwendet. So steht das Geheimnis nicht in der "
        "Konfigurationsdatei.",
    "Sub stream (low bandwidth)": "Substream (wenig Bandbreite)",
    "Main stream (full resolution)": "Hauptstream (volle Auflösung)",
    "RTSP": "RTSP",
    "HTTP-FLV (lower latency)": "HTTP-FLV (geringere Latenz)",
    "Use HTTPS for the control API": "HTTPS für die Steuer-API verwenden",
    "Show this camera": "Diese Kamera anzeigen",
    "Test connection": "Verbindung testen",
    "Contacting %1…": "Kontaktiere %1…",
    "Enter a host first.": "Bitte zuerst eine Adresse eintragen.",
    "Incomplete camera": "Unvollständige Kamera",
    "“%1” has no host address.": "„%1“ hat keine Adresse.",
    "%1 — firmware %2, %3 channel(s)": "%1 — Firmware %2, %3 Kanäle",

    # ── settings: discovery ──
    "Scan network…": "Netzwerk durchsuchen…",
    "Ask the network which ONVIF cameras are present. This sends one multicast "
    "probe; devices that stay quiet are never contacted.":
        "Fragt im Netz nach vorhandenen ONVIF-Kameras. Dabei geht eine einzige "
        "Multicast-Anfrage hinaus; Geräte, die schweigen, werden nicht "
        "kontaktiert.",
    "Looking for cameras…": "Suche Kameras…",
    "Stop": "Abbrechen",
    "Cameras found": "Kameras gefunden",
    "Add which one?": "Welche hinzufügen?",
    "No cameras found": "Keine Kameras gefunden",
    "No ONVIF device answered.\n\nCameras only reply if ONVIF is switched on, "
    "and the probe does not cross routers or most VPNs. You can still add a "
    "camera by typing its address.":
        "Kein ONVIF-Gerät hat geantwortet.\n\nKameras antworten nur, wenn "
        "ONVIF eingeschaltet ist; die Anfrage überquert weder Router noch die "
        "meisten VPNs. Sie können die Kamera weiterhin von Hand über ihre "
        "Adresse eintragen.",
    "unnamed device": "unbenanntes Gerät",
    " (Reolink)": " (Reolink)",
    "Cannot open a UDP socket for discovery.":
        "Für die Suche ließ sich kein UDP-Socket öffnen.",

    # ── settings: layout ──
    "Grid size": "Gittergröße",
    "Columns": "Spalten",
    "Rows": "Zeilen",
    "Column": "Spalte",
    "Row": "Zeile",
    "Row span": "Zeilen überspannen",
    "Column span": "Spalten überspannen",
    "automatic": "automatisch",
    "Position of the selected camera": "Position der gewählten Kamera",
    "Leave row and column on “automatic” to let cameras fill the grid in "
    "order. Spans let one camera cover several cells.":
        "Bleiben Zeile und Spalte auf „automatisch“, füllen die Kameras das "
        "Gitter der Reihe nach. Über die Überspannung belegt eine Kamera "
        "mehrere Felder.",

    # ── settings: events ──
    "Watch cameras for motion (ONVIF push)":
        "Kameras auf Bewegung überwachen (ONVIF-Push)",
    "The camera reports motion when it happens, rather than leolink asking "
    "once a second.":
        "Die Kamera meldet Bewegung, sobald sie auftritt — leolink muss nicht "
        "im Sekundentakt nachfragen.",
    "Run command": "Befehl ausführen",
    "notify-send \"Motion at %n\"": "notify-send \"Bewegung bei %n\"",
    "Runs when this camera reports motion.\n"
    "%n camera name · %h host · %t timestamp · %f recording file":
        "Wird ausgeführt, wenn diese Kamera Bewegung meldet.\n"
        "%n Kameraname · %h Adresse · %t Zeitstempel · %f Aufnahmedatei",
    "Record while motion lasts": "Während der Bewegung aufnehmen",
    "Records on this computer from the live stream, so it works even when the "
    "camera has no SD card fitted.":
        "Nimmt auf diesem Rechner aus dem Livestream auf — funktioniert also "
        "auch ohne SD-Karte in der Kamera.",
    "Keep recording after": "Nachlauf der Aufnahme",
    " s": " s",
    "Selected camera": "Gewählte Kamera",
    "All cameras": "Alle Kameras",
    "Recordings folder": "Aufnahmeordner",
    "Browse…": "Durchsuchen…",
    "Recordings are written as Matroska without re-encoding: the picture keeps "
    "the camera's original quality and the CPU stays nearly idle.":
        "Aufnahmen werden als Matroska ohne Neukodierung geschrieben: das Bild "
        "behält die Originalqualität der Kamera, und der Prozessor bleibt "
        "nahezu unbelastet.",

    # ── settings: window ──
    "Appearance": "Darstellung",
    "Show menu bar": "Menüleiste anzeigen",
    "Show toolbar": "Werkzeugleiste anzeigen",
    "Show status bar": "Statusleiste anzeigen",
    "Hide window decoration": "Fensterrahmen ausblenden",
    "Ctrl+M toggles this at any time.": "Strg+M schaltet das jederzeit um.",
    "For wall displays. Ctrl+Shift+D toggles it.":
        "Für Wanddisplays. Strg+Umschalt+D schaltet um.",
    "Notification area": "Systemabschnitt",
    "Show an icon in the notification area":
        "Symbol im Systemabschnitt anzeigen",
    "Closing the window hides it instead of quitting":
        "Schließen blendet das Fenster aus, statt zu beenden",
    "Minimising hides the window to the tray":
        "Minimieren blendet das Fenster in den Systemabschnitt aus",
    "On motion": "Bei Bewegung",
    "Bring the window up when motion is detected":
        "Fenster bei erkannter Bewegung hervorholen",
    "Come back as": "Zurückkommen als",
    "Previous size": "Vorherige Größe",
    "Full screen": "Vollbild",
    "Language": "Sprache",
    "System language": "Systemsprache",
    "Takes effect after restarting leolink.":
        "Wird nach einem Neustart von leolink wirksam.",
    "Menu bar hidden": "Menüleiste ausgeblendet",
    "With both the menu bar and the toolbar hidden, press Ctrl+M to bring the "
    "menu back.":
        "Sind Menü- und Werkzeugleiste beide ausgeblendet, holt Strg+M das "
        "Menü zurück.",

    # ── event log ──
    "Event log": "Ereignisprotokoll",
    "Camera:": "Kamera:",
    "Show:": "Anzeigen:",
    "All events": "Alle Ereignisse",
    "With recording": "Mit Aufnahme",
    "Refresh": "Aktualisieren",
    "When": "Wann",
    "Camera": "Kamera",
    "Event": "Ereignis",
    "Media": "Medien",
    "video": "Video",
    "image": "Bild",
    " + image": " + Bild",
    "no preview": "keine Vorschau",
    "recording only": "nur Aufnahme",
    "no events recorded yet": "noch keine Ereignisse aufgezeichnet",
    "Recording: %1%2": "Aufnahme: %1%2",
    " (file missing)": " (Datei fehlt)",
    "Image: %1": "Bild: %1",
    "Open recording": "Aufnahme öffnen",
    "Open image": "Bild öffnen",
    "Nothing to open": "Nichts zu öffnen",
    "The file for this event is no longer there.":
        "Die Datei zu diesem Ereignis ist nicht mehr vorhanden.",
    "Clear log…": "Protokoll leeren…",
    "Clear event log": "Ereignisprotokoll leeren",
    "Delete the whole event history?\n\nRecorded videos and images stay on "
    "disk — only the log is cleared.":
        "Den gesamten Ereignisverlauf löschen?\n\nAufgezeichnete Videos und "
        "Bilder bleiben erhalten — nur das Protokoll wird geleert.",

    # ── event actions ──
    "Command": "Befehl",
    "could not be started": "ließ sich nicht starten",
    "Webhook": "Webhook",
    "invalid URL": "ungültige Adresse",
    "Webhook → %1": "Webhook → %1",
    "%1 failed: %2": "%1 fehlgeschlagen: %2",
    "Event log…": "Ereignisprotokoll…",
    "MQTT broker or topic not set.":
        "MQTT-Broker oder Topic nicht gesetzt.",
    "MQTT broker did not respond.": "Der MQTT-Broker hat nicht geantwortet.",
    "MQTT: %1": "MQTT: %1",
    "MQTT: unexpected reply from the broker.":
        "MQTT: unerwartete Antwort des Brokers.",
    "MQTT refused the connection: %1":
        "MQTT hat die Verbindung abgelehnt: %1",

    # ── decoding ──
    "Video": "Video",
    "Decoding": "Dekodierung",
    "Hardware, fastest": "Hardware, am schnellsten",
    "Hardware, with frame copy": "Hardware, mit Bildkopie",
    "Software only": "Nur Software",
    "Hardware decoding keeps the processor free and is the right choice for "
    "main-stream resolutions.\n\n"
    "If the picture shows green blocks or stalls, pick “with frame copy”: it "
    "still decodes on the GPU but copies each frame to main memory, which some "
    "drivers need when the video sits inside another window.":
        "Hardware-Dekodierung hält den Prozessor frei und ist bei "
        "Hauptstream-Auflösungen die richtige Wahl.\n\n"
        "Zeigt das Bild grüne Flächen oder stockt es, wählen Sie „mit "
        "Bildkopie“: dekodiert weiterhin auf der GPU, kopiert aber jedes Bild "
        "in den Hauptspeicher — das brauchen manche Treiber, wenn das Video in "
        "einem anderen Fenster eingebettet ist.",
    "Favour low latency over smoothness":
        "Niedrige Latenz wichtiger als flüssige Wiedergabe",
    "Keeps buffering to a minimum. Turn this off if a high-bitrate stream "
    "stutters over a busy network.":
        "Hält die Pufferung minimal. Bei ruckelnden Streams mit hoher Bitrate "
        "in einem ausgelasteten Netz besser abschalten.",

    # ── frameless hint ──
    "Drag the strip under a camera to move the window. Ctrl+Shift+D brings the "
    "frame back, Ctrl+M the menu.":
        "Zum Verschieben die Leiste unter einer Kamera ziehen. Strg+Umschalt+D "
        "holt den Rahmen zurück, Strg+M das Menü.",

    # ── camera settings dialog ──
    "%1 — camera settings": "%1 — Kameraeinstellungen",
    "Reading settings from %1…": "Lese Einstellungen von %1…",
    "Apply to camera": "Auf Kamera anwenden",
    "Main stream": "Hauptstream",
    "Sub stream": "Substream",
    "Resolution": "Auflösung",
    "Frame rate": "Bildrate",
    "Bit rate (kbit/s)": "Bitrate (kbit/s)",
    "H.264 profile": "H.264-Profil",
    "Higher means better picture and more network traffic. The camera only "
    "offers the rates it can actually sustain.":
        "Höher heißt besseres Bild und mehr Netzlast. Die Kamera bietet nur "
        "die Raten an, die sie auch halten kann.",
    "These change the camera itself, so every client sees the result. The "
    "choices come from the camera and differ per model.":
        "Das verändert die Kamera selbst — jeder Client sieht das Ergebnis. "
        "Die Auswahl kommt von der Kamera und unterscheidet sich je Modell.",
    "Picture": "Bild",
    "Brightness": "Helligkeit",
    "Contrast": "Kontrast",
    "Saturation": "Sättigung",
    "Sharpness": "Schärfe",
    "Hue": "Farbton",
    "Ready.": "Bereit.",
    "Writing to the camera…": "Schreibe auf die Kamera…",
    "Nothing to write.": "Nichts zu schreiben.",
    "Saved. Changing the encoder restarts the stream, so the picture may drop "
    "out for a moment.":
        "Gespeichert. Eine Encoder-Änderung startet den Stream neu, das Bild "
        "kann daher kurz aussetzen.",

    # ── recording ──
    "&Record all cameras": "Alle Kameras &aufnehmen",
    "Record this camera": "Diese Kamera aufnehmen",
    "Watch this camera's recordings": "Aufnahmen dieser Kamera ansehen",
    "Recordings…": "Aufnahmen…",
    "Nothing was recorded this month or last, on this computer or on the camera's card.": "In diesem und im letzten Monat wurde nichts aufgenommen, weder auf diesem Computer noch auf der Karte der Kamera.",
    "This computer has no recording of this camera, and the camera's card cannot be read: %1": "Auf diesem Computer gibt es keine Aufnahme dieser Kamera, und die Karte der Kamera kann nicht gelesen werden: %1",
    "Stop recording": "Aufnahme beenden",
    "Recording all cameras": "Nehme alle Kameras auf",
    "Recording stopped": "Aufnahme beendet",
    "Recording started": "Aufnahme gestartet",
    "Could not start recording %1":
        "Aufnahme von %1 ließ sich nicht starten",

    # ── recorder ──
    "%1: %2": "%1: %2",
    "ffmpeg is not installed, so recording is unavailable.":
        "ffmpeg ist nicht installiert, Aufnahmen sind daher nicht möglich.",
    "No stream address for %1.": "Keine Stream-Adresse für %1.",
    "Recording failed: %1": "Aufnahme fehlgeschlagen: %1",
    "Recording produced no data (ffmpeg exit %1).":
        "Die Aufnahme enthält keine Daten (ffmpeg-Rückgabewert %1).",
    "Could not start ffmpeg.": "ffmpeg ließ sich nicht starten.",

    # ── custom source ──
    "Custom URL": "Eigene Adresse",
    "Any address libmpv can open. Use this for cameras from other makers, an "
    "NVR stream, or a local file.":
        "Jede Adresse, die libmpv öffnen kann — für Kameras anderer Hersteller, "
        "einen NVR-Stream oder eine lokale Datei.",

    # ── detectors ──
    "ffmpeg is not installed, so motion detection is unavailable.":
        "ffmpeg ist nicht installiert, Bewegungserkennung daher nicht möglich.",
    "ffmpeg is not installed, so sound detection is unavailable.":
        "ffmpeg ist nicht installiert, Geräuscherkennung daher nicht möglich.",
    "Motion detection stopped: %1": "Bewegungserkennung beendet: %1",
    "Sound detection stopped: %1": "Geräuscherkennung beendet: %1",
    "Could not start ffmpeg for motion detection.":
        "ffmpeg für die Bewegungserkennung ließ sich nicht starten.",
    "Could not start ffmpeg for sound detection.":
        "ffmpeg für die Geräuscherkennung ließ sich nicht starten.",
    "Sound detected": "Geräusch erkannt",
    "%1 at %2": "%1 bei %2",
    "Detection": "Erkennung",
    "Motion comes from": "Bewegung meldet",
    'The camera reports it (ONVIF or Baichuan)': "Die Kamera selbst (ONVIF / Baichuan)",
    "leolink watches the picture": "leolink beobachtet das Bild",
    "Either of the two": "Beides",
    "Do not watch": "Nicht überwachen",
    "Cameras that report motion themselves cost nothing to watch.\n\n"
    "Analysing the picture here works with any camera, including ones that "
    "report nothing, but opens a second connection to the sub stream for each.":
        "Kameras, die Bewegung selbst melden, kosten nichts.\n\n"
        "Die Bildanalyse hier funktioniert mit jeder Kamera, auch mit solchen, "
        "die nichts melden — öffnet aber je Kamera eine zweite Verbindung zum "
        "Substream.",
    "Motion zones…": "Bewegungszonen…",
    "Choose which parts of the picture are watched. Only applies when leolink "
    "analyses the picture itself.":
        "Legt fest, welche Bildbereiche überwacht werden. Gilt nur, wenn "
        "leolink das Bild selbst analysiert.",
    "Sensitivity": "Empfindlichkeit",
    "How much a spot in the picture must change to count. Higher notices more, "
    "including shadows and rain.":
        "Wie stark sich eine Bildstelle ändern muss, damit sie zählt. Höher "
        "erkennt mehr — auch Schatten und Regen.",
    "Minimum area": "Mindestfläche",
    " ‰": " ‰",
    "How much of the watched area must change before it counts as motion. 20‰ "
    "is two percent of the picture — roughly a person at middle distance.":
        "Wie viel der überwachten Fläche sich ändern muss, damit es als "
        "Bewegung gilt. 20 ‰ sind zwei Prozent des Bildes — etwa eine Person "
        "auf mittlerer Entfernung.",
    "Raise an event on sound": "Bei Geräuschen ein Ereignis auslösen",
    "Needs a camera with a microphone. Opens another connection to the sub "
    "stream.":
        "Setzt ein Mikrofon in der Kamera voraus. Öffnet eine weitere "
        "Verbindung zum Substream.",
    "Sound above": "Geräusch lauter als",
    " dB": " dB",
    "-60 dB is close to silence, -20 dB a raised voice nearby.":
        "-60 dB ist nahezu still, -20 dB eine erhobene Stimme in der Nähe.",
    "Hold for": "Nachhalten",
    "Keeps the event up after the noise stops, so one bark is not reported "
    "four times.":
        "Hält das Ereignis nach dem Geräusch noch aufrecht, damit ein Bellen "
        "nicht viermal gemeldet wird.",

    # ── zone editor ──
    "%1 — motion zones": "%1 — Bewegungszonen",
    "no picture available": "kein Bild verfügbar",
    "Drag over the picture to choose what is watched. Darkened areas are "
    "ignored — useful for a road at the edge of view, a tree that moves in the "
    "wind, or a neighbour's doorway.":
        "Über das Bild ziehen, um den überwachten Bereich festzulegen. "
        "Abgedunkelte Flächen werden ignoriert — praktisch für eine Straße am "
        "Bildrand, einen Baum im Wind oder die Haustür des Nachbarn.",
    "Watch all": "Alles überwachen",
    "Ignore all": "Alles ignorieren",
    "Invert": "Umkehren",
    "Fetching a picture from %1…": "Hole ein Bild von %1…",
    "No picture: %1 — the zones can still be set.":
        "Kein Bild: %1 — die Zonen lassen sich trotzdem festlegen.",

    # ── recordings on the camera ──
    "From": "Von",
    "Main stream": "Hauptstream",
    "Sub stream": "Substream",
    "Start": "Beginn",
    "Length": "Dauer",
    "Size": "Größe",
    "Play": "Abspielen",
    "Download…": "Herunterladen…",
    "Save recording": "Aufnahme speichern",
    "Cannot write to %1.": "Nach %1 lässt sich nicht schreiben.",
    "Saved to %1": "Gespeichert unter %1",

    # ── maintenance ──
    "Maintenance": "Wartung",
    "Restart": "Neustart",
    "Restart the camera": "Kamera neu starten",
    "The camera goes off the network for a minute or so and comes back on its "
    "own. Recordings on its SD card are not affected, and settings are kept.\n\n"
    "Worth trying when a camera has stopped answering, is refusing new "
    "connections, or has drifted out of step after a firmware update.":
        "Die Kamera ist etwa eine Minute lang nicht erreichbar und meldet sich "
        "danach von selbst zurück. Aufnahmen auf der SD-Karte und Einstellungen "
        "bleiben erhalten.\n\n"
        "Einen Versuch wert, wenn eine Kamera nicht mehr antwortet, keine neuen "
        "Verbindungen annimmt oder sich nach einem Firmware-Update seltsam "
        "verhält.",
    "<b>Restart %1?</b>": "<b>%1 neu starten?</b>",
    "The picture will be gone for about a minute. Anything being recorded right "
    "now will stop.":
        "Das Bild ist etwa eine Minute lang weg. Eine gerade laufende Aufnahme "
        "wird beendet.",
    "Asking %1 to restart…": "Fordere Neustart von %1 an…",
    "Restarting. The camera will be back in about a minute.":
        "Startet neu. Die Kamera ist in etwa einer Minute wieder da.",
    "Factory reset and formatting the SD card are not offered here. Both are "
    "irreversible and are better done in the camera's own web interface, where "
    "the warnings are the manufacturer's.":
        "Werksreset und das Formatieren der SD-Karte gibt es hier bewusst "
        "nicht. Beides ist unumkehrbar und gehört in die Weboberfläche der "
        "Kamera, wo die Warnungen vom Hersteller stammen.",

    # ── network tab and signal ──
    "Network": "Netzwerk",
    "Connection": "Verbindung",
    "Reading…": "Lese…",
    "Wi-Fi signal": "WLAN-Signal",
    "Wi-Fi signal unknown": "WLAN-Signal unbekannt",
    "Wi-Fi signal %1 of %2": "WLAN-Signal %1 von %2",
    "Link": "Anbindung",
    "Address": "Adresse",
    "Netmask": "Netzmaske",
    "Gateway": "Gateway",
    "MAC": "MAC",
    "DNS": "DNS",
    "Network name": "Netzwerkname",
    "Ports": "Ports",
    "The camera reported nothing.": "Die Kamera hat nichts gemeldet.",
    "Shown for reference. Addresses, Wi-Fi credentials and ports are changed "
    "in the camera's own web interface — a mistake here would put the camera "
    "out of reach.":
        "Nur zur Information. Adressen, WLAN-Zugangsdaten und Ports werden in "
        "der Weboberfläche der Kamera geändert — ein Fehler hier würde die "
        "Kamera unerreichbar machen.",

    # ── decoding, reworded ──
    "Hardware, with frame copy (recommended)":
        "Hardware, mit Bildkopie (empfohlen)",
    "Hardware, zero copy (fastest)": "Hardware, ohne Kopie (am schnellsten)",
    "All three decode on the graphics card where it can.\n\n"
    "“With frame copy” hands each frame through main memory. It is a few "
    "percent slower and it is the default, because the zero-copy path produces "
    "green blocks or a frozen picture on several drivers when the video sits "
    "inside another window.\n\n"
    "Try “zero copy” if you want the last few percent; go back if the picture "
    "breaks up.":
        "Alle drei dekodieren auf der Grafikkarte, soweit möglich.\n\n"
        "„Mit Bildkopie“ reicht jedes Bild durch den Hauptspeicher. Das ist "
        "wenige Prozent langsamer und die Vorgabe, weil der Weg ohne Kopie auf "
        "mehreren Treibern grüne Flächen oder ein stehendes Bild erzeugt, wenn "
        "das Video in einem anderen Fenster eingebettet ist.\n\n"
        "„Ohne Kopie“ holt die letzten Prozent heraus; bei Bildfehlern wieder "
        "zurückstellen.",

    # ── camera sections (generated forms) ──
    "This camera does not offer these settings.":
        "Diese Kamera bietet diese Einstellungen nicht.",
    "Exposure and orientation": "Belichtung und Ausrichtung",
    "Day / night": "Tag / Nacht",
    "Automatic": "Automatisch",
    "Always colour": "Immer Farbe",
    "Always black and white": "Immer Schwarzweiß",
    "“Auto” switches to infrared as the light goes. Forcing colour at night "
    "gives a picture too dark to use; forcing black and white by day loses "
    "colour for nothing.":
        "„Automatisch“ schaltet bei nachlassendem Licht auf Infrarot um. "
        "Erzwungene Farbe nachts ergibt ein zu dunkles Bild; erzwungenes "
        "Schwarzweiß tagsüber verschenkt die Farbe ohne Gegenwert.",
    "Anti-flicker": "Flimmerfilter",
    "Match your mains frequency — 50 Hz in Europe — or indoor lighting will "
    "beat against the shutter and the picture will pulse.":
        "Auf die Netzfrequenz stellen — in Europa 50 Hz — sonst schwebt "
        "Kunstlicht gegen den Verschluss und das Bild pulsiert.",
    "Exposure": "Belichtung",
    "Mirror": "Spiegeln",
    "Flip": "Kippen",
    "For a camera mounted upside down.": "Für über Kopf montierte Kameras.",
    "Backlight compensation": "Gegenlichtausgleich",
    "Helps when the subject stands against a bright window or sky.":
        "Hilft, wenn das Motiv vor einem hellen Fenster oder Himmel steht.",
    "Noise reduction": "Rauschunterdrückung",
    "Cleans up a dark picture, at the cost of smearing anything that moves.":
        "Beruhigt ein dunkles Bild, verschmiert dafür alles, was sich bewegt.",
    "Rotation": "Drehung",
    "Dynamic contrast": "Dynamischer Kontrast",
    "Infrared illumination": "Infrarotbeleuchtung",
    "Infrared lamps": "Infrarotlampen",
    "Always on": "Immer an",
    "Always off": "Immer aus",
    "“Auto” turns them on when it gets dark. Switch them off if the camera "
    "looks through glass — the reflection blinds it.":
        "„Automatisch“ schaltet sie bei Dunkelheit ein. Bei Blick durch eine "
        "Scheibe abschalten — die Reflexion blendet die Kamera.",

    # ── overlay ──
    "Overlay": "Einblendung",
    "On-screen text": "Text im Bild",
    "Background": "Hintergrund",
    "Draws a box behind the text so it stays readable over a bright scene.":
        "Legt einen Kasten hinter den Text, damit er auch vor hellem "
        "Hintergrund lesbar bleibt.",
    "Watermark": "Wasserzeichen",
    "Embeds a mark in the recording itself.":
        "Bettet eine Markierung in die Aufnahme selbst ein.",
    "The camera burns this into the picture, so it appears in every recording "
    "and every client — not only here.":
        "Die Kamera brennt das ins Bild — es erscheint in jeder Aufnahme und "
        "in jedem Client, nicht nur hier.",

    # ── detection in the camera ──
    "Motion detection in the camera": "Bewegungserkennung in der Kamera",
    "Switched on": "Eingeschaltet",
    "Higher notices more, including shadows and headlights.":
        "Höher erkennt mehr — auch Schatten und Scheinwerfer.",
    "This is the camera's own detection, the one it reports over ONVIF or "
    "Baichuan. leolink's own analysis of the picture is set separately, "
    "under In leolink → Detection by leolink.":
        "Das ist die Erkennung der Kamera selbst, die sie über ONVIF / Baichuan "
        "meldet. leolinks eigene Bildanalyse wird getrennt eingestellt, unter In "
        "leolink → Erkennung durch leolink.",

    # ── recording on the camera ──
    "Recording": "Aufnahme",
    "Recording to the camera's card": "Aufnahme auf die Karte der Kamera",
    "Overwrite when full": "Bei vollem Speicher überschreiben",
    "Off means recording simply stops once the card fills up.":
        "Aus bedeutet, dass die Aufnahme bei voller Karte einfach endet.",
    "Record before the event": "Vorlauf aufzeichnen",
    "Keeps the seconds leading up to a trigger, which is usually the "
    "interesting part.":
        "Behält die Sekunden vor dem Auslöser — meist der interessante Teil.",
    "Keep recording after": "Nachlauf aufzeichnen",
    "File length": "Dateilänge",
    "These govern what the camera writes to its own SD card. Recording to "
    "this computer is set under In leolink → Recording and needs no card.":
        "Das steuert, was die Kamera auf ihre eigene SD-Karte schreibt. Die "
        "Aufnahme auf diesen Rechner wird unter In leolink → Aufnahme "
        "eingestellt und braucht keine Karte.",

    # ── alerts from the camera ──
    "Alerts": "Benachrichtigungen",
    "E-mail": "E-Mail",
    "FTP": "FTP",
    "FTP upload": "FTP-Upload",
    "Push notification": "Push-Nachricht",
    "Server": "Server",
    "Port": "Port",
    "Send to": "Senden an",
    "Encrypted": "Verschlüsselt",
    "Not more often than": "Höchstens alle",
    "Attach": "Anhang",
    "Directory": "Verzeichnis",
    "Mode": "Modus",
    "Schedule": "Zeitplan",
    "Sent by the camera itself, so they keep working when this computer is "
    "switched off. leolink's own reactions — commands, webhooks, MQTT — are "
    "under In leolink → Reactions.":
        "Verschickt die Kamera selbst, sie funktionieren also auch bei "
        "ausgeschaltetem Rechner. leolinks eigene Reaktionen — Befehle, "
        "Webhooks, MQTT — stehen unter In leolink → Reaktionen.",

    # ── time ──
    "Time": "Zeit",
    "Time server": "Zeitserver",
    "Synchronise the clock": "Uhr abgleichen",
    "Every": "Alle",
    "Scheduled restart": "Geplanter Neustart",
    "Restart regularly": "Regelmäßig neu starten",
    "Some cameras become unreliable after weeks of uptime; a weekly restart is "
    "a cheap cure.":
        "Manche Kameras werden nach Wochen Laufzeit unzuverlässig; ein "
        "wöchentlicher Neustart ist ein billiges Gegenmittel.",
    "Day": "Tag",
    "Hour": "Stunde",
    "Minute": "Minute",
    "A camera with the wrong clock stamps its recordings wrongly, which is "
    "worth more than it sounds when you need to find one.":
        "Eine Kamera mit falscher Uhr stempelt ihre Aufnahmen falsch — das "
        "wiegt schwerer, als es klingt, wenn man eine davon sucht.",

    # ── wifi setup ──
    "Wi-Fi": "WLAN",
    "Network": "Netzwerk",
    "Scan": "Suchen",
    "Join network": "Netzwerk beitreten",
    "scanning…": "suche…",
    "The camera is scanning for networks…": "Die Kamera sucht nach Netzwerken…",
    "The camera scans, not this computer — what it can reach is what counts. "
    "The password is tried before it is saved, so a typo is refused rather "
    "than leaving the camera on no network at all.":
        "Es sucht die Kamera, nicht dieser Rechner — entscheidend ist, was sie "
        "erreicht. Das Passwort wird vor dem Speichern geprüft; ein Tippfehler "
        "wird also abgewiesen, statt die Kamera ohne Netz zurückzulassen.",
    "Change the camera's network": "Netzwerk der Kamera wechseln",
    "<b>Move %1 to “%2”?</b>": "<b>%1 in „%2“ umziehen?</b>",
    "The camera tests the password first and refuses if it is wrong, so this "
    "is safer than it sounds.\n\n"
    "It will still disappear for a minute while it reconnects, and if the new "
    "network hands out a different address you will have to update it here "
    "afterwards.":
        "Die Kamera prüft das Passwort vorab und lehnt ein falsches ab — das "
        "ist also ungefährlicher, als es klingt.\n\n"
        "Sie verschwindet trotzdem für eine Minute, und wenn das neue Netz "
        "eine andere Adresse vergibt, muss sie hier nachgetragen werden.",
    "Join": "Beitreten",
    "Testing the password on the camera…": "Prüfe das Passwort auf der Kamera…",
    "Saved. The camera is reconnecting and will be back shortly.":
        "Gespeichert. Die Kamera verbindet sich neu und ist gleich wieder da.",
    "The camera could not join that network: %1":
        "Die Kamera konnte diesem Netzwerk nicht beitreten: %1",
    "Addresses and ports are read here but changed in the camera's own web "
    "interface. Getting one wrong takes the camera off the network entirely, "
    "and the only way back is the reset pin — a warning dialog is no "
    "substitute for the manufacturer's own screen there.":
        "Adressen und Ports werden hier nur gelesen und in der Weboberfläche "
        "der Kamera geändert. Ein Fehler nimmt die Kamera komplett vom Netz, "
        "und der einzige Weg zurück ist die Reset-Nadel — dafür ist ein "
        "Warnhinweis kein Ersatz für den Bildschirm des Herstellers.",

    # ── stream status ──
    "%1 fps": "%1 fps",
    "%1 Mbit/s": "%1 Mbit/s",
    "%1 kbit/s": "%1 kbit/s",
    "stream lost — reconnecting (%1)": "Stream verloren — verbinde neu (%1)",

    # ── decoder options and signal ──
    "Hardware (recommended)": "Hardware (empfohlen)",
    "Hardware, driver's choice": "Hardware, Treiberwahl",
    "“Recommended” names the decoder explicitly so that decoding and drawing "
    "stay on the same graphics API. Left to itself, mpv may decode through one "
    "API and draw through another, which on some cards turns the picture solid "
    "green.\n\n"
    "If the picture is broken, try the others in turn. “Software only” always "
    "works but costs a whole processor core at full resolution.":
        "„Empfohlen“ benennt den Decoder ausdrücklich, damit Dekodieren und "
        "Zeichnen auf derselben Grafik-API bleiben. Sich selbst überlassen, "
        "dekodiert mpv womöglich über die eine API und zeichnet über die "
        "andere — auf manchen Karten wird das Bild dann komplett grün.\n\n"
        "Bei kaputtem Bild die anderen der Reihe nach probieren. „Nur "
        "Software“ funktioniert immer, kostet bei voller Auflösung aber einen "
        "ganzen Prozessorkern.",
    "Mobile data": "Mobilfunk",
    "Wired": "Kabel",
    "%1 — strength unknown": "%1 — Stärke unbekannt",
    "%1 — %2 of %3": "%1 — %2 von %3",

    # ── stream health ──
    "WEAK SIGNAL": "SCHWACHES SIGNAL",
    "BAD STREAM": "GESTÖRTER STROM",
    "stream ended (%1) — reconnecting":
        "Stream beendet (%1) — verbinde neu",
    "Open the &log file": "&Protokolldatei öffnen",
    "What the players and the cameras reported. Worth attaching to a bug "
    "report.":
        "Was die Wiedergabe und die Kameras gemeldet haben. Gehört an einen "
        "Fehlerbericht.",
    "Nothing logged yet.": "Noch nichts protokolliert.",

    # ── bitrate warning ──
    "Bit rate looks too low": "Bitrate wirkt zu niedrig",
    "<b>%1 kbit/s is very little for %2.</b>":
        "<b>%1 kbit/s sind sehr wenig für %2.</b>",
    "At this ratio the camera's encoder tends to emit damaged frames, which "
    "arrive as green blocks or a picture that freezes — not a network fault, "
    "and not something leolink can repair fully.\n\n"
    "Either raise the bit rate or lower the resolution.":
        "In diesem Verhältnis erzeugt der Encoder der Kamera beschädigte "
        "Bilder, die als grüne Flächen oder stehendes Bild ankommen — kein "
        "Netzwerkfehler, und von leolink nicht vollständig zu reparieren.\n\n"
        "Entweder die Bitrate erhöhen oder die Auflösung senken.",
    "Apply anyway": "Trotzdem anwenden",

    "camera is reconfiguring…": "Kamera stellt sich um…",

    # ── tests, condition, firmware, storage ──
    "Send a test e-mail": "Test-E-Mail senden",
    "Test the FTP upload": "FTP-Upload testen",
    "Asking the camera to send a test e-mail…":
        "Bitte die Kamera, eine Test-E-Mail zu senden…",
    "Asking the camera to try the FTP server…":
        "Bitte die Kamera, den FTP-Server zu versuchen…",
    "%1: the camera reported success.": "%1: Die Kamera meldet Erfolg.",
    "Condition": "Zustand",
    "Processor load %1%": "Prozessorlast %1 %",
    "Encoder load %1%": "Encoder-Last %1 %",
    "Network throughput %1 kbit/s": "Netzdurchsatz %1 kbit/s",
    "The camera is at its limit. Lowering the resolution or frame rate will "
    "steady it.":
        "Die Kamera ist am Anschlag. Eine niedrigere Auflösung oder Bildrate "
        "beruhigt sie.",
    "Firmware": "Firmware",
    "Not checked.": "Nicht geprüft.",
    "Check for updates": "Nach Aktualisierung suchen",
    "Asking Reolink…": "Frage bei Reolink an…",
    "Install update": "Aktualisierung einspielen",
    "Update available: %1": "Aktualisierung verfügbar: %1",
    "The firmware is up to date.": "Die Firmware ist aktuell.",
    "Install firmware": "Firmware einspielen",
    "<b>Update the firmware on %1?</b>": "<b>Firmware auf %1 aktualisieren?</b>",
    "The camera downloads the update itself and restarts. It will be "
    "unreachable for several minutes.\n\n"
    "Do not cut its power during the update — a camera interrupted mid-flash "
    "usually needs sending back.":
        "Die Kamera lädt die Aktualisierung selbst und startet neu. Sie ist "
        "dabei mehrere Minuten nicht erreichbar.\n\n"
        "Währenddessen keinesfalls die Stromversorgung trennen — eine mitten "
        "im Schreibvorgang unterbrochene Kamera muss meist eingeschickt "
        "werden.",
    "Install": "Einspielen",
    "Upgrading. The camera will restart on its own and be unreachable for "
    "several minutes. Do not cut its power.":
        "Wird eingespielt. Die Kamera startet von selbst neu und ist einige "
        "Minuten nicht erreichbar. Strom nicht trennen.",
    "Storage": "Speicher",
    "Format the SD card": "SD-Karte formatieren",
    "Formatting erases every recording on the card. There is no undo and no "
    "confirmation from the camera afterwards.":
        "Formatieren löscht jede Aufnahme auf der Karte. Das lässt sich nicht "
        "rückgängig machen, und die Kamera bestätigt es hinterher nicht.",
    "<b>Erase everything on the card in %1?</b>":
        "<b>Alles auf der Karte in %1 löschen?</b>",
    "Every recording on the card is deleted. This cannot be undone, and "
    "nothing that has not already been downloaded can be recovered.":
        "Jede Aufnahme auf der Karte wird gelöscht. Das ist unumkehrbar, und "
        "was nicht bereits heruntergeladen wurde, ist verloren.",
    "Erase": "Löschen",
    "Formatting…": "Formatiere…",
    "The card has been formatted.": "Die Karte wurde formatiert.",
    "Factory reset is not offered here. It clears the network settings as "
    "well, and a camera that has forgotten its Wi-Fi has to be fetched down "
    "and reset by hand.":
        "Werksreset gibt es hier nicht. Er löscht auch die Netzwerk"
        "einstellungen, und eine Kamera, die ihr WLAN vergessen hat, muss man "
        "herunterholen und von Hand einrichten.",

    # ── users ──
    "Users": "Benutzer",
    "Rights": "Rechte",
    "Administrator": "Administrator",
    "Viewer": "Betrachter",
    "Add…": "Hinzufügen…",
    "Change password…": "Passwort ändern…",
    "Delete": "Löschen",
    "New user": "Neuer Benutzer",
    "User name": "Benutzername",
    "Password for %1": "Passwort für %1",
    "Creating %1…": "Lege %1 an…",
    "Change password": "Passwort ändern",
    "New password for %1": "Neues Passwort für %1",
    "Changing the password for %1…": "Ändere das Passwort für %1…",
    "This is the account leolink uses": "Das ist das Konto, das leolink nutzt",
    "Change it here and leolink will be locked out until the new password is "
    "entered under Cameras as well.":
        "Wird es hier geändert, ist leolink ausgesperrt, bis das neue Passwort "
        "auch unter Kameras eingetragen ist.",
    "Cannot delete this account": "Dieses Konto lässt sich nicht löschen",
    "leolink is signed in as “%1”. Deleting it would cut the connection to "
    "this camera immediately.":
        "leolink ist als „%1“ angemeldet. Ein Löschen würde die Verbindung zu "
        "dieser Kamera sofort kappen.",
    "Delete user": "Benutzer löschen",
    "Delete “%1” from the camera?": "„%1“ von der Kamera löschen?",
    "Deleting %1…": "Lösche %1…",
    "Done.": "Fertig.",
    "These are accounts on the camera, not in leolink. A viewer account can "
    "watch but not change anything — worth using for anything that only needs "
    "to see the picture, so a stored password cannot be turned against the "
    "camera's settings.":
        "Das sind Konten auf der Kamera, nicht in leolink. Ein Betrachterkonto "
        "darf zusehen, aber nichts ändern — sinnvoll überall dort, wo nur das "
        "Bild gebraucht wird, damit ein gespeichertes Passwort nicht gegen die "
        "Einstellungen der Kamera verwendet werden kann.",
    "camera is reconfiguring… %1 s": "Kamera stellt sich um… %1 s",

    # ── errors from the camera ──
    "File format not recognised.": "Dateiformat nicht erkannt.",
    "Invalid input.": "Ungültige Eingabe.",
    "No free connections — the camera allows only a few sessions at a time.":
        "Keine freien Verbindungen — die Kamera erlaubt nur wenige Sitzungen "
        "gleichzeitig.",
    "Session expired.": "Sitzung abgelaufen.",
    "Wrong user name or password.": "Benutzername oder Passwort falsch.",
    "Timed out.": "Zeitüberschreitung.",
    "This firmware does not support that command.":
        "Diese Firmware kennt den Befehl nicht.",
    "Could not read the configuration.":
        "Die Konfiguration ließ sich nicht lesen.",
    "Could not verify the configuration.":
        "Die Konfiguration ließ sich nicht prüfen.",
    "Subsystem unavailable — typically no SD card fitted.":
        "Teilsystem nicht verfügbar — meist steckt keine SD-Karte.",
    "Not permitted — this model lacks the hardware.":
        "Nicht möglich — diesem Modell fehlt die Hardware dafür.",
    "Account invalid, log in again.":
        "Konto ungültig, bitte neu anmelden.",
    "User name already taken.": "Benutzername ist bereits vergeben.",
    "Maximum number of users reached.": "Maximale Benutzerzahl erreicht.",
    "Camera busy, try again shortly.":
        "Kamera beschäftigt, bitte gleich noch einmal versuchen.",
    "IP address conflict.": "IP-Adresskonflikt.",
    "Configuration test failed.": "Konfigurationstest fehlgeschlagen.",
    "FTP login failed.": "FTP-Anmeldung fehlgeschlagen.",
    "FTP could not create the directory.":
        "FTP konnte das Verzeichnis nicht anlegen.",
    "FTP upload failed.": "FTP-Übertragung fehlgeschlagen.",
    "FTP could not reach the server.": "FTP erreichte den Server nicht.",
    "Camera reported error %1.": "Die Kamera meldet Fehler %1.",
    "Cannot reach %1: %2": "%1 nicht erreichbar: %2",
    "Unexpected reply from %1.": "Unerwartete Antwort von %1.",
    "Login returned no token.": "Die Anmeldung lieferte kein Token.",
    "Snapshot failed.": "Standbild fehlgeschlagen.",
    "ONVIF subscription failed.": "ONVIF-Abonnement fehlgeschlagen.",

    # ── the settings, split by reach ──
    "%n camera name · %h host · %t time · %e event · %s on/off · %f recording "
    "· %p image":
        "%n Kameraname · %h Adresse · %t Zeit · %e Ereignis · %s an/aus · %f "
        "Aufnahme · %p Bild",
    "Run a command": "Befehl ausführen",
    "Call a webhook": "Webhook aufrufen",
    "Left empty, leolink sends a small JSON document describing the event.":
        "Bleibt es leer, schickt leolink ein kleines JSON-Dokument, das das "
        "Ereignis beschreibt.",
    "Method": "Methode",
    "Body": "Rumpf",
    "Publish an MQTT message": "MQTT-Nachricht veröffentlichen",
    "Left empty: the same JSON document as the webhook.":
        "Bleibt es leer: dasselbe JSON-Dokument wie beim Webhook.",
    "Keep the last message on the broker":
        "Letzte Nachricht auf dem Broker behalten",
    "A client connecting later is told the current state straight away, "
    "instead of waiting for the next event. This is what home automation "
    "usually wants.":
        "Ein Client, der sich später verbindet, erfährt sofort den aktuellen "
        "Stand, statt auf das nächste Ereignis zu warten. Das ist es, was "
        "Hausautomatisierung meist will.",
    "Broker": "Broker",
    "Topic": "Topic",
    "Payload": "Nutzlast",
    "MQTT": "MQTT",
    "In leolink": "In leolink",
    "In the camera": "In der Kamera",
    "Try again": "Nochmal versuchen",
    "<b>The camera reports it:</b> the camera's own detector decides, and "
    "sends an ONVIF event. What it watches and how readily it triggers is set "
    "under “Detection” further down, in the camera itself.<br><br><b>leolink "
    "watches the picture:</b> this computer opens a second sub-stream "
    "connection and analyses the picture. Works with any camera, including "
    "ones that report nothing — and the camera's own detector then plays no "
    "part.":
        "<b>Die Kamera meldet es:</b> der Detektor in der Kamera entscheidet "
        "und schickt ein ONVIF-Ereignis. Was er überwacht und wie leicht er "
        "anspricht, steht weiter unten unter „Erkennung“, in der Kamera "
        "selbst.<br><br><b>leolink beobachtet das Bild:</b> dieser Rechner "
        "öffnet eine zweite Verbindung zum Substream und wertet das Bild aus. "
        "Funktioniert mit jeder Kamera, auch mit solchen, die nichts melden — "
        "der Detektor der Kamera spielt dann keine Rolle.",
    "Choose what is watched…": "Überwachten Bereich wählen…",
    "How leolink learns of motion": "Woher leolink von Bewegung erfährt",
    "When leolink watches the picture": "Wenn leolink das Bild beobachtet",
    "Detection by leolink": "Erkennung durch leolink",
    "Recording on this computer": "Aufnahme auf diesem Rechner",
    "Where the files go is the same for every camera and is set under Settings "
    "▸ Recordings.":
        "Wohin die Dateien kommen, gilt für alle Kameras gleich und steht "
        "unter Einstellungen ▸ Aufnahmen.",
    "Follow the defaults under Settings":
        "Den Vorgaben unter Einstellungen folgen",
    "Use this camera's own": "Eigene dieser Kamera verwenden",
    "Reactions": "Reaktionen",
    "What happens on an event": "Was bei einem Ereignis geschieht",
    "Muted": "Stumm",
    "Sound in leolink": "Ton in leolink",
    "The same two controls sit on the camera's own tile, where they are "
    "quicker to reach. Cameras start muted: opening a wall of them should not "
    "fill the room with sound from every one at once.":
        "Dieselben zwei Regler sitzen auf der Kachel der Kamera, wo sie "
        "schneller zu erreichen sind. Kameras starten stumm: eine Wand voller "
        "Kameras zu öffnen soll nicht den Raum mit dem Ton von jeder einzelnen "
        "füllen.",
    "Playback": "Wiedergabe",
    "&Settings…": "&Einstellungen…",
    "Reactions": "Reaktionen",
    "Recordings": "Aufnahmen",
    "General": "Allgemein",
    "Tint the tile red for a moment": "Kachel kurz rot färben",
    "So a glance at a wall of cameras is enough to see which one it was.":
        "Damit ein Blick auf eine Wand voller Kameras reicht, um zu sehen, "
        "welche es war.",
    " ms": " ms",
    "Play a sound": "Einen Ton abspielen",
    "Empty: the desktop's own notification sound":
        "Leer: der Benachrichtigungston des Desktops",
    "Sound to play": "Abzuspielender Ton",
    "For": "Für",
    "Sound file": "Tondatei",
    "On the screen": "Auf dem Bildschirm",
    "The window": "Das Fenster",
    "Which cameras raise an event at all, and how, is set for each camera "
    "under Cameras ▸ Settings ▸ Detection by leolink.":
        "Welche Kameras überhaupt ein Ereignis auslösen und wie, steht je "
        "Kamera unter Kameras ▸ Einstellungen ▸ Erkennung durch leolink.",
    "What leolink does when a camera reports something. A camera follows these "
    "unless its own dialog says otherwise — all of them or none, never half: "
    "settings that are partly inherited are the hardest kind to reason about "
    "when something does not fire.":
        "Was leolink tut, wenn eine Kamera etwas meldet. Eine Kamera folgt "
        "dem, solange ihr eigener Dialog nichts anderes sagt — alles oder "
        "nichts, nie zur Hälfte: teilweise geerbte Einstellungen sind die "
        "Sorte, die sich am schwersten nachvollziehen lässt, wenn etwas nicht "
        "auslöst.",
    "Recordings and stills": "Aufnahmen und Standbilder",
    "Recordings are written as Matroska without re-encoding: the picture keeps "
    "the camera's original quality and the processor stays nearly "
    "idle.\n\nWhether a camera records at all is its own setting, under "
    "Cameras ▸ Settings ▸ Reactions.":
        "Aufnahmen werden als Matroska ohne Neukodierung geschrieben: das Bild "
        "behält die Originalqualität der Kamera, und der Prozessor bleibt "
        "nahezu unbelastet.\n\nOb eine Kamera überhaupt aufnimmt, ist ihre "
        "eigene Einstellung, unter Kameras ▸ Einstellungen ▸ Reaktionen.",
    "Settings for this camera…": "Einstellungen dieser Kamera…",
    "Detection, reactions and recording in leolink, and the camera's own "
    "encoder, picture and schedules.":
        "Erkennung, Reaktionen und Aufnahme in leolink, sowie Encoder, Bild "
        "und Zeitpläne der Kamera selbst.",

    # ── the settings, split by reach ──
    "nothing": "nichts",
    "The seconds leading up to the trigger — usually the part that shows how "
    "someone got there. The past cannot be recorded after the fact, so "
    "anything above zero keeps the stream running into a buffer: one more "
    "connection to the camera, and a little disk.":
        "Die Sekunden vor dem Auslöser — meist der Teil, der zeigt, wie jemand "
        "dorthin kam. Vergangenes lässt sich nicht nachträglich aufnehmen; "
        "alles über null hält den Stream deshalb dauerhaft in einem Puffer: "
        "eine Verbindung mehr zur Kamera, und etwas Platte.",
    "So an event does not stop mid-scene. Motion that resumes within this time "
    "continues the same file instead of starting a second.":
        "Damit ein Ereignis nicht mitten in der Szene endet. Bewegung, die "
        "innerhalb dieser Zeit wieder einsetzt, führt dieselbe Datei fort, "
        "statt eine zweite anzufangen.",
    "Include before": "Vorlauf",
    "When something happens": "Wenn etwas passiert",
    "Record without stopping": "Ohne Unterbrechung aufnehmen",
    " h": " h",
    "How far back the archive reaches. Once it is this old, a file is deleted "
    "to make room for the newest one.":
        "Wie weit das Archiv zurückreicht. Ist eine Datei so alt, wird sie "
        "gelöscht, um Platz für die neueste zu machen.",
    " min": " min",
    "The archive is a run of files, not one — a file cannot be trimmed at the "
    "front, so keeping a day in one of them would mean rewriting it every "
    "minute. Shorter files find a moment more precisely; longer ones are fewer "
    "to scroll past.":
        "Das Archiv ist eine Reihe von Dateien, nicht eine — eine Datei lässt "
        "sich vorn nicht abschneiden, einen ganzen Tag in einer zu halten "
        "hieße, sie jede Minute neu zu schreiben. Kürzere Dateien treffen "
        "einen Moment genauer, längere sind weniger zum Durchblättern.",
    "Keep the last": "Behalten",
    "One file per": "Eine Datei je",
    "Round the clock": "Rund um die Uhr",
    "With both switched on, one buffer serves both: the recording of an event "
    "is cut out of the archive, so nothing extra is opened to the "
    "camera.\n\nWhere the files go is the same for every camera and is set "
    "under Settings ▸ Recordings.":
        "Sind beide an, bedient ein Puffer beides: die Aufnahme eines "
        "Ereignisses wird aus dem Archiv geschnitten, es geht also nichts "
        "Zusätzliches zur Kamera auf.\n\nWohin die Dateien kommen, gilt für "
        "alle Kameras gleich und steht unter Einstellungen ▸ Aufnahmen.",
    "%1 hours of video. How much disk that is depends on the bit rate, which "
    "this camera has not reported yet.":
        "%1 Stunden Video. Wie viel Platte das ist, hängt von der Bitrate ab, "
        "die diese Kamera noch nicht gemeldet hat.",
    "About %1 GB at the %2 kbit/s this stream is set to. Make sure the "
    "recordings folder has that much to spare.":
        "Etwa %1 GB bei den %2 kbit/s, auf die dieser Stream eingestellt ist. "
        "Der Aufnahmeordner sollte so viel frei haben.",
    "ffmpeg is not installed, so continuous recording is unavailable.":
        "ffmpeg ist nicht installiert, Daueraufnahme daher nicht möglich.",
    "Nothing had been buffered yet.": "Es war noch nichts gepuffert.",
    "That moment is no longer in the buffer.":
        "Dieser Moment ist nicht mehr im Puffer.",
    "The recording could not be cut out of the buffer.":
        "Die Aufnahme ließ sich nicht aus dem Puffer schneiden.",

    # ── recorders ──
    "%1 (%2)":
        "%1 (%2)",
    "%1 — %2":
        "%1 — %2",
    "%1 channel %2":
        "%1 Kanal %2",
    "%1 — already in the list":
        "%1 — schon in der Liste",
    "%1 — nothing connected":
        "%1 — nichts angeschlossen",
    "All":
        "Alle",
    "None":
        "Keine",
    "Cameras on this recorder":
        "Kameras an diesem Rekorder",
    "Channel":
        "Kanal",
    "Channel %1":
        "Kanal %1",
    "Which input of the device this is. Leave at 0 for a camera.\n\nAn NVR answers for all of its cameras on one address, one login and one port, and the channel is the only thing that tells them apart. Testing the connection to a recorder offers to add them all, so this rarely has to be set by hand.":
        "Welcher Eingang des Geräts das ist. Bei einer Kamera auf 0 lassen.\n\nEin NVR antwortet für alle seine Kameras unter einer Adresse, einer Anmeldung und einem Port, und nur der Kanal unterscheidet sie. Beim Test der Verbindung zu einem Rekorder wird angeboten, sie alle hinzuzufügen — von Hand muss das daher selten gesetzt werden.",

    # ── where a password is kept ──
    "The keyring did not answer.":
        "Der Schlüsselbund hat nicht geantwortet.",
    "This build has no keyring support.":
        "Diese Fassung hat keine Schlüsselbund-Unterstützung.",
    "This configuration file":
        "Dieser Einstellungsdatei",
    "A command":
        "Einem Befehl",
    "The system keyring":
        "Dem Schlüsselbund des Systems",
    "Where this camera's password is kept.\n\nThe configuration file holds it in clear text, readable only by you (mode 600). A command — pass, secret-tool, anything that prints the password — keeps it out of the file. The system keyring stores it in the desktop's own secret service.\n\nThe keyring is usually locked until somebody logs in, so a machine that starts unattended and shows cameras on a wall is better served by the file or by a command.":
        "Wo das Passwort dieser Kamera aufbewahrt wird.\n\nDie Einstellungsdatei enthält es im Klartext, lesbar nur für Sie (Modus 600). Ein Befehl — pass, secret-tool, alles, was das Passwort ausgibt — hält es aus der Datei heraus. Der Schlüsselbund des Systems legt es im Geheimnisdienst des Desktops ab.\n\nDer Schlüsselbund ist normalerweise gesperrt, bis sich jemand anmeldet. Ein Rechner, der unbeaufsichtigt startet und Kameras an einer Wand zeigt, ist mit der Datei oder einem Befehl besser bedient.",
    "Password kept in":
        "Passwort liegt in",
    "The keyring would not take it":
        "Der Schlüsselbund hat es nicht angenommen",
    "“%1” could not be saved in the system keyring: %2\n\nIts password has been left in the configuration file.":
        "„%1“ konnte nicht im Schlüsselbund des Systems gespeichert werden: %2\n\nDas Passwort bleibt in der Einstellungsdatei.",
    "type it once; it moves to the keyring when you save":
        "einmal eingeben; beim Speichern wandert es in den Schlüsselbund",
    "no keyring is answering — it will stay in the file":
        "kein Schlüsselbund antwortet — es bleibt in der Datei",
    # ── reaching cameras over Baichuan, the About page, the automatic transport ──
    'Cannot reach %1 over Baichuan: %2':
        '%1 ist über Baichuan nicht erreichbar: %2',
    'Lost the connection to %1.':
        'Die Verbindung zu %1 ist abgebrochen.',
    'This camera':
        'Diese Kamera',
    'Wi-Fi, %1':
        'WLAN, %1',
    'Model':
        'Modell',
    'Item number':
        'Artikelnummer',
    'Hardware':
        'Hardware',
    'Build':
        'Build',
    'Board':
        'Platine',
    'Serial number':
        'Seriennummer',
    'MAC address':
        'MAC-Adresse',
    'IP address':
        'IP-Adresse',
    'What it is':
        'Was sie ist',
    'Found':
        'Gefunden',
    "Over Baichuan, port 9000 — this camera has no web server. Most settings are available; some, such as user accounts and e-mail server details, are only reachable through Reolink's own app.":
        'Über Baichuan, Port 9000 — diese Kamera hat keinen Webserver. Die meisten Einstellungen sind verfügbar; einige, etwa Benutzerkonten und die Angaben zum E-Mail-Server, sind nur über Reolinks eigene App erreichbar.',
    "Over the camera's web interface (HTTP API).":
        'Über die Weboberfläche der Kamera (HTTP-API).',
    'How leolink reaches it':
        'Wie leolink sie erreicht',
    'Copy':
        'Kopieren',
    'Puts all of this on the clipboard, for a bug report or a support request.':
        'Legt all das in die Zwischenablage, für eine Fehlermeldung oder eine Supportanfrage.',
    'About':
        'Info',
    'Asking the cameras what they offer…':
        'Die Kameras werden gefragt, was sie bieten…',
    "Not available without the camera's web server.":
        'Ohne den Webserver der Kamera nicht verfügbar.',
    'Snapshots from %1 need its web server, which it does not have.':
        'Standbilder von %1 brauchen ihren Webserver, und den hat sie nicht.',
    'Automatic (HTTP-FLV, then RTSP, then Baichuan)':
        'Automatisch (HTTP-FLV, dann RTSP, dann Baichuan)',
    "Automatic asks the camera what it offers and takes the first of HTTP-FLV, RTSP and Baichuan, cheapest for this computer first. If one never shows a picture it moves on to the next.\n\nRTSP suits most cameras.\n\nHTTP-FLV needs only port 80, which helps where RTSP is blocked.\n\nBaichuan is what Reolink's own app speaks. It is the answer for cameras that keep RTSP switched off — battery models do — and it does not use the camera's small pool of web sessions. Video only: sound still comes over RTSP.":
        'Automatisch fragt die Kamera, was sie bietet, und nimmt das Erste von HTTP-FLV, RTSP und Baichuan, das für diesen Computer Günstigste zuerst. Zeigt eines nie ein Bild, geht es zum nächsten über.\n\nRTSP passt zu den meisten Kameras.\n\nHTTP-FLV braucht nur Port 80, was hilft, wo RTSP gesperrt ist.\n\nBaichuan spricht Reolinks eigene App. Es ist die Antwort für Kameras, die RTSP abgeschaltet lassen — Akkumodelle tun das — und es belegt keine der wenigen Websitzungen der Kamera. Nur Video: der Ton kommt weiterhin über RTSP.',
    # ── firmware from a file ──
    'The camera did not take the firmware: %1':
        'Die Kamera hat die Firmware nicht angenommen: %1',
    'Sending the firmware… %1 %':
        'Firmware wird gesendet… %1 %',
    'Firmware for %1':
        'Firmware für %1',
    'Reolink firmware (*.pak)':
        'Reolink-Firmware (*.pak)',
    '%1 cannot be read.':
        '%1 kann nicht gelesen werden.',
    '<b>Install build %1 on %2?</b>':
        '<b>Build %1 auf %2 installieren?</b>',
    '%1\n\nThe package is for board %2, which is what the camera reports, and replaces %3. leolink sends it from this computer, which takes a minute or two; keep this window open until it says so. The camera then installs it and restarts, unreachable for several minutes.\n\nDo not cut its power during the update — a camera interrupted mid-flash usually needs sending back.':
        '%1\n\nDas Paket ist für die Platine %2, die die Kamera meldet, und ersetzt %3. leolink sendet es von diesem Computer aus, was ein bis zwei Minuten dauert; lassen Sie dieses Fenster offen, bis es das meldet. Danach installiert die Kamera es und startet neu und ist einige Minuten nicht erreichbar.\n\nTrennen Sie während der Aktualisierung nicht die Stromversorgung — eine mitten im Schreiben unterbrochene Kamera muss meist eingeschickt werden.',
    'Sending the firmware…':
        'Firmware wird gesendet…',
    'Install from file…':
        'Aus Datei installieren…',
    "A .pak from Reolink's download centre, sent from this computer over port 9000. Unzip the download first.":
        'Eine .pak aus Reolinks Download-Center, von diesem Computer über Port 9000 gesendet. Den Download vorher entpacken.',
    "Installing from a file needs the camera's port 9000, which it does not offer.":
        'Die Installation aus einer Datei braucht Port 9000 der Kamera, den sie nicht anbietet.',
    'Sent. The camera is installing it and will restart on its own, unreachable for several minutes. Do not cut its power.':
        'Gesendet. Die Kamera installiert sie und startet von selbst neu; einige Minuten ist sie nicht erreichbar. Nicht die Stromversorgung trennen.',
    "This is not named like a Reolink firmware package (board.build_date…pak). Use the .pak from inside the zip Reolink's download centre gives.":
        'Der Name passt nicht zu einem Reolink-Firmwarepaket (Platine.Build_Datum…pak). Verwenden Sie die .pak aus dem Zip, das Reolinks Download-Center liefert.',
    'This file does not look like a Reolink firmware package.':
        'Diese Datei sieht nicht wie ein Reolink-Firmwarepaket aus.',
    'The camera has not said which board it has, so no package can be checked against it.':
        'Die Kamera hat ihre Platine nicht gemeldet, also lässt sich kein Paket damit abgleichen.',
    'This package is for %1, and the camera is %2. Installing firmware for another board can leave a camera that no longer starts.':
        'Dieses Paket ist für %1, die Kamera ist %2. Firmware für eine andere Platine kann eine Kamera hinterlassen, die nicht mehr startet.',
    'Build %1 is already installed.':
        'Build %1 ist bereits installiert.',
    'Build %1 is older than the installed %2. leolink only installs newer firmware.':
        'Build %1 ist älter als das installierte %2. leolink installiert nur neuere Firmware.',
    # ── firmware: after the install ──
    'Installing. The camera is still on the old firmware… %1':
        'Installation läuft. Die Kamera hat noch die alte Firmware… %1',
    'Installing. The camera is restarting… %1':
        'Installation läuft. Die Kamera startet neu… %1',
    'You can close this window: the camera finishes on its own. Do not cut its power.':
        'Sie können dieses Fenster schließen: Die Kamera macht von selbst fertig. Nicht die Stromversorgung trennen.',
    'Installed. The camera is running %1.':
        'Installiert. Die Kamera läuft mit %1.',
    'The camera restarted on %1, the build it had before, so the update was not installed.':
        'Die Kamera ist mit %1 neu gestartet, dem Build von vorher; die Aktualisierung wurde also nicht installiert.',
    # ── turning the camera, and alarms over Baichuan ──
    'The camera would not move: %1':
        'Die Kamera ließ sich nicht bewegen: %1',
    "Lost the camera's alarms: %1":
        'Alarme der Kamera verloren: %1',
    'Up and left':
        'Nach oben links',
    'Up':
        'Nach oben',
    'Up and right':
        'Nach oben rechts',
    'Left':
        'Nach links',
    'Right':
        'Nach rechts',
    'Down and left':
        'Nach unten links',
    'Down':
        'Nach unten',
    'Down and right':
        'Nach unten rechts',
    'Zoom in':
        'Vergrößern',
    'Zoom out':
        'Verkleinern',
    'Turn the camera':
        'Kamera schwenken',

    # The handbook shipped with the program.
    "leolink handbook":
        "leolink-Handbuch",
    "Back":
        "Zurück",
    "Forward":
        "Vor",
    "Contents":
        "Inhalt",
    "Protocol notes":
        "Protokollnotizen",
    "View on the web":
        "Im Web ansehen",
    "This page on GitHub, as it was for leolink %1":
        "Diese Seite auf GitHub, wie sie für leolink %1 war",
    "&Handbook":
        "&Handbuch",
    "<h3>leolink %1</h3><p>A native Linux client for Reolink cameras.</p><p>Speaks the camera's own protocols directly, on the local network: the HTTP API, RTSP, ONVIF, and Reolink's own Baichuan for cameras without a web server.</p><p><a href=\"%2\">Handbook</a> · <a href=\"https://github.com/tombueng/leolink\">Source</a></p><p>Not affiliated with or endorsed by Reolink.</p>":
        "<h3>leolink %1</h3><p>Ein nativer Linux-Client für Reolink-Kameras.</p><p>Spricht direkt die Protokolle der Kamera, im lokalen Netz: die HTTP-API, RTSP, ONVIF und Reolinks eigenes Baichuan für Kameras ohne Webserver.</p><p><a href=\"%2\">Handbuch</a> · <a href=\"https://github.com/tombueng/leolink\">Quelltext</a></p><p>Nicht mit Reolink verbunden und nicht von Reolink unterstützt.</p>",

    # The camera list: the UID field, until P2P exists.
    "optional, not used yet":
        "optional, noch nicht verwendet",

    # The camera dialog, closed while a firmware package is on its way.
    "The firmware is still being sent to the camera.":
        "Die Firmware wird noch an die Kamera gesendet.",
    "This window can be closed once it says the camera is installing. Closing it now cuts the package short.":
        "Dieses Fenster kann geschlossen werden, sobald es meldet, dass die Kamera installiert. Jetzt zu schließen bricht das Paket mittendrin ab.",
    "Keep open":
        "Offen lassen",
    "Close anyway":
        "Trotzdem schließen",
    # ── added with the review fixes, 02Dec2026 ──
    "Stopped.":
        "Angehalten.",
    "Asking %1 what it offers…":
        "Frage %1, was sie bietet…",
    "The new password could not be saved in the system keyring: %1\n\nIt has been kept in the configuration file instead.":
        "Das neue Passwort ließ sich nicht im Schlüsselbund des Systems speichern: %1\n\nEs wurde stattdessen in der Einstellungsdatei behalten.",
    "The new password is not saved yet":
        "Das neue Passwort ist noch nicht gespeichert",
    "This entry is saved for %1, and the new password is for %2. It is kept when the Cameras list is saved; if that is cancelled, %2 will want the new password next time.":
        "Dieser Eintrag ist für %1 gespeichert, das neue Passwort gilt für %2. Es wird behalten, wenn die Kameraliste gespeichert wird; wird das abgebrochen, verlangt %2 beim nächsten Mal das neue Passwort.",
    "leolink signs in to %1 as “%2”. Change its password?":
        "leolink meldet sich bei %1 als „%2“ an. Dessen Passwort ändern?",
    "This camera's password comes from a command, which leolink cannot change. Update what the command reads as well, or leolink will be locked out.":
        "Das Passwort dieser Kamera kommt aus einem Befehl, den leolink nicht ändern kann. Passen Sie auch an, was der Befehl liest, sonst wird leolink ausgesperrt.",
    "leolink will sign in with the new password from now on.":
        "leolink meldet sich von nun an mit dem neuen Passwort an.",
    "Schedule left as it is":
        "Zeitplan bleibt, wie er ist",
    "MQTT broker is not keeping up; an older message for %1 was dropped.":
        "Der MQTT-Broker kommt nicht hinterher; eine ältere Nachricht für %1 wurde verworfen.",
    "Report an event again when detection restarts":
        "Ereignis erneut melden, wenn die Erkennung neu startet",
    "Changing a camera's detection settings, or how video is decoded, restarts its detection. With this on, motion still going on then is reported as ended and starts a new event — still, sound and actions included. Off, it simply carries on.":
        "Ändern Sie die Erkennung einer Kamera oder die Videodekodierung, startet ihre Erkennung neu. Ist dies an, wird noch andauernde Bewegung dann als beendet gemeldet und beginnt ein neues Ereignis — mit Standbild, Ton und Aktionen. Ist es aus, läuft sie einfach weiter.",
    "A file called %1 is already there.":
        "Eine Datei namens %1 gibt es dort schon.",
    "The keyring would not give it up":
        "Der Schlüsselbund hat es nicht herausgegeben",
    "“%1” is to keep its password in the configuration file, but the keyring would not hand it over: %2\n\nType the password in again.":
        "„%1“ soll sein Passwort in der Einstellungsdatei halten, aber der Schlüsselbund gab es nicht heraus: %2\n\nGeben Sie das Passwort erneut ein.",
    # ── what the camera recognised ──
    "Person":
        "Person",
    "Vehicle":
        "Fahrzeug",
    "Animal":
        "Tier",
    "Face":
        "Gesicht",
    "Package":
        "Paket",
    "Visitor":
        "Besucher",
    "Detected: %1":
        "Erkannt: %1",
    "%o what was recognised":
        "%o was erkannt wurde",
    "Act again when the camera recognises something more":
        "Erneut ausführen, wenn die Kamera noch etwas erkennt",
    "A camera often reports motion first and a person, vehicle or animal a moment later. With this on, the actions above run again each time something more is recognised, with %o filled in.":
        "Eine Kamera meldet oft zuerst Bewegung und einen Augenblick später eine Person, ein Fahrzeug oder ein Tier. Ist dies eingeschaltet, laufen die Aktionen oben jedes Mal erneut, wenn noch etwas erkannt wird; %o ist dann ausgefüllt.",
}


# Plural forms, singular first. German has two.
PLURALS: dict[str, list[str]] = {
    ", %n access point(s)": [", %n Zugangspunkt", ", %n Zugangspunkte"],
    "Heard from %n access point(s) — one network, several nodes. The strongest "
    "is what is shown.": [
        "Von %n Zugangspunkt empfangen — ein Netz, mehrere Knoten. Angezeigt "
        "wird der stärkste.",
        "Von %n Zugangspunkten empfangen — ein Netz, mehrere Knoten. Angezeigt "
        "wird der stärkste."],
    "%n network(s) found, strongest first.": [
        "%n Netz gefunden, stärkstes zuerst.",
        "%n Netze gefunden, stärkstes zuerst."],
    "Asking about %n command(s)…": ["Frage %n Befehl ab…", "Frage %n Befehle ab…"],
    "%n area(s) blanked": ["%n Bereich geschwärzt", "%n Bereiche geschwärzt"],
    "%n area(s), switched off": ["%n Bereich, abgeschaltet",
                                 "%n Bereiche, abgeschaltet"],
    "%n hour(s) a week.": ["%n Stunde pro Woche.", "%n Stunden pro Woche."],

    "%n camera(s) live": ["%n Kamera live", "%n Kameras live"],
    "Saved %n snapshot(s)": ["%n Standbild gespeichert",
                             "%n Standbilder gespeichert"],
    "Found %n device(s)…": ["%n Gerät gefunden…", "%n Geräte gefunden…"],
    "%n recording(s) found.": ["%n Aufnahme gefunden.", "%n Aufnahmen gefunden."],
    "%n network(s) found.": ["%n Netzwerk gefunden.", "%n Netzwerke gefunden."],
    "%n damaged frame(s) in the last ten seconds.\n\n"
    "Usually a weak Wi-Fi signal, or a bitrate set too low for the resolution. "
    "leolink repairs what it can — this is what it could not.": [
        "%n beschädigtes Bild in den letzten zehn Sekunden.\n\n"
        "Meist ein schwaches WLAN-Signal oder eine für die Auflösung zu "
        "niedrige Bitrate. leolink repariert, was es kann — das hier ging "
        "nicht mehr.",
        "%n beschädigte Bilder in den letzten zehn Sekunden.\n\n"
        "Meist ein schwaches WLAN-Signal oder eine für die Auflösung zu "
        "niedrige Bitrate. leolink repariert, was es kann — das hier ging "
        "nicht mehr."],

    # ── recorders ──
    "%1 answers for %n channel(s). Which of them should be added?": [
        "%1 antwortet für %n Kanal. Soll er hinzugefügt werden?",
        "%1 antwortet für %n Kanäle. Welche davon sollen hinzugefügt "
        "werden?"],
    "Added %n camera(s) from this recorder.": [
        "%n Kamera von diesem Rekorder hinzugefügt.",
        "%n Kameras von diesem Rekorder hinzugefügt."],
    # ── firmware: after the install ──
    'The camera has not answered for %n minute(s). It may still be installing; leave its power on and look again later.': [
        'Die Kamera hat seit %n Minute nicht geantwortet. Vielleicht installiert sie noch; lassen Sie sie am Strom und sehen Sie später wieder nach.',
        'Die Kamera hat seit %n Minuten nicht geantwortet. Vielleicht installiert sie noch; lassen Sie sie am Strom und sehen Sie später wieder nach.'],
    'The camera still reports %1 after %n minute(s).': [
        'Die Kamera meldet nach %n Minute immer noch %1.',
        'Die Kamera meldet nach %n Minuten immer noch %1.'],
    "This camera keeps its schedule in a form leolink does not know (%n entries rather than a week of hours), so it is left as it is. Change it in Reolink's own app.": [
        "Diese Kamera speichert ihren Zeitplan in einer Form, die leolink nicht kennt (%n Eintrag statt einer Woche in Stunden), daher bleibt er, wie er ist. Ändern Sie ihn in Reolinks eigener App.",
        "Diese Kamera speichert ihren Zeitplan in einer Form, die leolink nicht kennt (%n Einträge statt einer Woche in Stunden), daher bleibt er, wie er ist. Ändern Sie ihn in Reolinks eigener App.",
    ],
}
