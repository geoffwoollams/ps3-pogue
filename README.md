<p align="center"><img src=".github/ps3-pogue.svg" width="128" alt=""></p>

<h1 align="center">ps3-pogue</h1>

<p align="center"><i>PlayStation 3 games for Pogue.</i></p>

Runs PlayStation 3 games for [Pogue](https://github.com/geoffwoollams/pogue). It is [RPCS3](https://github.com/RPCS3/rpcs3) without an
interface: no list of games, dialogs or settings window. The game opens in a window of its own, with its own name, and the program
ends when the game does.

It is for 64-bit Linux on x86-64 and ARM64 (glibc 2.35 or later; ARM64 is experimental, and needs an ARMv8.1 processor, so not a Raspberry Pi 4) and needs Vulkan 1.2 or OpenGL 4.3, a fast processor with at least six cores, and
the console's own software, which Sony gives out (below).

## Using it

```
ps3-pogue firmware PATH            # installs the console's software, PS3UPDAT.PUP; once
ps3-pogue firmware                 # which is installed (JSON)
ps3-pogue info PATH                # the games at PATH: names, ids, versions (JSON), without starting them
    --icons FOLDER       puts their pictures there
ps3-pogue install PATH             # installs a .pkg: an update, extra content or a whole game
ps3-pogue patches PATH             # RPCS3's patches for the game at PATH (JSON); with --all, those for its other versions too
ps3-pogue settings                 # what --set takes (JSON); with --all, RPCS3's own too
ps3-pogue controllers              # the controllers plugged in (JSON)
ps3-pogue launch PATH              # shows the game, returns when it ends
    --title NAME         the window's title
    --player DEVICE=N    gives a controller's id, or keyboard, to player N; the rest are player 1's
    --only-players       the rest are ignored; those named are heard while another window is in front
    --windowed           starts in a window rather than full screen
    --set NAME=VALUE     a setting
    --recommended FILE   RPCS3's settings for this game, under those of --set
    --patch NAME         turns a patch on; once for each
    --patch-value NAME=VALUE   one of the values of the patch named before it
    --wait-text TEXT     what is shown while the game is made ready
    --progress           says how far that is, in lines of JSON; also for firmware and install
ps3-pogue version
```

`PATH` is a disc's folder (with `PS3_GAME` in it), an `.iso`, an installed game's `.pkg`, a program (`.elf`, `.self`), or a folder with
games anywhere in it.

**The console's software.** Games need it, and Sony has it for everyone: the update file on
[its support pages](https://www.playstation.com/en-us/support/hardware/ps3/system-software/). Pogue downloads it from there by itself.

**The first start of a game takes minutes**, because the game is translated for this computer. A bar shows how far that is.
Later starts take seconds.

**Encrypted images** need their key beside them, with the same name and `.dkey` or `.key`.

What goes wrong is told as `{"error": {"code": ..., "message": ...}}` with exit status 1.

### Settings

| | |
|---|---|
| `resolution=auto` | times the console's own: `1`, `1.5`, `2`, `3`, `4`; `auto` fits the display and the graphics card |
| `picture_shape=game` | `stretch`: fills the window |
| `screen=smooth` | `sharp` (FidelityFX), `pixels` |
| `smooth_edges=on` | `off`: faster on a slow graphics card |
| `anisotropic_filter=auto` | `2`, `4`, `8`, `16`: sharper floors and roads |
| `frame_limit=auto` | `30`, `60`, `off` |
| `frame_skip=off` | `on`: leaves pictures out when the graphics card is too slow |
| `vsync=off` | `on`: no torn pictures on X11 |
| `shaders=background` | `wait`: nothing is ever missing for a moment, but the game stutters; `interpreter` |
| `processor=safe` | `fast`, `fastest`: speeds up some games and breaks others |
| `language=auto` | the console's language: `en`, `en-GB`, `ja`, `fr`, `es`, `de`, `it`, `nl`, `pt`, `pt-BR`, ... |
| `confirm_button=cross` | `circle`: as in Japan |
| `sound=stereo` | `surround`, `surround7` |
| `volume=` | 0 to 100; as it was last time without it |
| `rumble=on` | |
| `motion=on` | the controller's motion sensors |
| `lan_play=on` | `off`: the game sees no network |
| `lan_peers=` | addresses or names of other players' computers, separated by commas, for a network where they aren't found by themselves |
| `player_name=` | what games call the player: up to 15 letters without accents, digits and single spaces, a letter first; without it, a name drawn from a list |
| `show_fps=off` | |
| `graphics_card=auto` | `fast`, `saving`: which, where there are two |
| `renderer=auto` | `vulkan`, `opengl` |
| `core.SECTION/NAME=VALUE` | any of RPCS3's own |

### Patches

RPCS3's community keeps a list of patches for about 1100 games and editions: more pictures a second, wide displays, effects
turned off, cheats, a few repairs. ps3-pogue reads it from `patches/patch.yml` in its data folder, and Pogue downloads it there from RPCS3.
**No patch is on unless you choose it**, as one can crash a game or harm its saves. Most are for a game's
last version, so its update has to be installed first (`ps3-pogue install`).

One repair of ps3-pogue's own is always there: Call of Duty 4 could hang or crash on a busy computer.

### Playing

The menu (volume, screenshot, quit) opens with the Guide button, View+B, or Shift+Esc, and the game waits while it is open. F11 or
Alt+Enter goes in and out of full screen. Keys: arrows for the direction pad, WASD and IJKL for the sticks, Space, C, R and F for
cross, circle, square and triangle, Q and E for L1 and R1, Z and X for L2 and R2, G and H for pressing the sticks, Enter for
start, Tab for select.

Games with a LAN or System Link mode can be played with others, each with a copy of the game: choose that mode in the game, and it finds
the others by itself, in a local network and over a VPN such as Tailscale. Where it doesn't, `--set lan_peers=ADDRESS` on one side says where
the other is. This uses the UDP ports 47630 to 47637, and some games also open TCP ports, which they choose themselves. Several copies on
one computer find each other too, each with a data folder of its own (`PS3_POGUE_DATA`). The menu doesn't stop such a match. There is no
other online play: PlayStation Network is never contacted, and games can't look up their old servers.

Each player has a name, such as "Otter", which is drawn from a list the first time and stays the same after that. `--set player_name=NAME`
gives another. If somebody else on the network has the same name, one of the two gets a number, such as "Otter 2", until the game is closed.

### Files

Saves, installed games, the console's software, caches and `log.txt` live in `~/.local/share/ps3-pogue/`, or in the folder
`PS3_POGUE_DATA` names. An RPCS3 of your own is never touched, and nothing is ever written beside a game.

## Licences

ps3-pogue's own code, and its changes to RPCS3, are Copyright (C) 2026 Geoff Woollams ([NOTICE](NOTICE)). It is under the GNU General Public License 2.0 ([LICENSE](LICENSE)), as RPCS3 is. A release has the licences of everything in
it in `THIRD-PARTY`, and the source of all of it beside it.

RPCS3's source, as it is built here, is in `upstream/`, each part with its own licence; `upstream.txt` says where each is from. The changes to it are in `patches/`.

PlayStation is a trademark of Sony Interactive
Entertainment, which has no part in this project.
