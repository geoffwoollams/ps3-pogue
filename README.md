<p align="center"><img src=".github/ps3-pogue.svg" width="128" alt=""></p>

<h1 align="center">ps3-pogue</h1>

<p align="center"><i>PlayStation 3 games for Pogue.</i></p>

Runs PlayStation 3 games for [Pogue](https://github.com/geoffwoollams/pogue). It is [RPCS3](https://github.com/RPCS3/rpcs3) without an
interface: no list of games, dialogs or settings window. The game opens in a window of its own, with its own name, and the program
ends when the game does.

It is for 64-bit Linux on x86-64 (glibc 2.35 or later) and needs Vulkan 1.2 or OpenGL 4.3, a fast processor with at least six cores, and
the console's own software, which Sony gives out (below).

## Using it

```
ps3-pogue firmware PS3UPDAT.PUP                      # installs the console's software; once
ps3-pogue install update.pkg                         # installs a .pkg: an update, extra content or a whole game
ps3-pogue launch "My Game" --set resolution=1.5      # shows the game, returns when it ends
```

A game is a disc's folder (with `PS3_GAME` in it), an `.iso`, an installed game's `.pkg`, or a program (`.elf`, `.self`).

**The console's software.** Games need it, and Sony has it for everyone: the update file on
[its support pages](https://www.playstation.com/en-us/support/hardware/ps3/system-software/). Pogue downloads it from there by itself.

**The first start of a game takes minutes**, because the game is translated for this computer. A bar shows how far that is.
What was translated is kept, so later starts take seconds. That takes from tens to some hundred MB a game, in the
folder `~/.local/share/pogue/runnerdata/ps3-pogue/cache`, which can be deleted: the next start is then a long one again. After an update of ps3-pogue a
part is translated anew.

**Encrypted images** need their key beside them, with the same name and `.dkey` or `.key`.

The wiki has [all commands, patches and folders](https://github.com/geoffwoollams/ps3-pogue/wiki/Using-it-without-Pogue), [the settings](https://github.com/geoffwoollams/ps3-pogue/wiki/Settings), and
[what to do when something goes wrong](https://github.com/geoffwoollams/ps3-pogue/wiki/Troubleshooting).

`ps3-pogue update` gets the newest release and puts it in place of this one; saves, states and settings stay. Pogue updates
the copy it has by itself.

## Playing

The menu (volume, screenshot, quit) opens with View+B on a controller or Shift+Esc, and the game waits while it is open. F11 or
Alt+Enter goes in and out of full screen.

Games with a LAN or System Link mode can be played with others, in a local network, over a VPN such as Tailscale, or with several copies on one
computer: choose that mode in the game, and it finds the others by itself. This uses the UDP ports 47630 to 47637, and some games also open TCP
ports, which they choose themselves. [Playing together](https://github.com/geoffwoollams/ps3-pogue/wiki/Playing-together) has the rest: firewalls, names, and computers that aren't found.

## Compared to RPCS3

- A game starts from Pogue or with one command, without a list of games, dialogs or a settings window, and a bar shows how far the first
  start is.
- LAN and System Link games find each other on a local network or a VPN with nothing to set up, also between several copies on one computer,
  and each player has a name of their own.
- There is no online service and no account: network play is between your own computers. Games are cut off from the internet unless you
  let one use it.
- SPU programs are compiled once and kept, so later starts are quicker: in one game about 4,800 of them are ready in 0.02 seconds instead
  of 3.
- Repaired: Call of Duty 4 no longer hangs or crashes on a busy computer.
- Your games' details are read in a separate, limited process, so a damaged file doesn't take the program down with it.
- It keeps its own data folder and never touches an RPCS3 of your own.

## Thanks

To the developers of [RPCS3](https://github.com/RPCS3/rpcs3), who made these games playable on a computer, and to the people in its community
who make the game patches. To the authors of LLVM, FFmpeg, SDL and the other libraries it is built with.

## Licences

ps3-pogue's own code, and its changes to RPCS3, are Copyright (C) 2026 Geoff Woollams ([NOTICE](NOTICE)). It is under the GNU General Public License 2.0 ([LICENSE](LICENSE)), as RPCS3 is. A release has the licences of everything in
it in `THIRD-PARTY`, and the source of all of it beside it.

RPCS3's source, as it is built here, is in `upstream/`, each part with its own licence; `upstream.txt` says where each is from. The changes to it are in `patches/`.

PlayStation is a trademark of Sony Interactive
Entertainment, which has no part in this project.
