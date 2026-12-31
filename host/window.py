#!/usr/bin/python3
"""The window behind the icon on the PC (see desktop.sh). It starts everything, and shows and changes
what cemu3ds.sh and hotspot.sh are doing. Closing it leaves everything running, and the icon in the
top bar too, if the bar can show one (see tray.py).

Usage: window.py          opens the window, or brings it to the front
       window.py stop     asks before it stops a running game
"""
import os, re, subprocess, sys, threading, time
from pathlib import Path

import gi
gi.require_version("Gtk", "4.0")
gi.require_version("Adw", "1")
from gi.repository import Adw, Gio, GLib, Gtk

from tray import Tray

HERE = Path(__file__).resolve().parent
STATE = Path(os.environ.get("CEMU3DS_STATE") or Path.home() / ".config/cemu-3ds-stream")
RUN = Path(os.environ["XDG_RUNTIME_DIR"]) / "cemu-3ds-stream"
TITLE = "Cemu 3DS Stream"
APP_ID = "io.github.woff3037.Cemu3dsStream"  # as in desktop.sh
LID = "Stay awake with the lid closed"
STATUS = "Status line on the 3DS"
# What this PC's own Wi-Fi does while the direct link is on: for hotspot.sh, in the list, and below it
WIFI_MODES = (
    ("both", "2.4 + 5 GHz", "This PC keeps its own Wi-Fi as it is, also on 5 GHz."),
    ("2.4ghz", "2.4 GHz", "This PC's own Wi-Fi leaves 5 GHz while the direct link is on, so its internet is slower."),
    ("off", "Off", "This PC's own Wi-Fi is off while the direct link is on, so there is no internet over Wi-Fi."))
SWITCH_3DS = "The 3DS has its own switch: HOME, then MICROPHONE."


def script(name, *args):
    done = subprocess.run([HERE / name, *args], capture_output=True, text=True, stdin=subprocess.DEVNULL)
    return done.returncode, done.stdout.strip(), done.stderr.strip()


def own_address():
    """The PC's address in its own network, or None"""
    def ip(*args):
        return subprocess.run(["ip", "-4", "route", *args], capture_output=True, text=True).stdout
    device = re.search(r"\bdev (\S+)", ip("show", "default"))
    address = device and re.search(r"\bsrc (\S+)", ip("get", "192.0.2.1", "oif", device[1]))
    return address and address[1]


def sound_works():
    log = RUN / "sound.out"  # from sound.sh
    return not (log.exists() and re.search(r"^sound: (no answer|stopped)", log.read_text(), re.M))


def look():
    """What is going on right now"""
    network = re.match(r"Network: +(\S+)", script("hotspot.sh", "status")[1])
    link = bool(network)
    microphone = script("cemu3ds.sh", "microphone")[1]
    return {"host": script("cemu3ds.sh", "status")[1], "sound": sound_works(), "paused": (RUN / "paused").exists(), "link": link,
            "network": network and network[1],
            "address": None if link else own_address(),
            "microphone": microphone == "anywhere" or microphone == "on" and link,
            "wifi_mode": script("hotspot.sh", "own-wifi")[1], "lid": script("lid.sh", "status")[1],
            "status_line": script("cemu3ds.sh", "status-line")[1] == "on",
            "no_password": script("hotspot.sh", "no-password")[1] == "on"}


def start_host():
    """Returns what went wrong, or None"""
    if script("cemu3ds.sh", "status")[1] == "off":
        RUN.mkdir(exist_ok=True)
        with open(RUN / "start.out", "w") as out:
            host = subprocess.Popen([HERE / "cemu3ds.sh"], stdin=subprocess.DEVNULL, stdout=out, stderr=out,
                                    start_new_session=True)
        for _ in range(10):
            time.sleep(0.3)
            if host.poll() is not None:
                return "It did not start.\n\n" + "\n".join((RUN / "start.out").read_text().splitlines()[-3:])
            if script("cemu3ds.sh", "status")[1] != "off":
                break
    for _ in range(75):
        conf = STATE / "sunshine.conf"
        port = re.search(r"^port *= *(\d+)", conf.read_text() if conf.exists() else "", re.M)
        if subprocess.run(["ss", "-lntH", f"sport = :{port[1] if port else 47989}"], capture_output=True).stdout:
            return None
        time.sleep(0.2)
    return f"The stream does not answer. Details are in {RUN}/sunshine.out"


def hotspot(*args):
    """Returns what went wrong, or None"""
    code, _, errors = script("hotspot.sh", *args)
    # Without the noise of a cancelled password question
    noise = r"Error executing command as another user|This incident|The hotspot did not start|Nothing was changed"
    return "\n".join(line for line in errors.splitlines() if not re.match(noise, line)) if code or errors else None


def start_link():
    code, missing, _ = script("needs.sh", "nmcli:NetworkManager", "pkexec:polkit", "iw:iw", "nft:nftables",
                              "wpa_supplicant:wpa_supplicant", "dnsmasq:dnsmasq")
    if code:
        return missing
    return hotspot("start", str(RUN / "lock"))


class Window(Adw.ApplicationWindow):
    def __init__(self, app):
        super().__init__(application=app, title=TITLE, default_width=460, default_height=750)
        self.busy = 0         # while something is going on, the switches show what was asked for
        self.syncing = False  # while the switches follow the real state
        self.changes = 0      # so that an older look at the state does not count any more
        self.now = None
        self.waited = 0       # seconds since the last look
        self.problem = None   # why the last start failed

        self.heading = Gtk.Label(css_classes=["title-2"], wrap=True, justify=Gtk.Justification.CENTER)
        self.text = Gtk.Label(wrap=True, justify=Gtk.Justification.CENTER)
        self.again = Gtk.Button(label="Start again", halign=Gtk.Align.CENTER, css_classes=["pill", "suggested-action"])
        self.again.connect("clicked", lambda _: self.start())
        self.link = self.switch("Direct link", "", self.change_link)
        self.no_password = self.switch("Do not ask for the password", "", self.change_no_password)
        self.first = Adw.ActionRow(title="First time only", subtitle_selectable=True)
        self.wifi_mode = Adw.ComboRow(title="Wi-Fi mode", model=Gtk.StringList.new([name for _, name, _ in WIFI_MODES]))
        self.wifi_mode.connect("notify::selected", lambda *_: self.syncing or self.change_wifi_mode())
        self.microphone = self.switch("Microphone", "", self.change_microphone)
        self.lid = self.switch(LID, "Only once: when you open the lid again, this goes off. "
                               "If this PC gets too hot meanwhile, it goes to sleep.", self.change_lid)

        self.status_line = self.switch(STATUS, "This PC's battery and heat, the direct link and the time, below the "
                                       "GamePad picture.", self.change_status_line)

        blank = Gtk.Button(label="Turn the screen off", css_classes=["pill"], hexpand=True)
        blank.connect("clicked", lambda _: self.work(lambda: script("desktop.sh", "blank")))
        stop = Gtk.Button(label="Stop", css_classes=["pill", "destructive-action"], hexpand=True)
        stop.connect("clicked", lambda _: self.stop())
        self.buttons = Gtk.Box(spacing=12, homogeneous=True)
        self.buttons.append(blank)
        self.buttons.append(stop)

        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=18, margin_start=18, margin_end=18,
                      margin_top=6, margin_bottom=18)
        for part in (self.heading, self.text, self.again,
                     self.group(self.link, self.first, self.no_password, self.wifi_mode),
                     self.group(self.status_line, self.microphone, self.lid), self.buttons,
                     Gtk.Label(label="You can close this window. Everything keeps running until you choose Stop.",
                               wrap=True, justify=Gtk.Justification.CENTER, css_classes=["dim-label", "caption"])):
            box.append(part)
        view = Adw.ToolbarView(content=Gtk.ScrolledWindow(child=box, hscrollbar_policy=Gtk.PolicyType.NEVER))
        view.add_top_bar(Adw.HeaderBar())
        self.set_content(view)
        self.show_state(None)
        GLib.timeout_add_seconds(3, self.watch)
        self.connect("close-request", self.closing)

    def switch(self, title, subtitle, change):
        row = Adw.SwitchRow(title=title, subtitle=subtitle)
        row.connect("notify::active", lambda *_: self.syncing or change(row.get_active()))
        return row

    @staticmethod
    def group(*rows):
        group = Adw.PreferencesGroup()
        for row in rows:
            group.add(row)
        return group

    # --- showing what is going on

    def show_state(self, now, heading=None, text=None):
        """now: from look(), or None while nothing is known"""
        self.now = now
        host = now["host"] if now else None
        if host == "playing" and now["paused"]:
            heading = "The game is paused until the 3DS is back"
        if host in ("off", "waiting") and self.problem:
            heading, text = "Something went wrong", GLib.markup_escape_text(self.problem)
        self.heading.set_label(heading or {None: "Starting…", "off": "Stopped", "playing": "A game is running"}.get(
            host, "Ready for the 3DS"))
        if text is None and now and host != "off":
            if now["link"]:
                text = "In the app on the 3DS, choose <b>direct link</b>."
            elif now["address"]:
                text = (f"In the app on the 3DS, choose <b>{now['address']}</b>. "
                        "If it is not in the list, choose <b>new</b> and enter it.")
            else:
                text = "This PC is not connected to a network, so turn on the direct link."
            if not now["sound"]:
                text += ("\n\n<b>The sound does not work, and games can freeze without it.</b> Choose Stop, and then "
                         f"start again. Details are in {RUN}/sound.out")
        self.text.set_markup(text or "")
        self.text.set_visible(bool(text))
        self.text.set_selectable(host == "off")  # to copy a command from it
        self.again.set_visible(host == "off")
        self.show_tray()
        for part in (self.link, self.no_password, self.wifi_mode, self.status_line, self.microphone, self.lid,
                     self.buttons):
            part.set_sensitive(host not in (None, "off"))
        if not now:
            return
        if host == "off" and not self.get_visible():
            self.get_application().quit()
        self.syncing = True
        self.link.set_active(now["link"])
        self.no_password.set_active(now["no_password"])
        mode = [key for key, _, _ in WIFI_MODES].index(now["wifi_mode"] or "both")
        self.wifi_mode.set_selected(mode)
        self.wifi_mode.set_subtitle(WIFI_MODES[mode][2])
        self.microphone.set_active(now["microphone"])
        self.status_line.set_active(now["status_line"])
        self.lid.set_active(now["lid"] == "on")
        self.lid.set_visible(now["lid"] != "none")
        self.syncing = False
        self.link.set_subtitle("The 3DS connects straight to this PC." +
                               ("" if now["no_password"] else " Needs your password."))
        self.no_password.set_subtitle("All your programs can switch the direct link, but do nothing else as admin."
                                      if now["no_password"] else "This PC asks one last time, and then never again "
                                      "for the direct link.")
        self.first.set_visible(now["link"])
        if now["link"]:
            password = (STATE / "hotspot-password").read_text().strip()
            self.first.set_subtitle(f"In the 3DS's internet settings, add the network <b>{now['network']}</b> "
                                    f"with the password <b>{password}</b>.")
        exposed = now["microphone"] and not now["link"]
        self.microphone.set_subtitle("Others in this network could listen. " + SWITCH_3DS if exposed else
                                     SWITCH_3DS if now["microphone"] else "Games cannot hear you.")
        (self.microphone.add_css_class if exposed else self.microphone.remove_css_class)("warning")

    def show_tray(self):
        now = self.now
        running = now and now["host"] != "off"
        free = bool(running and not self.busy)
        self.get_application().tray.show(running and [
            ("state", self.heading.get_label(), None, False), None, ("open", "Open", None, True),
            ("link", "Direct link", now["link"], free), ("microphone", "Microphone", now["microphone"], free),
            *([] if now["lid"] == "none" else [("lid", LID, now["lid"] == "on", free)]),
            ("blank", "Turn the screen off", None, True), None, ("stop", "Stop", None, free)])

    def chosen(self, entry):
        """Something in the menu of the icon in the top bar"""
        if entry == "open":
            self.open()
        elif entry == "look":
            self.waited = 60
            self.watch()
        elif entry == "blank":
            self.work(lambda: script("desktop.sh", "blank"))
        elif self.busy or not self.now:
            self.open()
        elif entry == "stop":
            self.stop()
        else:
            row = {"link": self.link, "microphone": self.microphone, "lid": self.lid}[entry]
            row.set_active(not row.get_active())

    def open(self):
        tray = self.get_application().tray
        if tray.token:
            self.set_startup_id(tray.token)
            tray.token = None
        self.present()

    def closing(self, _):
        if self.get_application().tray.available and self.now and self.now["host"] != "off":
            self.set_visible(False)
            return True
        return False

    def watch(self):
        self.waited += 3
        seen = self.get_mapped() and not self.is_suspended()
        if not self.busy and self.waited >= (3 if seen else 15):
            self.waited = 0
            self.work(look, self.show_state, quiet=True)
        return True

    def work(self, job, then=None, quiet=False):
        """Runs job() without freezing the window, then passes on what it returned"""
        if not quiet:
            self.busy += 1
            self.changes += 1
        changes = self.changes

        def finish(result):
            if quiet and (self.busy or self.changes != changes):
                return  # something newer is going on
            if not quiet:
                self.busy -= 1
            if then:
                then(result)

        threading.Thread(target=lambda: GLib.idle_add(finish, job()), daemon=True).start()

    def refresh(self, problem=None):
        if problem:
            self.ask("That did not work", problem, {"close": "Close"})
        self.work(look, self.show_state)

    def ask(self, heading, body, answers, then=None, careful=None):
        """answers: the first one is for closing the question, and usually changes nothing"""
        first = next(iter(answers))
        dialog = Adw.AlertDialog(heading=heading, body=body, close_response=first, default_response=first)
        for name, label in answers.items():
            dialog.add_response(name, label)
        if careful:
            dialog.set_response_appearance(careful, Adw.ResponseAppearance.DESTRUCTIVE)
        self.busy += 1

        def answered(_, answer):
            dialog.disconnect(handler)  # only the first answer counts
            self.busy -= 1
            if then:
                then(answer)

        handler = dialog.connect("response", answered)
        self.question = dialog
        self.open()
        dialog.present(self)

    # --- changing it

    def start(self):
        self.problem = None
        self.show_state(None)

        def started(problem):
            self.problem = problem
            self.refresh()

        self.work(start_host, started)

    def change_link(self, on):
        self.link.set_sensitive(False)
        self.heading.set_label("Turning the direct link on…" if on else "Turning the direct link off…")
        self.show_tray()
        if on:
            self.work(start_link, self.refresh)
        else:
            self.work(lambda: script("hotspot.sh", "stop"), lambda _: self.refresh())

    def change_no_password(self, on):
        self.work(lambda: hotspot("no-password", "on" if on else "off"), self.refresh)

    def change_microphone(self, on):
        def save(value):
            self.work(lambda: script("cemu3ds.sh", "microphone", value), lambda _: self.refresh())

        if on and not self.now["link"]:
            self.ask("Others could listen", "Without the direct link, the sound of the microphone is not encrypted. "
                     "Others in this network could listen to the people around the 3DS.\n\nOnly turn it on in a "
                     "network where you trust everybody. It goes off again when you choose Stop.",
                     {"no": "Leave it off", "yes": "Turn it on anyway"},
                     lambda answer: save("anywhere") if answer == "yes" else self.refresh(), careful="yes")
        else:
            save("on" if on else "off")

    def change_status_line(self, on):
        self.work(lambda: script("cemu3ds.sh", "status-line", "on" if on else "off"), lambda _: self.refresh())

    def change_lid(self, on):
        def change():
            code, _, errors = script("lid.sh", "on" if on else "off")
            return errors if code else None

        self.work(change, self.refresh)

    def change_wifi_mode(self):
        mode, name, effect = WIFI_MODES[self.wifi_mode.get_selected()]
        if mode == self.now["wifi_mode"]:
            return

        def save(answer):
            if answer == "no":
                self.refresh()
                return
            self.work(lambda: script("hotspot.sh", "own-wifi", mode) and
                      (start_link() if answer == "now" else None), self.refresh)

        if mode == "both" and not self.now["link"]:
            save("later")
            return
        body = effect
        if mode == "off":
            body += " Downloads, calls and everything else that needs it stop meanwhile."
        if mode != "both":
            body += "\n\nOnly use it if the 3DS loses the connection."
        answers = {"no": "Cancel", "later": "Use it from next time" if self.now["link"] else "Use it"}
        if self.now["link"]:
            body += "\n\nUsing it now restarts the hotspot and interrupts the stream, but the game stays open."
            answers["now"] = "Use it now"
        self.ask(f"Change the Wi-Fi mode to {name}?", body, answers, save)

    def stop(self):
        def stop_now():
            self.show_state(None, "Stopping…")
            self.work(lambda: script("desktop.sh", "stop", "now"), lambda _: self.get_application().quit())

        def decide(host):
            if host != "playing":
                stop_now()
                return
            self.ask("A game is still running", "Anything you have not saved in it is lost.",
                     {"no": "Keep playing", "yes": "Stop"},
                     lambda answer: stop_now() if answer == "yes" else self.refresh(), careful="yes")

        self.work(lambda: script("cemu3ds.sh", "status")[1], decide)


class App(Adw.Application):
    def __init__(self):
        super().__init__(application_id=APP_ID, flags=Gio.ApplicationFlags.HANDLES_COMMAND_LINE)

    def do_startup(self):
        Adw.Application.do_startup(self)
        self.tray = Tray(self.get_dbus_connection(), TITLE, HERE / "icons/cemu-3ds-stream-symbolic.svg",
                         lambda what: self.get_windows() and self.get_windows()[0].chosen(what))

    def do_command_line(self, line):
        window = self.get_active_window()
        new = window is None
        if new:
            window = Window(self)
        if line.get_arguments()[1:] == ["stop"]:
            window.stop()
        elif new or window.now and window.now["host"] == "off":
            window.start()
        window.present()
        return 0


if __name__ == "__main__":
    sys.exit(App().run(sys.argv))
