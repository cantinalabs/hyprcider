#!/bin/sh
# The stand-ins for Linux commands, against fake Mac tools: nothing real is touched.
# usage: linux.sh DIR (build/linux)
d=$1; t=$(mktemp -d); trap 'rm -rf "$t"' EXIT; mkdir "$t/bin" "$t/pics"; bad=0; n=0
for f in screencapture pbcopy pbpaste open pmset hyprctl osascript; do
    cat > "$t/bin/$f" <<'FAKE'
#!/bin/sh
me=${0##*/}; echo "$me $*" >> "$LOG"
case "$me $*" in
    *"output volume of"*) echo "${VOL:-50}" ;;
    *"input volume of"*) echo "${MIC:-60}" ;;
    *"output muted of"*) echo "${MUTED:-false}" ;;
    *"choose color"*) echo "65535, 0, 32896" ;;
    *"choose from list"*) echo beta ;;
    "hyprctl activewindow -j") echo '{"address": "0x1f", "x": 1}' ;;
    "hyprctl mac brightness get") echo 70 ;;
    "hyprctl mac"*) echo ok ;;
    screencapture*) for a; do :; done; [ -n "$CANCEL" ] || printf '\211PNG\r\n\032\nxx' > "$a" ;;
    pbcopy*) cat >> "$LOG" ;;
    pbpaste*) echo pasted ;;
esac
FAKE
    chmod +x "$t/bin/$f"
done
export LOG="$t/log" PATH="$t/bin:/usr/bin:/bin:$d" XDG_PICTURES_DIR="$t/pics" TMPDIR="$t/"
# is NAME EXPECTED ACTUAL
is() { n=$((n + 1)); case $3 in *"$2"*) ;; *) bad=$((bad + 1)); echo "FAIL $1: wanted '$2', got '$3'" ;; esac; }
ran() { : > "$LOG"; out=$("$@" 2>&1); code=$?; log=$(cat "$LOG"); } # run it, keep what it said and called

ran wpctl set-volume -l 1 @DEFAULT_AUDIO_SINK@ 5%+;  is up "set volume output volume 55" "$log"
ran wpctl set-volume @DEFAULT_AUDIO_SINK@ 5%-;       is down "set volume output volume 45" "$log"
ran wpctl set-volume @DEFAULT_AUDIO_SINK@ 0.3;       is fraction "set volume output volume 30" "$log"
ran wpctl set-volume -l 1.5 @DEFAULT_AUDIO_SINK@ 80%+; is limit "output volume 100" "$log"
ran wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle;      is mute "output muted true" "$log"
ran env MUTED=true wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle; is unmute "output muted false" "$log"
ran wpctl set-mute @DEFAULT_AUDIO_SOURCE@ toggle;    is mic "input volume 0" "$log"
ran env MIC=0 wpctl set-mute @DEFAULT_AUDIO_SOURCE@ toggle; is micback "input volume 60" "$log"
ran wpctl get-volume @DEFAULT_AUDIO_SINK@;           is get "Volume: 0.50" "$out"
ran env MUTED=true wpctl get-volume @DEFAULT_AUDIO_SINK@; is getmuted "Volume: 0.50 [MUTED]" "$out"
ran pactl set-sink-volume @DEFAULT_SINK@ +10%;       is pactl "output volume 60" "$log"
ran pactl set-source-mute @DEFAULT_SOURCE@ 1;        is pactlmic "input volume 0" "$log"
ran pamixer -d 5;                                    is pamixer "output volume 45" "$log"
ran pamixer --default-source -t;                     is pamixermic "input volume 0" "$log"
ran amixer -q set Master 5%-;                        is amixer "output volume 45" "$log"
ran amixer set Master toggle;                        is amixermute "output muted true" "$log"
ran brightnessctl -e4 -n2 set 5%+;                   is bright "mac brightness 5%+" "$log"
ran brightnessctl s 10%-;                            is dim "mac brightness 10%-" "$log"
ran brightnessctl set +10%;                          is brightplus "mac brightness 10%+" "$log"
ran brightnessctl set 40%;                           is brightset "mac brightness 40%" "$log"
ran brightnessctl get;                               is brightget "70" "$out"
ran light -U 5;                                      is light "mac brightness 5%-" "$log"
ran playerctl play-pause;                            is play "mac media play" "$log"
ran playerctl -p spotify next;                       is next "mac media next" "$log"
ran playerctl status;                                is status "No players found" "$out"
ran hyprlock;                                        is lock "hyprctl mac lock" "$log"
ran loginctl lock-session;                           is loginctl "hyprctl mac lock" "$log"
ran systemctl suspend;                               is suspend "pmset sleepnow" "$log"
ran notify-send -u low -t 900 Hello "big world";     is notify "notify 1 900 0 Hello: big world" "$log"
ran hyprpicker -a;                                   is picker "#FF0080" "$out"; is pickercopy "#FF0080" "$log"
ran wl-copy some text;                               is copy "some text" "$log"
ran sh -c 'echo piped | wl-copy';                    is copypipe "piped" "$log"
ran wl-paste;                                        is paste "pasted" "$out"
ran sh -c 'grim -g "$(slurp)" - | wl-copy';          is region "screencapture -i -x" "$log"; is picture "class PNGf" "$log"
ran grim -g "10,20 300x400" "$t/a.png";              is geometry "-R 10,20,300,400 $t/a.png" "$log"; [ -s "$t/a.png" ]; is file 0 $?
ran grim;                                            is name "_grim.png" "$(ls "$t/pics")"
ran env CANCEL=1 grim -g "$(slurp)" "$t/no.png";     is cancelled 1 "$code"
ran hyprshot -m region --clipboard-only;             is hyprshot "copied to the clipboard" "$log"; is one 0 "$(ls "$t/pics" | grep -c hyprshot)"
ran hyprshot -m window -m active -o "$t/pics" -f w.png; is active "-l 31" "$log"; is saved "saved to $t/pics/w.png" "$log"
ran grimblast --notify copysave area "$t/g.png";     is grimblast "$t/g.png" "$out"
ran grimblast copy output;                           is whole "screencapture -x " "$log"
ran sh -c 'printf "alpha\nbeta\n" | rofi -dmenu -p Pick'; is menu beta "$out"
ran rofi -show drun;                                 is launcher "open -b com.apple.apps.launcher" "$log"
ran xdg-open https://example.org;                    is open "open https://example.org" "$log"
echo "$((n - bad)) stand-in checks passed, $bad failed"
[ $bad -eq 0 ]
