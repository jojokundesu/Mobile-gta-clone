// The port on a Linux machine, without a phone: draws off screen with any EGL that has OpenGL ES 3.1 (Mesa, ANGLE with SwiftShader),
// takes touches from a script and writes pictures. It is how the touch build is tried where there is no device. From the repository's root:
//   g++ -std=c++17 -O1 -I. port/host.cpp -lEGL -lGLESv2 -lpthread -o gridlock-host
//   ./gridlock-host SAVE_DIR WIDTH HEIGHT < script
// Script, one command a line (positions in pixels): frames N | sim N (the same without drawing) | shot FILE.ppm | down ID X Y | move ID X Y
// | up ID | tap X Y | back | log | at X Y Z (put the player there, on foot: world metres) | seat N (into the nearest car 0, motorbike 1, bicycle 2) | arm (every weapon) | talk (start a conversation)
#define GAME_PORT 1
#include "port.h"

// What each stage of a picture asks of the chip, counted here on its way out (see prof.h).
#include <unordered_map>
static GLuint gVao = 0;
static std::unordered_map<GLuint, int> gVaoKind;  // filled by the "prof" command: what each vertex array holds
static long gByKind[PS_N][8][2];
static inline void countDraw(long n) {
  if (portProf.now < 0) return;
  portProf.calls[portProf.now]++, portProf.tris[portProf.now] += n / 3;
  auto k = gVaoKind.find(gVao);
  const int kind = k == gVaoKind.end() ? 7 : k->second;
  gByKind[portProf.now][kind][0]++, gByKind[portProf.now][kind][1] += n / 3;
}
static inline void countBind(GLuint v) { gVao = v; glBindVertexArray(v); }
#define glBindVertexArray countBind
static inline void countElements(GLenum m, GLsizei n, GLenum t, const void *p) { countDraw(n); glDrawElements(m, n, t, p); }
static inline void countArrays(GLenum m, GLint f, GLsizei n) { countDraw(n); glDrawArrays(m, f, n); }
static inline void countInstanced(GLenum m, GLsizei n, GLenum t, const void *p, GLsizei k) { countDraw((long)n * k); glDrawElementsInstanced(m, n, t, p, k); }
// COUNT=1: every scene shader counts the pixels it shades, one counter a family (mirror image: six further on).
static void countedSource(GLuint sh, GLsizei n, const GLchar *const *part, const GLint *len) {
  std::string src;
  for (GLsizei i = 0; i < n; i++) src += part[i];
  const size_t at = src.find("void main(){");
  if (getenv("COUNT") && src.find("#define COLOUR") != std::string::npos && src.find("oC=") != std::string::npos && at != std::string::npos) {
    static const char *fam[6] = {"#define P_BASE", "#define P_GROUND", "#define P_WALL", "#define P_RICH", "#define P_CUT", "#define P_PANE"};
    int f = 0;
    for (int k = 0; k < 6; k++)
      if (src.find(fam[k]) != std::string::npos) f = k;
    if (src.find("#define MIRROR") != std::string::npos) f += 6;
    const bool early = f != 4 && f < 6;  // those that drop pixels keep their order of things
    // and what the chip really runs: it shades in blocks of 2x2, the pixels of a block that the triangle misses included. Each live one of a block adds 12/(its live ones).
    src.insert(at + 12, " atomicCounterIncrement(uHits); { float a_=gl_HelperInvocation?0.:1.; vec2 s_=1.-2.*vec2(ivec2(gl_FragCoord.xy)&1); float b_=a_+s_.x*dFdx(a_), c_=a_+s_.y*dFdy(a_), d_=b_+s_.y*dFdy(b_); "
                        "int n_=int(12./clamp(a_+b_+c_+d_,1.,4.)+.5); for(int i_=0;i_<n_;i_++) atomicCounterIncrement(uQuad); }");
    std::string head = std::string(early ? "layout(early_fragment_tests) in;\n" : "") + "layout(binding=0, offset=" + std::to_string(f * 4) + ") uniform atomic_uint uHits;\n" +
                       "layout(binding=0, offset=" + std::to_string(48 + f * 4) + ") uniform atomic_uint uQuad;\n";
    src.insert(src.find("in vec3 vP;"), head);
  }
  const GLchar *p = src.c_str();
  glShaderSource(sh, 1, &p, nullptr);
  (void)len;
}
#define glShaderSource countedSource
// DUMP=dir: the sources of every program, as given to the driver, into dir/N.vert and dir/N.frag (for a shader compiler elsewhere).
static void dumpedLink(GLuint p) {
  if (const char *dir = getenv("DUMP")) {
    static int n = 0;
    GLuint sh[4];
    GLsizei count = 0;
    glGetAttachedShaders(p, 4, &count, sh);
    for (GLsizei i = 0; i < count; i++) {
      GLint type = 0, len = 0;
      glGetShaderiv(sh[i], GL_SHADER_TYPE, &type);
      glGetShaderiv(sh[i], GL_SHADER_SOURCE_LENGTH, &len);
      std::string src((size_t)len + 1, 0);
      GLsizei got = 0;
      glGetShaderSource(sh[i], len + 1, &got, &src[0]);
      src.resize((size_t)got);
      if (FILE *f = fopen((std::string(dir) + "/" + std::to_string(n) + (type == GL_VERTEX_SHADER ? ".vert" : ".frag")).c_str(), "w")) {
        fputs(src.c_str(), f);
        fclose(f);
      }
    }
    n++;
  }
  glLinkProgram(p);
}
#define glLinkProgram dumpedLink
#define glDrawElements countElements
#define glDrawArrays countArrays
#define glDrawElementsInstanced countInstanced
#include "../gridlock.cpp"
#include "app.h"

#include <EGL/eglext.h>
#include <execinfo.h>
#include <signal.h>
#include <unistd.h>

static double gClock = 0;  // a picture every 1/60 s, however long it takes to draw

// "sample on" ... "sample off FILE": where the main thread's processor time goes, a look every half millisecond of it
#include <dlfcn.h>
#include <sys/syscall.h>
static std::vector<void *> gSample;
static void onSample(int) {
  void *bt[32];
  const int n = backtrace(bt, 32);
  if (gSample.size() + n + 1 < gSample.capacity()) {
    gSample.push_back((void *)(intptr_t)n);
    for (int i = 0; i < n; i++) gSample.push_back(bt[i]);
  }
}
static void sampling(bool on, const char *file) {
  static timer_t t;
  if (on) {
    gSample.reserve(1 << 22);
    void *prime[2];
    backtrace(prime, 2);
    signal(SIGPROF, onSample);
    sigevent e{};
    e.sigev_notify = SIGEV_THREAD_ID;
    e.sigev_signo = SIGPROF;
    e._sigev_un._tid = (pid_t)syscall(SYS_gettid);
    timer_create(CLOCK_THREAD_CPUTIME_ID, &e, &t);
    itimerspec it{{0, 500000}, {0, 500000}};
    timer_settime(t, 0, &it, nullptr);
    return;
  }
  timer_delete(t);
  FILE *f = fopen(file, "w");
  for (size_t i = 0; i < gSample.size();) {
    const int n = (int)(intptr_t)gSample[i++];
    for (int k = 0; k < n; k++) {
      Dl_info d{};
      dladdr(gSample[i + k], &d);
      const char *lib = d.dli_fname ? strrchr(d.dli_fname, '/') : nullptr;
      fprintf(f, "%s:%lx ", lib ? lib + 1 : d.dli_fname ? d.dli_fname : "?", (unsigned long)((char *)gSample[i + k] - (char *)d.dli_fbase));
    }
    fprintf(f, "\n");
    i += n;
  }
  fclose(f);
  gSample.clear();
}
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
  if (getenv("EXTENSIONS")) fprintf(stderr, "%s\n%s\n", glGetString(GL_VERSION), glGetString(GL_EXTENSIONS));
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
  if (getenv("FULL")) R.phone = false;  // the desktop's scene shaders, to compare with
  if (const char *f = getenv("PHONE_GLSL")) {  // the phone's shader from the file as it is now, to try changes without rebuilding
    static std::string text;
    if (FILE *in = fopen(f, "r")) {
      for (int c; (c = fgetc(in)) != EOF;) text += (char)c;
      fclose(in);
    }
    const size_t at = text.find("*FS_PHONE ="), a = text.find("R\"GLSL(", at), b = text.find(")GLSL\"", a);
    if (at == std::string::npos || a == std::string::npos || b == std::string::npos) portFail("no FS_PHONE in PHONE_GLSL");
    text = text.substr(a + 7, b - a - 7);
    FS_PHONE = text.c_str();
  }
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
      timespec c0, c1;
      clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c0);
      for (int i = 0; i < n; i++) {
        const View v = game.advance(1.f / 60);
        front.paint(game.mode == Game::PLAY, game.mode == Game::REPLAY, game.shown, v, 1.f / 60, 0, w, h);
        touch.seen();
        gClock += 1.0 / 60;
      }
      clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c1);
      if (n >= 100) fprintf(stderr, "sim: %.2f ms of one core for each sixtieth of the game (two ticks and the flat display)\n",
                            ((c1.tv_sec - c0.tv_sec) * 1e3 + (c1.tv_nsec - c0.tv_nsec) * 1e-6) / n);
      picture();
    } else if (c == "tap" && sscanf(line, "%*s %f %f", &x, &y) == 2) {
      touch.begin(99, x * k, y * k);
      touch.end(99, x * k, y * k);
      picture();
    } else if (c == "back")
      touch.tap(pad::ESC);
    else if (c == "sample" && sscanf(line, "%*s %199s", arg) == 1) {
      if (!strcmp(arg, "on")) sampling(true, nullptr);
      else sampling(false, arg);
    } else if (c == "talk")
      missions.talk(0, {{C_MINA, "A first thing to say, with a button to go on."}, {C_MINA, "And a second one."}});
    else if (float h_ = 0; c == "hour" && sscanf(line, "%*s %f", &h_) == 1)
      gEnv.hour = h_;
    else if (c == "weather") {
      float r = 0, w_ = 0, f = 0;
      sscanf(line, "%*s %f %f %f", &r, &w_, &f);
      gEnv.rain = r, gEnv.wet = w_, gEnv.fog = f;
    } else if (float st = 0; c == "heat" && sscanf(line, "%*s %f", &st) == 1)
      hero.heat = st;
    else if (c == "quality" && sscanf(line, "%*s %d", &n) == 1)
      portSetQuality(n);
    else if (c == "rate" && sscanf(line, "%*s %d", &n) == 1)
      portShowRate(n != 0);
    else if (c == "prof" && sscanf(line, "%*s %d", &n) == 1) {
      static GLuint hits = 0;
      const uint32_t zero[24] = {};
      if (getenv("COUNT")) {
        if (!hits) glGenBuffers(1, &hits);
        glBindBuffer(GL_ATOMIC_COUNTER_BUFFER, hits);
        glBufferData(GL_ATOMIC_COUNTER_BUFFER, sizeof zero, zero, GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_ATOMIC_COUNTER_BUFFER, 0, hits);
      }
      glFinish();  // what came before is not counted
      portProf.finish = getenv("PROF_GPU") != nullptr;
      portProf.clear();
      memset(gByKind, 0, sizeof gByKind);
      auto kinds = [&] {  // vertex arrays are made when first drawn, so this is asked again after the pictures
        gVaoKind.clear();
        for (auto &t : W.tile) {
          for (GLuint v : {t->mesh.vao, t->mesh.vaoI}) gVaoKind[v] = 0;
          for (GLuint v : {t->far.vao, t->far.vaoI}) gVaoKind[v] = 1;
          for (GLuint v : {t->glass.vao, t->glass.vaoI}) gVaoKind[v] = 4;
        }
        gVaoKind[R.dyn.vao] = 2;
        for (int i = 0; i < PR_COUNT; i++)
          for (GLuint v : {W.propMesh[i].vao, W.propMesh[i].vaoI, W.propGlass[i].vao, W.propGlass[i].vaoI}) gVaoKind[v] = 3;
        gVaoKind[R.emptyVao] = 5;
        gVaoKind[R.partVao] = 6;
        gVaoKind.erase(0);
      };
      for (int i = 0; i < 2; i++) picture();  // warm: every vertex array exists after this
      kinds();
      memset(gByKind, 0, sizeof gByKind);
      if (hits) {
        glFinish();
        glBindBuffer(GL_ATOMIC_COUNTER_BUFFER, hits);
        glBufferSubData(GL_ATOMIC_COUNTER_BUFFER, 0, sizeof zero, zero);
      }
      portProf.clear();
      const double t1 = seconds();
      for (int i = 0; i < n; i++) {
        const double t2 = seconds();
        picture();
        if (getenv("PROF_EACH")) glFinish(), fprintf(stderr, "  picture %d: %.2f s\n", i, seconds() - t2);
      }
      glFinish();
      portProf.finish = false;
      const double total = seconds() - t1;
      fprintf(stderr, "prof: %d pictures, %.1f ms each, 3D %d x %d, scale %.2f lite %d\n", n, total / n * 1000, R.W, R.H, R.scale, (int)R.lite);
      for (int i = 0; i < PS_N; i++)
        if (portProf.wall[i] > 0)
          fprintf(stderr, "  %-18s wall %8.1f ms  cpu %6.1f ms  draws %5ld  triangles %8ld\n", PORT_STAGE_NAME[i], portProf.wall[i] / n * 1000,
                  portProf.cpu[i] / n * 1000, portProf.calls[i] / n, portProf.tris[i] / n);
      static const char *kindName[8] = {"tiles near", "tiles far", "moving mesh", "props", "glass", "screen", "particles", "other instances"};
      for (int i = 0; i < PS_N; i++) {
        if (i == PS_UI || !portProf.calls[i]) continue;
        fprintf(stderr, "  %-10s", PORT_STAGE_NAME[i]);
        for (int k = 0; k < 8; k++)
          if (gByKind[i][k][0] && k != 5) fprintf(stderr, "  %s %ld/%ldk", kindName[k], gByKind[i][k][0] / n, gByKind[i][k][1] / n / 1000);
        fprintf(stderr, "\n");
      }
      if (getenv("COUNT")) {
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
        glBindBuffer(GL_ATOMIC_COUNTER_BUFFER, hits);
        if (const uint32_t *v = (const uint32_t *)glMapBufferRange(GL_ATOMIC_COUNTER_BUFFER, 0, sizeof zero, GL_MAP_READ_BIT)) {
          static const char *name[12] = {"base", "ground", "wall", "rich", "cut", "pane", "mirror base", "mirror ground", "mirror wall", "mirror rich", "mirror cut", "-"};
          double sum = 0, ran = 0;
          for (int i = 0; i < 12; i++)
            if (v[i]) {
              const double k = v[i] / (double)n, q = v[12 + i] / 3.0 / n;  // invocations, helpers included
              sum += k, ran += q;
              fprintf(stderr, "  shaded %-14s %9.0f pixels  %.2f of the picture, %.2f with the blocks' others\n", name[i], k, k / (R.W * R.H), q / (R.W * R.H));
            }
          fprintf(stderr, "  shaded in all       %9.0f pixels  %.2f of the picture, %.2f with the blocks' others\n", sum, sum / (R.W * R.H), ran / (R.W * R.H));
          glUnmapBuffer(GL_ATOMIC_COUNTER_BUFFER);
        }
      }
    } else if (c == "arm")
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
