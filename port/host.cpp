// The port on a Linux machine, without a phone: draws off screen with any EGL that has OpenGL ES 3.1 (Mesa, ANGLE with SwiftShader),
// takes touches from a script and writes pictures. It is how the touch build is tried where there is no device. From the repository's root:
//   g++ -std=c++17 -O1 -I. port/host.cpp -lEGL -lGLESv2 -lpthread -o gridlock-host
//   ./gridlock-host SAVE_DIR WIDTH HEIGHT < script
// Script, one command a line (positions in pixels): frames N | sim N (the same without drawing) | shot FILE.ppm | down ID X Y | move ID X Y
// | up ID | tap X Y | back | log | at X Y Z (put the player there, on foot: world metres) | seat N (into the nearest car 0, motorbike 1, bicycle 2) | arm (every weapon) | talk (start a conversation)
#define GAME_PORT 1
#include "../gridlock.cpp"
#include "app.h"

#include <EGL/eglext.h>
#include <execinfo.h>
#include <signal.h>
#include <unistd.h>

static double gClock = 0;  // a picture every 1/60 s, however long it takes to draw
static double portNow() { return gClock; }
static EGLDisplay gDisplay;
static EGLSurface gSurface;
static void portSwap() {
  if (getenv("SWAPTIMES")) {  // the longest the program goes without coming back here: a phone wants a word every few seconds
    static double last = 0, longest = 0;
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    const double now = t.tv_sec + t.tv_nsec * 1e-9;
    long rss = 0;
    if (FILE *f = fopen("/proc/self/status", "r")) {
      for (char l[128]; fgets(l, sizeof l, f);) sscanf(l, "VmRSS: %ld", &rss);
      fclose(f);
    }
    if (last > 0 && !game.mode)
      fprintf(stderr, "swap after %.2f s, %ld MB, progress %.3f%s\n", now - last, rss / 1024, app.progress, now - last > longest ? " (longest)" : ""), longest = std::max(longest, now - last);
    last = now;
  }
  eglSwapBuffers(gDisplay, gSurface);
  gClock += 1.0 / 60;
}
static void portPump() {}
bool portFile(const char *name, std::vector<uint8_t> &out) {
  const char *root = getenv("GRIDLOCK_ASSETS");
  FILE *f = fopen((std::string(root ? root : "android/assets") + "/" + name).c_str(), "rb");
  if (!f) return false;
  fseek(f, 0, SEEK_END);
  out.resize((size_t)ftell(f));
  fseek(f, 0, SEEK_SET);
  const bool ok = fread(out.data(), 1, out.size(), f) == out.size();
  fclose(f);
  return ok;
}
[[noreturn]] void portFail(const std::string &why) {
  fprintf(stderr, "FAIL: %s\n", why.c_str());
  exit(1);
}
bool portAudioStart(void (*)(void *, float *, float *, int), void *) { return false; }
void portAudioStop() {}

static void context(int w, int h) {
  const char *client = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
  auto platform = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  if (platform && client && strstr(client, "EGL_ANGLE_platform_angle")) {
    const EGLint swift[] = {0x3203 /*ANGLE type*/, 0x3450 /*Vulkan*/, 0x3209 /*device*/, 0x3487 /*SwiftShader*/, EGL_NONE};
    gDisplay = platform(0x3202 /*EGL_PLATFORM_ANGLE_ANGLE*/, (void *)EGL_DEFAULT_DISPLAY, swift);
  } else if (platform && client && strstr(client, "EGL_MESA_platform_surfaceless"))
    gDisplay = platform(0x31DD /*EGL_PLATFORM_SURFACELESS_MESA*/, (void *)EGL_DEFAULT_DISPLAY, nullptr);
  else
    gDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  if (!eglInitialize(gDisplay, nullptr, nullptr)) portFail("no EGL");
  const EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
  EGLConfig config;
  EGLint n = 0;
  eglChooseConfig(gDisplay, want, &config, 1, &n);
  if (!n) portFail("no EGL config");
  eglBindAPI(EGL_OPENGL_ES_API);
  const EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE};
  EGLContext c = eglCreateContext(gDisplay, config, EGL_NO_CONTEXT, version);
  if (c == EGL_NO_CONTEXT) portFail("no OpenGL ES 3.1");
  const EGLint size[] = {EGL_WIDTH, w, EGL_HEIGHT, h, EGL_NONE};
  gSurface = eglCreatePbufferSurface(gDisplay, config, size);
  if (!eglMakeCurrent(gDisplay, gSurface, gSurface, c)) portFail("cannot use the context");
  portProbe();
  portCaps.lowMemory = getenv("LOWMEM") != nullptr;
  if (!portCaps.floatTargets) portFail("no float render targets");
  // GLDEBUG=1: the driver says what it does not like, the first few dozen times
  auto listen = (PFNGLDEBUGMESSAGECALLBACKKHRPROC)eglGetProcAddress("glDebugMessageCallbackKHR");
  if (listen && getenv("GLDEBUG")) {
    glEnable(0x92E0 /*GL_DEBUG_OUTPUT*/);
    glEnable(0x8242 /*GL_DEBUG_OUTPUT_SYNCHRONOUS*/);
    listen(
        [](GLenum, GLenum type, GLuint, GLenum, GLsizei, const GLchar *m, const void *) {
          static int n = 0;
          if (type == 0x824C /*GL_DEBUG_TYPE_ERROR*/ && n++ < 4) {
            fprintf(stderr, "GL: %s\n", m);
            GLint d = 0, rd = 0;
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &d);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rd);
            fprintf(stderr, "  draw fb %d, read fb %d; msFb %u hdr %u refl %u air %u ssr %u ao %u %u\n", d, rd, R.msFb, R.hdr.fb, R.refl.fb, R.airT.fb, R.ssrT.fb,
                    R.aoT.fb, R.aoB.fb);
            for (GLenum a : {GL_COLOR_ATTACHMENT0, GL_DEPTH_ATTACHMENT}) {
              GLint type = 0, name = 0;
              glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, a, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &type);
              glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, a, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &name);
              GLint samples = -1, fixed = -1;
              if (type == GL_RENDERBUFFER) {
                glBindRenderbuffer(GL_RENDERBUFFER, name);
                glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &samples);
              } else if (type == GL_TEXTURE) {
                GLint was = 0;
                glGetIntegerv(GL_TEXTURE_BINDING_2D_MULTISAMPLE, &was);
                glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, name);
                glGetTexLevelParameteriv(GL_TEXTURE_2D_MULTISAMPLE, 0, GL_TEXTURE_SAMPLES, &samples);
                glGetTexLevelParameteriv(GL_TEXTURE_2D_MULTISAMPLE, 0, GL_TEXTURE_FIXED_SAMPLE_LOCATIONS, &fixed);
                glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, was);
              }
              fprintf(stderr, "  %x: type %x name %d samples %d fixed %d\n", a, type, name, samples, fixed);
            }
          }
        },
        nullptr);
  }
}

static void shot(const char *name, int w, int h) {
  std::vector<uint8_t> px((size_t)w * h * 4), row;
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
  FILE *f = fopen(name, "wb");
  if (!f) return;
  fprintf(f, "P6\n%d %d\n255\n", w, h);
  for (int y = h - 1; y >= 0; y--)
    for (int x = 0; x < w; x++) fwrite(&px[((size_t)y * w + x) * 4], 1, 3, f);
  fclose(f);
}

static void crashed(int sig) {  // say where (with -rdynamic, the functions have names)
  void *at[64];
  backtrace_symbols_fd(at, backtrace(at, 64), 2);
  _exit(128 + sig);
}

int main(int argc, char **argv) {
  signal(SIGSEGV, crashed);
  signal(SIGABRT, crashed);
  if (argc < 4) return fprintf(stderr, "use: %s SAVE_DIR WIDTH HEIGHT < script\n", argv[0]), 2;
  const int w = atoi(argv[2]), h = atoi(argv[3]);
  context(w, h);
  auto seconds = [] {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
  };
  const double t0 = seconds();
  app.size(w, h, 60);
  app.start(argv[1]);
  fprintf(stderr, "started in %.1f s; %s\n", seconds() - t0, glGetString(GL_RENDERER));
  // The display is drawn on the frame that follows a command, so that the picture is of the state the commands left.
  const float k = 720.f / h;
  char line[256];
  int frames = 0;
  auto picture = [&] {
    app.picture();
    frames++;
  };
  picture();
  while (fgets(line, sizeof line, stdin)) {
    char cmd[32] = {0}, arg[200] = {0};
    int id = 0, n = 0;
    float x = 0, y = 0;
    if (sscanf(line, "%31s", cmd) != 1 || cmd[0] == '#') continue;
    const std::string c = cmd;
    const double t = seconds();
    if (c == "frames" && sscanf(line, "%*s %d", &n) == 1)
      for (int i = 0; i < n; i++) picture();
    else if (c == "shot" && sscanf(line, "%*s %199s", arg) == 1)
      shot(arg, w, h);
    else if (c == "down" && sscanf(line, "%*s %d %f %f", &id, &x, &y) == 3)
      touch.begin(id, x * k, y * k);
    else if (c == "move" && sscanf(line, "%*s %d %f %f", &id, &x, &y) == 3)
      touch.move(id, x * k, y * k);
    else if (c == "up" && sscanf(line, "%*s %d", &id) == 1) {
      if (Touch::Finger *f = touch.find(id)) touch.end(id, f->x, f->y);
    } else if (c == "sim" && sscanf(line, "%*s %d", &n) == 1) {
      // the world and the flat display move on; the 3D picture is left out, which is where the time goes without a graphics chip
      for (int i = 0; i < n; i++) {
        const View v = game.advance(1.f / 60);
        front.paint(game.mode == Game::PLAY, game.mode == Game::REPLAY, game.shown, v, 1.f / 60, 0, w, h);
        touch.seen();
        gClock += 1.0 / 60;
      }
      picture();
    } else if (c == "tap" && sscanf(line, "%*s %f %f", &x, &y) == 2) {
      touch.begin(99, x * k, y * k);
      touch.end(99, x * k, y * k);
      picture();
    } else if (c == "back")
      touch.tap(pad::ESC);
    else if (c == "talk")
      missions.talk(0, {{C_MINA, "A first thing to say, with a button to go on."}, {C_MINA, "And a second one."}});
    else if (c == "arm")
      for (int k = 0; k < WP_N; k++) hero.has[k] = true, hero.ammo[k] = 50;
    else if (float z = 0; c == "at" && sscanf(line, "%*s %f %f %f", &x, &y, &z) == 3)
      player.toFoot({x, y, z}, hero.yaw);
    else if (c == "seat" && sscanf(line, "%*s %d", &n) == 1) {
      const int v = cars.nearest(hero.p, 1e4f, [&](const Vehicle &o) { return o.s().cls == n; });
      if (v >= 0)
        player.enter(v);
      else
        fprintf(stderr, "none of that kind about\n");
    }
    else if (c == "log") {
      fprintf(stderr, "mode %d page %d hero mode %d pos %.1f %.1f %.1f veh %d  buttons:", (int)game.mode, (int)front.page, hero.mode, hero.p.x, hero.p.y, hero.p.z, hero.veh);
      for (const auto &b : touch.buttons)
        fprintf(stderr, " %s%s@%.0f,%.0f", b.flags & Touch::HIDDEN ? "~" : "", b.label ? b.label : "*", b.x / k, b.y / k);
      if (missions.talking()) fprintf(stderr, "  talking: beat %d of %d, %.2f of %.2f s", (int)missions.beat, (int)missions.scene.size(), missions.beatT, missions.beatD);
      fprintf(stderr, "  scale %.2f lite %d half %d\n", R.scale, (int)R.lite, (int)app.half);
      if (FILE *f = fopen("/proc/self/status", "r")) {  // how much memory, at most and now
        for (char l[128]; fgets(l, sizeof l, f);)
          if (!strncmp(l, "VmHWM", 5) || !strncmp(l, "VmRSS", 5)) fputs(l, stderr);
        fclose(f);
      }
    } else
      fprintf(stderr, "unknown: %s", line);
    if (c == "frames") fprintf(stderr, "%d frames, %.2f s each\n", n, n ? (seconds() - t) / n : 0.);
  }
  if (const GLenum e = glGetError()) fprintf(stderr, "GL error %x\n", e);
  fprintf(stderr, "end of script\n");
  app.stop();
  fprintf(stderr, "stopped\n");
  return 0;
}
