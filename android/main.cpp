// The Android side of the game. The activity's callbacks and the touches arrive on the system's thread and are passed on as messages; the game runs
// on a thread of its own, where it also draws. (The NDK's ready-made glue is not used: it gives the game a 1 MB stack, and it lets a long loading
// stage hold up touches, which Android reports as "not responding".)
#define GAME_PORT 1
#include "../gridlock.cpp"
#include "../port/app.h"

#include <aaudio/AAudio.h>
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include <android/input.h>
#include <android/log.h>
#include <android/looper.h>
#include <android/native_activity.h>
#include <android/native_window.h>
#include <jni.h>
#include <pthread.h>

#include <condition_variable>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "gridlock", __VA_ARGS__)

namespace host {

struct Msg {
  enum Kind { TOUCH_DOWN, TOUCH_MOVE, TOUCH_UP, TOUCH_CANCEL, BACK, WINDOW, NO_WINDOW, RESIZED, RESUME, PAUSE, BLUR, ATTACH, QUIT } kind;
  int id;
  float x, y;  // pixels of the window
  ANativeWindow *window;
};

// ---- between the two threads -------------------------------------------------
static std::mutex lock;
static std::condition_variable arrived, dealt;
static std::vector<Msg> inbox;
static uint64_t sent = 0, done = 0;

static uint64_t post(Msg::Kind kind, int id = 0, float x = 0, float y = 0, ANativeWindow *window = nullptr) {
  std::lock_guard<std::mutex> g(lock);
  if (kind == Msg::TOUCH_MOVE)  // of a moving finger only the latest place matters
    for (auto it = inbox.rbegin(); it != inbox.rend() && it->kind == Msg::TOUCH_MOVE; ++it)
      if (it->id == id) {
        it->x = x, it->y = y;
        return sent;
      }
  inbox.push_back({kind, id, x, y, window});
  arrived.notify_one();
  return ++sent;
}
// For what the system expects to be over when the callback returns. Not for ever: a loading stage may be in the way.
static void postAndWait(Msg::Kind kind, int ms) {
  const uint64_t n = post(kind);
  std::unique_lock<std::mutex> g(lock);
  dealt.wait_for(g, std::chrono::milliseconds(ms), [n] { return done >= n; });
}

// ---- the activity --------------------------------------------------------------
// The system may do away with it and make a new one while the program stays (after a change of the phone's theme, say). The game, which is built
// once a process, goes on and takes up the new one.
static ANativeActivity *activity;  // the present one, or none; this and the next are guarded by lock
static jobject instance;           // a global reference to its Java object

// ---- what stays -----------------------------------------------------------------
static JavaVM *vm;
static AAssetManager *assets;  // the application's, not one activity's
static std::string dir;        // the saved game and the options, which the system backs up
static std::string here;       // notes about this phone, which must not travel to another in a backup

// ---- the game thread's own ----------------------------------------------------
static JNIEnv *env;
static pthread_t gameThread;
static std::string failure;  // why the game cannot go on, once it cannot

static EGLDisplay display = EGL_NO_DISPLAY;
static EGLConfig config;
static EGLContext context = EGL_NO_CONTEXT;
static EGLSurface surface = EGL_NO_SURFACE, spare = EGL_NO_SURFACE;  // spare: something to draw on while there is no window
static ANativeWindow *window = nullptr;
static int viewW = 1, viewH = 1;  // the window in pixels, which is what touches are counted in
static int cap = 0;               // the most lines the picture has

static bool resumed = false, resized = false, started = false, loading = false, finishing = false;

static std::string marker() { return here + "/loading"; }  // there while the world is built: if it is still there at the next start, that one died
static void mark(bool on) {
  if (!on)
    remove(marker().c_str());
  else if (FILE *f = fopen(marker().c_str(), "w"))
    fclose(f);
}

// ---- the picture --------------------------------------------------------------
static int lines() { return app.quality == 3 ? 1080 : 720; }  // more is wasted on the display on top, and costs on every pixel of the grade and the HUD
static void surfaceDown() {
  if (surface == EGL_NO_SURFACE) return;
  eglMakeCurrent(display, spare, spare, context);
  eglDestroySurface(display, surface);
  surface = EGL_NO_SURFACE;
}
static void surfaceUp() {
  if (!window || context == EGL_NO_CONTEXT) return;
  surfaceDown();
  EGLint format = 0;
  eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &format);
  ANativeWindow_setBuffersGeometry(window, 0, 0, format);
  viewW = std::max(1, ANativeWindow_getWidth(window));
  viewH = std::max(1, ANativeWindow_getHeight(window));
  cap = lines();
  const int shorter = std::min(viewW, viewH);
  if (shorter > cap)  // the system's scaler brings it up to the screen's size
    ANativeWindow_setBuffersGeometry(window, (int)((double)viewW * cap / shorter + .5), (int)((double)viewH * cap / shorter + .5), format);
  surface = eglCreateWindowSurface(display, config, window, nullptr);
  if (surface == EGL_NO_SURFACE) {
    LOG("no window surface: 0x%x", eglGetError());
    return;
  }
  eglMakeCurrent(display, surface, surface, context);
  eglSwapInterval(display, 1);
  LOG("window %d x %d", viewW, viewH);
}

// ---- sound --------------------------------------------------------------------
static AAudioStream *stream = nullptr;  // opened, paused and closed by the game thread only
static void (*mix)(void *, float *, float *, int) = nullptr;
static void *mixer = nullptr;
static std::atomic<bool> lost{false};  // the output changed, headphones for instance: open again

static aaudio_data_callback_result_t samples(AAudioStream *, void *, void *out, int32_t n) {
  float *o = (float *)out, left[256], right[256];
  while (n > 0) {
    const int k = std::min(n, 256);
    mix(mixer, left, right, k);
    for (int i = 0; i < k; i++) o[2 * i] = left[i], o[2 * i + 1] = right[i];
    o += 2 * k;
    n -= k;
  }
  return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
static void broken(AAudioStream *, void *, aaudio_result_t) { lost = true; }
static bool openAudio() {
  AAudioStreamBuilder *b = nullptr;
  if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return false;
  AAudioStreamBuilder_setSampleRate(b, 44100);
  AAudioStreamBuilder_setChannelCount(b, 2);
  AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_FLOAT);
  AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
  AAudioStreamBuilder_setDataCallback(b, samples, nullptr);
  AAudioStreamBuilder_setErrorCallback(b, broken, nullptr);
  const aaudio_result_t r = AAudioStreamBuilder_openStream(b, &stream);
  AAudioStreamBuilder_delete(b);
  if (r != AAUDIO_OK) {
    LOG("no sound: %s", AAudio_convertResultToText(r));
    stream = nullptr;
    return false;
  }
  AAudioStream_setBufferSizeInFrames(stream, 4 * AAudioStream_getFramesPerBurst(stream));  // a little slack against crackles
  if (resumed) AAudioStream_requestStart(stream);
  return true;
}
static void closeAudio() {
  if (!stream) return;
  AAudioStream_requestStop(stream);
  AAudioStream_close(stream);
  stream = nullptr;
}

static void finish() {
  std::lock_guard<std::mutex> g(lock);
  if (!finishing && activity) ANativeActivity_finish(activity), finishing = true;
}

// Calls a method of the activity's Java object, if there is one at the moment.
template <class F>
static void onActivity(const char *name, const char *signature, F call) {
  jobject self = nullptr;
  {
    std::lock_guard<std::mutex> g(lock);
    if (instance) self = env->NewLocalRef(instance);
  }
  if (!self) return;
  jclass c = env->GetObjectClass(self);
  call(self, env->GetMethodID(c, name, signature));
  env->DeleteLocalRef(c);
  env->DeleteLocalRef(self);
}
static void showFailure() {
  onActivity("fail", "(Ljava/lang/String;)V", [](jobject self, jmethodID m) {
    jstring s = env->NewStringUTF(failure.c_str());
    env->CallVoidMethod(self, m, s);
    env->DeleteLocalRef(s);
  });
}

static void handle(const Msg &m) {
  const float k = 720.f / viewH;  // touches in the display's own units
  const bool play = started && !loading;
  switch (m.kind) {
    case Msg::TOUCH_DOWN:
      if (play) touch.begin(m.id, m.x * k, m.y * k);
      break;
    case Msg::TOUCH_MOVE:
      if (play) touch.move(m.id, m.x * k, m.y * k);
      break;
    case Msg::TOUCH_UP:
      if (play) touch.end(m.id, m.x * k, m.y * k);
      break;
    case Msg::TOUCH_CANCEL:
      if (play)
        for (const Touch::Finger &f : std::vector<Touch::Finger>(touch.fingers))  // a copy: ending one takes it out
          if (!f.up) touch.end(f.id, f.x, f.y, true);
      break;
    case Msg::BACK:  // ESC, except on the title, where there is nothing to go back to but the home screen
      if (!play) break;
      if (game.mode == Game::TITLE && front.page == Front::HOME)
        finish();
      else
        touch.tap(pad::ESC);
      break;
    case Msg::WINDOW:
      window = m.window;
      surfaceUp();
      break;
    case Msg::NO_WINDOW:
      surfaceDown();
      if (window) ANativeWindow_release(window);
      window = nullptr;
      break;
    case Msg::RESIZED:
      resized = true;
      break;
    case Msg::RESUME:
      resumed = true;
      if (loading) mark(true);
      if (stream) AAudioStream_requestStart(stream);
      break;
    case Msg::PAUSE:
      resumed = false;
      if (loading) mark(false);  // closed on purpose, not a crash
      if (stream) AAudioStream_requestPause(stream);
      if (play) app.away();  // pauses and writes the game down: the system may end the program at any time now
      break;
    case Msg::BLUR:
      if (play) app.away();
      break;
    case Msg::ATTACH:  // a new activity
      finishing = false;
      if (!failure.empty()) showFailure();
      break;
    case Msg::QUIT:
      if (play) app.away();
      break;
  }
}

static void pump(bool wait) {
  std::vector<Msg> now;
  {
    std::unique_lock<std::mutex> g(lock);
    if (wait) arrived.wait(g, [] { return !inbox.empty(); });
    now.swap(inbox);
  }
  if (now.empty()) return;
  for (const Msg &m : now) handle(m);
  std::lock_guard<std::mutex> g(lock);
  done += now.size();
  dealt.notify_all();
}

// ---- starting up ----------------------------------------------------------------
static float refreshRate() {
  static float hz = 60;  // as it was last, while there is no activity to ask
  onActivity("refreshRate", "()F", [](jobject self, jmethodID m) { hz = env->CallFloatMethod(self, m); });
  return hz;
}

static void eglStart() {
  display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  if (!eglInitialize(display, nullptr, nullptr)) portFail("The graphics system did not start (EGL).");
  const EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT | EGL_PBUFFER_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
  EGLConfig all[64];
  EGLint n = 0;
  eglChooseConfig(display, want, all, 64, &n);
  if (n < 1) portFail("No suitable picture format (EGL config).");
  config = all[0];
  for (int i = 0; i < n; i++) {  // without an alpha channel, so that nothing shows through
    EGLint r = 0, a = 0;
    eglGetConfigAttrib(display, all[i], EGL_RED_SIZE, &r);
    eglGetConfigAttrib(display, all[i], EGL_ALPHA_SIZE, &a);
    if (r == 8 && a == 0) {
      config = all[i];
      break;
    }
  }
  const EGLint es31[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE}, es3[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
  context = eglCreateContext(display, config, EGL_NO_CONTEXT, es31);
  if (context == EGL_NO_CONTEXT) context = eglCreateContext(display, config, EGL_NO_CONTEXT, es3);
  if (context == EGL_NO_CONTEXT) portFail("This device has no OpenGL ES 3, which the game needs.");
  const EGLint one[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
  spare = eglCreatePbufferSurface(display, config, one);
  eglMakeCurrent(display, spare, spare, context);
}

static void *run(void *) {
  JavaVMAttachArgs args{JNI_VERSION_1_6, "game", nullptr};
  vm->AttachCurrentThread(&env, &args);
  pthread_setname_np(pthread_self(), "game");
  mkdir(dir.c_str(), 0700);
  mkdir(here.c_str(), 0700);
  while (!(window && resumed)) pump(true);
  eglStart();
  surfaceUp();
  portProbe();
  int major = 0, minor = 0;
  const char *version = (const char *)glGetString(GL_VERSION);
  if (version) sscanf(version, "OpenGL ES %d.%d", &major, &minor);
  LOG("%s, %s", version ? version : "?", glGetString(GL_RENDERER));
  if (major * 10 + minor < 31) portFail(std::string("The game needs OpenGL ES 3.1. This device has ") + (version ? version : "none") + ".");
  if (!portCaps.floatTargets) portFail("This device cannot draw into floating-point pictures (GL_EXT_color_buffer_float), which the game needs.");

  // Short of memory, or the last start died while building the world: half-size textures from now on.
  const double gb = (double)sysconf(_SC_PHYS_PAGES) * (double)sysconf(_SC_PAGE_SIZE) / (1 << 30);
  const std::string small = here + "/small";
  if (access(marker().c_str(), F_OK) == 0)
    if (FILE *f = fopen(small.c_str(), "w")) fclose(f);
  portCaps.lowMemory = gb < 5.5 || access(small.c_str(), F_OK) == 0;
  LOG("memory %.1f GB%s, up to %d samples, timer %d", gb, portCaps.lowMemory ? " (small textures)" : "", portCaps.most, (int)portCaps.timer);

  EGLint w = 1, h = 1;
  if (surface != EGL_NO_SURFACE) {
    eglQuerySurface(display, surface, EGL_WIDTH, &w);
    eglQuerySurface(display, surface, EGL_HEIGHT, &h);
  }
  float hz = refreshRate();
  double hzAt = portNow();
  app.size(w, h, hz);
  LOG("picture %d x %d at %.0f Hz", w, h, hz);
  const double t0 = portNow();
  mark(true);
  loading = started = true;
  app.start(dir);
  loading = false;
  mark(false);
  LOG("ready in %.1f s", portNow() - t0);

  int mode = -1, page = -1;
  double toldAt = 0;
  for (;;) {
    const bool drawing = resumed && window;
    pump(!drawing);
    if (!(resumed && window)) continue;
    if (resized || cap != lines() || surface == EGL_NO_SURFACE) {
      resized = false;
      surfaceUp();
    }
    if (surface == EGL_NO_SURFACE) {
      usleep(100000);
      continue;
    }
    eglQuerySurface(display, surface, EGL_WIDTH, &w);
    eglQuerySurface(display, surface, EGL_HEIGHT, &h);
    if (portNow() - hzAt > 2) hz = refreshRate(), hzAt = portNow();  // the screen may change its beat at any time
    app.size(w, h, hz);
    if (lost.exchange(false)) {
      closeAudio();
      openAudio();
    }
    app.picture();
    if (front.quit) finish();
    if (game.mode != mode || front.page != page || portNow() - toldAt > 10) {  // a word in the log now and then
      mode = game.mode;
      page = front.page;
      toldAt = portNow();
      LOG("mode %d page %d fps %.1f at %.1f %.1f %.1f, 3D %d x %d", mode, page, app.fps, hero.p.x, hero.p.y, hero.p.z, R.W, R.H);
    }
  }
  return nullptr;
}

// ---- the system's thread ---------------------------------------------------------
static int input(int, int, void *data) {
  AInputQueue *q = (AInputQueue *)data;
  AInputEvent *e = nullptr;
  while (AInputQueue_getEvent(q, &e) >= 0) {
    if (AInputQueue_preDispatchEvent(q, e)) continue;
    int used = 0;
    if (AInputEvent_getType(e) == AINPUT_EVENT_TYPE_KEY) {
      if (AKeyEvent_getKeyCode(e) == AKEYCODE_BACK) {
        if (AKeyEvent_getAction(e) == AKEY_EVENT_ACTION_UP && !(AKeyEvent_getFlags(e) & AKEY_EVENT_FLAG_CANCELED)) post(Msg::BACK);
        used = 1;
      }
    } else if (AInputEvent_getType(e) == AINPUT_EVENT_TYPE_MOTION && (AInputEvent_getSource(e) & AINPUT_SOURCE_CLASS_POINTER)) {
      const int a = AMotionEvent_getAction(e), what = a & AMOTION_EVENT_ACTION_MASK;
      const size_t i = (size_t)((a & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
      const auto finger = [e](Msg::Kind kind, size_t n) { post(kind, AMotionEvent_getPointerId(e, n), AMotionEvent_getX(e, n), AMotionEvent_getY(e, n)); };
      if (what == AMOTION_EVENT_ACTION_DOWN || what == AMOTION_EVENT_ACTION_POINTER_DOWN)
        finger(Msg::TOUCH_DOWN, i);
      else if (what == AMOTION_EVENT_ACTION_UP || what == AMOTION_EVENT_ACTION_POINTER_UP)
        finger(Msg::TOUCH_UP, i);
      else if (what == AMOTION_EVENT_ACTION_MOVE)
        for (size_t n = 0; n < AMotionEvent_getPointerCount(e); n++) finger(Msg::TOUCH_MOVE, n);
      else if (what == AMOTION_EVENT_ACTION_CANCEL)
        post(Msg::TOUCH_CANCEL);
      used = 1;
    }
    AInputQueue_finishEvent(q, e, used);
  }
  return 1;
}

// (the lines in the log tell, when something goes wrong, what the system did)
static void onResume(ANativeActivity *) {
  LOG("resume");
  post(Msg::RESUME);
}
static void onPause(ANativeActivity *) {
  LOG("pause");
  postAndWait(Msg::PAUSE, 2000);
}
static void onFocus(ANativeActivity *, int focused) {
  LOG("focus %d", focused);
  if (!focused) post(Msg::BLUR);
}
static void onWindow(ANativeActivity *, ANativeWindow *w) {
  LOG("window made");
  ANativeWindow_acquire(w);
  post(Msg::WINDOW, 0, 0, 0, w);
}
static void onNoWindow(ANativeActivity *, ANativeWindow *) {
  LOG("window gone");
  postAndWait(Msg::NO_WINDOW, 2000);
}
static void onResized(ANativeActivity *, ANativeWindow *) { post(Msg::RESIZED); }
static void onInput(ANativeActivity *, AInputQueue *q) { AInputQueue_attachLooper(q, ALooper_forThread(), 1, input, q); }
static void onNoInput(ANativeActivity *, AInputQueue *q) { AInputQueue_detachLooper(q); }
static void onDestroy(ANativeActivity *a) {
  JNIEnv *e = a->env;
  jclass c = e->GetObjectClass(a->clazz);
  const bool closing = e->CallBooleanMethod(a->clazz, e->GetMethodID(c, "isFinishing", "()Z"));
  e->DeleteLocalRef(c);
  LOG(closing ? "destroy" : "destroy; another will be made");
  if (closing) {
    postAndWait(Msg::QUIT, 3000);
    _exit(0);  // the game's state is made to be built once a process; the next start gets a new one
  }
  std::lock_guard<std::mutex> g(lock);
  activity = nullptr;
  e->DeleteGlobalRef(instance);
  instance = nullptr;
}

}  // namespace host

// ---- what the game and port/app.h ask for -------------------------------------
static double portNow() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec * 1e-9;
}
static void portSwap() {
  if (host::surface == EGL_NO_SURFACE) return;
  if (!eglSwapBuffers(host::display, host::surface)) {
    const EGLint e = eglGetError();
    LOG("swap failed: 0x%x", e);
    if (e == EGL_CONTEXT_LOST) portFail("The graphics context was lost. Please start the game again.");
    host::surfaceDown();  // made again at the next picture
  }
}
static void portPump() {  // between the stages of loading
  host::pump(false);
  if (host::window && host::surface == EGL_NO_SURFACE) host::surfaceUp();
}
bool portFile(const char *name, std::vector<uint8_t> &out) {
  AAsset *a = AAssetManager_open(host::assets, name, AASSET_MODE_BUFFER);
  if (!a) return false;
  out.resize((size_t)AAsset_getLength(a));
  const bool ok = AAsset_read(a, out.data(), out.size()) == (int)out.size();
  AAsset_close(a);
  return ok;
}
bool portAudioStart(void (*fill)(void *, float *, float *, int), void *self) {
  host::mix = fill;
  host::mixer = self;
  return host::openAudio();
}
void portAudioStop() { host::closeAudio(); }
[[noreturn]] void portFail(const std::string &why) {
  __android_log_print(ANDROID_LOG_ERROR, "gridlock", "%s", why.c_str());
  if (host::env && pthread_equal(pthread_self(), host::gameThread)) {
    host::failure = why;
    host::showFailure();
    host::loading = host::started = false;  // nothing more is played; the dialog's button ends the program
    for (;;) host::pump(true);
  }
  _exit(1);
}

extern "C" JNIEXPORT void ANativeActivity_onCreate(ANativeActivity *a, void *, size_t) {
  LOG("create");
  {
    std::lock_guard<std::mutex> g(host::lock);
    host::activity = a;
    host::instance = a->env->NewGlobalRef(a->clazz);
  }
  ANativeActivityCallbacks *c = a->callbacks;
  c->onResume = host::onResume;
  c->onPause = host::onPause;
  c->onWindowFocusChanged = host::onFocus;
  c->onNativeWindowCreated = host::onWindow;
  c->onNativeWindowDestroyed = host::onNoWindow;
  c->onNativeWindowResized = host::onResized;
  c->onNativeWindowRedrawNeeded = host::onResized;
  c->onInputQueueCreated = host::onInput;
  c->onInputQueueDestroyed = host::onNoInput;
  c->onDestroy = host::onDestroy;
  static bool running = false;  // the game thread, from the first activity on
  if (running) {
    host::post(host::Msg::ATTACH);
    return;
  }
  running = true;
  host::vm = a->vm;
  host::dir = a->internalDataPath;
  host::here = host::dir.substr(0, host::dir.find_last_of('/')) + "/no_backup";  // what Context.getNoBackupFilesDir() returns
  JNIEnv *e = a->env;
  const jobject application = e->CallObjectMethod(a->clazz, e->GetMethodID(e->GetObjectClass(a->clazz), "getApplication", "()Landroid/app/Application;"));
  const jobject manager = e->CallObjectMethod(application, e->GetMethodID(e->GetObjectClass(application), "getAssets", "()Landroid/content/res/AssetManager;"));
  host::assets = AAssetManager_fromJava(e, e->NewGlobalRef(manager));
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 8u << 20);  // as on the Mac, whose main thread this code was written for
  pthread_create(&host::gameThread, &attr, host::run, nullptr);
  pthread_attr_destroy(&attr);
}
