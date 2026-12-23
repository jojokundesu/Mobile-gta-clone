#!/usr/bin/env bash
# Installs the APK on an emulator and plays a little: the title, a push along the street, the pause menu and the map, onto a vehicle, away to the
# home screen and back, the activity remade, and a second start from the saved game on the default settings. Screenshots and logs go to out/.
# Fails if the game does not get that far, or crashes.
#   bash .github/emulator-test.sh build/Gridlock02.apk
set -uo pipefail
APK=${1:?usage: emulator-test.sh APK}
PKG=io.github.jojokundesu.gridlock
IMG='system-images;android-34;google_apis;x86_64'
export ANDROID_AVD_HOME=$HOME/.android/avd
export PATH=$ANDROID_HOME/cmdline-tools/latest/bin:$ANDROID_HOME/platform-tools:$ANDROID_HOME/emulator:$PATH
mkdir -p out "$ANDROID_AVD_HOME"

yes | sdkmanager --licenses > /dev/null 2>&1 || true  # "yes" ends with a broken pipe
sdkmanager --install platform-tools emulator "$IMG" > /tmp/sdk.txt 2>&1 || { tail -n 40 /tmp/sdk.txt; exit 1; }
echo no | avdmanager create avd --force -n test -k "$IMG" > /dev/null || exit 1
cfg=$ANDROID_AVD_HOME/test.avd/config.ini
# small, and on the lightest setting below: a software graphics chip needs seconds for a picture, and after four Android gives a program up
sed -i '/^hw\.lcd\.\|^skin\.\|^hw\.ramSize\|^hw\.cpu\.ncore\|^hw\.keyboard\|^hw\.gpu/d' "$cfg"
cat >> "$cfg" <<'EOF'
hw.lcd.width=640
hw.lcd.height=360
hw.lcd.density=160
hw.ramSize=4096
hw.cpu.ncore=4
hw.gpu.enabled=yes
hw.keyboard=yes
skin.name=640x360
skin.path=640x360
EOF
alive() { adb shell pidof $PKG > /dev/null; }
log() { adb logcat -d -s gridlock; }
shot() { adb exec-out screencap -p > "out/$1.png"; echo "shot $1 at ${SECONDS}s"; }
finish() {
  local status=$?
  if [ $status != 0 ]; then
    echo "::error::the emulator test failed"
    timeout 60 adb exec-out screencap -p > out/failed.png
  fi
  timeout 60 adb logcat -d > /tmp/logcat.txt
  gzip -9 < /tmp/logcat.txt > out/logcat-all.gz
  timeout 60 adb shell dumpsys activity exit-info $PKG > out/exit-info.txt
  timeout 60 adb shell dmesg | tail -n 300 > out/dmesg.txt
  grep -E "gridlock|AndroidRuntime|DEBUG *:|Fatal signal|ANR in|lowmemorykiller|am_crash|am_anr" /tmp/logcat.txt | tail -n 1500 >> out/logcat.txt
  log 2> /dev/null | tail -n 40
  timeout 30 adb emu kill > /dev/null 2>&1
  exit $status
}
trap finish EXIT
fail() { echo "::error::$1"; exit 1; }

# "isn't responding": a software graphics chip can keep a picture waiting longer than Android likes. Answer "Wait".
patient() {
  adb shell dumpsys window 2> /dev/null | grep -q "mCurrentFocus=.*Not Responding" || return 0
  adb shell uiautomator dump /sdcard/ui.xml > /dev/null 2>&1
  local b
  b=$(adb shell cat /sdcard/ui.xml | grep -oE 'resource-id="android:id/aerr_wait"[^>]*bounds="[^"]*"' | grep -oE 'bounds="[^"]*"' | grep -oE '[0-9]+' | tr '\n' ' ')
  if [ -n "$b" ]; then
    set -- $b
    adb shell input tap $((($1 + $3) / 2)) $((($2 + $4) / 2))
    echo "answered 'isn't responding' with Wait at ${SECONDS}s"
  fi
}
nap() { local end=$((SECONDS + $1)); while [ $SECONDS -lt $end ]; do patient; sleep 5; done; }
mode() { log | grep -oE "mode [0-9]" | tail -n 1; }  # 0 title, 1 play, 3 menu

# waits for a line of the game's log; gives up when the game dies, says it cannot run, or time is up
await() {  # pattern seconds
  local end=$((SECONDS + $2))
  while [ $SECONDS -lt $end ]; do
    log | grep -qE "$1" && { echo "'$1' at ${SECONDS}s"; return 0; }
    if adb logcat -d -s gridlock:E | grep -q " E "; then fail "the game reports: $(adb logcat -d -s gridlock:E | grep ' E ' | head -n 3)"; fi
    alive || fail "the game is gone while waiting for '$1'"
    patient
    sleep 5
  done
  fail "no '$1' after $2 s"
}

# the game needs OpenGL ES 3.1, which not every way of emulating the graphics chip offers: take the first that does
adb start-server > /dev/null 2>&1  # not from a pipe: the server would keep it open
{ sudo apt-get update -qq && sudo apt-get install -y -qq xvfb libgl1-mesa-dri; } > /tmp/apt.txt 2>&1 || tail -n 5 /tmp/apt.txt
Xvfb :99 > /dev/null 2>&1 &
export DISPLAY=:99
es=0
for gpu in host lavapipe swangle_indirect swiftshader_indirect; do
  emulator -avd test -no-window -no-audio -no-boot-anim -no-snapshot -gpu $gpu -feature GLESDynamicVersion > out/emulator-$gpu.txt 2>&1 &
  pid=$!
  for i in $(seq 140); do
    [ "$(adb shell getprop sys.boot_completed 2> /dev/null | tr -d '\r')" = 1 ] && es=$(adb shell getprop ro.opengles.version | tr -d '\r') && break
    kill -0 $pid 2> /dev/null || break
    sleep 3
  done
  echo "gpu $gpu: ES $es at ${SECONDS}s"
  [ "${es:-0}" -ge 196609 ] && break
  es=0
  timeout 30 adb emu kill > /dev/null 2>&1
  for i in $(seq 30); do kill -0 $pid 2> /dev/null || break; sleep 2; done
  kill -9 $pid 2> /dev/null
done
[ "$es" != 0 ] || fail "no emulated graphics chip with OpenGL ES 3.1"
adb root > /dev/null && sleep 5 && adb wait-for-device  # for the kernel's log, if something dies
adb shell settings put secure immersive_mode_confirmations confirmed
for s in window_animation_scale transition_animation_scale animator_duration_scale; do adb shell settings put global $s 0; done
adb shell input keyevent KEYCODE_WAKEUP
adb shell wm dismiss-keyguard
sleep 30  # let the system settle
adb logcat -G 16M
adb logcat -c
adb install -r "$APK" || fail "the APK does not install"
# Battery saver with the rate shown, put where the game keeps its settings
files=/data/data/$PKG/files
owner=$(adb shell stat -c %u /data/data/$PKG | tr -d '\r')
label=$(adb shell ls -Zd /data/data/$PKG | awk '{print $1}')
adb shell "mkdir -p $files && echo 'quality 1 rate 1' > $files/port.txt && chown -R $owner:$owner $files && chcon -R $label $files && ls -lZ $files"
adb shell am start -W -n $PKG/.MainActivity
await 'ready in' 900
nap 90  # the title fades in by the game's clock, which a slow picture holds back
shot 1-title

# positions as on the game's canvas, 720 high
H=$(log | grep -oE "window [0-9]+ x [0-9]+" | head -n 1 | awk '{print $4}')
px() { echo $(($1 * ${H:-360} / 720)); }
adb shell input tap $(px 110) $(px 356)  # PLAY
await 'mode 1 ' 300
nap 60
if [ "$(mode)" = "mode 3" ]; then adb shell input keyevent KEYCODE_BACK; nap 30; fi  # paused behind a dialog
shot 2-play
adb shell input motionevent DOWN $(px 186) $(px 570)  # the stick, pushed forward
sleep 3
adb shell input motionevent MOVE $(px 186) $(px 490)
nap 45
shot 3-moving
adb shell input motionevent UP $(px 186) $(px 490)
nap 10
[ "$(mode)" = "mode 3" ] || adb shell input keyevent KEYCODE_BACK
await 'mode 3 ' 300
nap 30
shot 4-pause
adb shell input tap $(px 106) $(px 250)  # MAP
await 'page 4 ' 120
nap 30
shot 5-map
adb shell input tap $(px 1202) $(px 612)  # BACK
nap 20
adb shell input keyevent KEYCODE_BACK  # to the street
nap 20
adb shell input tap $(px 830) $(px 464)  # RIDE: the nearest vehicle
nap 30
adb shell input motionevent DOWN $(px 1172) $(px 612)  # GAS
nap 40
shot 6-ride
adb shell input motionevent UP $(px 1172) $(px 612)
nap 10
adb shell input keyevent KEYCODE_HOME
sleep 30
alive || fail "the game died in the background"
adb shell am start -n $PKG/.MainActivity
nap 45
shot 7-back
alive || fail "the game died on coming back"
# a change of the system's look makes it remake activities: the game has to carry on in the new one
for bar in threebutton gestural; do
  adb shell cmd overlay enable-exclusive --category com.android.internal.systemui.navbar.$bar
  nap 30
done
log | grep -q "another will be made" || echo "::warning::the system did not remake the activity"
adb shell am start -n $PKG/.MainActivity
nap 30
shot 8-remade
alive || fail "the game died when the activity was remade"
adb shell dumpsys meminfo $PKG > out/meminfo.txt
adb shell cat $files/save.txt > out/save.txt || echo "::warning::no saved game"
adb shell am force-stop $PKG
sleep 5
adb logcat -d -s gridlock >> out/logcat.txt
adb logcat -c
adb shell rm $files/port.txt  # again, now from the saved game and on the default settings
adb shell am start -W -n $PKG/.MainActivity
await 'ready in' 900
nap 90
shot 9-again
adb shell input tap $(px 110) $(px 356)  # CONTINUE
await 'mode 1 ' 300
nap 90
shot 10-continued
alive || fail "the game died playing on the default settings"
echo "all well at ${SECONDS}s"
