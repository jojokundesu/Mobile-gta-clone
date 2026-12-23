# Mobile-gta-clone
From bijan on YouTube 

## Gridlock '02 on Android

`gridlock.cpp` is the whole game. It was written for the Mac, and it also builds as an Android app with touch controls.

**Play:** on the phone, download `Gridlock02.apk` from the [android release](https://github.com/jojokundesu/Mobile-gta-clone/releases/tag/android) and open it. It needs Android 8 or newer with OpenGL ES 3.1.

**Build:** on Linux with a JDK and the Android SDK and NDK (`ANDROID_HOME`), `bash android/build.sh` writes `build/Gridlock02.apk`. A push that changes the game or the app also builds it, tries it on an emulator and publishes the release again (`.github/workflows/android.yml`).

**What is where:**
- `gridlock.cpp`: the game. The Android build compiles it with `GAME_PORT` defined.
- `port/`: touch controls, the OpenGL ES layer and the platform interface. `port/host.cpp` runs the touch build on a Linux machine from a script, for testing without a phone.
- `android/`: the app (native activity, manifest, icon, fonts) and the build script.
