#!/usr/bin/env python3
"""Host-side tests for rdr2-60fps.c with its resolution patch (fake 4K).

Builds the 60fps payload and runs it against fake_rdr2's fake game
(settings node, apply step, mode snap, size function, cave interpreter), with
the 60fps patch site added to its memory.

    python3 test/run_tests_combined.py
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time

import fake_rdr2 as rs
from run_tests import CTX as FPS_CTX, NEW as FPS_NEW, ROOT

FPS = 0x5853029
ORDER_H = open(os.path.join(ROOT, "src", "order.h")).read()


def order_num(name):
    return int(re.search(rf"#define {name} (0x\w+|\d+)u", ORDER_H).group(1), 0)


ORDER, ORDER_CAVE = (rs.BASE + order_num(n) for n in ("ORDER_RVA", "ORDER_CAVE"))
ORDER_LEN = order_num("ORDER_LEN")
ORDER_CTX = bytes(int(b, 16) for b in re.findall(
    r"0x(\w\w)\b", re.search(r"ORDER_CTX\[64\] = \{(.*?)\}", ORDER_H, re.S).group(1)))
SCALE_CAVE = rs.CAVE
NO_GAME, RDR2 = rs.NO_GAME, rs.RDR2


class Console(rs.FakeConsole):
    """The resolution fake game plus the 60fps site and the call that hands a frame over."""

    def __init__(self, tmp, fg_seq, fps_ctx=FPS_CTX, order_ctx=ORDER_CTX, **kw):
        super().__init__(tmp, fg_seq, **kw)
        self.regions[FPS - 0x80] = bytearray(0x100)
        self._put(FPS - 32, fps_ctx)
        self.regions[ORDER - 0x80] = bytearray(0x100)
        self._put(ORDER - 32, order_ctx)

    def called(self):
        """where the call that hands a frame over goes"""
        b = self.get(ORDER, 5)
        return ORDER + 5 + rs.s32(b[1:]) if b[0] == 0xe8 else None


def build(tmp, lock=47962):
    exe = os.path.join(tmp, "rdr2-60fps-host")
    subprocess.run(
        ["clang", "-Wall", "-Wextra", "-Werror", "-O1",
         "-I", os.path.join(ROOT, "test", "stub"),
         "-DHOST_TEST", "-Daccess=console_access", f'-DLOG_DIR="{tmp}/out"', f"-DFAKE_PORT={rs.PORT}",
         f'-DAPPMETA_DIR="{tmp}/appmeta"', "-DRES_SIZES_POLLS=20",
         f'-DTILE_DIR="{tmp}/homebrew/PPSA91898"', f'-DTILE_ART="{tmp}/pictures"',
         f'-DLAUNCHER_APP="{tmp}/app/PPSA91899"', f'-DAPP_DB="{tmp}/app.db"', "-DLOOK_TRIES=50", "-DSTART_AGAIN=40", f"-DLOCK_PORT={lock}",
         os.path.join(ROOT, "src", "rdr2-60fps.c"),
         os.path.join(ROOT, "test", "stub", "notify_stub.c"),
         os.path.join(ROOT, "test", "stub", "game_stub.c"),
         "-lsqlite3", "-o", exe], check=True)
    return exe


def run(exe, tmp, con, settings="fps=60\ngraphics=stock\n", timeout=60, keep=False):
    """settings=None: no file, so the payload writes its defaults."""
    out = os.path.join(tmp, "out")
    if not keep:
        shutil.rmtree(out, ignore_errors=True)
        os.makedirs(out)
    if settings is not None:
        with open(os.path.join(out, "settings.ini"), "w") as f:
            f.write(settings)
    p = subprocess.run([exe], capture_output=True, text=True, timeout=timeout)
    time.sleep(0.05)
    con.close()
    with open(os.path.join(out, "port.log")) as f:
        log = f.read()
    # whole notifications, including multi-line ones
    toasts = [t.rstrip("\n") for t in ("\n" + p.stdout).split("\nTOAST ")[1:]]
    return p.returncode, toasts, log


results = []


def check(name, cond, detail=""):
    results.append(cond)
    print(f"  {'PASS' if cond else 'FAIL'}  {name}" + (f"  -- {detail}" if not cond else ""))


def scenario(title):
    print(f"\n[{title}]")


def has(toasts, s):
    return any(s in t for t in toasts)


def is_order(addr):
    return addr == ORDER + 1 or addr == ORDER_CAVE


def addrs(con):
    """what was written, the frame order apart: it goes into every game"""
    return [hex(a) for a, _ in con.writes if not is_order(a)]


def order_addrs(con):
    return [hex(a) for a, _ in con.writes if is_order(a)]


def rows():
    """gfx_settings.h's table: name -> (offset, type)"""
    text = open(os.path.join(ROOT, "src", "gfx_settings.h")).read()
    return {n: (int(o, 16), t) for n, o, t in
            re.findall(r"GFX\((\w+),\s+(0x\w+), ([LIBF]),", text)}


ROWS = rows()

# What the game picks by itself on a PS4 Pro (and a PS5) with a 4K TV, from its own code for it at 0x783e20
PRO = {"shadowSoftShadows": 3, "motionBlur": 1, "particleLightingQuality": 2, "waterRefractionQuality": 2,
       "waterReflectionQuality": 2, "waterSimulationQuality": 2, "waterLightingQuality": 2, "furDisplayQuality": 2,
       "shadowParticleShadows": 1, "directionalScreenSpaceShadowQuality": 1.0, "scatteringVolumeQuality": 1,
       "volumetricsRaymarchQuality": 1, "volumetricsLightingQuality": 1, "terrainShadowQuality": 1,
       "decalQuality": 2, "snowGlints": 1, "POMQuality": 3, "lodScale": 1.0, "grassLod": 1.0,
       "sharpenIntensity": 1.0, "treeQuality": 2, "deepsurfaceQuality": 3, "treeTessellationEnabled": 1,
       "tessellation": 2, "shadowQuality": 2, "ssao": 1, "textureQuality": 3, "particleQuality": 2,
       "lightingQuality": 3, "ambientLightingQuality": 1, "taa": 2}


def as_on_a_pro(con):
    for name, v in PRO.items():
        off, kind = ROWS[name]
        con._put(rs.NODE + off, bytes([v]) if kind == "B" else struct.pack("<f" if kind == "F" else "<I", v))


def node(con, name):
    off, kind = ROWS[name]
    if kind == "B":
        return con.get(rs.NODE + off, 1)[0]
    return struct.unpack("<f" if kind == "F" else "<I", con.get(rs.NODE + off, 4))[0]


def changed(con):
    """the graphics settings that aren't 0, as they all are in the fake game"""
    return [n for n in ROWS if node(con, n)]


def untouched(con):
    """every byte of the node outside our table is as the fake game had it"""
    ours = {o + i for o, t in ROWS.values() for i in range(1 if t == "B" else 4)}
    known = {0xe9} | set(range(0x13c, 0x140)) | set(range(0x1a4, 0x1a8)) | set(range(0x1bc, 0x1c4))
    b = con.get(rs.NODE, 0x1000)
    return not [i for i in range(0x1000) if b[i] and i not in ours | known]


ROOM_WRITES = [hex(rs.ROOM_CAVE), hex(rs.ROOM_STATE)] + [hex(rs.ROOM_TABLE + e) for e in (0x58, 0x30, 0x20)]


def msaa(con):
    return rs.u32(con.get(rs.NODE + 0x1a4, 4))


def room(con):
    """(MB asked for, fake 4K, the full picture)"""
    want, fake, full = struct.unpack("<QII", con.get(rs.ROOM_STATE, 16))
    return want >> 20, fake, full


def main():
    tmp = tempfile.mkdtemp(prefix="rdr2-combined-test-")
    exe = build(tmp)

    scenario("no settings yet: written, quality mode at 30 with the full 4K picture")
    con = Console(tmp, [NO_GAME, RDR2])
    rc, toasts, log = run(exe, tmp, con, settings=None)
    check("exit 0", rc == 0, rc)
    conf = open(os.path.join(tmp, "out", "settings.ini")).read()
    check("settings.ini has every key", all(f"\n{k}\n" in conf for k in
          ("fps=30", "checkerboard=1", "native4k=1", "render_scale=0", "graphics=auto", "stats=0")), conf)
    check("fake game ran clean", not con.errors, con.errors)
    check("frame rate not touched", hex(FPS) not in addrs(con), addrs(con))
    check("frame order is in: the menu can switch to 60", con.called() == ORDER_CAVE, log)
    check("toast", has(toasts, "quality mode, 30 fps.\nResolution: 3840x2160, the full 4K picture\n"
                       "Graphics: ultra, "), toasts)
    check("3840x2160, not checkerboard, no MSAA", con.sizes() == (3840, 2160) * 3 and
          con.get(rs.NODE + 0xe9, 1) == b"\0" and msaa(con) == 0, con.sizes())
    check("896 MB asked for", room(con) == (896, 1, 1), room(con))
    check("the pool's three functions are ours", [struct.unpack("<Q", con.get(rs.ROOM_TABLE + e, 8))[0] - rs.ROOM_CAVE
          < len(rs.ROOM_CODE) for e in rs.ROOM_ENTRIES] == [True] * 3)
    check("logged", "full 4K on" in log and "picture memory: 0 of 896 MB used, 0 of the game's own 1291 MB, and 0 MB in 0 pieces" in log, log)
    check("ultra preset is in the game's settings", node(con, "treeQuality") == 3 and
          node(con, "anisotropicFiltering") == 16 and node(con, "grassLod") == 3 and node(con, "lodScale") == 2 and
          node(con, "shadowLongShadows") == 1 and node(con, "shadowQuality") == 3, con.get(rs.NODE + 0xa8, 0x110).hex())
    check("what the game has at its highest is left alone", node(con, "textureQuality") == 0 and node(con, "taa") == 0)
    check("nothing else in the node changed", untouched(con), changed(con))
    check("writes: the picture's memory, then the graphics cave, one jump into the game's code last",
          addrs(con) == ROOM_WRITES + [hex(rs.GFX_CAVE), hex(rs.FAKE_CAVE), hex(rs.SNAP), hex(rs.FAKE)],
          addrs(con))

    scenario("the full 4K picture on a 4K TV, and where it isn't for")
    for title, conf, tv, sizes, want in (
            ("a 4K TV", "fps=30\n", (3840, 2160), (3840, 2160) * 3, (896, 1, 1)),
            ("a 4K TV, checkerboard=0", "fps=30\ncheckerboard=0\n", (3840, 2160), (3840, 2160) * 3, (896, 0, 1)),
            ("a 1080p TV, checkerboard=0", "fps=30\ncheckerboard=0\n", (1920, 1080), (1920, 1080) * 3, (896, 0, 1)),
            ("native4k=0", "fps=30\nnative4k=0\ngraphics=quality\n", (1920, 1080), (1920, 2160, 1920, 2160, 3840, 2160), (0, 0, 0)),
            ("no limit", "fps=0\n", (3840, 2160), (3840, 2160) * 3, (896, 1, 1)),
            ("60 fps", "fps=60\n", (1920, 1080), (1920, 2160, 1920, 2160, 3840, 2160), (0, 0, 0)),
            ("native4k=2 at 60", "fps=60\nnative4k=2\n", (1920, 1080), (3840, 2160) * 3, (512, 1, 1)),
            ("quality at 60 with full width", "fps=60\nnative4k=2\nrender_scale=2\ngraphics=quality\n", (3840, 2160),
             (3840, 2160, 2560, 1440, 3840, 2160), (512, 1, 1)),
            ("native4k=1 at 30, render_scale=5", "fps=30\nrender_scale=5\n", (3840, 2160),
             (3840, 2160, 3200, 1800, 3840, 2160), (896, 1, 1)),
            ("quality", "fps=30\ngraphics=quality\n", (3840, 2160), (3840, 2160) * 3, (512, 1, 1)),
            ("ultra with checkerboard", "fps=60\ngraphics=ultra\n", (3840, 2160),
             (1920, 2160, 1920, 2160, 3840, 2160), (384, 1, 0)),
            ("larger shadows of the player's own", "fps=30\ngraphics=quality\nshadowQuality=3\n", (3840, 2160), (3840, 2160) * 3, (832, 1, 1)),
            ("larger reflections of the player's own", "fps=30\ngraphics=quality\nreflectionQuality=1\n", (3840, 2160),
             (3840, 2160) * 3, (576, 1, 1))):
        con = Console(tmp, [NO_GAME, RDR2], mode=tv)
        rc, toasts, log = run(exe, tmp, con, settings=conf)
        check(f"{title}: exit 0, ran clean", rc == 0 and not con.errors, con.errors)
        check(f"{title}: {sizes[2]}x{sizes[3]} for {sizes[4]}x{sizes[5]}", con.sizes() == sizes, con.sizes())
        check(f"{title}: memory asked for", room(con) == want, room(con))
        check(f"{title}: MSAA only on a TV that stays 1080p", msaa(con) == (2 if sizes[5] == 1080 else 0), msaa(con))
        if not want[0]:
            check(f"{title}: the pool is left alone", not set(ROOM_WRITES) & set(addrs(con)), addrs(con))

    scenario("Ultra at 60 on a 4K TV: lower render resolutions with Full 4K set to Always (#11)")
    for scale, w, h in ((0, 3840, 2160), (5, 1600, 1800), (3, 1440, 1620), (2, 1280, 1440), (1, 960, 1080)):
        con = Console(tmp, [NO_GAME, RDR2], mode=(3840, 2160), zero_unmapped=True)
        as_on_a_pro(con)
        conf = f"fps=60\ngraphics=ultra\nnative4k=2\ncheckerboard=0\nmods=1\nrender_scale={scale}\n"
        rc, toasts, log = run(exe, tmp, con, settings=conf)
        check(f"{h}p: exit 0, ran clean", rc == 0 and not con.errors, con.errors)
        check(f"{h}p: Ultra and scale kept", node(con, "shadowQuality") == 3 and
              con.render_scale == (scale, scale), con.render_scale)
        check(f"{h}p: 4K video mode", con.video == (3840, 2160), con.video)
        check(f"{h}p: base, render and output", con.sizes() == (1920 if scale else 3840, 2160, w, h, 3840, 2160),
              con.sizes())
        check(f"{h}p: picture memory", room(con) == ((384, 0, 0) if scale else (896, 0, 1)), room(con))
        picture = f"{w}x{h} checkerboard, 3840x2160 frame" if scale else "3840x2160, the full 4K picture"
        check(f"{h}p: shown at launch", has(toasts, "Resolution: " + picture), toasts)
        check(f"{h}p: full 4K logged", ("full 4K off" if scale else "full 4K on") in log, log)
        check(f"{h}p: override explained only when used", ("skipping native4k=2" in log) == bool(scale), log)
        with open(os.path.join(tmp, "out", "settings.ini")) as f:
            check(f"{h}p: saved settings unchanged", f.read() == conf)

    scenario("no memory for the full picture: checkerboard, and the log says why")
    con = Console(tmp, [NO_GAME, RDR2], main_memory=False)
    rc, toasts, log = run(exe, tmp, con, settings="fps=30\n")
    check("exit 0, ran clean", rc == 0 and not con.errors, con.errors)
    check("checkerboard", con.sizes() == (1920, 2160, 1920, 2160, 3840, 2160), con.sizes())
    check("said", has(toasts, "Resolution: 1920x2160 checkerboard, 3840x2160 frame") and
          "the game's main memory had no room" in log, log)

    scenario("the game's pool isn't as expected: left alone, checkerboard")
    for title, junk in (("other functions in its table", rs.ROOM_TABLE + 0x31), ("its data goes on there", rs.ROOM_STATE + 0x100)):
        con = Console(tmp, [NO_GAME, RDR2], room_junk=junk)
        rc, toasts, log = run(exe, tmp, con, settings="fps=30\n")
        check(f"{title}: exit 0, ran clean", rc == 0 and not con.errors, con.errors)
        check(f"{title}: nothing written there", not set(ROOM_WRITES) & set(addrs(con)), addrs(con))
        check(f"{title}: checkerboard, and the graphics", con.sizes() == (1920, 2160, 1920, 2160, 3840, 2160) and
              node(con, "anisotropicFiltering") == 16, con.sizes())
        check(f"{title}: said", "picture memory: the game's own isn't as expected" in log, log)

    scenario("the full 4K picture, loaded again in the same session")
    con = Console(tmp, [NO_GAME, RDR2])
    run(exe, tmp, con, settings="fps=30\n")
    saved = {a: con.get(a, n) for a, n in ((rs.TAIL, 0x4000), (rs.FAKE, 15), (rs.SNAP, 2), (ORDER, 5), (rs.SIZES, 24),
                                           (rs.VIDEO, 8), (rs.ROOM_STATE, 0x128), (rs.ROOM_TABLE, 0x60))}
    con = Console(tmp, [NO_GAME, RDR2], t_apply=None, t_sizing=None)
    for a, b in saved.items():
        con._put(a, b)
    rc, toasts, log = run(exe, tmp, con, settings="fps=30\n", keep=True)
    check("exit 0, nothing written", rc == 0 and not con.writes, addrs(con))
    check("known again", has(toasts, "Resolution: 3840x2160, the full 4K picture"), toasts)

    scenario("graphics=auto at 60: quality; stock: the game's own settings")
    con = Console(tmp, [NO_GAME, RDR2])
    rc, toasts, log = run(exe, tmp, con, settings="fps=60\n")
    check("exit 0, ran clean", rc == 0 and not con.errors, con.errors)
    check("quality, on the checkerboard", node(con, "tessellation") == 2 and node(con, "shadowQuality") == 0 and
          has(toasts, "performance mode, 60 fps.\nResolution: 1920x2160 checkerboard, 3840x2160 frame\nGraphics: quality, "), toasts)
    con = Console(tmp, [NO_GAME, RDR2])
    rc, toasts, log = run(exe, tmp, con, settings="fps=60\ngraphics=stock\n")
    check("exit 0", rc == 0, rc)
    check("no graphics cave", hex(rs.GFX_CAVE) not in addrs(con), addrs(con))
    check("no graphics line", not has(toasts, "Graphics:"), toasts)

    scenario("fps=0: quality mode without a limit")
    con = Console(tmp, [NO_GAME, RDR2])
    rc, toasts, log = run(exe, tmp, con, settings="fps=0\nstats=9\n")
    check("exit 0, ran clean", rc == 0 and not con.errors, con.errors)
    check("the 30 fps limit is off", hex(FPS) in addrs(con), addrs(con))
    check("ultra, and all of 3840x2160", con.sizes() == (3840, 2160) * 3 and node(con, "shadowQuality") == 3, con.sizes())
    check("toast", has(toasts, "quality mode without a limit.\nResolution: 3840x2160, the full 4K picture\nGraphics: ultra, "), toasts)
    check("logged", "settings: 0 fps (no limit)" in log and "ignoring stats=9" in log, log)

    scenario("graphics=ultra, two settings of the player's own")
    con = Console(tmp, [NO_GAME, RDR2])
    rc, toasts, log = run(exe, tmp, con, settings="fps=30\ngraphics=ultra\n"
                          "shadowQuality=1\nsharpenIntensity=2.5\n")
    check("exit 0", rc == 0, rc)
    check("fake game ran clean", not con.errors, con.errors)
    check("their values win", node(con, "shadowQuality") == 1 and
          node(con, "sharpenIntensity") == 2.5, node(con, "shadowQuality"))
    check("the rest is the preset", node(con, "farShadowQuality") == 3 and
          node(con, "reflectionQuality") == 3 and node(con, "grassLod") == 3)
    check("nothing else in the node changed", untouched(con), changed(con))
    check("sizes are the full 4K", con.sizes() == (3840, 2160) * 3, con.sizes())

    scenario("a preset never lowers what the game has picked itself")
    for preset, higher in (("quality", {"shadowGrassShadows": 1, "shadowLongShadows": 1, "terrainShadowQuality": 2,
                                        "volumetricsLightingQuality": 2, "ssao": 2,
                                        "farShadowQuality": 2, "anisotropicFiltering": 16, "grassLod": 1.75}),
                           ("ultra", {n: 3 for n in ROWS if n in """tessellation shadowQuality farShadowQuality
                                       reflectionQuality mirrorQuality ssao particleQuality
                                       particleLightingQuality waterRefractionQuality waterReflectionQuality
                                       waterLightingQuality shadowGrassShadows scatteringVolumeQuality
                                       volumetricsRaymarchQuality volumetricsLightingQuality terrainShadowQuality
                                       decalQuality treeQuality grassLod""".split()}
                            | {"shadowLongShadows": 1, "anisotropicFiltering": 16, "lodScale": 2,
                               "waterSimulationQuality": 4})):
        con = Console(tmp, [NO_GAME, RDR2])
        as_on_a_pro(con)
        rc, toasts, log = run(exe, tmp, con, settings=f"fps=30\ngraphics={preset}\n")
        check(f"{preset}: exit 0, ran clean", rc == 0 and not con.errors, con.errors)
        now = {n: node(con, n) for n in ROWS}
        want = {n: higher.get(n, PRO.get(n, 0)) for n in ROWS}
        check(f"{preset}: these are higher, the rest is the game's own", now == want,
              {n: (now[n], want[n]) for n in ROWS if now[n] != want[n]})
    con = Console(tmp, [NO_GAME, RDR2])
    as_on_a_pro(con)
    rc, toasts, log = run(exe, tmp, con, settings="fps=30\ngraphics=quality\nlightingQuality=1\ngrassLod=0.5\n")
    check("the player's own can be lower", node(con, "lightingQuality") == 1 and node(con, "grassLod") == 0.5)
    for preset in ("quality", "ultra"):  # above 1: see gfx_settings.h
        con = Console(tmp, [NO_GAME, RDR2])
        as_on_a_pro(con)
        rc, toasts, log = run(exe, tmp, con, settings=f"fps=60\ngraphics={preset}\nambientLightingQuality=2\n")
        check(f"{preset}: ambientLightingQuality stays where the game has it", node(con, "ambientLightingQuality") == 1 and
              "ignoring ambientLightingQuality (0 to 1)" in log, node(con, "ambientLightingQuality"))

    scenario("graphics without fake 4K")
    con = Console(tmp, [NO_GAME, RDR2])
    rc, toasts, _ = run(exe, tmp, con, settings="fps=60\ncheckerboard=0\n"
                        "graphics=stock\nanisotropicFiltering=16\n")
    check("exit 0", rc == 0, rc)
    check("fake game ran clean", not con.errors, con.errors)
    check("the setting is in, the resolution is the TV's",
          node(con, "anisotropicFiltering") == 16 and
          con.sizes() == (1920, 1080, 1920, 1080, 1920, 1080), con.sizes())
    check("the snap is left alone", hex(rs.SNAP) not in addrs(con), addrs(con))
    check("only that setting", changed(con) == ["anisotropicFiltering"], changed(con))

    scenario("settings that make no sense are ignored")
    con = Console(tmp, [NO_GAME, RDR2])
    rc, toasts, log = run(exe, tmp, con, settings="fps=60\ncheckerboard=0\ngraphics=stock\ngraphics=best\n"
                          "shadowQuality=9\ntreeQuality=1.5\ngrassLod=lots\nmsaa=8\n")
    check("exit 0", rc == 0, rc)
    check("only the 60fps write", addrs(con) == [hex(FPS)], addrs(con))
    check("each one is in the log", all(f"ignoring {k} " in log for k in
          ("shadowQuality", "treeQuality", "grassLod")) and "graphics is auto" in log, log)

    scenario("60 fps with 4K checkerboard")
    con = Console(tmp, [NO_GAME, RDR2])
    rc, toasts, log = run(exe, tmp, con)
    check("exit 0", rc == 0, rc)
    check("fake game ran clean", not con.errors, con.errors)
    check("writes: fake cave, snap, fake jump, then 60fps",
          addrs(con) == [hex(rs.FAKE_CAVE), hex(rs.SNAP), hex(rs.FAKE), hex(FPS)],
          addrs(con))
    check("60fps bytes", con.get(FPS, 3) == FPS_NEW, con.get(FPS, 3).hex())
    check("sizes 1920x2160 checkerboard -> 3840x2160",
          con.sizes() == (1920, 2160, 1920, 2160, 3840, 2160), con.sizes())
    check("final toast: 60fps + resolution",
          has(toasts, "performance mode, 60 fps.\n"
                      "Resolution: 1920x2160 checkerboard, 3840x2160 frame"), toasts)
    check("settings logged", "60 fps, 4K on 1080p TVs on, full 4K off, render scale stock (0)" in log, log)
    check("frame order: its code first, then the 4 bytes of the call",
          order_addrs(con) == [hex(ORDER_CAVE), hex(ORDER + 1)] and con.called() == ORDER_CAVE and
          len(dict(con.writes)[ORDER + 1]) == 4 and len(dict(con.writes)[ORDER_CAVE]) == ORDER_LEN, order_addrs(con))
    check("nothing around the call changed", con.get(ORDER - 32, 32) == ORDER_CTX[:32] and
          con.get(ORDER + 5, 27) == ORDER_CTX[37:])
    check("logged, and no warning", f"frame order: {ORDER_LEN} bytes at" in log and not has(toasts, "freeze"), log)
    print("  toasts:", *toasts, sep="\n    ")

    scenario("render_scale=2: 1440p checkerboard")
    con = Console(tmp, [NO_GAME, RDR2])
    rc, toasts, _ = run(exe, tmp, con, settings="fps=60\ncheckerboard=1\nrender_scale=2\ngraphics=stock\n")
    check("exit 0", rc == 0, rc)
    check("fake game ran clean", not con.errors, con.errors)
    check("writes: caves, snap, jumps, 60fps",
          addrs(con) == [hex(rs.FAKE_CAVE), hex(SCALE_CAVE), hex(rs.SNAP),
                         hex(rs.FAKE), hex(rs.SITE), hex(FPS)], addrs(con))
    check("node and index 2", con.render_scale == (2, 2), con.render_scale)
    check("sizes 1280x1440 checkerboard, final 3840x2160",
          con.sizes() == (1920, 2160, 1280, 1440, 3840, 2160), con.sizes())
    check("toast", has(toasts, "Resolution: 1280x1440 checkerboard, 3840x2160 frame"),
          toasts)

    scenario("checkerboard=0, render_scale=0: 60fps only")
    con = Console(tmp, [NO_GAME, RDR2])
    rc, toasts, _ = run(exe, tmp, con, settings="fps=60\ncheckerboard=0\nrender_scale=0\ngraphics=stock\n")
    check("exit 0", rc == 0, rc)
    check("only the 60fps write", addrs(con) == [hex(FPS)], addrs(con))
    check("no resolution line", not has(toasts, "Resolution:"), toasts)

    scenario("render_scale=12 (above 1) is ignored")
    con = Console(tmp, [NO_GAME, RDR2])
    rc, toasts, log = run(exe, tmp, con, settings="fps=60\ncheckerboard=1\nrender_scale=12\n")
    check("exit 0", rc == 0, rc)
    check("warned", "ignoring render_scale=12" in log, log)
    check("stock 4K checkerboard",
          con.sizes() == (1920, 2160, 1920, 2160, 3840, 2160), con.sizes())

    scenario("real 4K TV: stock 4K checkerboard")
    con = Console(tmp, [NO_GAME, RDR2], mode=(3840, 2160))
    rc, toasts, _ = run(exe, tmp, con)
    check("exit 0", rc == 0, rc)
    check("fake game ran clean", not con.errors, con.errors)
    check("sizes stock 4K", con.sizes() == (1920, 2160, 1920, 2160, 3840, 2160),
          con.sizes())
    check("toast", has(toasts, "Resolution: 1920x2160 checkerboard, 3840x2160 frame"),
          toasts)

    scenario("RDR2 already open: 60fps only")
    con = Console(tmp, [RDR2])
    rc, toasts, _ = run(exe, tmp, con)
    check("exit 0", rc == 0, rc)
    check("only the 60fps write", addrs(con) == [hex(FPS)], addrs(con))
    check("resolution skipped toast",
          has(toasts, "resolution: RDR2 was already open"), toasts)

    scenario("settings applied before the payload: 60fps only")
    con = Console(tmp, [NO_GAME, RDR2], t_defaults="pre", t_apply="pre",
                  t_sizing=0.5)
    rc, toasts, _ = run(exe, tmp, con)
    check("exit 0", rc == 0, rc)
    check("only the 60fps write", addrs(con) == [hex(FPS)], addrs(con))
    check("too-late toast", has(toasts, "resolution: RDR2 already set it"), toasts)

    scenario("resolution code differs: 60fps only")
    bad = bytearray(rs.FAKE_CTX)
    bad[50] ^= 0xff
    con = Console(tmp, [NO_GAME, RDR2], fake_ctx=bytes(bad))
    rc, toasts, _ = run(exe, tmp, con)
    check("exit 0", rc == 0, rc)
    check("only the 60fps write", addrs(con) == [hex(FPS)], addrs(con))
    check("mismatch toast",
          has(toasts, "resolution: game code doesn't match v1.32 (fake 4K), frame rate only."),
          toasts)

    scenario("a cheat tool has added code to the game: hands off")
    con = Console(tmp, [NO_GAME, RDR2], tail_junk=True)
    rc, toasts, _ = run(exe, tmp, con)
    check("exit 9", rc == 9, rc)
    check("no writes", not con.writes, con.writes)
    check("toast", has(toasts, "a cheat or patch tool has added code"), toasts)

    scenario("firmware 14.x: the code's end isn't mapped but reads as zeros")
    con = Console(tmp, [NO_GAME, RDR2], zero_unmapped=True)
    del con.regions[rs.TAIL]
    rc, toasts, _ = run(exe, tmp, con)
    check("no code written there", addrs(con) == [hex(FPS)], addrs(con))
    check("toast", has(toasts, "couldn't read the game code"), toasts)

    scenario("60fps site differs after the resolution patch: says so")
    bad = bytearray(FPS_CTX)
    bad[5] ^= 0xff
    con = Console(tmp, [NO_GAME, RDR2], fps_ctx=bytes(bad))
    rc, toasts, _ = run(exe, tmp, con)
    check("exit 5", rc == 5, rc)
    check("resolution-still-on toast",
          has(toasts, "the resolution patch is on; restart RDR2 to undo it."), toasts)

    scenario("other code where the frame is handed over: 60 fps, and says it can freeze")
    for name, at in (("the call goes elsewhere", 33), ("other code before it", 3), ("other code after it", 60)):
        bad = bytearray(ORDER_CTX)
        bad[at] ^= 0xff
        con = Console(tmp, [NO_GAME, RDR2], order_ctx=bytes(bad))
        rc, toasts, log = run(exe, tmp, con, settings="fps=60\ncheckerboard=0\n")
        check(f"{name}: exit 0, 60 fps is on", rc == 0 and con.get(FPS, 3) == FPS_NEW, rc)
        check(f"{name}: left alone", not order_addrs(con), order_addrs(con))
        check(f"{name}: said", has(toasts, "The picture can freeze at 60") and "so 60 fps can freeze" in log, toasts)

    scenario("something where the frame order's code goes, in a game that was open: left alone")
    con = Console(tmp, [RDR2])
    con._put(ORDER_CAVE + ORDER_LEN - 1, b"\x90")
    rc, toasts, log = run(exe, tmp, con, settings="fps=60\ncheckerboard=0\n")
    check("exit 0, 60 fps is on", rc == 0 and con.get(FPS, 3) == FPS_NEW, rc)
    check("left alone and said", not order_addrs(con) and has(toasts, "The picture can freeze at 60"), toasts)

    scenario("the frame order is already in")
    con = Console(tmp, [NO_GAME, RDR2])
    run(exe, tmp, con, settings="fps=60\ncheckerboard=0\n")
    saved = con.get(ORDER_CAVE, ORDER_LEN), con.get(ORDER, 5)
    con = Console(tmp, [NO_GAME, RDR2])
    con._put(ORDER_CAVE, saved[0]), con._put(ORDER, saved[1])
    rc, toasts, log = run(exe, tmp, con, settings="fps=30\ncheckerboard=0\ngraphics=stock\n", keep=True)
    check("exit 0, not written again", rc == 0 and not con.writes, addrs(con))
    check("logged", "frame order: already in" in log, log)

    scenario("loaded again in the same session")
    con = Console(tmp, [NO_GAME, RDR2])
    run(exe, tmp, con)
    saved = {a: con.get(a, n) for a, n in ((rs.TAIL, 0x4000), (rs.FAKE, 15),
                                           (rs.SNAP, 2), (FPS - 32, 64),
                                           (rs.SIZES, 24), (rs.VIDEO, 8))}
    con = Console(tmp, [NO_GAME, RDR2], t_apply=None, t_sizing=None)
    for a, b in saved.items():
        con._put(a, b)
    rc, toasts, _ = run(exe, tmp, con, keep=True)
    check("exit 0", rc == 0, rc)
    check("no writes", not con.writes, con.writes)
    check("'already ON' toast", has(toasts, "60fps already ON"), toasts)

    shutil.rmtree(tmp, ignore_errors=True)
    print(f"\n{sum(results)}/{len(results)} checks passed")
    sys.exit(0 if all(results) else 1)


if __name__ == "__main__":
    main()
