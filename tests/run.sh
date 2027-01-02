#!/bin/bash
# Tests dist/xbox-pogue with small discs of its own (tests/images.py): no games, no sound, and only on a hidden desktop.
# usage: tests/run.sh    What it made stays in build/tests/ to look at. Needs a graphics card with Vulkan, Xvfb and gamescope.
cd "$(dirname "$0")/.." || exit 1
work=$PWD/build/${WORK:-tests} program=${XBOX_POGUE:-$PWD/dist/xbox-pogue}
rm -rf "$work"; mkdir -p "$work/discs"
export LAN_TEST_TAILSCALE=/nonexistent # not this computer's
python3 tests/images.py "$work/discs"
command -v chdman > /dev/null && chdman createdvd -i "$work/discs/Test Game.iso" -o "$work/discs/packed.chd" > /dev/null 2>&1
before=$(cd "$work/discs" && find . | sort | xargs -d '\n' stat -c '%n %s %Y' | sha256sum)
extras=$(cd "$work/extras" && find . -type f | sort | xargs -d '\n' stat -c '%n %s %Y' | sha256sum)
passed=0 failed=0
ok() { passed=$((passed + 1)); }
bad() { failed=$((failed + 1)); echo "FAILED: $1"; }
is() { [ "$2" = "$3" ] && ok || bad "$1: $2, not $3"; }
# a value in JSON: json FILE EXPRESSION
json() { python3 -I -c 'import json, sys
d = json.load(open(sys.argv[1]))
print(eval(sys.argv[2]))' "$1" "$2" 2>&1 | tail -1; }
info() { # PATH EXPRESSION EXPECTED
    timeout 30 "$program" info "$work/discs/$1" --icons "$work/icons" > "$work/info.json" 2> /dev/null
    is "info $1: $2" "$(json "$work/info.json" "$2")" "$3"
}
info "Test Game.iso" 'd[0]["name"], d[0]["title_id"], d[0]["version"], d[0]["regions"]' "('Test Game', '54530001', 3, ['NTSC-U', 'PAL'])"
info "Test Game.iso" 'd[0]["icon"].split("/")[-1]' 54530001.3.png
is "the icon" "$(python3 -I -c 'import struct, sys
print(struct.unpack(">II", open(sys.argv[1], "rb").read()[16:24]))' "$work/icons/54530001.3.png" 2>&1 | tail -1)" "(64, 64)"
info folder 'd[0]["name"], d[0]["path"].split("/")[-1]' "('Über Spiel ゲーム', 'folder')"
info folder/default.xbe 'd[0]["path"].split("/")[-1]' folder
info deep 'd[0]["title_id"], d[0]["path"].split("/")[-1]' "('54530003', 'Deep.xiso')"
info . 'len(d) >= 5' True
info full.iso 'd[0]["title_id"]' 54530001
info packed.cci 'd[0]["title_id"], d[0]["icon"] is not None' "('54530001', True)"
[ -f "$work/discs/packed.chd" ] && info packed.chd 'd[0]["title_id"]' 54530001
for each in 360.iso:xbox-360 360:xbox-360 360/default.xex:xbox-360 video.iso:not-a-game cut.iso:incomplete bad-program.iso:incomplete \
    cut-program.iso:incomplete noise.iso:not-a-game noise.cci:not-a-game noise.chd:not-a-game empty.iso:not-a-game \
    text.txt:not-a-game ../none:no-game nothing-here:no-file; do
    info "odd/${each%:*}" 'd["error"]["code"]' "${each#*:}"
done
# downloadable content and updates, which are no games
content() { # PATH EXPRESSION EXPECTED [OPTION...]
    "$program" content list "$work/extras/$1" "${@:4}" > "$work/content.json" 2> /dev/null
    is "content $1: $2" "$(json "$work/content.json" "$2")" "$3"
}
reads=$work/discs/reads.iso
content TDATA '[(x["kind"], x["title_id"], x["name"], x["game"], x["file"], x["whole"], x["fits"]) for x in d]' \
    "[('dlc', '54530010', 'Neue Straßen', '', '5453001000000001', True, 'unknown'), ('update', '54530010', '', 'Reads', '\$u', True, 'unknown')]"
content TDATA '[x["fits"] for x in d]' "['yes', 'yes']" --game "$reads"
content 'TDATA/54530010/$u' '[(x["kind"], x["path"][-3:]) for x in d]' "[('update', '/\$u')]"
content 'TDATA/54530010/$u/default.xbe' '[x["kind"] for x in d]' "['update']"
content older '[(x["fits"], x["why"]) for x in d]' "[('no', 'not-newer')]" --game "$reads"
content editions '[(x["fits"], x["why"], x["exact"]) for x in d]' "[('no', 'another-edition', False), ('yes', '', False)]" --game "$reads"
content 'TDATA/54530010/$u' '[(x["fits"], x["exact"]) for x in d]' "[('yes', True)]" --game "$reads"
content "By another name" '[(x["file"], x["name"], x["fits"], x["why"]) for x in d]' "[('5453000100000007', 'Elsewhere', 'no', 'another-game')]" --game "$reads"
content Update '[(x["kind"], x["name"], x["game"], x["title_id"]) for x in d]' "[('update', 'Update 2', 'Test Game', '54530001')]"
content damaged '[x["whole"] for x in d]' "[False, False]"
content saved d "[]"; content nothing-here d "[]"
content Reads '[x["file"] for x in d]' "['5453001000000005']"
content TDATA 'd["error"]["code"]' not-a-game --game "$work/discs/odd/text.txt"
"$program" content list 2> /dev/null; is "content without a path" $? 2
info ../extras '[x["path"].split("/")[-1] for x in d]' "['Reads']"
info '../extras/TDATA' 'd["error"]["code"]' no-game
info '../extras/TDATA/54530010/$u/default.xbe' 'd["error"]["code"]' no-game
"$program" settings > "$work/settings.json"; is settings "$(json "$work/settings.json" 'all("default" in x for x in d)')" True
is "the option it says it has" "$(json "$work/settings.json" '[x["name"] for x in d if x.get("option")]')" "['--only-players']"
patches() { XBOX_POGUE_DATA=$1 "$program" patches "$2" > "$work/patches.json" 2> /dev/null; json "$work/patches.json" "$3"; }
is "no patches" "$(patches "$work/none" "$work/discs/Test Game.iso" d)" "[]"
is patches "$(patches "$work" "$work/discs/Test Game.iso" 'sorted((p["kind"], p["name"], p["author"], p["description"]) for p in d)')" \
    "[('cheat', 'Always blue', '', 'Every frame'), ('frame rate', 'Blue', 'Us', 'Turns it blue.'), ('other', 'Offset', '', ''), ('widescreen', 'Widescreen (Someone)', 'Someone Else', 'Blue too')]"
is "patches for another game" "$(patches "$work" "$work/discs/quits.iso" d)" "[]"
is "patches with places that wrap around" "$(patches "$work" "$work/discs/wraps.iso" '[p["name"] for p in d]')" "['Check']"
is "patches for a wrong file" "$(patches "$work" "$work/discs/odd/text.txt" 'd["error"]["code"]')" not-a-game
"$program" controllers > "$work/controllers.json"; is controllers "$(json "$work/controllers.json" 'type(d).__name__')" list
"$program" update now 2> /dev/null; is "update takes nothing else" $? 2
mkdir -p "$work/pogue/xbox/runtime"; cp "$program" "$work/pogue/xbox/runtime/xbox-pogue"
is "Pogue's own copy" "$("$work/pogue/xbox/runtime/xbox-pogue" update 2>&1; echo $?)" "xbox-pogue: this one belongs to Pogue, which updates it
1"
"$program" nonsense 2> /dev/null; is "a command that isn't one" $? 2
"$program" launch 2> /dev/null; is "launch without a game" $? 2

# play NAME PATH EXPECTED-STATUS [OPTION...] < SCRIPT, whose @ is the test's own folder
play() {
    local name=$1 path=$2 status=$3; shift 3
    local dir=$work/$name; mkdir -p "$dir"; sed "s#@#$dir/#g" > "$dir/script"
    # (the shaders that all games share, from the first program on: a score of programs that build them at once take a minute)
    [ -n "${DATA:-}" ] || [ -d "$dir/data/shaders" ] || [ ! -d "$work/warm/data/shaders" ] || { mkdir -p "$dir/data"; cp -r "$work/warm/data/shaders" "$dir/data/"; }
    # (a home of its own: the menu's screenshots go there, not among the player's pictures)
    echo "XDG_PICTURES_DIR=\"$dir\"" > "$dir/user-dirs.dirs"
    SDL_AUDIO_DRIVER=${AUDIO:-dummy} XBOX_POGUE_DATA="${DATA:-$dir/data}" HOME="$dir" XDG_CONFIG_HOME="$dir" XDG_CACHE_HOME="$work/cache" __GL_SHADER_DISK_CACHE_PATH="$work/cache" XBOX_POGUE_SCRIPT="$dir/script" \
        timeout -k 5 "${LIMIT:-90}" tests/hidden-desktop.sh "${KIND:-wayland}" ${ENDS:+python3 -I tests/ends.py "$dir/took"} "$program" launch "$path" --windowed "$@" > "$dir/out" 2> "$dir/err"
    is "$name: exit status" $? "$status"
}
code() { is "$1: code" "$(json "$work/$1/out" 'd["error"]["code"]')" "$2"; }
says() { grep -qx "xbox-pogue: $2" "$work/$1/err" && ok || bad "$1 doesn't say: $2"; }
log() { grep -q "$2" "$work/$1/data/log.txt" && ok || bad "$1: no \"$2\" in log.txt"; }
# the colour in the middle of a PNG, as red green blue
colour() { python3 -I tests/colour.py "$1"; }
part() { # NAME: what a part that ran beside the others found
    echo "$passed $failed" > "$work/$1.count"
}
game="$work/discs/Test Game.iso"
if [ -n "${EMULATED:-}" ]; then # tests/aarch64.sh, where a second of a game takes a minute: one game, all the
    # way through. A state is saved several times, as drawing can be too slow for one to be made just then
    play emulated "$game" 0 <<< "0 crawl
20 shot @1.png
21 save 1
40 save 1
60 save 1
80 save 1
110 load 1
140 shot @2.png
180 close"
    for each in 1 2; do
        read -r red green blue <<< "$(colour "$work/emulated/$each.png")"
        [ "${red:-0}" -gt 240 ] && [ "$blue" -lt 20 ] && ok || bad "emulated: picture $each is $red $green $blue"
    done
    log emulated "^state 1: saved"; log emulated "^state 1: loading"; log emulated "^ended after"
    grep -v "can't be saved now" "$work/emulated/data/log.txt" | grep -q '^error' && bad "emulated: an error in the log" || ok
    echo "$passed passed, $failed failed"
    [ "$failed" = 0 ]; exit
fi
# the graphics driver's first look at xbased's own shaders takes it long, so once for all of the rest
play warm "$game" 0 <<< "60 save 1
120 load 1
240 quit"

{ passed=0 failed=0
play starts "$game" 0 --title "A Game" <<'S'
150 shot @1.png
160 save 3
640 shot @2.png
650 load 3
750 shot @3.png
810 shot @4.png
850 keydown Left_Shift
851 key Escape
859 keyup Left_Shift
910 press down
925 press down
940 press down
955 press down
970 press down
985 press a
1060 window @menu.png
1070 press b
1160 hold back
1163 press b
1172 release back
1220 press up
1240 press a
1300 press up
1320 press a
3000 crash
S
# the program's screen is red with more and more green; a state goes back (the times are far apart, as the program goes on
# counting while a busy computer keeps the script waiting)
read -r red green blue <<< "$(colour "$work/starts/1.png")"; read -r _ later _ <<< "$(colour "$work/starts/2.png")"
[ "${red:-0}" -gt 240 ] && [ "${blue:-99}" -lt 20 ] && [ "${later:-0}" -gt "${green:-0}" ] && ok || bad "the picture: $red $green $blue, then $later"
read -r _ back _ <<< "$(colour "$work/starts/3.png")"; read -r _ on _ <<< "$(colour "$work/starts/4.png")"
[ "${back:-255}" -lt "${later:-0}" ] && [ "${on:-0}" -gt "${back:-255}" ] && ok || bad "a loaded state's picture: $later, then $back, then $on"
is "the menu's screenshot" "$(find "$work/starts" -name 'A Game *.png' | wc -l)" 1
is "a state's file" "$(ls "$work/starts/data/states/54530001.3" | grep -c slot3)" 1
part 1; } > "$work/1.log" 2>&1 &

{ passed=0 failed=0
KIND=x11 play x11 "$game" 0 --set resolution=2 --set picture=fsr --set show_fps=on --set volume=40 --player keyboard=2 <<'S'
40 save 1
70 load 1
100 fullscreen on
200 shot @1.png
210 size 700 500
220 term
S
is "player 2 after loading a state" "$(grep -o '(players [0-9]*)' "$work/x11/data/log.txt" | tail -1)" "(players 12)"
read -r red _ blue <<< "$(colour "$work/x11/1.png")"; [ "${red:-0}" -gt 240 ] && [ "${blue:-99}" -lt 20 ] && ok || bad "the picture on X11"
log x11 "told to end"; log x11 "2 times the resolution"
play quits "$work/discs/quits.iso" 0 <<< "2000 crash"; log quits "the game quit"
play asks "$work/discs/asks.iso" 0 <<< "1000 crash"; log asks "the game quit"
play cci "$work/discs/packed.cci" 0 <<< "100 shot @1.png
300 close"
read -r red _ _ <<< "$(colour "$work/cci/1.png")"; [ "${red:-0}" -gt 240 ] && ok || bad "a CCI's picture"
# a graphics driver so slow that no shader is ever ready: a state loads all the same, and the game ends well
play slow "$game" 0 <<< "1 slow 600000
60 save 1
90 load 1
150 load 1
300 shot @1.png
400 quit"
is "states loaded with a slow driver" "$(grep -c 'the run before it ended' "$work/slow/data/log.txt")" 2
most=$(sed -n 's/.*the run before it ended in \([0-9]*\) ms/\1/p' "$work/slow/data/log.txt" | sort -n | tail -1)
[ "${most:-99999}" -lt 10000 ] && ok || bad "a state waited $most ms for a slow driver"
read -r red _ _ <<< "$(colour "$work/slow/1.png")"; [ "${red:-0}" -gt 240 ] && ok || bad "the picture with a slow driver"
play folder "$work/discs/folder" 0 <<< "100 shot @1.png
300 close"
read -r red _ _ <<< "$(colour "$work/folder/1.png")"; [ "${red:-0}" -gt 240 ] && ok || bad "a folder's picture"
part 2; } > "$work/2.log" 2>&1 &

{ passed=0 failed=0
play crashes "$work/discs/crashes.iso" 139 <<< "2000 quit"; code crashes crashed; says crashes "the game crashed"
# (each shader still being made starts the wait again, and a slow driver may take long over them)
# (and the state is asked for again when drawing was too slow for one to be made just then)
mkdir -p "$work/stuck/data"; : > "$work/stuck/data/log.txt"
{ asked=1
until grep -q "^state 1: saved" "$work/stuck/data/log.txt"; do
    [ "$(grep -cE "^(error )?state 1: " "$work/stuck/data/log.txt")" -lt $asked ] || { echo "save 1" >> "$work/stuck/script"; asked=$((asked + 1)); }
    sleep 0.5
done
printf '+30 stick\n+5 load 1\n' >> "$work/stuck/script"; } &
LIMIT=600 play stuck "$game" 1 <<< "1 patience 5
60 save 1"
kill $! 2> /dev/null; wait $! 2> /dev/null
code stuck not-responding; says stuck "the game stopped responding"
AUDIO=nonsense play silent "$game" 0 <<< "120 quit"
play no-pads "$game" 0 <<< "pads 0
120 quit"
# the same data twice
DATA=$work/twice play twice-1 "$game" 0 <<< "900 quit" & sleep 5
DATA=$work/twice play twice-2 "$game" 1 <<< "1 quit"; code twice-2 already-running; wait $!
# each kind of patch turns the red screen blue; a state saved with one has the game's own code back without it
blue() { # NAME PATCH
    mkdir -p "$work/$1/data"; cp -r "$work/patches" "$work/$1/data/"
    play "$1" "$game" 0 ${2:+--patch "$2"} ${3:-} ${3:+1} <<< "60 save 1
200 shot @1.png
400 quit"
    read -r red _ blue <<< "$(colour "$work/$1/1.png")"
    [ -n "$2" ] && { [ "${red:-99}" -lt 20 ] && [ "${blue:-0}" -gt 240 ] && ok || bad "$1: $red $blue isn't blue"; }
    [ -z "$2" ] && { [ "${red:-0}" -gt 240 ] && [ "${blue:-99}" -lt 20 ] && ok || bad "$1: $red $blue isn't red"; }
}
blue patch-mod Blue; blue patch-jmp "Widescreen (Someone)"; blue patch-ips Offset; blue patch-code "Always blue"; blue patch-off ""
# a cheat file whose table is said to be just below it
mkdir -p "$work/patch-table/data"; cp -r "$work/patches" "$work/patch-table/data/"
play patch-table "$work/discs/cheats.iso" 0 --patch Table <<< "200 shot @1.png
400 quit"
read -r red _ _ <<< "$(colour "$work/patch-table/1.png")"; [ "${red:-0}" -gt 240 ] && ok || bad "the picture with a cheat file"
log patch-table "cheats: .*1 of 1 options on"
# a repair in the folder beside the program is on without being chosen, and isn't in the list
repaired=$work/repaired; mkdir -p "$repaired"; cp "$program" "$repaired/xbox-pogue"
for folder in "$work"/patches/mods/*/"blue 60fps"; do
    mkdir -p "$repaired/mods/$(basename "$(dirname "$folder")")"
    cp -r "$folder" "$repaired/mods/$(basename "$(dirname "$folder")")/system-link"
done
is "repairs aren't listed" "$(program=$repaired/xbox-pogue patches "$work/none" "$game" d)" "[]"
mkdir -p "$work/repair"; program=$repaired/xbox-pogue play repair "$game" 0 <<< "60 save 1
200 shot @1.png
400 quit"
read -r red _ blue <<< "$(colour "$work/repair/1.png")"
[ "${red:-99}" -lt 20 ] && [ "${blue:-0}" -gt 240 ] && ok || bad "repair: $red $blue isn't blue"
grep -q system-link "$work/repair/data/log.txt" && ok || bad "the repair isn't in the log"
grep -q system-link "$work/patch-off/data/log.txt" && bad "a game without a repair has one in its log" || ok
[ -f "$(dirname "$program")/mods/4D530004/system-link/mod.txt" ] && ok || bad "no repair beside the program"
mkdir -p "$work/patch-gone/data"; cp -r "$work/patch-mod/data/states" "$work/patch-gone/data/"; blue patch-gone "" --state
part 3; } > "$work/3.log" 2>&1 &

# content and updates, used from where they are
{ passed=0 failed=0
picture() { read -r red green blue <<< "$(colour "$work/$1.png")"; echo "$((${red:-0} > 240)) $((${green:-0} > 240)) $((${blue:-0} > 240))"; }
told() { python3 -I tests/told.py "$work/$1/data/hdd/Partition1/told.bin" "$2" 2>&1 | tail -1; }
e=$work/extras/TDATA/54530010
play plain "$reads" 0 <<< "150 shot @1.png
200 quit"
is "without its content" "$(picture plain/1) $(told plain names)" "1 0 0 nothing"
play content "$reads" 0 --content "$e/\$c" --content "$work/nothing-here" --content "$work/extras/By another name" --content "$work/extras/older" <<< "150 save 1
200 shot @1.png
300 load 1
400 shot @2.png
500 quit"
is "with its content" "$(picture content/1), $(picture content/2)" "0 1 0, 0 1 0"
is "its description, refused twice, its folder" "$(told content all)" "signed c0000022 c0000022 5453001000000001"
is "nothing of it on the hard disk" "$(find "$work/content/data/hdd" -name '$c' -o -name '5453001000000001' | wc -l)" 0
log content "nothing at"; log content "another game"; log content "the game is newer"
play update "$reads" 0 --content "$work/extras/editions" --content "$e/\$u" --content "$e/\$c" <<< "150 save 1
200 shot @1.png
300 load 1
400 shot @2.png
500 quit"
is "with its update" "$(picture update/1), $(picture update/2)" "0 0 1, 0 0 1"
log update "it was made for another edition: .*japan"; log update "it is there already: .*part"
# a state of the update's, and one of a game that had its content open, without them
play update "$reads" 1 --state 1 <<< "200 quit"; code update bad-state
play content "$reads" 1 --state 1 <<< "200 quit"; code content bad-state
play content "$reads" 0 --state 1 --content "$work/extras/TDATA" <<< "150 shot @3.png
200 quit"
is "a state of before its update" "$(picture content/3)" "0 1 0"
part 12; } > "$work/12.log" 2>&1 &

{ passed=0 failed=0
play xbox360 "$work/discs/odd/360.iso" 1 <<< "1 quit"; code xbox360 xbox-360
play cut "$work/discs/odd/cut.iso" 1 <<< "1 quit"; code cut incomplete
play missing "$work/discs/nothing.iso" 1 <<< "1 quit"; code missing no-file; says missing "the game's files are missing"
play several "$work/discs" 1 <<< "1 quit"; code several several-games
play setting "$game" 1 --set resolution=99 <<< "1 quit"; code setting bad-setting
play setting2 "$game" 1 --set nothing=1 <<< "1 quit"; code setting2 bad-setting
play setting3 "$game" 1 --set core.nonsense=1 <<< "1 quit"; code setting3 bad-setting
play setting4 "$game" 1 --set 'lan_peers=here;there' <<< "1 quit"; code setting4 bad-setting
play setting5 "$game" 1 --set 'player_name=2 Kiri' <<< "1 quit"; code setting5 bad-setting
play player "$game" 1 --player keyboard=9 <<< "1 quit"; code player bad-player
play state "$game" 1 --state 99 <<< "1 quit"; code state bad-state
play state2 "$game" 1 --state 5 <<< "1 quit"; code state2 bad-state
play option "$game" 2 --nonsense x <<< "1 quit"
DATA=/proc/nothing play data "$game" 1 <<< "1 quit"; code data data-folder
mkdir -p "$work/window"
env -u DISPLAY WAYLAND_DISPLAY=/nonexistent SDL_VIDEO_DRIVER=nonsense XBOX_POGUE_DATA="$work/window/data" timeout 20 "$program" launch "$game" > "$work/window/out" 2> "$work/window/err"
code window no-window
mkdir -p "$work/graphics"
KIND=x11 VK_DRIVER_FILES=/nonexistent play graphics "$game" 1 <<< "1 quit"; code graphics no-graphics
play patch "$game" 1 --patch Nothing <<< "1 quit"; code patch bad-patch
part 4; } > "$work/4.log" 2>&1 &

# The player's name: first in the console's list, before those that games wrote there
{ passed=0 failed=0
names() { python3 -I tests/nicknames.py read "$work/$1/data/hdd/Partition1/UDATA/NICKNAME.XBN" 2>&1 | tail -1; }
if ${CC:-cc} -std=gnu11 -DNAMES_LIST='"src/player_names.txt"' -Isrc -o "$work/names-test" tests/names.c src/names.c 2> "$work/names.log"; then
    mkdir -p "$work/names"
    unshare --map-current-user -n timeout 60 "$work/names-test" "$work/names" && ok || bad "the players' names"
else bad "tests/names.c doesn't compile: $(tail -1 "$work/names.log")"; fi
mkdir -p "$work/nickname/data/hdd/Partition1/UDATA"
python3 -I tests/nicknames.py write "$work/nickname/data/hdd/Partition1/UDATA/NICKNAME.XBN" Bob Zoë
play nickname "$game" 0 --set player_name=Kiri <<< "30 quit"; is "the name given" "$(names nickname)" "Kiri|Bob|Zoë"
play nickname "$game" 0 --set "player_name=Moa 2" <<< "30 quit"; is "another name" "$(names nickname)" "Moa 2|Bob|Zoë"
play nickname "$game" 0 <<< "30 quit"; drawn=$(head -1 "$work/nickname/data/player_name")
is "a name that is drawn" "$(names nickname)" "${drawn:-none}|Bob|Zoë"
play nickname "$game" 0 --set player_name= <<< "30 quit"; is "the same one after that" "$(names nickname)" "$drawn|Bob|Zoë"
part 10; } > "$work/10.log" 2>&1 &

# Two consoles with a cable between them, or one alone, in networks of their own. The screen turns blue once a console was
# spoken to, and the menu pauses only the one that is alone
{ passed=0 failed=0
export work program; export -f play is ok bad
links() { # NAME [OPTION...]
    name=$1; shift
    play "$name" "$work/discs/links.iso" 0 "$@" <<< "400 shot @1.png
410 menu
480 shot @2.png
560 shot @3.png
700 quit"
}
export -f links
unshare --map-current-user --keep-caps -mn bash -c '
    ip link set lo up; export NETWORK=same
    unshare -n sleep 85 & other=$!; sleep 1
    ip link add here type veth peer name there netns $other; ip addr add 10.9.0.1/24 dev here; ip link set here up
    nsenter -t $other -n bash -c "ip link set lo up; ip addr add 10.9.0.2/24 dev there; ip link set there up"
    links linked-1 & one=$!
    links linked-2 & two=$!
    nsenter -t $other -n bash -c "links linked-3"
    wait $one $two; kill $other' &
links unlinked & links link-off --set system_link=off
wait
for name in linked-1 linked-2 linked-3 unlinked link-off; do
    [ -s "$work/$name/3.png" ] || { bad "$name: no pictures"; continue; }
    read -r red _ blue <<< "$(colour "$work/$name/1.png")"
    read -r _ then _ <<< "$(colour "$work/$name/2.png")"; read -r _ now _ <<< "$(colour "$work/$name/3.png")"
    case $name in
        linked*) [ "$blue" -gt 240 ] && [ "$red" -lt 20 ] && [ "$now" != "$then" ] && ok || bad "$name: $red $blue, $then then $now" ;;
        *) [ "$red" -gt 240 ] && [ "$blue" -lt 20 ] && [ "$now" = "$then" ] && ok || bad "$name: $red $blue, $then then $now" ;;
    esac
done
log unlinked "lan: UDP port 3075"; log link-off "network off"
grep -q "UDP port" "$work/starts/data/log.txt" && bad "a game that says nothing opened a port" || ok
part 5; } > "$work/5.log" 2>&1 &

# Consoles on worse networks: one on more networks than it has addresses to remember, one with none, two that were given the same
# identity, one that a stranger speaks to from elsewhere and one that is sent nonsense, and two with a slow cable between them that
# loses some of what it carries. Then two with a VPN between them, through which nothing can be broadcast, and only that to go by
{ passed=0 failed=0
export work program; export -f play is ok bad
short() { # NAME [TURNS [OPTION...]]
    play "$1" "$work/discs/links.iso" 0 "${@:3}" <<< "${2:-300} shot @1.png
+60 quit"; }
# tunnel KEY OTHER'S-KEY ADDRESS OTHER'S-ADDRESS: WireGuard, which carries no broadcasts, to the other computer
tunnel() { ip link add vpn mtu 1280 type wireguard; wg set vpn listen-port 5000 private-key <(echo $1) peer $(wg pubkey <<< $2) allowed-ips 10.66.0.0/24 endpoint $4:5000; ip addr add $3/24 dev vpn; ip link set vpn up; }
export -f tunnel
cable() { # COMMANDS here, then with $other as the other computer
    unshare --map-current-user --keep-caps -mn bash -c '
    ip link set lo up; export NETWORK=same
    unshare -n sleep 85 & other=$!; sleep 1
    ip link add here type veth peer name there netns $other; ip addr add 10.9.0.1/24 dev here; ip link set here up
    nsenter -t $other -n bash -c "ip link set lo up; ip addr add 10.9.0.2/24 dev there; ip link set there up"
    there() { nsenter -t $other -n bash -c "$*"; }
    '"$1"'; kill $other'
}
mac() { sed -n 's/.*lan: this console is //p' "$work/$1/data/log.txt"; }
export -f short
unshare --map-current-user --keep-caps -mn bash -c 'ip link set lo up; export NETWORK=same
    for i in {1..12}; do ip link add n$i type veth peer name p$i; ip addr add 10.20.$i.1/24 dev n$i; ip link set n$i up; ip link set p$i up; done
    short networks' &
short no-network &
for each in twin-1 twin-2; do mkdir -p "$work/$each/data/hdd"; done
{ short twin-0; for each in 1 2; do cp "$work/twin-0/data/hdd/eeprom.bin" "$work/twin-$each/data/hdd/"; done
  cable 'short twin-1 & there short twin-2; wait %2'
  first=$(mac twin-0) one=$(mac twin-1) two=$(mac twin-2)
  cable 'short twin-1 & there short twin-2; wait %2'; echo "$first $one $two $(mac twin-1) $(mac twin-2)" > "$work/twins"; } &
for each in good bad; do
    cable 'ip route add 10.77.0.0/24 via 10.9.0.2; there ip addr add 10.77.0.9/32 dev lo
    there "python3 -I tests/stranger.py '$each' 10.77.0.9 60 > $work/stranger-'$each'" & short told-'$each' 700; wait %2' &
done
cable 'short same-1 700 --set player_name=Kiri & there short same-2 700 --set player_name=kiri; wait %2' &
cable 'tc qdisc add dev here root netem delay 20ms 5ms loss 5%; there tc qdisc add dev there root netem delay 20ms 5ms loss 5%
    short slow-1 700 & there short slow-2 700; wait %2' &
wait
if command -v wg > /dev/null; then
    cable 'one=$(wg genkey) two=$(wg genkey)
    export LAN_TEST_INTERFACES=vpn
    tunnel $one $two 10.66.0.1 10.9.0.2; there tunnel $two $one 10.66.0.200 10.9.0.1
    short wireguard-1 700 & there short wireguard-2 700; wait %2' &
fi
# as OpenVPN's: the other end's address is the interface's
carry='tunnel() { ip tuntap add $5 mode tun; ip link set $5 mtu 1280 up; python3 -I tests/tunnel.py carry $5 $3 $4 & ip addr add $1 $2 dev $5; }; export -f tunnel'
cable "$carry"'; export LAN_TEST_INTERFACES=vpn
    tunnel 10.67.0.1 "peer 10.67.0.2" 10.9.0.1 10.9.0.2 vpn; there "tunnel 10.67.0.2 \"peer 10.67.0.1\" 10.9.0.2 10.9.0.1 vpn; short tun-2 700; kill %1 2> /dev/null" & short tun-1 700; wait %3; kill %2 2> /dev/null' &
# as Tailscale's: only its program knows who is there
cable "$carry"'; export LAN_TEST_INTERFACES=tailscale0 LAN_TEST_TAILSCALE
    for each in 1 2; do python3 -I tests/tunnel.py status $work/status-$each 100.64.0.$((3 - each)) 100.64.0.77 & done
    tunnel 100.64.0.1/32 "" 10.9.0.1 10.9.0.2 tailscale0; ip route add 100.64.0.0/10 dev tailscale0
    there "LAN_TEST_TAILSCALE=$work/status-2; tunnel 100.64.0.2/32 \"\" 10.9.0.2 10.9.0.1 tailscale0; ip route add 100.64.0.0/10 dev tailscale0; short tailscale-2 700; kill %1 2> /dev/null" & last=$!
    LAN_TEST_TAILSCALE=$work/status-1; short tailscale-1 700; wait $last; kill $(jobs -p) 2> /dev/null' &
# no network in common, and only one is told of the other
apart='ip addr del 10.9.0.1/24 dev here; ip addr add 10.9.0.1/32 dev here; ip route add 10.9.1.2 dev here
    there "ip addr del 10.9.0.2/24 dev there; ip addr add 10.9.1.2/32 dev there; ip route add 10.9.0.1 dev there"'
cable "$apart"'; short named-1 700 --set lan_peers=nobody.invalid,10.9.1.2 & there short named-2 700; wait %2' &
cable "$apart"'; short unnamed-1 700 & there short unnamed-2 700; wait %2' &
wait
log networks "10.20.12.255"
if command -v wg > /dev/null; then
    # two copies on each: all four find each other, the second ones too, whose port is not the first
    cable 'one=$(wg genkey) two=$(wg genkey)
    export LAN_TEST_INTERFACES=vpn
    tunnel $one $two 10.66.0.1 10.9.0.2; there tunnel $two $one 10.66.0.200 10.9.0.1
    short four-1 1200 & first=$!; short four-2 1200 & second=$!; there "short four-3 1200 & short four-4 1200; wait"; wait $first $second'
    for each in 1 2 3 4; do
        is "four-$each: consoles found" "$(grep -o 'lan: console [0-9a-f:]*' "$work/four-$each/data/log.txt" | sort -u | wc -l)" 3
    done
    # the first port there is free again: the copy on the second one is found soon
    cable 'one=$(wg genkey) two=$(wg genkey); export LAN_TEST_INTERFACES=vpn
    port() { for _ in {1..300}; do grep -qs "lan: UDP port" "$work/$1/data/log.txt" && break; sleep 0.1; done; }
    tunnel $one $two 10.66.0.1 10.9.0.2; there tunnel $two $one 10.66.0.200 10.9.0.1
    there short left-1 600 & first=$!; port left-1; there short left-2 1800 & second=$!; port left-2; wait $first
    short left-3 600 & third=$!; short left-4 600; wait $second $third'
    for each in 2:3 3:2 4:2; do
        is "left-${each%:*}: consoles found" "$(grep -o 'lan: console [0-9a-f:]*' "$work/left-${each%:*}/data/log.txt" | sort -u | wc -l)" ${each#*:}
    done
fi
grep -q "has this one's MAC" "$work/networks/data/log.txt" && bad "a console on many networks took itself for another" || ok
log no-network "broadcasts to no network"; grep -q "send:" "$work/no-network/data/log.txt" && bad "a console on no network sent something" || ok
read -r first one two later1 later2 < "$work/twins"
[ -n "$first" ] && [ "$one" = "$first" ] && [ "$two" = "$first" ] && [ -n "$later1" ] && [ "$later1" != "$later2" ] && ok || bad "consoles with one identity: $(cat "$work/twins")"
names=$(for each in 1 2; do python3 -I tests/nicknames.py read "$work/same-$each/data/hdd/Partition1/UDATA/NICKNAME.XBN"; done 2>&1 | sort -f | paste -sd"|")
case $names in "Kiri|kiri 2" | "kiri|Kiri 2") ok ;; *) bad "two players with one name: $names" ;; esac
for each in good bad; do is "a stranger" "$(cat "$work/stranger-$each")" "told 10.9.0.1"; done
vpns=; command -v wg > /dev/null && vpns="wireguard-1:blue wireguard-2:blue"
for each in told-good:blue told-bad:red slow-1:blue slow-2:blue $vpns tun-1:blue tun-2:blue tailscale-1:blue tailscale-2:blue \
    named-1:blue named-2:blue unnamed-1:red unnamed-2:red; do
    read -r red _ blue <<< "$(colour "$work/${each%:*}/1.png")"
    is="no picture"; [ "${red:-0}" -gt 240 ] && is=red; [ "${blue:-0}" -gt 240 ] && is=blue
    is "${each%:*}" "$is" "${each#*:}"
done
part 7; } > "$work/7.log" 2>&1 &

# The program ends at once whatever the graphics driver is still doing, and what it kept is whole
{ passed=0 failed=0
quick() { # NAME [MILLISECONDS], but for what a busy disk takes to have the game's files
    local took disk; took=$(cat "$work/$1/took")
    disk=$(sed -n "s/.*the run ends: the title's files let go of.*gone, \([0-9]*\)\..* ms$/\1/p" "$work/$1/data/log.txt" | tail -1)
    [ $((took - ${disk:-0})) -lt "${2:-2500}" ] && ok || bad "$1 took $took ms to end, ${disk:-0} of them for the disk"
}
whole() { is "$1: the file it was saving" "$(python3 -I -c 'import sys
data = open(sys.argv[1], "rb").read()
print(len(data), data == data[:4] * (len(data) // 4))' "$work/$1/data/hdd/Partition1/save.bin" 2>&1 | tail -1)" "1228800 True"; }
export ENDS=1
for how in quit close term; do
    play "ends-$how" "$work/discs/saves.iso" 0 <<< "1 slow 20000
150 $how"
    quick "ends-$how"; whole "ends-$how"
done
# also with the window's thread stuck, or with the game
TERM_AT="script: frozen" play ends-frozen "$work/discs/saves.iso" 0 <<< "150 freeze"
quick ends-frozen; whole ends-frozen; log ends-frozen "without the window's thread"
TERM_AT="script: stuck" play ends-stuck "$work/discs/saves.iso" 0 <<< "150 stick"
quick ends-stuck 8000; whole ends-stuck # (two seconds, and five more if its threads wait for their turn on a busy computer)
# also when the graphics card is lost: as the driver says, by the driver crashing, and with the window's thread stuck as well
for how in "" " crash" " crash
150 freeze"; do
    name=ends-lost$(tr -cd a-z <<< "$how"); play "$name" "$work/discs/saves.iso" 1 <<< "150 lose$how"
    code "$name" graphics-lost; whole "$name"
done
log ends-lostcrash "the graphics driver crashed"; log ends-lostcrashfreeze "without the window's thread"
# the window's surface is lost and made again, and the window still ends in order (on Wayland, gamescope's layer is there)
play ends-surface "$game" 0 <<< "100 lose surface
200 window @1.png
260 quit"
read -r red _ _ <<< "$(colour "$work/ends-surface/1.png")"; [ "${red:-0}" -gt 240 ] && ok || bad "no picture after the window's surface was lost"
# what it left: a state saved the moment before, the shaders and the console's settings
play ends-state "$game" 0 <<< "1 slow 20000
100 save 1
101 quit"
quick ends-state
cache=$(stat -c %s "$work"/ends-state/data/shaders/hle_pipeline_cache/interpreters-*.bin)
play ends-state "$game" 0 --state 1 <<< "60 shot @1.png
90 quit"
quick ends-state
read -r red _ _ <<< "$(colour "$work/ends-state/1.png")"; [ "${red:-0}" -gt 240 ] && ok || bad "the picture of a state saved while quitting"
log ends-state "interpreters' pipeline cache: $cache bytes"
grep -q "cut off\|new console EEPROM" "$work/ends-state/data/log.txt" && bad "something wasn't kept whole" || ok
is "the console's settings" "$(stat -c %s "$work/ends-state/data/hdd/eeprom.bin")" 256
# told to end while a state is being loaded
TERM_AT="state 1: loading" play ends-loading "$game" 0 <<< "1 slow 20000
60 save 1
90 load 1"
quick ends-loading
part 6; } > "$work/6.log" 2>&1 &
# Copies side by side with a controller each: made-up ones, that only the hidden desktop has
{ passed=0 failed=0
if cc -shared -fPIC -O1 -o "$work/pads.so" tests/pads.c 2> "$work/pads.log"; then
    mkdir -p "$work/players"
    SCREEN=1920x1080 timeout -k 5 300 tests/hidden-desktop.sh x11 python3 -I tests/players.py "$program" "$game" "$work/players" "$work/pads.so" > "$work/players/found" 2>&1
    grep -v '^[0-9]* [0-9]*$' "$work/players/found"
    read -r passed failed <<< "$(grep '^[0-9]* [0-9]*$' "$work/players/found" || echo "0 1")"
else bad "tests/pads.c doesn't compile: $(tail -1 "$work/pads.log")"; fi
part 8; } > "$work/8.log" 2>&1 &
# Inside another program's window
{ passed=0 failed=0
mkdir -p "$work/part"
SCREEN=1920x1080 timeout -k 5 300 tests/hidden-desktop.sh x11 python3 -I tests/part.py "$program" "$game" "$work/part" > "$work/part/found" 2>&1
grep -v '^[0-9]* [0-9]*$' "$work/part/found"
read -r passed failed <<< "$(grep '^[0-9]* [0-9]*$' "$work/part/found" || echo "0 1")"
part 9; } > "$work/9.log" 2>&1 &
# A window that another one takes the keyboard from, on a desktop without a clipboard, as gamescope is
{ passed=0 failed=0
mkdir -p "$work/behind/first" "$work/behind/second"; echo "pads 0" > "$work/behind/first/script"; echo "200 quit" > "$work/behind/second/script"
SDL_AUDIO_DRIVER=dummy XDG_CACHE_HOME="$work/cache" __GL_SHADER_DISK_CACHE_PATH="$work/cache" timeout -k 5 200 tests/hidden-desktop.sh wayland bash -c 'cd "$1" || exit 1
one() { HOME=$1/$2 XDG_CONFIG_HOME=$1/$2 XBOX_POGUE_DATA=$1/$2/data XBOX_POGUE_SCRIPT=$1/$2/script "$3" launch "$4" --windowed > "$2/out" 2> "$2/err"; }
one "$1" first "$2" "$3" & first=$!
for _ in {1..600}; do grep -q "first picture" first/data/log.txt 2> /dev/null && { echo yes > there; break; }; sleep 0.1; done
one "$1" second "$2" "$3"; echo $? > second/status
echo quit >> first/script; wait $first; echo $? > first/status' - "$work/behind" "$program" "$game" > "$work/behind/out" 2>&1
is "a window to be behind another" "$(cat "$work/behind/there" 2>&1)" yes
is "a window behind another" "$(cat "$work/behind/first/status" 2>&1)" 0
is "the one in front" "$(cat "$work/behind/second/status" 2>&1)" 0
part 11; } > "$work/11.log" 2>&1 &
wait

after=$(cd "$work/discs" && find . | sort | xargs -d '\n' stat -c '%n %s %Y' | sha256sum)
is "nothing written beside the discs" "$after" "$before"
is "nor beside the content" "$(cd "$work/extras" && find . -type f | sort | xargs -d '\n' stat -c '%n %s %Y' | sha256sum)" "$extras"
for n in 1 2 3 4 5 6 7 8 9 10 11 12; do
    cat "$work/$n.log"
    read -r p f < "$work/$n.count" || f=1
    passed=$((passed + p)) failed=$((failed + f))
done
# The picture of the window and what the desktop knows it by
mkdir -p "$work/icon"
env -u VK_DRIVER_FILES HOME="$work/icon" XDG_CONFIG_HOME="$work/icon" XDG_CACHE_HOME="$work/icon/cache" SDL_AUDIO_DRIVER=dummy XBOX_POGUE_DATA="$work/icon/data" \
    timeout -k 5 $((400 * ${slower:-1})) tests/hidden-desktop.sh x11 python3 -I tests/icon.py "$program" launch "$game" --windowed
case $? in 0) ok ;; 77) echo "(not tried: the window's picture or what the desktop knows it by, which needs an X server with xprop and xwininfo)" ;; *) bad "the window's picture or what the desktop knows it by" ;; esac
echo "$passed passed, $failed failed"
[ $failed = 0 ]
