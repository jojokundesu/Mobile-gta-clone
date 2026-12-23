// The port's side of the program: what the Window class does on the Mac. Included after gridlock.cpp by android/main.cpp and by the test build.
// The file that includes this provides the three functions below, portFile(), portFail(), portAudioStart() and portAudioStop().
#pragma once
#include "touch.h"

static double portNow();  // seconds from any start, never going back
static void portSwap();   // show the picture
static void portPump();   // deal with what the system wants, between the stages of loading

struct App {
  Pacer pace;
  int pw = 1, ph = 1;
  float scale = 1;  // the 3D picture's share of the screen's width, before the game's own adjustment
  double hz = 60, touched = 0, shownAt = 0;
  int quality = 0;  // 0 adjusts itself, 1 saves the battery, 2 smooth, 3 sharp
  bool rate = false, ready = false;
  bool half = false;  // thirty pictures a second: better even than an unsteady forty
  std::string dir;
  int frames = 0, late = 0, easy = 0, slow = 0, fast = 0;
  double countedAt = 0;
  int counted = 0;
  float fps = 0;

  // ---- the port's own two settings, in a file beside the saved game ----
  void load() {
    if (FILE *f = fopen((dir + "/port.txt").c_str(), "r")) {
      int q = 0, r = 0;
      if (fscanf(f, "quality %d rate %d", &q, &r) == 2) {
        quality = q >= 0 && q < 4 ? q : 0;
        rate = r != 0;
      }
      fclose(f);
    }
  }
  void save() const { Saves::write(dir, "port.txt", fmt("quality %d\nrate %d\n", quality, rate ? 1 : 0)); }

  // ---- how much to draw ----
  void tune() {
    static const float WIDE[] = {1440, 960, 1200, 1680};  // pixels across for the 3D picture; the display on top is always sharp
    scale = std::min(1.f, WIDE[quality] / (float)std::max(1, std::max(pw, ph)));
    R.lite = quality == 1;
    // every sample is written to memory and read back, which a phone's chip pays dearly for: two do on a small screen
    portCaps.samples = std::min(portCaps.most, quality == 3 ? 4 : 2);
    R.scale = quality == 0 ? .82f : 1.f;
    R.gpuMs = 0;
    half = quality == 1;
    R.budget = half ? 27.f : 13.5f;
    frames = late = easy = slow = fast = 0;
  }
  void size(int w, int h, double screenHz) {
    if (w == pw && h == ph && fabs(screenHz - hz) < .5) return;
    pw = w;
    ph = h;
    hz = screenHz >= 24 && screenHz <= 500 ? screenHz : 60;
    pace.screen(hz);
    tune();
  }

  // Without a clock on the graphics chip the only sign of too much work is that pictures come late.
  void heavier() {
    if (half)
      half = false;
    else if (R.scale < 1)
      R.scale = std::min(1.f, R.scale / .88f);
    else
      R.lite = false;
  }
  void lighter() {
    if (R.scale > .56f)
      R.scale = std::max(.55f, R.scale * .88f);
    else if (!R.lite)
      R.lite = true;
    else
      half = true;
  }
  void judge(double interval, bool idle) {
    if (quality != 0 || idle || game.mode == Game::TITLE) return;
    if (portCaps.timer) {  // the game adjusts resolution and detail itself; here only the choice between sixty and thirty
      slow = !half && R.lite && R.scale < .6f && R.gpuMs > 17 ? slow + 1 : 0;
      fast = half && R.gpuMs > 0 && R.gpuMs < 8 ? fast + 1 : 0;
      if (slow > 180 || fast > 600) {
        half = slow > 180;
        R.budget = half ? 27.f : 13.5f;
        slow = fast = 0;
      }
      return;
    }
    frames++;
    late += interval > (half ? 1.25 / 30 : 1.4 / std::min(hz, 60.));
    if (frames < 90) return;
    if (late > 22) {
      lighter();
      easy = std::min(easy, 0) - 6;  // try again later, and later still if it keeps happening
    } else if (late < 3) {
      if (++easy >= 5) {
        heavier();
        easy = 0;
      }
    } else
      easy = std::min(easy, 0);
    frames = late = 0;
  }

  float progress = 0;
  void loading(float k) {
    progress = k;
    portPump();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    front.loading(k, 0, pw, ph);
    portSwap();
  }
  void start(const std::string &d) {
    dir = d;
    load();
    saves.open(dir);  // takes over the options of the saved game
    game.init([this](float k) { loading(k); });
    game.warm(0, pw, ph, scale, [this](float k) { loading(.95f + .05f * k); });
    game.in = Input();
    touch.release();
    tune();
    ready = true;
    touched = portNow();
    snd.start();
  }

  void picture() {
    const double t0 = portNow();
    const float dt = pace.step(t0);
    const bool idle = game.mode == Game::PAUSE && t0 - touched > 15;  // a menu nobody touches needs no sixty pictures a second
    R.dozing = idle || quality != 0;
    ears.away = false;
    game.frame(dt, 0, pw, ph, scale * R.scale);
    touch.seen();
    double t = portNow(), due = t + pace.wait(t);
    if (half) due = std::max(due, shownAt + 1.0 / 30 - .004);
    if (idle) due = std::max(due, shownAt + .05);
    if (due > t) {
      glFlush();
      if (t = portNow(); t < due) usleep((useconds_t)((due - t) * 1e6));
      t = portNow();
    }
    portSwap();
    const double now_ = portNow();
    pace.shown(t, now_);
    if (shownAt > 0) judge(now_ - shownAt, idle);
    shownAt = now_;
    counted++;
    if (now_ - countedAt >= .5) {
      fps = (float)(counted / (now_ - countedAt));
      counted = 0;
      countedAt = now_;
    }
  }
  void readout() const {
    if (rate) ink.text(FN_CAPS, 13, ink.W * .5f, ink.H - 9, Ink::C(0xffffff, .8f), fmt("%.0f FPS   %d x %d", fps, R.W, R.H), 0, Hud::ol(1.6f));
  }

  // Writes the game down now: a phone may end an app in the background without another word.
  static void keep() {
    if (saves.off) return;
    if (saves.pen.joinable()) saves.pen.join();
    if (saves.result.exchange(0) == 2) saves.last.clear();
    SaveData d = saves.held;
    if (saves.on && (saves.ours || saves.take().secs > 60)) d = saves.take();
    saves.keep(d);
    const std::string s = Saves::text(d);
    if (s != saves.last && Saves::write(saves.dir, "save.txt", s)) saves.last = s;
  }
  void away() {  // the screen is taken: another app, a call, the lock button
    if (!ready) return;
    touch.release();
    ears.away = true;
    if (game.mode == Game::PLAY) {
      game.mode = Game::PAUSE;
      front.openPause();
    }
    keep();
    shownAt = 0;
  }
  void stop() {
    if (!ready) return;
    saves.quit();
    snd.stop();
    W.shut();
    ready = false;
  }
};
static App app;

int portQuality() { return app.quality; }
void portSetQuality(int q) {
  app.quality = q;
  app.tune();
  app.save();
}
bool portShowsRate() { return app.rate; }
void portShowRate(bool on) {
  app.rate = on;
  app.save();
}
static void portOverlay() {
  touch.layout();
  touch.draw();
  app.readout();
}
