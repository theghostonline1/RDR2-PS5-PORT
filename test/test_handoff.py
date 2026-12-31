#!/usr/bin/env python3
"""The launcher's side of the payload: settings put into its file before it is sent, starting the
game once the launcher has closed, and the report the launcher shows."""
import json
import os
import shutil
import socket
import sqlite3
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import fake_rdr2 as rs  # noqa: E402
import run_tests_combined as t  # noqa: E402

AMERICAN = os.environ.get("RDR2_TITLE") == "CUSA03041"  # run_all.sh runs this for both copies
STARTS = sys.argv[1:] == ["starts"]  # only start_checks, which run_all.sh runs beside the rest
rs.PORT = 47973 + AMERICAN + 2 * STARTS
MARK = b"RDR2PS5PORT/one\0"
NO_GAME, RDR2 = t.NO_GAME, t.RDR2
TITLE = RDR2[1]
FONTS = ("oswald-latin-700-normal.ttf", "texgyreheroscn-bold.otf", "texgyreheroscn-regular.otf")


def filled(exe, tell=0, play=0, launcher=b"", settings=b"", name="filled"):
    """The payload as the launcher sends it. `name`: another file, for a second one beside it."""
    data = bytearray(open(exe, "rb").read())
    assert data.count(MARK) == 1, data.count(MARK)
    at = data.index(MARK) + 16
    block = struct.pack("<HH12s8000s", tell, play, launcher, settings)
    data[at:at + len(block)] = block
    out = f"{exe}-{name}"
    with open(out, "wb") as f:
        f.write(data)
    os.chmod(out, 0o755)
    subprocess.run(["codesign", "-f", "-s", "-", out], check=True, capture_output=True)
    return out


def report(exe):
    """What `tell` sends back."""
    srv = socket.socket()
    srv.bind(("127.0.0.1", 0))
    srv.listen(1)
    srv.settimeout(20)
    got = []

    def take():
        c, _ = srv.accept()
        while chunk := c.recv(65536):
            got.append(chunk)
    th = threading.Thread(target=take)
    th.start()
    p = subprocess.run([filled(exe, tell=srv.getsockname()[1])], capture_output=True, text=True, timeout=30)
    th.join()
    srv.close()
    return p, b"".join(got).split(b"\0")


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def png(w, h, colour):
    """A PNG file; colour(x, y) -> 3 bytes."""
    rows = b"".join(b"\0" + b"".join(colour(x, y) for x in range(w)) for y in range(h))

    def part(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return (b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            part(b"IDAT", zlib.compress(rows)) + part(b"IEND", b""))


def artwork_checks(tmp, exe, ini):
    """The launcher in the game's artwork: made before the report goes out. After tile_checks."""
    ours, app = os.path.join(tmp, "launcher"), os.path.join(tmp, "app", "PPSA91899")
    art, meta = os.path.join(tmp, "pictures", TITLE), os.path.join(tmp, "pictures", "PPSA91899")
    shown = [os.path.join(d, f) for d, names in ((os.path.join(ours, "sce_sys"), ("icon0.png", "pic0.dds", "pic1.dds")),
                                                 (os.path.join(app, "sce_sys"), ("icon0.png", "pic0.dds", "pic1.dds")),
                                                 (app, ("icon0.png",)), (meta, ("icon0.png", "pic0.dds"))) for f in names]
    made = [os.path.join(ours, "assets", f) for f in ("game1.pic", "game1.png")]
    for path in shown:
        write(path, b"painted")
    write(os.path.join(ours, "assets/game/label"), bytes(i // 96 % 2 * 255 for i in range(512 * 96)))
    read = lambda path: open(path, "rb").read()  # noqa: E731
    left = lambda: [f for d, _, files in os.walk(tmp) for f in files if f.endswith(".part")]  # noqa: E731

    t.scenario("the artwork: a copy without the two pictures")
    p, got = report(exe)
    t.check("the launcher stays as it is", p.returncode == 0 and got[0] == TITLE.encode() and not any(map(os.path.exists, made)) and
            read(shown[0]) == b"painted" and not left(), p.stdout)

    plain = lambda x, y: bytes((200, 10, 20)) if (x // 9 + y // 9) % 2 else bytes((190, 20, 10))  # noqa: E731
    write(os.path.join(art, "pic0.png"), png(960, 540, plain))
    write(os.path.join(art, "pic1.png"), png(960, 540, lambda x, y: b"\xff\xff\xff" if 60 < x < 400 and 120 < y < 250 else plain(x, y)))
    open(ini, "w").write("fps=30\ntile=0\n")
    t.scenario("the artwork: turned off")
    report(exe)
    t.check("nothing made", not any(map(os.path.exists, made)) and read(shown[0]) == b"painted")

    open(ini, "w").write("fps=30\n")
    t.scenario("the artwork")
    p, got = report(exe)
    data = read(made[0])
    size = struct.unpack("<4i", data[4:20])
    t.check("behind the launcher, with the name", data[:4] == b"PIC1" and size[:3] == (1920, 1080, 660) and
            len(data) == 20 + 1920 * 1080 * 3 + size[2] * size[3] * 4 and size[3] in range(245, 262), size)
    icon = read(made[1])
    t.check("on every copy of its tile", icon[:4] == b"\x89PNG" and
            all(read(f) == (icon if f.endswith("png") else b"pic0.dds" * 9) for f in shown), [len(read(f)) for f in shown])
    t.check("nothing half written, nothing where there was nothing", not left() and not os.path.exists(os.path.join(meta, "pic1.dds")))
    t.check("not a word", p.returncode == 0 and "TOAST" not in p.stdout, p.stdout)

    t.scenario("the artwork: once is enough, and a new launcher gets it back")
    before = [os.stat(f).st_mtime_ns for f in made + shown[1:]]
    write(shown[0], b"painted")
    report(exe)
    t.check("only what changed is written", [os.stat(f).st_mtime_ns for f in made + shown[1:]] == before and read(shown[0]) == icon)


def tile_checks(tmp, exe, ini):
    """The game's own PS5 tile, made when the launcher asks for its report."""
    ours, tile = os.path.join(tmp, "launcher"), os.path.join(tmp, "homebrew", "PPSA91898")
    art = os.path.join(tmp, "pictures", TITLE)
    game = os.path.join(HERE, "..", "launcher", "game")
    parts = {"eboot.bin": os.urandom(200000), "sce_module/libc.prx": os.urandom(65536),
             "assets/rdr2-ps5-port.elf": b"payload one", **{"assets/" + f: f.encode() * 7 for f in FONTS},
             "assets/game/start": open(os.path.join(game, "start"), "rb").read(),
             "assets/game/param.json": open(os.path.join(game, "param.json"), "rb").read()}
    for name, data in parts.items():
        write(os.path.join(ours, name), data)
    os.makedirs(os.path.dirname(tile), exist_ok=True)
    con = t.Console(tmp, [NO_GAME, RDR2])  # puts the installed game back
    con.close()

    def there():
        return {os.path.relpath(os.path.join(d, f), tile): open(os.path.join(d, f), "rb").read()
                for d, _, files in os.walk(tile) for f in files}

    t.scenario("the game's tile: the launcher's folder isn't known")
    p, got = report(exe)
    t.check("no tile, the report is as ever", p.returncode == 0 and got[0] == TITLE.encode() and not there(), got[:2])

    write(os.path.join(tmp, "app", "PPSA91899", "mount.lnk"), ours.encode())
    t.scenario("the game's tile: no picture yet")
    p, _ = report(exe)
    t.check("it says so and there's no title", "couldn't be made" in p.stdout and "sce_sys/param.json" not in there(), p.stdout)

    for name in ("icon0.png", "pic0.dds", "snd0.at9"):
        write(os.path.join(art, name), name.encode() * 9)
    open(ini, "w").write("fps=30\ntile=0\n")
    t.scenario("the game's tile: turned off")
    p, _ = report(exe)
    t.check("none", "sce_sys/param.json" not in there() and "TOAST" not in p.stdout, p.stdout)

    open(ini, "w").write("fps=30\n")
    t.scenario("the game's tile")
    p, _ = report(exe)
    want = {"eboot.bin": parts["eboot.bin"], "sce_module/libc.prx": parts["sce_module/libc.prx"],
            "assets/rdr2-ps5-port.elf": b"payload one", "assets/start": parts["assets/game/start"],
            **{"assets/" + f: f.encode() * 7 for f in FONTS},
            "sce_sys/param.json": parts["assets/game/param.json"], "sce_sys/icon0.png": b"icon0.png" * 9,
            "sce_sys/pic0.dds": b"pic0.dds" * 9, "sce_sys/pic1.dds": b"pic0.dds" * 9, "sce_sys/snd0.at9": b"snd0.at9" * 9}
    t.check("the launcher's program with the game's pictures, and nothing half written", there() == want, sorted(there()))
    t.check("it says so once", "PS5 tile of its own" in p.stdout, p.stdout)
    t.check("every user can read it", all(os.stat(os.path.join(d, f)).st_mode & 0o777 == 0o777
                                          for d, _, files in os.walk(tile) for f in files))
    data = json.loads(want["sce_sys/param.json"])
    t.check("a PS5 title with the game's name", data["titleId"] == "PPSA91898" and data["contentId"][7:16] == "PPSA91898" and
            data["localizedParameters"]["en-US"]["titleName"] == "Red Dead Redemption 2", data)

    t.scenario("the game's tile: a newer launcher, and a picture of your own")
    write(os.path.join(ours, "assets/rdr2-ps5-port.elf"), b"payload two")
    write(os.path.join(tile, "sce_sys/icon0.png"), b"mine")
    p, _ = report(exe)
    want["assets/rdr2-ps5-port.elf"], want["sce_sys/icon0.png"] = b"payload two", b"mine"
    t.check("the program follows, the picture stays, not a word", there() == want and "TOAST" not in p.stdout, p.stdout)


def shelf_checks(tmp, exe, ini):
    """Which tiles the home screen shows. After tile_checks: the game's own PS5 tile is made."""
    path = os.path.join(tmp, "app.db")
    db = sqlite3.connect(path, isolation_level=None)
    db.execute("CREATE TABLE tbl_iconinfo_0415175948 (titleId TEXT NOT NULL, dispLocation INT, visible INT, PRIMARY KEY(titleId))")
    db.executemany("INSERT INTO tbl_iconinfo_0415175948 VALUES(?,?,1)",
                   [(x, 138) for x in (TITLE, "PPSA91898", "PPSA91899", "PPSA00001")])
    # another player, who has the game on a disc that isn't in: the console hid that one itself
    db.execute("CREATE TABLE tbl_iconinfo_0000000077 (titleId TEXT NOT NULL, dispLocation INT, visible INT, PRIMARY KEY(titleId))")
    db.executemany("INSERT INTO tbl_iconinfo_0000000077 VALUES(?,?,?)",
                   [(TITLE, 139, 0), ("PPSA91898", 138, 1), ("PPSA91899", 138, 1)])
    other = lambda: "".join(str(n) for n, in db.execute(  # noqa: E731
        "SELECT visible FROM tbl_iconinfo_0000000077 ORDER BY titleId DESC"))  # launcher, PS5 tile, game

    playing, used = [], [""]  # what is there while the game is open; what it was started from

    def ask(*sql):  # the console's side has its own threads
        with sqlite3.connect(path, isolation_level=None) as own:
            return own.execute(*sql).fetchall()

    def shows_it():  # the PS5 does this at every start, and with the launcher that has just closed
        ask("UPDATE tbl_iconinfo_0415175948 SET visible=1 WHERE titleId IN(?,?)", (TITLE, used[0]))

    def play(settings, launcher=b"PPSA91899", start=shows_it, by_hand=False):
        used[0] = launcher.decode()
        con = t.Console(tmp, [NO_GAME, RDR2])
        if not by_hand:
            con.fg_seq, con.launcher_looks = [NO_GAME], 2
        playing.clear()
        con.on_start, con.game_looks = start, 3
        con.on_look = lambda: playing.append(shown())
        rc, toasts, log = t.run(filled(exe, play=not by_hand, launcher=launcher, settings=settings), tmp, con, keep=True, settings=None)
        return rc == 0 and con.started_titles == [(TITLE, 0)][by_hand:], toasts, log
    shown = lambda: "".join(str(n) for n, in ask(  # noqa: E731
        "SELECT visible FROM tbl_iconinfo_0415175948 ORDER BY titleId=? DESC, titleId DESC", (TITLE,)))  # game, launcher, PS5 tile, another

    t.scenario("the home screen's tiles: as they come")
    ok, toasts, log = play(b"fps=30\n")
    t.check("the game starts, nothing is hidden or said", ok and shown() == "1111" and "home screen" not in log, log)
    t.check("and it doesn't wait for the game to close", not playing, playing)
    t.scenario("the home screen's tiles: game and launcher")
    ok, toasts, log = play(b"fps=30\ntiles=1\n")
    t.check("the PS4 game's is there while it runs", ok and playing == ["1111"] * 3, playing)
    t.check("and hidden once it is closed", shown() == "0111" and log.index("tiles=1") > log.index("asked the console to start"), log)
    t.check("no word about the launcher", not t.has(toasts, "Triangle"), toasts)
    ok, toasts, log = play(b"", start=None)
    t.check("it comes back for the next start, whatever the console does", ok and playing == ["1111"] * 3 and shown() == "0111" and
            "until the game is closed" in log, (playing, shown()))
    shows_it()
    ok, toasts, log = play(b"", by_hand=True)
    t.check("a game started by hand: the same", ok and playing == ["1111"] * 3 and shown() == "0111", (playing, shown()))
    t.scenario("the home screen's tiles: game only")
    ok, toasts, log = play(b"fps=30\ntiles=2\n")
    t.check("the launcher's goes first, for every player", ok and playing == ["1011"] * 3, playing)
    t.check("only the PS5 tile is left", shown() == "0011" and other() == "010", (shown(), other()))
    t.check("the start's message says how to get to the launcher, and so does the log", sum("hold Triangle" in x for x in toasts) == 1 and
            "hold Triangle" in toasts[-1] and "quality mode" in toasts[-1] and "hold Triangle" in log, toasts)
    ours, tile = os.path.join(tmp, "launcher"), os.path.join(tmp, "homebrew", "PPSA91898")
    write(os.path.join(ours, "assets/rdr2-ps5-port.elf"), b"payload three")
    db.execute("UPDATE tbl_iconinfo_0415175948 SET visible=1 WHERE titleId='PPSA91899'")  # an update put it back
    ok, toasts, log = play(b"", b"PPSA91898")
    t.check("started from the PS5 tile: hidden again, and it follows an update", ok and shown() == "0011" and
            open(os.path.join(tile, "assets/rdr2-ps5-port.elf"), "rb").read() == b"payload three", shown())
    ok, toasts, log = play(b"", b"PPSA91898")
    t.check("and again at every start", ok and sum("hold Triangle" in x for x in toasts) == 1 and len(toasts) == 1, toasts)
    shows_it()  # the console was switched off while playing
    p, _ = report(exe)
    t.check("opening the launcher's pages hides it too", p.returncode == 0 and shown() == "0011", shown())
    t.scenario("the home screen's tiles: without the PS5 tile")
    db.execute("DELETE FROM tbl_iconinfo_0415175948 WHERE titleId='PPSA91898'")
    ok, toasts, log = play(b"")
    t.check("the others come back", ok and shown() == "111" and "isn't there yet" in log, log)
    db.execute("INSERT INTO tbl_iconinfo_0415175948 VALUES('PPSA91898',138,1)")
    play(b"")
    t.scenario("the home screen's tiles: all three again")
    ok, toasts, log = play(b"fps=30\ntiles=0\n")
    t.check("all there, and the disc's stays the console's business", ok and shown() == "1111" and other() == "110", (shown(), other()))
    t.scenario("the home screen's tiles: the console is busy with its list")
    db.execute("BEGIN EXCLUSIVE")
    con = t.Console(tmp, [NO_GAME, RDR2])
    con.fg_seq, con.launcher_looks = [NO_GAME], 2
    con.on_look = lambda: None
    rc, toasts, log = t.run(filled(exe, play=1, launcher=b"PPSA91899", settings=b"fps=30\ntiles=2\n"), tmp, con, keep=True, settings=None)
    db.execute("ROLLBACK")
    t.check("the game starts all the same, nothing changed", rc == 0 and con.started_titles and shown() == "1111" and
            "can't be read" in log, log)
    db.close()


def start_checks(tmp, exe):
    """The game doesn't come at once: what the log says, and pressing Play again (GitHub issue #6)."""
    # as the console showed it there: the launcher, our payload while the ELF loader starts it, the PS5 tile
    ours = [(205, "PPSA91899", ""), (206, "", ""), (205, "PPSA91899", ""), NO_GAME, (203, "", ""), (202, "PPSA91898", ""), NO_GAME]
    path = os.path.join(tmp, "out", "port.log")

    def console(seq, refuse=0):
        con = t.Console(tmp, [NO_GAME, RDR2])
        con.fg_seq, con.refuse = list(seq), refuse
        return con

    t.scenario("waiting, and only our own apps come by")
    con = console(ours + [RDR2])
    rc, toasts, log = t.run(filled(exe), tmp, con)
    t.check("exit 0", rc == 0, rc)
    t.check("no warning and no word about them", "WARN" not in log.split("RDR2 found")[0] and "param.sfo" not in log and
            "PPSA9189" not in log and not t.has(toasts, "is not RDR2"), log)
    t.scenario("waiting, and an app without a name stays")
    con = console([(300, "", "")] * 60 + [RDR2])
    rc, toasts, log = t.run(filled(exe), tmp, con)
    t.check("the log says so once, the screen doesn't", rc == 0 and log.count("pid 300") == 1 and not t.has(toasts, "is not RDR2"), log)

    t.scenario("PLAY: the console refuses the first start")
    con = console([NO_GAME], refuse=1)
    rc, toasts, log = t.run(filled(exe, play=1), tmp, con)
    t.check("it is asked again and the game starts", rc == 0 and con.started_titles == [(TITLE, 0)] * 2, con.started_titles)
    t.check("the log says why, the screen says nothing", "0x80940033" in log and "WARN the console" in log and
            not t.has(toasts, "refused") and not t.has(toasts, "home screen"), (log, toasts))

    t.scenario("PLAY: the console keeps refusing, and Play is pressed again")
    con = console([NO_GAME], refuse=99)
    first = subprocess.Popen([filled(exe, play=1, settings=b"fps=30\n", name="first")], stdout=subprocess.PIPE, text=True)
    end = time.monotonic() + 25
    while time.monotonic() < end and not (os.path.exists(path) and "Start it from" in open(path).read()):
        time.sleep(0.1)
    log = open(path).read()
    asked = len(con.started_titles)
    t.check("it says so with the number, and stops asking", "refused to start" in log and "0x80940033" in log and asked == 3, (asked, log))
    con.refuse = 0
    rc, toasts, log = t.run(filled(exe, play=1, settings=b"fps=60\ngraphics=stock\n"), tmp, con, keep=True, settings=None)
    gone = first.poll()
    if gone is None:
        first.kill()
    said = first.communicate()[0]
    t.check("the one that waited goes", gone == 10, gone)
    t.check("the new one starts the game with the new settings", rc == 0 and len(con.started_titles) == asked + 1 and
            "settings: 60 fps" in log and t.has(toasts, "60 fps"), (rc, con.started_titles, toasts))
    t.check("nobody says it's already running", "already running" not in said + "".join(toasts), (said, toasts))


def usb_checks(tmp, exe, ini):
    """The game on a USB extended storage drive (GitHub issues #7 and #9). After artwork_checks."""
    meta, art = os.path.join(tmp, "appmeta"), os.path.join(tmp, "pictures")
    tile, app = os.path.join(tmp, "homebrew", "PPSA91898"), os.path.join(tmp, "ext0", "user", "app", TITLE, "app.pkg")
    icon = os.path.join(tile, "sce_sys", "icon0.png")
    con = t.Console(tmp, [NO_GAME, RDR2])  # puts param.sfo there
    con.close()
    for d in (meta, art):
        os.makedirs(os.path.join(d, "external"), exist_ok=True)
        shutil.move(os.path.join(d, TITLE), os.path.join(d, "external", TITLE))
    write(os.path.join(art, "external", TITLE, "icon0.png"), b"from the drive")
    shutil.rmtree(tile)
    open(ini, "w").write("fps=30\n")

    t.scenario("a USB drive: only what the console left of a game that is gone")
    p, got = report(exe)
    t.check("isn't installed, and no tile", p.returncode == 0 and got[:2] == [b"", b""] and not os.path.exists(icon), got[:2])
    con = t.Console(tmp, [NO_GAME])
    con.fg_seq = [NO_GAME, RDR2]
    rc, toasts, _ = t.run(filled(exe, play=1), tmp, con)
    t.check("Play starts nothing", not con.started_titles and t.has(toasts, "isn't installed"), toasts)

    write(app, b"game")
    t.scenario("a USB drive: the game is on it")
    p, got = report(exe)
    t.check("the launcher knows it and its version", p.returncode == 0 and got[:2] == [TITLE.encode(), b"01.32"], got[:2])
    t.check("its tile has the game's picture", os.path.exists(icon) and open(icon, "rb").read() == b"from the drive", p.stdout)
    con = t.Console(tmp, [NO_GAME])
    rc, toasts, log = t.run(filled(exe, play=1), tmp, con)
    t.check("Play starts it", rc == 0 and con.started_titles == [(TITLE, 0)], (rc, con.started_titles))
    t.check("the version is checked, and the log says where it is", f"{TITLE} v01.32" in log and "on a USB drive" in log and
            "version unknown" not in log, log)

    t.scenario("a USB drive: an older copy on it, and the game on the console")
    write(os.path.join(meta, "external", TITLE, "param.sfo"), rs.make_sfo([("APP_VER", "01.00"), ("VERSION", "01.00")]))
    write(os.path.join(meta, TITLE, "param.sfo"), rs.make_sfo([("APP_VER", "01.32"), ("VERSION", "01.00")]))
    p, got = report(exe)
    t.check("the console's own counts", got[:2] == [TITLE.encode(), b"01.32"], got[:2])


def main():
    tmp = tempfile.mkdtemp(prefix="rdr2-handoff-")
    exe = t.build(tmp, lock=47963 + 2 * AMERICAN + 4 * STARTS)
    if STARTS:
        start_checks(tmp, exe)
        return done(tmp)
    out = os.path.join(tmp, "out")
    ini = os.path.join(out, "settings.ini")

    t.scenario("the report before anything is there")
    p, got = report(exe)
    t.check("exit 0", p.returncode == 0, p.returncode)
    t.check("no game, no settings, no log", got == [b"", b"", b"", b"", b""], got)
    t.check("no word on the screen", "TOAST" not in p.stdout, p.stdout)

    t.scenario("PLAY: new settings, the launcher closes, the game starts")
    con = t.Console(tmp, [NO_GAME, RDR2])
    con.fg_seq, con.launcher_looks = [NO_GAME], 4
    want = "fps=60\ncheckerboard=0\nrender_scale=0\ngraphics=stock\n"
    rc, toasts, log = t.run(filled(exe, play=1, launcher=b"PPSA99132", settings=want.encode()), tmp, con)
    t.check("exit 0", rc == 0, rc)
    t.check("the settings are saved as they were sent", open(ini).read() == want)
    t.check("nothing left half written", not os.path.exists(ini + ".new"))
    t.check("used in this start", "settings: 60 fps, checkerboard off" in log, log)
    t.check("the game is started once, after the launcher", con.started_titles == [(TITLE, 0)], con.started_titles)
    t.check("60 fps on, in a game that is new to it", t.has(toasts, "60") and not t.has(toasts, "already open"), toasts)
    t.check("not asked to start it by hand", not t.has(toasts, "Start Red Dead"), toasts)

    t.scenario("the report afterwards")
    p, got = report(exe)
    t.check("game, version, settings, log", got[:3] == [TITLE.encode(), b"01.32", want.encode()] and
            got[3].decode() == log and got[4:] == [b""], got[:3])
    t.check("the log is still that of the game", open(os.path.join(out, "port.log")).read() == log)

    t.scenario("settings only")
    con = t.Console(tmp, [NO_GAME, RDR2])
    rc, toasts, log = t.run(filled(exe, settings=b"fps=30\ngraphics=ultra\n"), tmp, con, keep=True, settings=None)
    t.check("exit 0", rc == 0, rc)
    t.check("taken", "30 fps" in log and "graphics ultra" in log, log)
    t.check("the game isn't started for you", not con.started_titles and t.has(toasts, "Start Red Dead"), toasts)

    t.scenario("PLAY with the game already running")
    con = t.Console(tmp, [RDR2])
    rc, toasts, _ = t.run(filled(exe, play=1), tmp, con)
    t.check("isn't started again, and it says why the picture stays", not con.started_titles and
            t.has(toasts, "already open"), toasts)

    t.scenario("PLAY without the game")
    shutil.rmtree(os.path.join(tmp, "appmeta"))
    con = t.Console(tmp, [NO_GAME])
    con.fg_seq = [NO_GAME, RDR2]
    rc, toasts, _ = t.run(filled(exe, play=1), tmp, con)
    t.check("says so, starts nothing", not con.started_titles and t.has(toasts, "isn't installed"), toasts)

    tile_checks(tmp, exe, ini)
    shelf_checks(tmp, exe, ini)
    artwork_checks(tmp, exe, ini)
    usb_checks(tmp, exe, ini)
    return done(tmp)


def done(tmp):
    shutil.rmtree(tmp, ignore_errors=True)
    print(f"\n{sum(t.results)}/{len(t.results)} checks passed")
    return 0 if all(t.results) else 1


if __name__ == "__main__":
    sys.exit(main())
