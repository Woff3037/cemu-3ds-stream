#!/usr/bin/python3
"""Offers the PC's Wii U games to the 3DS.

games.py list FOLDER   finds the games and writes FOLDER/apps.json, the list that
                       Sunshine shows on the 3DS. Prints "changed" if it is new.
games.py play FOLDER ID   asks the running cemu3ds.sh to switch to that game.
games.py close FOLDER     asks it to close the game, if a 3DS wants that.

Games are looked for in ~/Games/roms/wiiu and in the game folders set in Cemu, or
only in $CEMU3DS_GAMES (folders separated by colons) if that is set.
"""
import hashlib
import json
import os
import re
import socket
import sys
import unicodedata
import xml.etree.ElementTree as ET
from pathlib import Path

CEMU_SETTINGS = Path.home() / ".var/app/info.cemu.Cemu/config/Cemu/settings.xml"
CONTROL = Path(os.environ.get("XDG_RUNTIME_DIR", "/run/user/%d" % os.getuid())) / "cemu-3ds-stream/control"


def folders():
    if os.environ.get("CEMU3DS_GAMES"):
        return [Path(f) for f in os.environ["CEMU3DS_GAMES"].split(":") if f]
    found = [Path.home() / "Games/roms/wiiu"]
    try:
        found += [Path(e.text) for e in ET.parse(CEMU_SETTINGS).findall("GamePaths/Entry") if e.text]
    except (OSError, ET.ParseError):
        pass
    return found


def clean(name):
    """A tidy name in the plain letters that the 3DS console can show."""
    name = re.sub(r"\s*[\[(][^\])]*[\])]", "", name).replace("_", " ")
    name = unicodedata.normalize("NFKD", name.replace("™", "").replace("®", ""))
    name = " ".join(name.encode("ascii", "ignore").decode().split())
    return name.title().replace("'S", "'s") if name.isupper() else name


def is_game(tmd):
    """Updates and add-ons look the same on disk, but cannot be started."""
    try:
        with open(tmd, "rb") as f:
            f.seek(0x18C)
            return f.read(4) in (b"\x00\x05\x00\x00", b"\x00\x05\x00\x02")
    except OSError:
        return False


def long_name(folder):
    try:
        text = ET.parse(folder / "meta/meta.xml").findtext("longname_en") or ""
        return " ".join(text.split())
    except (OSError, ET.ParseError):
        return ""


def search(folder, depth=3):
    """Yields (name, file to start) for every game below the folder."""
    try:
        entries = sorted(folder.iterdir())
    except OSError:
        return
    if folder / "title.tmd" in entries:
        if is_game(folder / "title.tmd"):
            yield clean(folder.name), folder / "title.tmd"
        return
    programs = sorted((folder / "code").glob("*.rpx"))
    if programs:
        yield clean(long_name(folder) or folder.name), programs[0]
        return
    for entry in entries:
        if entry.is_dir():
            if depth:
                yield from search(entry, depth - 1)
        elif entry.suffix.lower() in (".wua", ".wud", ".wux", ".rpx"):
            yield clean(entry.stem), entry


def list_games(state):
    games = {}
    for folder in folders():
        for name, path in search(folder):
            games[hashlib.sha1(str(path).encode()).hexdigest()[:12]] = (name or "Unnamed game", str(path))
    names = [name for name, _ in games.values()]
    apps = []
    for key, (name, path) in sorted(games.items(), key=lambda g: g[1][0].lower()):
        if names.count(name) > 1:
            name += f" ({Path(path).suffix[1:]} {key[:3]})"
        apps.append((name, key))
    if not apps:
        apps = [("Cemu (no games found)", "none")]

    me = Path(__file__).resolve()
    # Sunshine only passes the choice on. It does not run the game itself, so the
    # game survives when Sunshine restarts or the 3DS goes away. "undo" is for "quit" on the 3DS.
    text = json.dumps({"env": {}, "apps": [
        {"name": name, "prep-cmd": [{"do": f'"{me}" play "{state}" {key}',
                                     "undo": f'"{me}" close "{state}"'}]}
        for name, key in apps]}, indent=2)
    (state / "games.json").write_text(json.dumps({key: path for key, (_, path) in games.items()}, indent=2))
    apps_file = state / "apps.json"
    if not apps_file.exists() or apps_file.read_text() != text:
        apps_file.write_text(text)
        print("changed")


def tell(wish):
    fd = os.open(CONTROL, os.O_WRONLY | os.O_NONBLOCK)  # fails at once if nobody listens
    os.write(fd, (wish + "\n").encode())
    os.close(fd)


def play(state, key):
    tell("" if key == "none" else json.loads((state / "games.json").read_text())[key])


def close(state):
    """Sunshine also asks for this when it ends or restarts. By then, it does not listen any more,
    and the game has to stay open."""
    port = re.search(r"^port *= *(\d+)", (state / "sunshine.conf").read_text(), re.M)
    try:
        socket.create_connection(("127.0.0.1", int(port[1]) if port else 47989), 2).close()
    except OSError:
        return
    tell("close")


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "list":
        list_games(Path(sys.argv[2]).resolve())
    elif len(sys.argv) == 4 and sys.argv[1] == "play":
        play(Path(sys.argv[2]), sys.argv[3])
    elif len(sys.argv) == 3 and sys.argv[1] == "close":
        close(Path(sys.argv[2]))
    else:
        sys.exit(__doc__)
