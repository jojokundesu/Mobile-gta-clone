package io.github.jojokundesu.gridlock;

import android.app.AlertDialog;
import android.app.NativeActivity;
import android.content.DialogInterface;
import android.media.AudioManager;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;

/** The window around the native game (android/main.cpp): the whole screen, kept on, and a place to say what went wrong. */
public final class MainActivity extends NativeActivity {
  @Override
  protected void onCreate(Bundle state) {
    super.onCreate(state);
    getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    WindowManager.LayoutParams screen = getWindow().getAttributes();
    screen.preferredRefreshRate = 60;  // a steady sixty looks better than a ninety that stumbles, and runs cooler
    getWindow().setAttributes(screen);
    setVolumeControlStream(AudioManager.STREAM_MUSIC);
    wholeScreen();
  }

  @Override
  protected void onResume() {
    super.onResume();
    wholeScreen();
  }

  @Override
  public void onWindowFocusChanged(boolean focused) {
    super.onWindowFocusChanged(focused);
    if (focused) wholeScreen();
  }

  /** No status bar and no navigation buttons; a swipe from an edge shows them for a moment. */
  @SuppressWarnings("deprecation")  // the older way, for before Android 11
  private void wholeScreen() {
    if (Build.VERSION.SDK_INT >= 30) {
      getWindow().setDecorFitsSystemWindows(false);
      WindowInsetsController bars = getWindow().getInsetsController();
      if (bars != null) {
        bars.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        bars.hide(WindowInsets.Type.systemBars());
      }
    } else {
      getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN
          | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
          | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }
  }

  /** Called from the game's thread. */
  @SuppressWarnings("deprecation")
  public float refreshRate() {
    return getWindowManager().getDefaultDisplay().getRefreshRate();
  }

  /** Called from the game's thread when it cannot go on. */
  public void fail(final String why) {
    runOnUiThread(new Runnable() {
      @Override
      public void run() {
        new AlertDialog.Builder(MainActivity.this, android.R.style.Theme_Material_Dialog_Alert)
            .setTitle("Gridlock '02 cannot run")
            .setMessage(why)
            .setCancelable(false)
            .setPositiveButton("Close", new DialogInterface.OnClickListener() {
              @Override
              public void onClick(DialogInterface dialog, int which) {
                finish();
              }
            })
            .show();
      }
    });
  }
}
