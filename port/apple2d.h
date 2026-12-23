// The part of Core Graphics and Core Text that the game paints with, for systems that do not have them: an anti-aliased software rasterizer
// over gray or premultiplied RGBA bitmaps, and lettering from TrueType files (stb_truetype). Same names, same conventions: user space has
// y up, the first row of a bitmap in memory is the top of the picture, colours are not managed. Only what the game calls is here.
//
// The platform provides portFile(), which returns the bytes of a bundled file.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

bool portFile(const char *name, std::vector<uint8_t> &out);

// ---- geometry ---------------------------------------------------------------
typedef double CGFloat;
struct CGPoint {
  CGFloat x, y;
};
struct CGSize {
  CGFloat width, height;
};
struct CGRect {
  CGPoint origin;
  CGSize size;
};
static inline CGRect CGRectMake(CGFloat x, CGFloat y, CGFloat w, CGFloat h) { return {{x, y}, {w, h}}; }
struct CGAffineTransform {
  CGFloat a, b, c, d, tx, ty;
};  // x' = a x + c y + tx, y' = b x + d y + ty
static const CGAffineTransform CGAffineTransformIdentity = {1, 0, 0, 1, 0, 0};

// ---- Core Foundation, as far as lettering needs it ----------------------------
struct PortCF {
  virtual ~PortCF() {}
};
typedef const void *CFTypeRef;
struct PortString : PortCF {
  std::string s;
  explicit PortString(const char *c) : s(c) {}
};
typedef const PortString *CFStringRef;
typedef const void *CFAllocatorRef;
enum { kCFStringEncodingUTF8 = 0x08000100 };
static inline CFStringRef CFStringCreateWithCString(CFAllocatorRef, const char *s, int) { return new PortString(s); }
static inline void CFRelease(CFTypeRef p) { delete static_cast<const PortCF *>(p); }
struct CFDictionaryKeyCallBacks {
  int unused;
};
struct CFDictionaryValueCallBacks {
  int unused;
};
static const CFDictionaryKeyCallBacks kCFTypeDictionaryKeyCallBacks = {0};
static const CFDictionaryValueCallBacks kCFTypeDictionaryValueCallBacks = {0};

// ---- fonts --------------------------------------------------------------------
// The game asks for the typefaces of macOS; each is stood in for by a free one of the same kind, brought to about the same cap height and width.
struct PortFace {
  std::vector<uint8_t> data;
  stbtt_fontinfo info{};
  float perEm = 0, cap = 0, size = 1, wide = 1;  // font units to ems; cap height in ems; corrections
};
struct PortFont : PortCF {
  const PortFace *face = nullptr;
  float size = 0;  // of an em, in user units
};
typedef const PortFont *CTFontRef;

static const PortFace *portFace(const std::string &name) {
  struct Row {
    const char *apple, *file;
    float size, wide;
  };
  static const Row rows[] = {
      {"HelveticaNeue-CondensedBlack", "roboto-condensed-900.ttf", 1.f, 1.f}, {"HelveticaNeue-CondensedBold", "roboto-condensed-700.ttf", 1.f, .98f},
      {"Helvetica-Bold", "arimo-700.ttf", 1.04f, .97f},                       {"MarkerFelt-Wide", "permanent-marker-400.ttf", .95f, 1.f},
      {"Impact", "anton-400.ttf", .92f, 1.18f},                               {"Futura-CondensedExtraBold", "jost-800.ttf", 1.08f, .70f},
      {"Copperplate-Bold", "cinzel-700.ttf", 1.f, 1.f},                       {"BrushScriptMT", "yellowtail-400.ttf", .95f, .90f},
      {"Rockwell-Bold", "rokkitt-700.ttf", 1.18f, .92f},                      {"Chalkduster", "fredericka-the-great-400.ttf", .97f, 1.f},
      {"Menlo-Bold", "dejavu-mono-700.ttf", 1.f, 1.f},                        {"DINCondensed-Bold", "barlow-condensed-700.ttf", 1.f, 1.f}};
  static std::mutex lock;
  static std::map<std::string, std::unique_ptr<PortFace>> made;
  std::lock_guard<std::mutex> hold(lock);
  auto &slot = made[name];
  if (slot) return slot.get();
  const Row *row = &rows[0];
  for (auto &r : rows)
    if (name == r.apple) row = &r;
  auto f = std::unique_ptr<PortFace>(new PortFace);
  if (!portFile((std::string("fonts/") + row->file).c_str(), f->data) || !stbtt_InitFont(&f->info, f->data.data(), 0)) {
    fprintf(stderr, "font file missing or broken: %s\n", row->file);
    abort();
  }
  f->perEm = stbtt_ScaleForMappingEmToPixels(&f->info, 1.f);
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  stbtt_GetCodepointBox(&f->info, 'H', &x0, &y0, &x1, &y1);
  f->cap = (float)y1 * f->perEm;
  f->size = row->size;
  f->wide = row->wide;
  slot = std::move(f);
  return slot.get();
}
static inline CTFontRef CTFontCreateWithName(CFStringRef name, CGFloat size, const CGAffineTransform *) {
  PortFont *f = new PortFont;
  f->face = portFace(name->s);
  f->size = (float)size * f->face->size;
  return f;
}
static inline CGFloat CTFontGetCapHeight(CTFontRef f) { return f->face->cap * f->size; }

typedef uint16_t UniChar;
typedef uint16_t CGGlyph;
enum { kCTFontOrientationHorizontal = 1 };
static inline bool CTFontGetGlyphsForCharacters(CTFontRef f, const UniChar *c, CGGlyph *g, long n) {
  for (long i = 0; i < n; i++) g[i] = (CGGlyph)stbtt_FindGlyphIndex(&f->face->info, c[i]);
  return true;
}
static inline double CTFontGetBoundingRectsForGlyphs(CTFontRef f, int, const CGGlyph *g, CGRect *out, long n) {
  const float ky = f->face->perEm * f->size, kx = ky * f->face->wide;
  for (long i = 0; i < n; i++) {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (!stbtt_GetGlyphBox(&f->face->info, g[i], &x0, &y0, &x1, &y1)) x0 = y0 = x1 = y1 = 0;
    out[i] = CGRectMake(x0 * kx, y0 * ky, (x1 - x0) * kx, (y1 - y0) * ky);
  }
  return 0;
}
static inline double CTFontGetAdvancesForGlyphs(CTFontRef f, int, const CGGlyph *g, CGSize *out, long n) {
  double sum = 0;
  for (long i = 0; i < n; i++) {
    int adv = 0, lsb = 0;
    stbtt_GetGlyphHMetrics(&f->face->info, g[i], &adv, &lsb);
    double w = adv * f->face->perEm * f->size * f->face->wide;
    if (out) out[i] = {w, 0};
    sum += w;
  }
  return sum;
}

// ---- lines of text ------------------------------------------------------------
static const PortString portFontKey("NSFont"), portColourKey("CTForegroundColorFromContext");
static const CFStringRef kCTFontAttributeName = &portFontKey, kCTForegroundColorFromContextAttributeName = &portColourKey;
static const int portTrue = 1;
static const CFTypeRef kCFBooleanTrue = &portTrue;
struct PortDictionary : PortCF {
  PortFont font;
};
typedef const PortDictionary *CFDictionaryRef;
static inline CFDictionaryRef CFDictionaryCreate(CFAllocatorRef, const void **keys, const void **values, long n, const CFDictionaryKeyCallBacks *,
                                                 const CFDictionaryValueCallBacks *) {
  PortDictionary *d = new PortDictionary;
  for (long i = 0; i < n; i++)
    if (keys[i] == kCTFontAttributeName) {
      CTFontRef f = static_cast<CTFontRef>(values[i]);
      d->font.face = f->face;
      d->font.size = f->size;
    }
  return d;
}
struct PortAttributed : PortCF {
  std::string s;
  PortFont font;
};
typedef const PortAttributed *CFAttributedStringRef;
static inline CFAttributedStringRef CFAttributedStringCreate(CFAllocatorRef, CFStringRef s, CFDictionaryRef d) {
  PortAttributed *a = new PortAttributed;
  a->s = s->s;
  a->font.face = d->font.face;
  a->font.size = d->font.size;
  return a;
}
struct PortLine : PortCF {
  std::vector<int> glyph;
  std::vector<float> at;  // pen position of each glyph
  float width = 0;
  PortFont font;
};
typedef const PortLine *CTLineRef;
static inline CTLineRef CTLineCreateWithAttributedString(CFAttributedStringRef a) {
  PortLine *l = new PortLine;
  l->font.face = a->font.face;
  l->font.size = a->font.size;
  const PortFace &f = *a->font.face;
  const float k = f.perEm * a->font.size * f.wide;
  float x = 0;
  int last = -1;
  for (size_t i = 0; i < a->s.size();) {
    uint32_t c = (uint8_t)a->s[i++];  // UTF-8
    int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    if (more) c &= 0x3f >> more;
    for (; more && i < a->s.size(); more--) c = c << 6 | ((uint8_t)a->s[i++] & 0x3f);
    const int g = stbtt_FindGlyphIndex(&f.info, (int)c);
    if (last >= 0) x += stbtt_GetGlyphKernAdvance(&f.info, last, g) * k;
    int adv = 0, lsb = 0;
    stbtt_GetGlyphHMetrics(&f.info, g, &adv, &lsb);
    l->glyph.push_back(g);
    l->at.push_back(x);
    x += adv * k;
    last = g;
  }
  l->width = x;
  return l;
}
static inline double CTLineGetTypographicBounds(CTLineRef l, CGFloat *, CGFloat *, CGFloat *) { return l->width; }

// ---- the bitmap context ---------------------------------------------------------
struct PortColorSpace {
  int channels;
};
typedef const PortColorSpace *CGColorSpaceRef;
static inline CGColorSpaceRef CGColorSpaceCreateDeviceRGB() {
  static const PortColorSpace rgb{3};
  return &rgb;
}
static inline CGColorSpaceRef CGColorSpaceCreateDeviceGray() {
  static const PortColorSpace gray{1};
  return &gray;
}
static inline void CGColorSpaceRelease(CGColorSpaceRef) {}
enum { kCGImageAlphaNone = 0, kCGImageAlphaPremultipliedLast = 1 };
enum CGLineCap { kCGLineCapButt, kCGLineCapRound, kCGLineCapSquare };
enum CGLineJoin { kCGLineJoinMiter, kCGLineJoinRound, kCGLineJoinBevel };
enum CGTextDrawingMode { kCGTextFill, kCGTextStroke, kCGTextFillStroke };
enum CGBlendMode { kCGBlendModeNormal = 0, kCGBlendModeClear = 16 };

struct PortContext {
  struct P {
    float x, y;
  };
  typedef std::vector<P> Contour;
  struct State {
    CGAffineTransform m = CGAffineTransformIdentity;
    float fill[4] = {0, 0, 0, 1}, stroke[4] = {0, 0, 0, 1};
    float line = 1;
    bool clear = false;
    float cx0, cy0, cx1, cy1;  // clip, in pixels, y down
    int mode = kCGTextFill;
    float tx = 0, ty = 0;
  };
  uint8_t *px = nullptr;
  int w = 0, h = 0, stride = 0, n = 4;  // n: bytes per pixel
  State s;
  std::vector<State> saved;
  std::vector<Contour> path;  // in user space
  std::vector<bool> closed;

  P dev(double x, double y) const {  // user space to pixels, y down
    return {(float)(s.m.a * x + s.m.c * y + s.m.tx), (float)(h - (s.m.b * x + s.m.d * y + s.m.ty))};
  }
  float scale() const { return (float)std::sqrt(std::fabs(s.m.a * s.m.d - s.m.b * s.m.c)); }

  // ---- putting colour down ----
  static int div255(int v) { return (v + 1 + (v >> 8)) >> 8; }
  void blend(uint8_t *p, const float *col, float cov) const {
    if (s.clear) {
      const int k = 255 - (int)(cov * 255 + .5f);
      for (int i = 0; i < n; i++) p[i] = (uint8_t)div255(p[i] * k);
      return;
    }
    const float a = col[3] * cov;
    const int sa = (int)(a * 255 + .5f);
    if (sa <= 0) return;
    if (n == 1) {
      const float g = col[0] * .299f + col[1] * .587f + col[2] * .114f;
      p[0] = (uint8_t)std::min(255, (int)(g * a * 255 + .5f) + div255(p[0] * (255 - sa)));
      return;
    }
    for (int i = 0; i < 3; i++) p[i] = (uint8_t)std::min(255, (int)(col[i] * a * 255 + .5f) + div255(p[i] * (255 - sa)));
    p[3] = (uint8_t)std::min(255, sa + div255(p[3] * (255 - sa)));
  }
  // cov[x] for x0 <= x < x1 of row y; the clip is applied here.
  void row(int y, int x0, int x1, const float *cov, const float *col) const {
    const float ky = std::min(1.f, std::min((float)y + 1, s.cy1) - std::max((float)y, s.cy0));
    if (ky <= 0) return;
    uint8_t *line = px + (size_t)y * stride;
    for (int x = x0; x < x1; x++) {
      float c = cov[x - x0];
      if (c <= 0) continue;
      const float kx = std::min(1.f, std::min((float)x + 1, s.cx1) - std::max((float)x, s.cx0));
      if (kx <= 0) continue;
      blend(line + (size_t)x * n, col, std::min(1.f, c) * kx * ky);
    }
  }
  bool box(float ax, float ay, float bx, float by, int &x0, int &y0, int &x1, int &y1) const {  // pixels to visit
    x0 = std::max(0, (int)std::floor(std::max(ax, s.cx0)));
    y0 = std::max(0, (int)std::floor(std::max(ay, s.cy0)));
    x1 = std::min(w, (int)std::ceil(std::min(bx, s.cx1)));
    y1 = std::min(h, (int)std::ceil(std::min(by, s.cy1)));
    return x1 > x0 && y1 > y0;
  }

  // An upright rectangle in pixels: the case of nearly all backgrounds and bars.
  void rect(float ax, float ay, float bx, float by, const float *col) const {
    if (ax > bx) std::swap(ax, bx);
    if (ay > by) std::swap(ay, by);
    ax = std::max(ax, s.cx0), ay = std::max(ay, s.cy0), bx = std::min(bx, s.cx1), by = std::min(by, s.cy1);
    if (bx <= ax || by <= ay) return;
    const int x0 = std::max(0, (int)std::floor(ax)), y0 = std::max(0, (int)std::floor(ay)), x1 = std::min(w, (int)std::ceil(bx)),
              y1 = std::min(h, (int)std::ceil(by));
    if (x1 <= x0 || y1 <= y0) return;
    uint8_t solid[4];
    const bool plain = !s.clear && col[3] >= .999f;
    if (plain) {
      if (n == 1)
        solid[0] = (uint8_t)(std::min(1.f, col[0] * .299f + col[1] * .587f + col[2] * .114f) * 255 + .5f);
      else {
        for (int i = 0; i < 3; i++) solid[i] = (uint8_t)(std::min(1.f, col[i]) * 255 + .5f);
        solid[3] = 255;
      }
    }
    for (int y = y0; y < y1; y++) {
      const float ky = std::min((float)y + 1, by) - std::max((float)y, ay);
      uint8_t *p = px + (size_t)y * stride + (size_t)x0 * n;
      for (int x = x0; x < x1; x++, p += n) {
        const float c = ky * (std::min((float)x + 1, bx) - std::max((float)x, ax));
        if (plain && c >= .999f)
          memcpy(p, solid, n);
        else if (c > 0)
          blend(p, col, std::min(1.f, c));
      }
    }
  }

  // ---- areas: the signed area of every edge is added up row by row (non-zero winding), exact coverage without supersampling ----
  static void span(float *r, int wide, float xa, float xb, float d) {
    if (xa > xb) std::swap(xa, xb);
    if (xb <= 0) {
      r[0] += d;
      return;
    }
    if (xa >= wide) return;
    if (xa < 0) {
      const float t = -xa / (xb - xa);
      r[0] += d * t;
      d *= 1 - t;
      xa = 0;
    }
    if (xb > wide) {
      d *= 1 - (xb - wide) / (xb - xa);
      xb = (float)wide;
    }
    const int i0 = (int)xa, i1 = (int)std::ceil(xb);
    if (i1 <= i0 + 1) {
      const float m = .5f * (xa + xb) - i0;
      r[i0] += d * (1 - m);
      r[i0 + 1] += d * m;
      return;
    }
    const float k = 1 / (xb - xa), f0 = xa - i0, a0 = .5f * k * (1 - f0) * (1 - f0), f1 = xb - i1 + 1, am = .5f * k * f1 * f1;
    r[i0] += d * a0;
    if (i1 == i0 + 2)
      r[i0 + 1] += d * (1 - a0 - am);
    else {
      const float a1 = k * (1.5f - f0);
      r[i0 + 1] += d * (a1 - a0);
      for (int i = i0 + 2; i < i1 - 1; i++) r[i] += d * k;
      r[i1 - 1] += d * (1 - (a1 + (i1 - i0 - 3) * k) - am);
    }
    r[i1] += d * am;
  }
  void area(const std::vector<Contour> &cs, const float *col) const {  // contours in pixels
    float ax = 1e30f, ay = 1e30f, bx = -1e30f, by = -1e30f;
    for (auto &c : cs)
      for (auto &p : c) ax = std::min(ax, p.x), ay = std::min(ay, p.y), bx = std::max(bx, p.x), by = std::max(by, p.y);
    int x0, y0, x1, y1;
    if (!(bx > ax && by > ay) || !box(ax, ay, bx, by, x0, y0, x1, y1)) return;
    const int W = x1 - x0, H = y1 - y0, S = W + 2;
    static thread_local std::vector<float> acc, cov;
    acc.assign((size_t)S * H, 0.f);
    cov.resize(W);
    for (auto &c : cs)
      for (size_t i = 0, m = c.size(); i < m; i++) {
        float ex = c[i].x - x0, ey = c[i].y - y0, fx = c[(i + 1) % m].x - x0, fy = c[(i + 1) % m].y - y0, dir = 1;
        if (ey == fy) continue;
        if (ey > fy) std::swap(ex, fx), std::swap(ey, fy), dir = -1;
        const float slope = (fx - ex) / (fy - ey);
        if (ey < 0) ex -= ey * slope, ey = 0;
        if (fy > H) fy = (float)H;
        for (int y = (int)ey; y < H && y < fy; y++) {
          const float a = std::max(ey, (float)y), b = std::min(fy, (float)y + 1);
          if (b > a) span(&acc[(size_t)y * S], W, ex + (a - ey) * slope, ex + (b - ey) * slope, (b - a) * dir);
        }
      }
    for (int y = 0; y < H; y++) {
      float sum = 0;
      for (int x = 0; x < W; x++) {
        sum += acc[(size_t)y * S + x];
        const float v = std::fabs(sum);
        cov[x] = v < 1e-4f ? 0 : v;
      }
      row(y0 + y, x0, x1, cov.data(), col);
    }
  }

  // ---- lines: coverage from the distance to the nearest segment, which gives round ends and joins without seams ----
  void pen(const std::vector<Contour> &cs, const std::vector<bool> &shut, float half, const float *col) const {  // in pixels
    float ax = 1e30f, ay = 1e30f, bx = -1e30f, by = -1e30f;
    for (auto &c : cs)
      for (auto &p : c) ax = std::min(ax, p.x), ay = std::min(ay, p.y), bx = std::max(bx, p.x), by = std::max(by, p.y);
    const float grow = half + 1;
    int x0, y0, x1, y1;
    if (ax > bx || !box(ax - grow, ay - grow, bx + grow, by + grow, x0, y0, x1, y1)) return;
    const int W = x1 - x0, H = y1 - y0;
    static thread_local std::vector<float> cov;
    cov.assign((size_t)W * H, 0.f);
    const float most = std::min(1.f, 2 * half);
    for (size_t q = 0; q < cs.size(); q++) {
      const Contour &c = cs[q];
      const size_t m = c.size(), segs = m < 2 ? m : shut[q] ? m : m - 1;
      for (size_t i = 0; i < segs; i++) {
        const P a = c[i], b = c[(i + 1) % m];
        const float dx = b.x - a.x, dy = b.y - a.y, L = dx * dx + dy * dy, inv = L > 1e-8f ? 1 / L : 0;
        const int u0 = std::max(x0, (int)std::floor(std::min(a.x, b.x) - grow)), u1 = std::min(x1, (int)std::ceil(std::max(a.x, b.x) + grow));
        const int v0 = std::max(y0, (int)std::floor(std::min(a.y, b.y) - grow)), v1 = std::min(y1, (int)std::ceil(std::max(a.y, b.y) + grow));
        for (int y = v0; y < v1; y++)
          for (int x = u0; x < u1; x++) {
            float &k = cov[(size_t)(y - y0) * W + (x - x0)];
            if (k >= most) continue;
            const float px_ = x + .5f - a.x, py_ = y + .5f - a.y, t = std::max(0.f, std::min(1.f, (px_ * dx + py_ * dy) * inv)), ex = px_ - dx * t,
                        ey = py_ - dy * t;
            const float d2 = ex * ex + ey * ey, lim = half + .5f;
            if (d2 < lim * lim) k = std::max(k, std::min(most, lim - std::sqrt(d2)));
          }
      }
    }
    for (int y = 0; y < H; y++) row(y0 + y, x0, x1, &cov[(size_t)y * W], col);
  }

  // ---- shapes ----
  Contour ellipse(double cx, double cy, double rx, double ry, bool back = false) const {
    const float r = (float)std::max(rx, ry) * std::max(1e-3f, scale());
    const int m = std::max(12, std::min(160, (int)(r * 1.1f) + 8));
    Contour c;
    c.reserve(m);
    for (int i = 0; i < m; i++) {
      const double a = 6.283185307179586 * (back ? m - i : i) / m;
      c.push_back(dev(cx + std::cos(a) * rx, cy + std::sin(a) * ry));
    }
    return c;
  }
  Contour quadrangle(double ax, double ay, double bx, double by, bool back = false) const {
    Contour c = {dev(ax, ay), dev(bx, ay), dev(bx, by), dev(ax, by)};
    if (back) std::reverse(c.begin(), c.end());
    return c;
  }
  void fillRect(const CGRect &r, const float *col) const {
    const double ax = r.origin.x, ay = r.origin.y, bx = ax + r.size.width, by = ay + r.size.height;
    if (s.m.b == 0 && s.m.c == 0) {
      const P a = dev(ax, ay), b = dev(bx, by);
      rect(a.x, a.y, b.x, b.y, col);
    } else
      area({quadrangle(ax, ay, bx, by)}, col);
  }
  // Adds a glyph's outline, flattened to what the size in pixels needs, with its origin at (ox, oy) in user space.
  void outline(const PortFont &f, int glyph, double ox, double oy, std::vector<Contour> &out) const {
    stbtt_vertex *v = nullptr;
    const int m = stbtt_GetGlyphShape(&f.face->info, glyph, &v);
    const float ky = f.face->perEm * f.size, kx = ky * f.face->wide;
    auto at = [&](float x, float y) { return dev(ox + x * kx, oy + y * ky); };
    P pen{0, 0};
    Contour *c = nullptr;
    for (int i = 0; i < m; i++) {
      const stbtt_vertex &q = v[i];
      const P to = at(q.x, q.y);
      if (q.type == STBTT_vmove) {
        out.emplace_back();
        c = &out.back();
        c->push_back(to);
      } else if (!c)
        continue;
      else if (q.type == STBTT_vline)
        c->push_back(to);
      else if (q.type == STBTT_vcurve) {
        const P k = at(q.cx, q.cy);
        const float dd = std::hypot(pen.x - 2 * k.x + to.x, pen.y - 2 * k.y + to.y);
        const int steps = std::max(1, std::min(24, (int)std::ceil(std::sqrt(dd / 1.2f))));
        for (int j = 1; j <= steps; j++) {
          const float t = (float)j / steps, u = 1 - t;
          c->push_back({u * u * pen.x + 2 * u * t * k.x + t * t * to.x, u * u * pen.y + 2 * u * t * k.y + t * t * to.y});
        }
      } else {
        const P k = at(q.cx, q.cy), l = at(q.cx1, q.cy1);
        const float dd = std::max(std::hypot(pen.x - 2 * k.x + l.x, pen.y - 2 * k.y + l.y), std::hypot(k.x - 2 * l.x + to.x, k.y - 2 * l.y + to.y));
        const int steps = std::max(1, std::min(32, (int)std::ceil(std::sqrt(dd * 3.75f))));
        for (int j = 1; j <= steps; j++) {
          const float t = (float)j / steps, u = 1 - t;
          c->push_back({u * u * u * pen.x + 3 * u * u * t * k.x + 3 * u * t * t * l.x + t * t * t * to.x,
                        u * u * u * pen.y + 3 * u * u * t * k.y + 3 * u * t * t * l.y + t * t * t * to.y});
        }
      }
      pen = to;
    }
    stbtt_FreeShape(&f.face->info, v);
  }
};
typedef PortContext *CGContextRef;

static inline CGContextRef CGBitmapContextCreate(void *data, size_t w, size_t h, size_t, size_t stride, CGColorSpaceRef cs, uint32_t) {
  PortContext *g = new PortContext;
  g->px = static_cast<uint8_t *>(data);
  g->w = (int)w;
  g->h = (int)h;
  g->stride = (int)stride;
  g->n = cs->channels == 1 ? 1 : 4;
  g->s.cx0 = g->s.cy0 = 0;
  g->s.cx1 = (float)w;
  g->s.cy1 = (float)h;
  return g;
}
static inline void CGContextRelease(CGContextRef g) { delete g; }

static inline void CGContextSaveGState(CGContextRef g) { g->saved.push_back(g->s); }
static inline void CGContextRestoreGState(CGContextRef g) {
  if (!g->saved.empty()) g->s = g->saved.back(), g->saved.pop_back();
}
static inline void CGContextTranslateCTM(CGContextRef g, CGFloat x, CGFloat y) {
  CGAffineTransform &m = g->s.m;
  m.tx += m.a * x + m.c * y;
  m.ty += m.b * x + m.d * y;
}
static inline void CGContextScaleCTM(CGContextRef g, CGFloat x, CGFloat y) {
  CGAffineTransform &m = g->s.m;
  m.a *= x, m.b *= x, m.c *= y, m.d *= y;
}
static inline void CGContextRotateCTM(CGContextRef g, CGFloat r) {
  CGAffineTransform &m = g->s.m;
  const CGAffineTransform o = m;
  const double c = std::cos(r), s = std::sin(r);
  m.a = o.a * c + o.c * s;
  m.b = o.b * c + o.d * s;
  m.c = -o.a * s + o.c * c;
  m.d = -o.b * s + o.d * c;
}
static inline void CGContextClipToRect(CGContextRef g, CGRect r) {  // the game clips upright rectangles only
  const PortContext::P a = g->dev(r.origin.x, r.origin.y), b = g->dev(r.origin.x + r.size.width, r.origin.y + r.size.height);
  g->s.cx0 = std::max(g->s.cx0, std::min(a.x, b.x));
  g->s.cy0 = std::max(g->s.cy0, std::min(a.y, b.y));
  g->s.cx1 = std::min(g->s.cx1, std::max(a.x, b.x));
  g->s.cy1 = std::min(g->s.cy1, std::max(a.y, b.y));
}
static inline void CGContextSetBlendMode(CGContextRef g, CGBlendMode m) { g->s.clear = m == kCGBlendModeClear; }
static inline void CGContextSetRGBFillColor(CGContextRef g, CGFloat r, CGFloat gr, CGFloat b, CGFloat a) {
  const float c[4] = {(float)r, (float)gr, (float)b, (float)a};
  memcpy(g->s.fill, c, sizeof c);
}
static inline void CGContextSetRGBStrokeColor(CGContextRef g, CGFloat r, CGFloat gr, CGFloat b, CGFloat a) {
  const float c[4] = {(float)r, (float)gr, (float)b, (float)a};
  memcpy(g->s.stroke, c, sizeof c);
}
static inline void CGContextSetGrayFillColor(CGContextRef g, CGFloat v, CGFloat a) { CGContextSetRGBFillColor(g, v, v, v, a); }
static inline void CGContextSetLineWidth(CGContextRef g, CGFloat w) { g->s.line = (float)w; }
static inline void CGContextSetLineCap(CGContextRef, CGLineCap) {}     // open lines always end round
static inline void CGContextSetLineJoin(CGContextRef, CGLineJoin) {}   // and turn round; rectangles are drawn mitred below

static inline void CGContextFillRect(CGContextRef g, CGRect r) { g->fillRect(r, g->s.fill); }
static inline void CGContextClearRect(CGContextRef g, CGRect r) {
  const bool was = g->s.clear;
  g->s.clear = true;
  g->fillRect(r, g->s.fill);
  g->s.clear = was;
}
static inline void CGContextStrokeRect(CGContextRef g, CGRect r) {
  const double h = g->s.line * .5, ax = r.origin.x, ay = r.origin.y, bx = ax + r.size.width, by = ay + r.size.height;
  std::vector<PortContext::Contour> c{g->quadrangle(ax - h, ay - h, bx + h, by + h)};
  if (bx - ax > 2 * h && by - ay > 2 * h) c.push_back(g->quadrangle(ax + h, ay + h, bx - h, by - h, true));
  g->area(c, g->s.stroke);
}
static inline void CGContextFillEllipseInRect(CGContextRef g, CGRect r) {
  const double rx = r.size.width * .5, ry = r.size.height * .5;
  g->area({g->ellipse(r.origin.x + rx, r.origin.y + ry, rx, ry)}, g->s.fill);
}
static inline void CGContextStrokeEllipseInRect(CGContextRef g, CGRect r) {
  const double rx = r.size.width * .5, ry = r.size.height * .5, h = g->s.line * .5, cx = r.origin.x + rx, cy = r.origin.y + ry;
  std::vector<PortContext::Contour> c{g->ellipse(cx, cy, rx + h, ry + h)};
  if (rx > h && ry > h) c.push_back(g->ellipse(cx, cy, rx - h, ry - h, true));
  g->area(c, g->s.stroke);
}
static inline void CGContextMoveToPoint(CGContextRef g, CGFloat x, CGFloat y) {
  g->path.push_back({{(float)x, (float)y}});
  g->closed.push_back(false);
}
static inline void CGContextAddLineToPoint(CGContextRef g, CGFloat x, CGFloat y) {
  if (g->path.empty()) CGContextMoveToPoint(g, x, y);
  else g->path.back().push_back({(float)x, (float)y});
}
static inline void CGContextAddQuadCurveToPoint(CGContextRef g, CGFloat cx, CGFloat cy, CGFloat x, CGFloat y) {
  if (g->path.empty()) return;
  const PortContext::P a = g->path.back().back();
  for (int i = 1; i <= 12; i++) {
    const float t = i / 12.f, u = 1 - t;
    g->path.back().push_back({(float)(u * u * a.x + 2 * u * t * cx + t * t * x), (float)(u * u * a.y + 2 * u * t * cy + t * t * y)});
  }
}
static inline void CGContextClosePath(CGContextRef g) {
  if (!g->closed.empty()) g->closed.back() = true;
}
static inline void portPath(CGContextRef g, std::vector<PortContext::Contour> &out) {
  out = g->path;
  for (auto &c : out)
    for (auto &p : c) p = g->dev(p.x, p.y);
}
static inline void CGContextFillPath(CGContextRef g) {
  std::vector<PortContext::Contour> c;
  portPath(g, c);
  g->area(c, g->s.fill);
  g->path.clear();
  g->closed.clear();
}
static inline void CGContextStrokePath(CGContextRef g) {
  std::vector<PortContext::Contour> c;
  portPath(g, c);
  g->pen(c, g->closed, g->s.line * .5f * g->scale(), g->s.stroke);
  g->path.clear();
  g->closed.clear();
}

static inline void CGContextSetTextMatrix(CGContextRef, CGAffineTransform) {}  // the game only ever sets the identity
static inline void CGContextSetTextDrawingMode(CGContextRef g, CGTextDrawingMode m) { g->s.mode = m; }
static inline void CGContextSetTextPosition(CGContextRef g, CGFloat x, CGFloat y) {
  g->s.tx = (float)x;
  g->s.ty = (float)y;
}
static inline void CTLineDraw(CTLineRef l, CGContextRef g) {
  std::vector<PortContext::Contour> c;
  for (size_t i = 0; i < l->glyph.size(); i++) g->outline(l->font, l->glyph[i], g->s.tx + l->at[i], g->s.ty, c);
  if (g->s.mode != kCGTextStroke) g->area(c, g->s.fill);
  if (g->s.mode != kCGTextFill) g->pen(c, std::vector<bool>(c.size(), true), g->s.line * .5f * g->scale(), g->s.stroke);
}
static inline void CTFontDrawGlyphs(CTFontRef f, const CGGlyph *glyphs, const CGPoint *at, size_t n, CGContextRef g) {
  std::vector<PortContext::Contour> c;
  for (size_t i = 0; i < n; i++) g->outline(*f, glyphs[i], at[i].x, at[i].y, c);
  g->area(c, g->s.fill);
}
