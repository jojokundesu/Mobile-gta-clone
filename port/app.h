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
  // "show frame rate" also tells what a picture costs: the processor's time for every one, and, one picture in ninety, the time of every stage, with the
  // graphics chip made to finish after each.
  float cpuMs = 0, stageMs[PS_N] = {};
  int probeIn = 30;
  std::string chip;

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
    if (const GLubyte *r = glGetString(GL_RENDERER)) chip = (const char *)r;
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
    R.dozing = idle || quality == 3;  // only SHARP keeps its resolution whatever the frame rate
    ears.away = false;
    const bool probe = rate && !idle && game.mode == Game::PLAY && --probeIn <= 0;
    if (probe) R.dozing = true;  // nor should this one's time change what the game draws
    if (probe) {
      glFinish();
      portProf.clear();
      portProf.finish = true;
    }
    const double c0 = PortProf::clock(CLOCK_THREAD_CPUTIME_ID);
    game.frame(dt, 0, pw, ph, scale * R.scale);
    touch.seen();
    if (!probe) cpuMs += ((float)((PortProf::clock(CLOCK_THREAD_CPUTIME_ID) - c0) * 1000) - cpuMs) * .1f;
    double t = portNow(), due = t + pace.wait(t);
    if (half) due = std::max(due, shownAt + 1.0 / 30 - .004);
    if (idle) due = std::max(due, shownAt + .05);
    STAGE(SWAP);
    if (due > t) {
      glFlush();
      if (t = portNow(); t < due) usleep((useconds_t)((due - t) * 1e6));
      t = portNow();
    }
    portSwap();
    const double now_ = portNow();
    pace.shown(t, now_);
    portProf.mark(-1);
    if (probe) {
      portProf.finish = false;
      for (int i = 0; i < PS_N; i++) stageMs[i] = (float)(portProf.wall[i] * 1000);
      probeIn = 90;
    }
    if (shownAt > 0) judge(now_ - shownAt, idle || probe);
    shownAt = now_;
    counted++;
    if (now_ - countedAt >= .5) {
      fps = (float)(counted / (now_ - countedAt));
      counted = 0;
      countedAt = now_;
    }
  }
  // At the top: the bottom of the screen belongs to the subtitles.
  void readout() const {
    if (!rate) return;
    static const char *const MODE[] = {"AUTO", "BATTERY SAVER", "SMOOTH", "SHARP"};
    float all = 0;
    for (int i = PS_SHADOW; i <= PS_UI; i++) all += stageMs[i];
    std::vector<std::string> line = {fmt("%.0f FPS   %d x %d on %d x %d   %s%s%s", fps, R.W, R.H, pw, ph, MODE[quality],
                                         R.lite && quality != 1 ? ", less detail" : "", half && quality != 1 ? ", at most 30" : "")};
    if (all > 0) {
      line.push_back(chip);
      line.push_back(fmt("graphics ms: shadows %.0f  mirror %.0f  scene %.0f  effects %.0f  grade %.0f  screen %.0f", stageMs[PS_SHADOW],
                         stageMs[PS_MIRROR], stageMs[PS_SCENE], stageMs[PS_SSR] + stageMs[PS_AIR] + stageMs[PS_METER] + stageMs[PS_AO] + stageMs[PS_BLOOM],
                         stageMs[PS_POST], stageMs[PS_UI]));
      line.push_back(fmt("processor ms %.0f   chip's own clock ms %.0f", cpuMs, R.gpuMs));
    }
    float wide = 0;
    std::vector<float> size;  // a chip with a long name gets small letters: the buttons stand on both sides
    for (auto &t : line) {
      const float w = ink.width(FN_CAPS, 13, t), k = std::min(1.f, 280 / std::max(1.f, w));
      size.push_back(13 * k);
      wide = std::max(wide, w * k);
    }
    ink.shade(ink.W * .5f - wide * .5f - 10, 3, wide + 20, line.size() * 15.f + 4, 8, 6, Ink::C(Ink::NIGHT, .6f));
    for (size_t i = 0; i < line.size(); i++) ink.text(FN_CAPS, size[i], ink.W * .5f, 12 + i * 15.f, Ink::C(0xffffff, .9f), line[i], 0, Hud::ol(1.6f));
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
