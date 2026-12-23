#!/usr/bin/env bash
# Builds build/Gridlock02.apk with the Android SDK and NDK alone (no Gradle). Needs ANDROID_HOME and a JDK.
#   VERSION_CODE       must grow for an update to install over an older copy (default 1)
#   KEYSTORE           PKCS12 file to sign with, KEYSTORE_PASSWORD its password (default: android/sideload.p12)
#   ABIS               default "arm64-v8a armeabi-v7a x86_64"
set -euo pipefail
cd "$(dirname "$0")/.."

: "${ANDROID_HOME:?set ANDROID_HOME to the Android SDK}"
VERSION_CODE=${VERSION_CODE:-1}
ABIS=${ABIS:-arm64-v8a armeabi-v7a x86_64}
MIN_SDK=26    # AAudio
TARGET_SDK=34 # from 35 on Android draws under the camera cut-out, where the game has its buttons

NDK=${ANDROID_NDK_HOME:-$(ls -d "$ANDROID_HOME"/ndk/* | sort -V | tail -n 1)}
BT=$(ls -d "$ANDROID_HOME"/build-tools/* | grep -v -- -rc | sort -V | tail -n 1)
JAR=
for v in 35 36 34; do
  if [ -f "$ANDROID_HOME/platforms/android-$v/android.jar" ]; then JAR=$ANDROID_HOME/platforms/android-$v/android.jar; break; fi
done
[ -n "$JAR" ] || { echo "no Android platform 34, 35 or 36 in $ANDROID_HOME/platforms" >&2; exit 1; }
TC=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
echo "NDK $NDK, build tools $BT, $JAR"

rm -rf build/apk build/obj build/classes build/*.apk build/res.zip
mkdir -p build/apk build/classes

# ---- the game -----------------------------------------------------------------
declare -A TRIPLE=([arm64-v8a]=aarch64-linux-android [armeabi-v7a]=armv7a-linux-androideabi [x86_64]=x86_64-linux-android)
pids=()
for abi in $ABIS; do
  mkdir -p build/obj/$abi build/apk/lib/$abi
  # char is signed where the game was written; 16 KB pages for the newest phones; nodelete, as the game thread outlives activities
  "$TC/${TRIPLE[$abi]}$MIN_SDK-clang++" -std=c++17 -O2 -fsigned-char -fPIC -shared -fvisibility=hidden -ffunction-sections -fdata-sections \
    -static-libstdc++ -Wl,-z,nodelete -Wl,--gc-sections -Wl,--no-undefined -Wl,-z,max-page-size=16384 -Wl,--build-id \
    -o build/obj/$abi/libgridlock.so android/main.cpp -laaudio -landroid -llog -lEGL -lGLESv3 > build/obj/$abi/log 2>&1 &
  pids+=($!)
done
failed=0
for p in "${pids[@]}"; do wait "$p" || failed=1; done
for abi in $ABIS; do
  echo "---- $abi"
  grep -E "error|warning: " build/obj/$abi/log | head -n 40 || true
done
[ $failed = 0 ] || { echo "compiling failed" >&2; exit 1; }
for abi in $ABIS; do "$TC/llvm-strip" --strip-unneeded -o build/apk/lib/$abi/libgridlock.so build/obj/$abi/libgridlock.so; done

# ---- the activity, the resources, the fonts --------------------------------------
javac --release 11 -classpath "$JAR" -d build/classes android/java/io/github/jojokundesu/gridlock/*.java
"$BT/d8" --release --min-api $MIN_SDK --lib "$JAR" --output build/apk build/classes/io/github/jojokundesu/gridlock/*.class
"$BT/aapt2" compile --dir android/res -o build/res.zip
"$BT/aapt2" link -o build/unaligned.apk -I "$JAR" --manifest android/AndroidManifest.xml -A android/assets \
  --min-sdk-version $MIN_SDK --target-sdk-version $TARGET_SDK --version-code "$VERSION_CODE" --version-name "1.0.$VERSION_CODE" build/res.zip
(cd build/apk && zip -q -r -X ../unaligned.apk classes.dex lib)
"$BT/zipalign" -f -P 16 4 build/unaligned.apk build/aligned.apk

KS=${KEYSTORE:-android/sideload.p12}
export KS_PASS=${KEYSTORE_PASSWORD:-gridlock}
"$BT/apksigner" sign --ks "$KS" --ks-pass env:KS_PASS --out build/Gridlock02.apk build/aligned.apk
"$BT/apksigner" verify --print-certs build/Gridlock02.apk
"$BT/aapt2" dump badging build/Gridlock02.apk
ls -l build/Gridlock02.apk build/apk/lib/*/libgridlock.so
