<p align="center"><img src=".github/xbox-pogue.svg" width="128" alt=""></p>

<h1 align="center">xbox-pogue</h1>

<p align="center"><i>Original Xbox games, straight from the disc.</i></p>

Runs games for the original Xbox (2001) for [Pogue](https://github.com/geoffwoollams/pogue). It is
[xbased](https://github.com/crazyriddler/xbased) without its interface: no dashboard, library or settings screens, and no
connections to the internet, except by `xbox-pogue update`. The game opens in a window of its own, with its own name, and the
program ends when the game does.

It has the same title bar and in-game menu as Pogue's other runners. View+B on a controller, Shift+Esc or the title bar's
menu button opens the menu: pause, save and load states, volume, screenshot and quit. In full screen the title bar slides
down when the mouse reaches the top.

It is one program of about 13 MB for 64-bit Linux on x86-64, and needs a graphics card with
Vulkan. It needs no BIOS and no files from a console.

## Using it

```
xbox-pogue launch "My Game.iso"
```

It takes a disc image (`.iso`, `.xiso`, `.cci`, `.chd`) or a folder with a `default.xbe` in it. Games are never written to.
F11 or Alt+Enter goes in and out of full screen.

Downloadable content and updates, as the folders a console's hard disk has (`$c` and `$u`), are used from where they are, and never
changed: `--content FOLDER` when a game is started, or a folder with several. `xbox-pogue content list FOLDER` says what is there, and
with `--game GAME` whether it fits that game. In Pogue, drop them on the window.

`xbox-pogue update` gets the newest release and puts it in place of this one; saves, states and settings stay. Pogue updates
the copy it has by itself.

The [wiki](https://github.com/geoffwoollams/xbox-pogue/wiki) has the rest:

- [Using it without Pogue](https://github.com/geoffwoollams/xbox-pogue/wiki/Using-it-without-Pogue): every command and option, controllers, the keyboard, folders
- [Settings](https://github.com/geoffwoollams/xbox-pogue/wiki/Settings): resolution, widescreen and the others, patches and cheats
- [Playing together](https://github.com/geoffwoollams/xbox-pogue/wiki/Playing-together)
- [Troubleshooting](https://github.com/geoffwoollams/xbox-pogue/wiki/Troubleshooting)

## Playing together

Games with System Link find other computers by themselves, on the same network or over a VPN such as Tailscale: start the game on
each, and choose System Link in its menu. A firewall has to let UDP ports 3075 to 3082 in.
[More about it](https://github.com/geoffwoollams/xbox-pogue/wiki/Playing-together)

## Compared to xbased

- A game starts from Pogue or with one command, without a dashboard or library, and has the same title bar and menu as Pogue's other games.
- System Link finds other computers on every network this one is on, VPNs such as Tailscale among them. Several copies can play on one
  computer, and each player has a name.
- No connections to the internet, except by `xbox-pogue update`.
- Repaired, among others: some pictures that turned white, looping sounds that played slightly off pitch, games left waiting for ever on a
  part of themselves that had ended, and a crash on desktops without a clipboard.
- With System Link on, the network chip sleeps until there is something to do, instead of waking the processor 50 times a second.
- Damaged saved states, patch files and cheat files are checked more closely.

## Thanks

To [crazyriddler](https://github.com/crazyriddler), who makes [xbased](https://github.com/crazyriddler/xbased), and to everyone xbased thanks,
above all the developers of [xemu](https://xemu.app) and [hakuX](https://github.com/rfandango/hakuX). To the authors of SDL, glslang, Zydis
and the other libraries.

## Licences

xbox-pogue has the licence of xbased, the GPL 3.0 or later ([LICENSE](LICENSE)). A release has the licences of everything
in it in `THIRD-PARTY`, and the complete source beside it.

One term is added under section 7(b) of the GPL 3: the attribution **"Based on xbox-pogue by Geoff Woollams,
https://github.com/geoffwoollams/xbox-pogue"** must be kept in every copy, modified version and work based on it. [NOTICE](NOTICE)
says where. It is for xbox-pogue's own work, not xbased's.

It has no system software, fonts or programs of Microsoft's in it, and no games. Xbox is a trademark of Microsoft, which has no part
in this project.
