<p align="center"><img src=".github/xbox-pogue.svg" width="128" alt=""></p>

<h1 align="center">xbox-pogue</h1>

<p align="center"><i>Original Xbox games, straight from the disc.</i></p>

Runs games for the original Xbox (2001) for [Pogue](https://github.com/geoffwoollams/pogue). It is
[xbased](https://github.com/crazyriddler/xbased) without its interface: no dashboard, library or settings screens, and no
connections to the internet. The game opens in a window of its own, with its own name, and the program ends when the game
does.

It has the same title bar and in-game menu as Pogue's other runners. View+B on a controller, Shift+Esc or the title bar's
menu button opens the menu: pause, save and load states, volume, screenshot and quit. In full screen the title bar slides
down when the mouse reaches the top.

It is one program of about 13 MB for 64-bit Linux, on x86_64 or ARM64 (experimental), and needs a graphics card with
Vulkan. It needs no BIOS and no files from a console.

## Using it

```
xbox-pogue info PATH [--icons FOLDER]   # the games at PATH: names, ids, versions, regions, icons (JSON), without starting them
xbox-pogue patches PATH                 # the patches and cheats for the game at PATH (JSON)
xbox-pogue settings                     # what --set takes (JSON)
xbox-pogue controllers                  # the controllers plugged in (JSON)
xbox-pogue launch PATH                  # shows the game, returns when it ends
    --title NAME         the window's title
    --player DEVICE=N    gives a controller's id, or keyboard, to player N, 1 to 4; the rest are player 1's
    --only-players       the rest are nobody's: this copy ignores them, the keyboard and mouse included
    --patch NAME         turns a patch or cheat on; once for each
    --state N            starts from saved state N, 1 to 10
    --windowed           starts in a window rather than full screen
    --set NAME=VALUE     one of the settings
```

`PATH` is a disc image (`.iso`, `.xiso`, a full disc or only its game part, `.cci`, `.chd`), a folder with a `default.xbe`
in it, or that file. `info` also takes a folder with any of those somewhere inside, and gives each game's own `path` for
`launch`. Games are never written to. F11 or Alt+Enter goes in and out of full screen.

It ends with 0 when the game does, 1 if something went wrong, 2 if it was called wrongly and 139 if the game crashed. The
last line on stderr then says why, and stdout has it as JSON: `{"error": {"code": "xbox-360", "message": "..."}}`.

The launcher gives the title bar and the menu the game's picture, a logo, a colour and a language with pogue-overlay's
`POGUE_OVERLAY_*` variables.

The game's saves, states, shader caches and `log.txt` live in `~/.local/share/xbox-pogue/`, or in the folder
`XBOX_POGUE_DATA` names.

## Patches and cheats

Patches by xbased's authors for 14 games come with it, most of them for 60 or 120 frames a second. More can go into
`patches/` in the data folder: `mods/<TITLE ID>/` for `.JMP` and `.ips` files and folders with a `mod.txt`,
`cheats/<TITLE ID>/` for `.etm` and `.xbtf` files. None of them is on until
`--patch` names it, and only what fits the game's version is listed.

One repair of xbox-pogue's own is always on: a System Link game of Halo goes on when one of the consoles leaves.

## Playing together over a network

Games that could link consoles (System Link) find other computers by themselves, on the same network or over a VPN such as
Tailscale: start the game on each, and choose System Link in its menu. `--set lan_peers=HOST,...` names computers that aren't
found, by address or name; one of the two is enough. The game goes on while the menu is open in a match, as the others don't
wait. A firewall has to let UDP port 3075 in. Several copies on one computer find each other too, each with a data folder of its
own; they use the ports after it, up to 3082. `--set system_link=off` turns it off.

`--set player_name=NAME` is for games that take a name from the console. Halo shows it in its list of games and above each
console in the lobby; in a match players have the names of their profiles there, as they do in Halo 2. Without it a word is
drawn from a list the first time, and kept. If two computers have the same name, one becomes "Kiri 2".

## Keyboard

The keyboard plays as player 1.

| Xbox | Key | Xbox | Key |
|---|---|---|---|
| Left stick | W A S D | Right stick | arrows |
| A, B, X, Y | Space, C, R, F | D-pad | I J K L |
| White, Black | Q, E | Triggers | Z, X |
| Start, Back | Enter, Tab | Press the sticks | Left Shift, V |

On a newer controller the shoulder buttons are White and Black.

## Licences

xbox-pogue has the licence of xbased, the GPL 3.0 or later ([LICENSE](LICENSE)). A release has the licences of everything
in it in `THIRD-PARTY`, and the complete source beside it.

One term is added under section 7(b) of the GPL 3: the attribution **"Based on xbox-pogue by Geoff Woollams,
https://github.com/geoffwoollams/xbox-pogue"** must be kept in every copy, modified version and work based on it. [NOTICE](NOTICE)
says where. It is for xbox-pogue's own work, not xbased's.

It has no system software, fonts or programs of Microsoft's in it, and no games. Xbox is a trademark of Microsoft, which has no part
in this project.
