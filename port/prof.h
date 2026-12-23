// Where the time of a picture goes. The game marks the start of each stage (STAGE in gridlock.cpp) and the port adds the time up: the test harness to
// measure, the phone for the readout under "show frame rate".
#pragma once
#include <time.h>

#define PORT_STAGES(X)                                                                                                               \
  X(SIM, "world") X(STREAM, "streaming") X(SCENERY, "scenery") X(MESH, "people, cars") X(PREP, "culling") X(SHADOW, "shadows") \
  X(MIRROR, "mirror") X(SCENE, "scene") X(SSR, "reflections") X(AIR, "air light") X(METER, "exposure") X(AO, "ambient occlusion")     \
  X(BLOOM, "bloom") X(POST, "grade") X(UI, "display") X(SWAP, "waiting")

enum PortStage {
#define X(n, s) PS_##n,
  PORT_STAGES(X)
#undef X
  PS_N
};
static const char *const PORT_STAGE_NAME[PS_N] = {
#define X(n, s) s,
    PORT_STAGES(X)
#undef X
};

struct PortProf {
  bool finish = false;  // the harness: the chip finishes at every mark, so that its work counts to the stage that asked for it
  int now = -1;
  double t = 0, c = 0, wall[PS_N] = {}, cpu[PS_N] = {};
  long calls[PS_N] = {}, tris[PS_N] = {};  // counted by the harness
  static double clock(clockid_t id) {
    timespec t;
    clock_gettime(id, &t);
    return (double)t.tv_sec + t.tv_nsec * 1e-9;
  }
  void mark(int stage) {
    if (finish) glFinish();
    const double w = clock(CLOCK_MONOTONIC), u = clock(CLOCK_THREAD_CPUTIME_ID);
    if (now >= 0) wall[now] += w - t, cpu[now] += u - c;
    now = stage;
    t = w;
    c = u;
  }
  void clear() {
    for (int i = 0; i < PS_N; i++) wall[i] = cpu[i] = 0, calls[i] = tris[i] = 0;
    now = -1;
  }
};
static PortProf portProf;
#define STAGE(s) portProf.mark(PS_##s)
