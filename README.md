# RDR2 PS5 PORT

[![Buy Me a Coffee](https://img.shields.io/badge/Buy_Me_a_Coffee-Support_this_project-8466FF?style=for-the-badge&logo=buymeacoffee&logoColor=white)](https://buymeacoffee.com/theghostonline) [![Ko-fi](https://img.shields.io/badge/Ko--fi-8466FF?style=for-the-badge&logo=kofi&logoColor=white)](https://ko-fi.com/theghostonline) [![Discord](https://img.shields.io/badge/Discord-%23rdr2--ps5--port-8466FF?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/CPMG3FQkbe)

A free, unofficial mod for Red Dead Redemption 2, played on a jailbroken PS5. 60 fps, better graphics,
DualSense triggers and a story mode menu, all from one app on your home screen. You need your own copy of the
game.

![The menu in the game](docs/menu.jpg)

It changes the game in memory while it runs. Your game's files stay as they are, and closing the game puts
everything back.

## What's in it

**Picture**
- 60 fps performance mode or 30 fps quality mode. You can switch while you play
- No limit: the quality mode as fast as the console can draw it, about 40 fps
- The quality mode draws the full 3840x2160 picture with every graphics setting at its highest, see
  [Full 4K](#full-4k)
- No more freezing at 60, see [60 fps](#60-fps)
- The PS4 Pro's 4K checkerboard picture at 60 fps, on 1080p TVs too, and lower render resolutions
- Numbers on the screen while you play: frame rate, the slowest 1%, heat, clocks, fan, power and memory
- 39 graphics settings from the PC version, as two presets or one by one. A preset only turns things up

**DualSense**
- Adaptive triggers with their own feel for each weapon
- The light bar shows your health, Dead Eye and wanted state
- The game's hints show a DualSense's Options button and touchpad, and its texts call it a DualSense

**Home screen**
- RDR2 Launcher. On your console it shows the artwork from your own copy
- A PS5 tile for the game that starts it with your settings from the launcher
- Show all three RDR2 tiles, the game and the launcher, or only the game, see [Fewer tiles](#fewer-tiles)

**Story mode menu**
- 17 pages: player, weapons, horse, wagons, satchel, money and the law, unlocks, travel, spawner, people,
  moves, world and the look of the game
- Favourites, quick buttons, colours, size and which side of the screen it's on
- Don't want it? Switch it off on the launcher's Trainer page

**Your own changes**
- A mods folder for lighting, weather and texture mods
- Change any text in the game, menus included
- Turn off the invisible snipers in Guarma and New Austin

## Requirements

- A jailbroken PS5 with an ELF loader on port 9021 and ShadowMount+. Tested on firmware 14.23 and 14.40, built for
  up to 14.42
- Your own copy of the game with the **plain 1.32 update**: `CUSA08519` (Europe), `CUSA03041` (America) or
  `CUSA08568`

I've only been able to test the European copy. The American one should work the same, so tell me if you try it.

Don't use an update with 60 fps built in, or another patch, cheat or menu tool at the same time. The port
checks for that when the game starts, and leaves the game alone if it finds one.

## Install

1. Download `RDR2-PS5-PORT-PPSA91899.zip` from the
   [latest release](https://github.com/theghostonline1/RDR2-PS5-PORT/releases/latest).
2. Unzip it and copy the `PPSA91899` folder to `/data/homebrew/` on the console. ShadowMount+ puts
   **RDR2 Launcher** on your home screen.
3. Open it and press Play.

The first time you open it, the launcher takes the artwork from your installed game. Its own tile keeps the
old picture until you uninstall RDR2 Launcher in ShadowMount+, which brings it straight back with the new one.

It also makes a PS5 tile for the game, called Red Dead Redemption 2. Don't delete the PS4 tile, because that's
the installed game. Starting from it gives you the normal PS4 game. If you don't want the new tile, set
`tile=0`, then delete the tile and `/data/homebrew/PPSA91898`.

You can also load `rdr2-ps5-port.elf` yourself and then start the game.

### Fewer tiles

**Home Screen Tiles** on the launcher's Display page picks which ones you see, from the next time you press Play:

- **Game and launcher** hides the PS4 tile
- **Game only** hides the launcher too. Hold Triangle while the game opens to get to its pages

The PS4 tile still shows while you play, because it's the way back into the game. It's hidden when you close
the game, and gone from the home screen once you open something else.

The hidden ones stay installed. Before you remove the port, choose **All three** and press Play once, or the
PS4 game stays hidden.

If you go to the home screen while playing, go back with the PS4 tile. The PS5 tile and the launcher close the
game without asking, and you lose what you haven't saved.

## Using it

In story mode, hold R3 and press Right on the D-pad to open the menu. Square makes a row a favourite. Every
option starts switched off, and it's off again next time unless you turn on *Keep them for next time*. The
ones that change your save say so. I haven't tried every row on a console yet, so tell me if one does nothing.

Story mode only. If an online session starts, the menu and the effects undo everything and stay off until
you start the game again.

The launcher's pages change most settings. All of them are in `/data/rdr2-ps5-port/settings.ini`:

| Setting | |
|---|---|
| `fps` | `30`, `60` or `0` for no limit, see [No limit](#no-limit) |
| `graphics` | `auto`, `stock`, `quality` or `ultra`. `auto` is quality at 60 fps and ultra otherwise |
| `native4k` | `1`: full 4K, except at 60 fps. `2`: at 60 too, which won't hold 60. `0`: always checkerboard |
| `stats` | numbers on the screen. `1`: frame rate. `2`: and where you are. `3`: all of them. Also in the menu |
| `checkerboard` | `1`: the 4K picture on a 1080p TV too |
| `render_scale` | `0` full, `5` 1800p, `3` 1620p, `2` 1440p, `1` 1080p |
| `triggers` | trigger strength, `0` (off) to `100` |
| `light_bar` | `1`: health, Dead Eye and the law on the light bar |
| `dualsense_buttons` | `1`: a DualSense's Options, touchpad and name in the game |
| `menu` | `1`: the story mode menu. `0`: off, and none of its options run. It's Trainer Menu in the launcher |
| `mods` | `1`: use the mods folder |
| `words` | `1`: use `words.txt`. `2`: also write the game's texts to `texts.txt` |
| `tile` | `1`: artwork for the launcher and a PS5 tile for the game |
| `tiles` | tiles you see. `0`: all three. `1`: the game and the launcher. `2`: only the game |
| `list_files` | `1`: write the files the game opens to `files.txt` |
| `report` | `1`: write more to the log, for a bug report |
| `mem8gb` | `1`: 8 GiB of memory for the game. Experimental, read [8 GiB memory](#8-gib-memory-experimental) first |

Any name in [src/gfx_settings.h](src/gfx_settings.h) works as a setting too, for example `grassLod=2.0`.
`ambientLightingQuality` stops at 1, the most the game itself uses on a PS4.

If something goes wrong, `port.log` in the same folder says what happened.

## 8 GiB memory (experimental)

**I've run this on one console so far, mine on 14.23.** The game's memory limit went from 6.19 to 9.19 GiB, and back
when I closed the game. On other firmwares nobody has run it with the port yet. It writes to the console's kernel, and
if something is off there it can freeze the console. It's off unless you turn it on: Memory on the launcher's Display
page, or `mem8gb=1`. I haven't seen a difference in the game itself yet.

In 1.1.4 this setting did nothing, on any firmware. Use 1.1.5 or newer.

It gives the game 8 GiB of memory for that start, instead of the 5.25 GiB a PS4 game gets. The code is from
[NeoEnabler](https://github.com/gasb07/NeoEnabler) by gasb07 and contributors, and the entry for 14.23 is mine. It
puts a hook in the console's menu that holds the game's start for a moment, raises the game's memory and lets it go
on. When the game closes, the memory goes back and the hook is taken out.

- Load [ps-patch-system](https://github.com/illusionyy/ps-patch-system) before you press Play, with its patches for
  RDR2 off. The hook needs it. Without it the game starts with its usual memory, and a message says so
- On 14.xx the official ps-patch-system doesn't work yet. I used
  [TheaCriminal's build](https://github.com/TheaCriminal/ps-patch-system/releases/tag/52327168640)
  (`patch-bundle-loader-prospero.elf`)
- Don't use it together with NeoEnabler
- It's for firmware 5.50 to 13.60, 14.23 and 14.42. In NeoEnabler it has been used on 9.00, 10.01, 12.02, 12.20,
  12.70, 13.00, 13.20, 13.60 and 14.42. The others haven't been tried there either
- If a message tells you to restart the console, do that before you start another game

The lines with `8GB` in `port.log` say what it did. If you try it, please send me that log, whether it worked or not.

## Full 4K

On a PS4 Pro the game draws 1920x2160 and fills in every other pixel to make 4K. It can draw all of 3840x2160
too, but that needs about 455 MB more than it has for its pictures, and it stops when that runs out. The highest
shadows need another 320 MB.

That memory comes from the game's main memory, which the PS4 Pro has more of than the first PS4. If
there isn't enough when the game starts, you get the checkerboard picture, and `port.log` says so. The code is
[core/room.c](core/room.c).

The resolution is set when the game starts. If you start at 30 and switch to 60 in the menu, the picture stays
full 4K and 60 won't hold. Start at 60 for a steady 60.

## No limit

At 30 fps the quality mode has time to spare. `fps=0`, or **No limit** in the launcher and the menu, lets it run
as fast as the console can draw it. I measured 36 to 46 fps with everything at its highest, standing and turning
in towns and in the swamp.

It reacts quicker than 30, but it looks less even. The TV gets 60 pictures a second, so some frames stay for one
of them and some for two. PS4 games can't use the PS5's VRR, which would fix that.

## 60 fps

RDR2 1.32 can freeze at 60 fps: the picture stops and gets a bit darker, and the game never comes back. It
froze on me four times in 49 minutes. I found out why, and it isn't down to one patch.

The game gives the graphics chip its drawing and its lighting work separately, and they wait for each other
through the same few numbers in every frame. At 30 fps one frame is done long before the next. At 60 the next
frame's lighting can start too early, take the last frame's number, and then both sides wait forever.

The port makes the lighting wait until its own frame has started. The fix is in
[src/order.h](src/order.h), under 200 bytes, and other 60 fps patches can use it under the GPL-3.0.

With it I played an hour on my PS5, 57 minutes of that at 60, and it didn't freeze once. That was riding,
cutscenes, a shootout and loading other parts of the map, all early in the story. It averaged 59.9 fps and
only dipped, to 57 at the lowest, while a new area loaded.

Later I went through 21 towns and places in one go, Saint Denis among them, and every one averaged 59.9 fps.
A thunderstorm in Saint Denis at night still averages 59.5 or more, but loses single frames. Set `graphics`
to `stock` if you notice them.

## Mods

Each mod gets its own folder in `/data/rdr2-ps5-port/mods`:

```
mods/My Light/common/data/visualsettings.dat    a file the game opens as common:/data/visualsettings.dat
mods/My Light/platform/...                      the same for platform:/
mods/My Light/update/...                        the same for update:/
mods/My Textures/stream/anything.otd            a texture or model, instead of the one with that name
```

- If two mods have the same file, the folder later in the alphabet wins. Put `-` in front of a folder's name
  to switch it off.
- Start the game again after a change. The log says which files were used.

The PS4 game can't read most PC files as they are. Text files like `visualsettings.dat` are the same on both.
Textures (`.ytd`) and data tables (`.ymt`) have to be converted first with
[rdr2-ps4-modding](https://github.com/bt-rs/rdr2-ps4-modding), and whole `.rpf` archives don't work. So far
only a small text file has been tried on a console, so tell me what works for you.

## Planned

- The launcher's settings inside the game: a tab of their own in RDR2's settings menu, the way
  [Leonida Enhanced Edition](https://github.com/lowbit/leonida-enhanced-edition) does it in GTA 6. Then you won't need
  the launcher to change something.

## Building

```sh
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk   # one that knows your firmware, see Dockerfile
make -C src                                   # the payload
tools/get_deps.sh                             # what the launcher is built with, and SQLite
tools/build_app.sh                            # the launcher, with the payload in it
test/run_all.sh                               # every test, about half a minute
```

The places in the game are in `core/functions.h`. To check them against your own decrypted `eboot.bin`:

```sh
python3 tools/check_eboot.py eboot.bin --out offsets.json
RDR2_EBOOT=eboot.bin test/run_all.sh
```

## Support

Everything here is free. If this is how you wanted to play RDR2 on PS5, you can buy me a coffee.

<a href="https://buymeacoffee.com/theghostonline"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-violet.png" alt="Buy Me a Coffee" height="50"></a> <a href="https://ko-fi.com/theghostonline"><img src="https://theghostonline.dev/assets/img/kofi-button.png" alt="Support on Ko-fi" height="50"></a>

Can't donate? A star or a bug report with your `port.log` helps too.
Every release gets posted on Discord, and it's the quickest place to get help: [#rdr2-ps5-port](https://discord.gg/CPMG3FQkbe).

## Credits

- **[armanate](https://github.com/armanate/rdr2-60fps-runtime-patcher)**: the 60 fps patcher this is built on,
  itself built on **[KurohaXR](https://github.com/KurohaXR/rdr2-60fps-autopatch)**'s. The patch is **Jao**'s, and
  the memory code is from **OpenSourcereR**'s [ps5debug-NG](https://github.com/OpenSourcereR-dev/ps5debug-NG)
- **[Evasion3356](https://github.com/Evasion3356/Rampagio)**: Rampagio, which the menu is based on
- **[Halen84](https://github.com/Halen84/RDR2-Native-Menu-Base)**: drawing a menu the way the game does, and the script
  listings that showed how its honor bar works
- **[OldKrab](https://github.com/OldKrab/rdr2-dualsense)**: how each weapon's trigger feels
- **[elripalda](https://github.com/elripalda/gta4-ps5)**: the launcher's layout
- **[BlackBear](https://github.com/BlackBearRevived/ps5-native-app-boilerplate)** and
  **[John Törnblom](https://github.com/ps5-payload-dev/sdk)**: the tools that make PS5 apps and payloads
- **[X1NONs](https://github.com/X1NONs/PrefBar)**: PrefBar, which showed how to read the console's heat, clocks,
  fan and power
- **[jamesst20](https://github.com/jamesst20/OpenLeonidaMenu)**: how a menu gets into a running game
- **[bt-rs](https://github.com/bt-rs/rdr2-ps4-modding)**: how the PS4 version stores its pictures
- **[ricardoofnl](https://github.com/ricardoofnl/cowboy-menu)**, **fresnohernandez99**, **femga** and
  **SuleMareVientu**: where 1.32 keeps its script functions, graphics settings, pictures and the snipers' shots

Licences are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## License

GPL-3.0, see [LICENSE](LICENSE).

## Legal notice

This is a free fan project. You need your own copy of the game, and no game files are included. It isn't made or
endorsed by Rockstar Games, Take-Two or Sony. A bit more is in [NOTICE.md](NOTICE.md).
