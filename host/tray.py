"""An icon with a menu in the top bar, for window.py.

This speaks to the bar directly over D-Bus (StatusNotifierItem and com.canonical.dbusmenu), as GTK 4
has nothing for it. KDE and others show such icons by themselves, GNOME needs the extension
"AppIndicator and KStatusNotifierItem Support". Without a bar that shows them, nothing happens.
"""
from gi.repository import Gio, GLib

WATCHER = "org.kde.StatusNotifierWatcher"
ITEM, MENU = "/StatusNotifierItem", "/StatusNotifierItem/Menu"
INTERFACES = Gio.DBusNodeInfo.new_for_xml("""<node>
<interface name="org.kde.StatusNotifierItem">
  <property name="Category" type="s" access="read"/><property name="Id" type="s" access="read"/>
  <property name="Title" type="s" access="read"/><property name="Status" type="s" access="read"/>
  <property name="IconName" type="s" access="read"/><property name="IconThemePath" type="s" access="read"/>
  <property name="Menu" type="o" access="read"/><property name="ItemIsMenu" type="b" access="read"/>
  <method name="Activate"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
  <method name="SecondaryActivate"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
  <method name="ContextMenu"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
  <method name="Scroll"><arg type="i" direction="in"/><arg type="s" direction="in"/></method>
  <method name="ProvideXdgActivationToken"><arg type="s" direction="in"/></method>
  <signal name="NewStatus"><arg type="s"/></signal>
</interface>
<interface name="com.canonical.dbusmenu">
  <property name="Version" type="u" access="read"/><property name="TextDirection" type="s" access="read"/>
  <property name="Status" type="s" access="read"/><property name="IconThemePath" type="as" access="read"/>
  <method name="GetLayout"><arg type="i" direction="in"/><arg type="i" direction="in"/><arg type="as" direction="in"/>
    <arg type="u" direction="out"/><arg type="(ia{sv}av)" direction="out"/></method>
  <method name="GetGroupProperties"><arg type="ai" direction="in"/><arg type="as" direction="in"/>
    <arg type="a(ia{sv})" direction="out"/></method>
  <method name="GetProperty"><arg type="i" direction="in"/><arg type="s" direction="in"/>
    <arg type="v" direction="out"/></method>
  <method name="Event"><arg type="i" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="in"/>
    <arg type="u" direction="in"/></method>
  <method name="EventGroup"><arg type="a(isvu)" direction="in"/><arg type="ai" direction="out"/></method>
  <method name="AboutToShow"><arg type="i" direction="in"/><arg type="b" direction="out"/></method>
  <method name="AboutToShowGroup"><arg type="ai" direction="in"/><arg type="ai" direction="out"/>
    <arg type="ai" direction="out"/></method>
  <signal name="LayoutUpdated"><arg type="u"/><arg type="i"/></signal>
</interface></node>""").interfaces


class Tray:
    """on(what): called with "open", "look" when the menu opens, or the name of an entry"""

    def __init__(self, bus, title, icon, on):
        self.bus, self.on = bus, on
        self.available = False  # whether there is a bar that shows us
        self.token = None       # lets a window of ours come to the front
        self.entries, self.revision = [], 1
        self.properties = {
            "Category": GLib.Variant("s", "ApplicationStatus"), "Id": GLib.Variant("s", icon.stem),
            "Title": GLib.Variant("s", title), "Status": GLib.Variant("s", "Passive"),
            "IconName": GLib.Variant("s", icon.stem), "IconThemePath": GLib.Variant("s", str(icon.parent)),
            "Menu": GLib.Variant("o", MENU), "ItemIsMenu": GLib.Variant("b", False),
            # The same names mean something else for the menu
            "Version": GLib.Variant("u", 3), "TextDirection": GLib.Variant("s", "ltr")}
        if not bus:
            return
        for path, interface in zip((ITEM, MENU), INTERFACES):
            bus.register_object(path, interface, self.called, self.asked, None)
        # The bar may come and go, as with GNOME's lock screen
        Gio.bus_watch_name_on_connection(bus, WATCHER, Gio.BusNameWatcherFlags.NONE, self.appeared, self.vanished)

    def appeared(self, bus, name, owner):
        self.available = True
        bus.call(WATCHER, "/StatusNotifierWatcher", WATCHER, "RegisterStatusNotifierItem",
                 GLib.Variant("(s)", (bus.get_unique_name(),)), None, Gio.DBusCallFlags.NONE, -1, None, None)

    def vanished(self, bus, name):
        self.available = False

    def show(self, entries):
        """entries: (name, label, on or off or None, whether it can be chosen), or None for a line between them.
        Without any, the icon goes away."""
        if not self.bus:
            return
        status = GLib.Variant("s", "Active" if entries else "Passive")
        if entries and entries != self.entries:
            self.entries = entries
            self.revision += 1
            self.bus.emit_signal(None, MENU, "com.canonical.dbusmenu", "LayoutUpdated",
                                 GLib.Variant("(ui)", (self.revision, 0)))
        if status != self.properties["Status"]:
            self.properties["Status"] = status
            self.bus.emit_signal(None, ITEM, "org.kde.StatusNotifierItem", "NewStatus",
                                 GLib.Variant("(s)", (status.get_string(),)))

    def asked(self, bus, sender, path, interface, name):
        if path == MENU and name == "Status":
            return GLib.Variant("s", "normal")
        if path == MENU and name == "IconThemePath":
            return GLib.Variant("as", [])
        return self.properties[name]

    def entry(self, number):
        if number == 0:
            return {"children-display": GLib.Variant("s", "submenu")}
        entry = self.entries[number - 1]
        if entry is None:
            return {"type": GLib.Variant("s", "separator")}
        _, label, on, enabled = entry
        look = {"label": GLib.Variant("s", label), "enabled": GLib.Variant("b", enabled)}
        if on is not None:
            look |= {"toggle-type": GLib.Variant("s", "checkmark"), "toggle-state": GLib.Variant("i", on)}
        return look

    def event(self, number, kind):
        if kind == "clicked" and 0 < number <= len(self.entries) and self.entries[number - 1]:
            self.on(self.entries[number - 1][0])

    def called(self, bus, sender, path, interface, method, arguments, call):
        given, answer = arguments.unpack(), None
        numbers = range(len(self.entries) + 1)
        if method == "ProvideXdgActivationToken":
            self.token = given[0]
        elif method in ("Activate", "SecondaryActivate"):
            self.on("open")
        elif method == "GetLayout":
            below = [] if given[0] or given[1] == 0 else [
                GLib.Variant("(ia{sv}av)", (number, self.entry(number), [])) for number in numbers[1:]]
            number = given[0] if given[0] in numbers else 0
            answer = GLib.Variant("(u(ia{sv}av))", (self.revision, (number, self.entry(number), below)))
        elif method == "GetGroupProperties":
            answer = GLib.Variant("(a(ia{sv}))", ([(n, self.entry(n)) for n in given[0] or numbers if n in numbers],))
        elif method == "GetProperty":
            value = self.entry(given[0]).get(given[1]) if given[0] in numbers else None
            answer = GLib.Variant("(v)", (value or GLib.Variant("s", ""),))
        elif method == "Event":
            self.event(given[0], given[1])
        elif method == "EventGroup":
            for number, kind, *_ in given[0]:
                self.event(number, kind)
            answer = GLib.Variant("(ai)", ([],))
        elif method == "AboutToShow":
            self.on("look")
            answer = GLib.Variant("(b)", (False,))
        elif method == "AboutToShowGroup":
            self.on("look")
            answer = GLib.Variant("(aiai)", ([], []))
        call.return_value(answer)
