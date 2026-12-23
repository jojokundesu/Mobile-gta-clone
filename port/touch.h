// The touch controls. A finger on a button holds the key it stands for; the game cannot tell the difference. Which buttons there are follows
// from what the player is doing. Included after gridlock.cpp (port/app.h does that), everything is in the game's canvas units, 720 high.
#pragma once

namespace pad {
// the key codes of the Mac's keyboard, which is what mapKey() reads
enum {
  A = 0, S = 1, D = 2, F = 3, H = 4, G = 5, Z = 6, X = 7, C = 8, V = 9, B = 11, Q = 12, W = 13, E = 14, R = 15, T = 17,
  ONE = 18, O = 31, U = 32, I = 34, P = 35, RETURN = 36, L = 37, J = 38, K = 40, N = 45, M = 46, SPACE = 49, ESC = 53,
  SHIFT = SRC_SHIFT, NONE = -1, NEXT_WEAPON = -2
};
}

struct Touch {
  enum Where { NOTHING, MAP, FOOT, BOARD, BMX, MOTO, CAR, SWIM, TAPE };
  enum { HIDDEN = 1, PILL = 2, LOOKS = 4, SLIDES = 8, DIM = 16 };  // PILL: w, h; LOOKS: dragging on it turns the camera too; SLIDES: the finger may roll on to the next
  struct Button {
    const char *label;
    int code;
    float x, y, w, h;  // x, y: the middle; a round one has its radius in w
    int flags, icon;
  };
  struct Finger {
    enum Role { BUTTON, STICK, LOOK, MENU, PINCH, SPENT } role = SPENT;
    int id = 0, code = pad::NONE, flags = 0;
    float x0 = 0, y0 = 0, x = 0, y = 0;
    long born = 0;
    bool up = false;  // lifted before the game has seen it go down; it is let go after the next picture
  };
  std::vector<Button> buttons;
  std::vector<Finger> fingers;
  bool down[SRC_N] = {};
  Held held;
  long picture = 0;
  Where where = NOTHING;
  float sx = 0, sy = 0, pinch = 0;  // the middle of the stick; the distance of two fingers on the map
  static constexpr float REACH = 82;

  static Where whereNow() {
    if (game.mode == Game::TITLE || game.mode == Game::PAUSE) return front.page == Front::CHART ? MAP : NOTHING;
    if (game.mode == Game::REPLAY) return TAPE;
    static const Where w[] = {FOOT, BOARD, BMX, MOTO, CAR, SWIM, TAPE};
    return w[Hud::guide(hero.mode, hero.veh) % GU_N];
  }
  static bool airborne() {  // the moment for tricks
    if (hero.mode == PM_BOARD) return sk8.st == SK_AIR || sk8.charging;
    if (hero.mode != PM_BIKE || hero.veh < 0) return false;
    const Vehicle &c = cars.v[hero.veh];
    return gBikes[hero.veh].mode != BM_ROLL || (!(c.contact[0] || c.contact[1] || c.contact[2] || c.contact[3]) && len(c.v) > 3);
  }
  static bool menus() { return game.mode == Game::TITLE || game.mode == Game::PAUSE; }
  bool steering() const { return where == BMX || where == MOTO || where == CAR; }  // the stick only steers; pedals do the rest
  static bool offered(const char *key) {                                          // the game is asking for this key right now
    if (gDash.tipT <= 0 || gDash.tip.empty()) return false;
    const std::string &t = gDash.tip;
    return !t.compare(0, 2, std::string(key) + ":") || t.find("[" + std::string(key) + "]") != std::string::npos;
  }

  // ---- what there is to press ----
  void add(const char *label, int code, float x, float y, float r, int flags = 0, int icon = -1) { buttons.push_back({label, code, x, y, r, r, flags, icon}); }
  void pill(const char *label, int code, float x, float y, float w, float h, int flags = 0, int icon = -1) {
    buttons.push_back({label, code, x, y, w, h, flags | PILL, icon});
  }
  void layout() {
    const float Wd = ink.W, Ht = ink.H;
    buttons.clear();
    where = whereNow();
    if (where == NOTHING) return;
    if (where == MAP) {  // the map itself is dragged and pinched
      add("BACK", pad::ESC, Wd - 78, Ht - 108, 46);
      add("ME", pad::R, Wd - 184, Ht - 108, 42);
      add("-", pad::Q, Wd - 282, Ht - 108, 40);
      add("+", pad::E, Wd - 372, Ht - 108, 40);
      return;
    }
    auto at = [&](float dx, float dy) { return std::make_pair(Wd - dx, Ht - dy); };
    auto round = [&](const char *label, int code, float dx, float dy, float r, int flags = 0) {
      const auto p = at(dx, dy);
      add(label, code, p.first, p.second, r, flags);
    };
    if (where == TAPE) {
      pill("ANGLE", pad::Z, Wd - 254, Ht - Ht * .0425f, 124, 50);
      pill("BACK", pad::SPACE, Wd - 112, Ht - Ht * .0425f, 124, 50);
      return;
    }
    // along the top, left of the money
    add(nullptr, pad::P, Wd - 270, 44, 27);
    add("CAM", pad::C, Wd - 334, 44, 27);
    add(nullptr, pad::Z, Wd - 398, 44, 27, 0, IC_TAPE);
    // parts of the display that answer to a finger
    if (!(airborne() && where == BOARD)) add(nullptr, pad::M, 112, 112, 98, HIDDEN);
    if (hud.prompt.w > 0) pill(nullptr, pad::F, hud.prompt.x + hud.prompt.w * .5f, hud.prompt.y + hud.prompt.h * .5f, hud.prompt.w + 16, hud.prompt.h + 20, HIDDEN);
    if (hud.replayOffer.w > 0)
      pill(nullptr, pad::Z, hud.replayOffer.x + hud.replayOffer.w * .5f, hud.replayOffer.y + hud.replayOffer.h * .5f, hud.replayOffer.w + 16, hud.replayOffer.h + 20,
           HIDDEN);
    add(nullptr, pad::NEXT_WEAPON, Wd - 60, 56, 42, HIDDEN);
    if (hero.dead || hero.busted) return;
    if (offered("T")) pill("TRY AGAIN", pad::T, Wd * .5f, Ht - 215, 190, 56);
    if (missions.talking()) {
      round("NEXT", pad::RETURN, 110, 110, 62);
      return;
    }
    const bool air = airborne();
    switch (where) {
      case FOOT: {
        round("JUMP", pad::SPACE, 108, 108, 60);
        round(hero.weapon >= WP_PISTOL ? "FIRE" : "HIT", pad::J, 246, 84, 52, LOOKS);
        round("KICK", pad::K, 214, 212, 42);
        round("RUN", pad::SHIFT, 90, 250, 46);
        round("RIDE", pad::F, 372, 80, 44);
        round("BOARD", pad::G, 364, 182, 42);
        round("USE", pad::E, 330, 290, 40, offered("E") ? 0 : DIM);
        round("CROUCH", pad::X, 70, 354, 36);
        if (hero.weapon >= WP_PISTOL) round("AIM", pad::Q, 204, 318, 40, LOOKS);
        int owned = 0;
        for (int k = 0; k < WP_N; k++) owned += hero.has[k];
        if (owned > 1) round("WEAPON", pad::NEXT_WEAPON, 68, 448, 36);
        break;
      }
      case BOARD: {
        const int quiet = air ? 0 : DIM;
        round("OLLIE", pad::SPACE, 104, 104, 66);
        round("KICK", pad::J, 260, 90, 44, quiet);
        round("HEEL", pad::K, 244, 190, 43, quiet);
        round("SHOVE", pad::L, 182, 258, 43, quiet);
        round("360", pad::U, 86, 274, 43, quiet);
        round("HARD", pad::I, 362, 94, 40, quiet);
        round("IMPOSS", pad::O, 342, 198, 40, quiet);
        round("INDY", pad::N, 284, 288, 40, quiet);
        round("METHOD", pad::M, 196, 352, 40, quiet);
        round("MANUAL", pad::SHIFT, 88, 370, 44);
        round("GRAB", pad::E, 462, 84, 38);
        round("OFF", pad::G, 456, 172, 36);
        round("RIDE", pad::F, 450, 256, 36);
        round("RESET", pad::R, 446, 338, 34);
        break;
      }
      case BMX:
      case MOTO: {
        const bool bmx = where == BMX;
        round(bmx ? "PEDAL" : "GAS", pad::W, 108, 108, 68, SLIDES);
        round("BRAKE", pad::S, 262, 90, 54, SLIDES);
        round(bmx ? "HOP" : "SLIDE", pad::SPACE, 108, 262, 50, SLIDES);
        round(bmx ? "MANUAL" : "WHEELIE", pad::SHIFT, 232, 214, 44, SLIDES);
        round("OFF", pad::F, 388, 80, 38);
        round(bmx ? "BELL" : "HORN", pad::H, 388, 170, 34);
        if (!bmx) round("RADIO", pad::B, 474, 80, 34);
        if (air) {  // tricks, further out so that the pedals stay where they are
          static const char *BT[] = {"BARSPIN", "WHIP", "TABLE", "SUPER", "CANCAN", "NOHAND", "X-UP", "NOFOOT"},
                            *MT[] = {"CLICKER", "NAC-NAC", "WHIP", "SUPER", "CANCAN", "NOHAND", "CLIFF", "LAZY"};
          static const int code[] = {pad::J, pad::K, pad::L, pad::U, pad::I, pad::O, pad::N, pad::M};
          static const float at_[8][2] = {{360, 268}, {264, 318}, {168, 356}, {70, 372}, {456, 232}, {370, 362}, {276, 412}, {180, 450}};
          for (int i = 0; i < 8; i++) round((bmx ? BT : MT)[i], code[i], at_[i][0], at_[i][1], 42);
        }
        break;
      }
      case CAR:
        round("GAS", pad::W, 108, 108, 68, SLIDES);
        round("BRAKE", pad::S, 262, 90, 54, SLIDES);
        round("SLIDE", pad::SPACE, 122, 264, 48, SLIDES);
        round("EXIT", pad::F, 256, 224, 42);
        round("HORN", pad::H, 390, 80, 36);
        round("RADIO", pad::B, 390, 170, 36);
        round("REAR", pad::V, 390, 260, 34);
        round("RESET", pad::R, 478, 80, 34);
        if (offered("E")) round("USE", pad::E, 370, 350, 42);
        break;
      case SWIM:
        round("OUT", pad::SPACE, 108, 108, 60);
        round("FASTER", pad::SHIFT, 252, 90, 50);
        break;
      default: break;
    }
  }

  const Button *under(float x, float y) const {
    const Button *best = nullptr;
    float near = 1e9f;
    for (const auto &b : buttons) {
      float d;
      if (b.flags & PILL)
        d = fabsf(x - b.x) <= b.w * .5f && fabsf(y - b.y) <= b.h * .5f ? -1.f : 1e9f;
      else
        d = hypotf(x - b.x, y - b.y) - b.w * 1.14f;
      if (b.flags & HIDDEN) d = d <= 0 ? 0 : d;  // what is drawn wins over what is only there
      if (d <= 0 && d < near) {
        near = d;
        best = &b;
      }
    }
    return best;
  }

  // ---- from the fingers to the keys ----
  void apply() {
    bool want[SRC_N] = {};
    for (const auto &f : fingers) {
      if (f.role == Finger::BUTTON && f.code >= 0) want[f.code] = true;
      if (f.role != Finger::STICK) continue;
      const float dx = f.x - sx, dy = f.y - sy, d = hypotf(dx, dy);
      if (steering()) {
        if (dx < -REACH * .24f) want[pad::A] = true;
        if (dx > REACH * .24f) want[pad::D] = true;
      } else if (d > REACH * .28f) {
        // eight ways: an axis counts when the finger leans towards it by more than 22 degrees
        if (dx < -d * .38f) want[pad::A] = true;
        if (dx > d * .38f) want[pad::D] = true;
        if (dy < -d * .38f) want[pad::W] = true;
        if (dy > d * .38f) want[pad::S] = true;
        if (d > REACH * 1.32f && (where == FOOT || where == SWIM)) want[pad::SHIFT] = true;  // pushed past the rim: run
      }
    }
    for (int c = 0; c < SRC_N; c++)
      if (want[c] != down[c]) {
        down[c] = want[c];
        held.set(c, want[c], game.in);
      }
  }
  void release() {  // the app has lost the screen
    fingers.clear();
    memset(down, 0, sizeof down);
    held.none(game.in);
    front.press = false;
    pinch = 0;
  }
  Finger *find(int id) {
    for (auto &f : fingers)
      if (f.id == id && !f.up) return &f;
    return nullptr;
  }
  void point(float x, float y) { front.point(x / ink.W, y / ink.H); }

  // x, y in canvas units
  void begin(int id, float x, float y) {
    if (find(id)) end(id, x, y, true);
    if (ink.pw <= 0) return;
    Finger f;
    f.id = id;
    f.x = f.x0 = x;
    f.y = f.y0 = y;
    f.born = picture;
    game.in.any = true;
    const Button *b = under(x, y);
    if (b) {
      f.role = Finger::BUTTON;
      f.flags = b->flags;
      f.code = b->code;
      if (b->code == pad::NEXT_WEAPON) {
        f.code = pad::NONE;
        for (int k = 1; k < WP_N; k++) {
          const int w = (hero.weapon + k) % WP_N;
          if (hero.has[w]) {
            f.code = pad::ONE + w;
            break;
          }
        }
      }
    } else if (menus()) {
      Finger *first = nullptr;
      for (auto &q : fingers)
        if (q.role == Finger::MENU && !q.up) first = &q;
      if (first && where == MAP) {  // two fingers zoom
        first->role = Finger::PINCH;
        front.press = false;
        f.role = Finger::PINCH;
        pinch = hypotf(x - first->x, y - first->y);
      } else if (!first) {
        f.role = Finger::MENU;
        point(x, y);
        front.press = true;
      }
    } else if (x < ink.W * .42f && y > 228 && where != TAPE && !has(Finger::STICK)) {
      f.role = Finger::STICK;
      sx = clampf(x, REACH + 24, ink.W * .42f);
      sy = clampf(y, 228, ink.H - REACH - 20);
      if (fabsf(x - sx) < REACH && fabsf(y - sy) < REACH) sx = x, sy = y;
    } else
      f.role = Finger::LOOK;
    fingers.push_back(f);
    apply();
  }
  bool has(Finger::Role r) const {
    for (const auto &f : fingers)
      if (f.role == r && !f.up) return true;
    return false;
  }
  void move(int id, float x, float y) {
    Finger *f = find(id);
    if (!f) return;
    const float dx = x - f->x, dy = y - f->y;
    f->x = x;
    f->y = y;
    if (f->role == Finger::LOOK || (f->role == Finger::BUTTON && (f->flags & LOOKS))) {
      game.in.mx += dx * 1.7f;
      game.in.my += dy * 1.3f;
    }
    if (f->role == Finger::BUTTON && (f->flags & SLIDES)) {
      const Button *b = under(x, y);
      if (b && (b->flags & SLIDES)) f->code = b->code;
    }
    if (f->role == Finger::STICK) {  // the stick follows a thumb that has wandered far
      const float d = hypotf(x - sx, y - sy), most = REACH * 1.75f;
      if (d > most) {
        sx += (x - sx) * (d - most) / d;
        sy += (y - sy) * (d - most) / d;
      }
    }
    if (f->role == Finger::MENU) point(x, y);
    if (f->role == Finger::PINCH) {
      for (auto &q : fingers)
        if (q.role == Finger::PINCH && q.id != id && !q.up) {
          const float d = hypotf(x - q.x, y - q.y);
          if (pinch > 20 && d > 20) front.wheel += logf(d / pinch) / .12f;
          pinch = d;
          front.point((x + q.x) * .5f / ink.W, (y + q.y) * .5f / ink.H);
        }
    }
    apply();
  }
  void end(int id, float x, float y, bool cancelled = false) {
    Finger *f = find(id);
    if (!f) return;
    if (!cancelled) move(id, x, y);
    if (f->role == Finger::MENU && cancelled) front.press = false;
    f->up = true;
    if (f->born != picture) drop();
  }
  // Takes out the fingers that are gone and lets go of what they held.
  void drop() {
    for (auto &f : fingers)
      if (f.up && f.role == Finger::MENU && front.press) {
        front.click = true;
        front.press = false;
      }
    fingers.erase(std::remove_if(fingers.begin(), fingers.end(), [](const Finger &f) { return f.up; }), fingers.end());
    apply();
  }
  // After each picture: the game has now seen everything that went down.
  void seen() {
    picture++;
    for (auto &f : fingers)
      if (f.up) {
        drop();
        break;
      }
  }
  // A key pressed and released at once, such as Android's way back.
  void tap(int code) {
    Finger f;
    f.role = Finger::BUTTON;
    f.id = -1000 - code;
    f.code = code;
    f.born = picture;
    f.up = true;
    fingers.push_back(f);
    bool want = down[code];
    if (!want) {
      down[code] = true;
      held.set(code, true, game.in);
    }
  }

  // ---- how it looks ----
  bool pressed(int code) const {
    for (const auto &f : fingers)
      if (f.role == Finger::BUTTON && f.code == code && !f.up) return true;
    return false;
  }
  void draw() const {
    static const auto C = [](unsigned h, float a) { return Ink::C(h, a); };
    if (where == NOTHING) return;
    for (const auto &b : buttons) {
      if (b.flags & HIDDEN) continue;
      const bool on = b.code >= 0 ? pressed(b.code) : false;
      Ink::Dim d(ink, (b.flags & DIM) && !on ? .48f : 1);
      const vec4 face = on ? C(Ink::CAB, .82f) : C(Ink::NIGHT, .40f), edge = on ? C(0xffffff, .9f) : C(Ink::PAPER, .55f), ink_ = C(on ? Ink::NIGHT : Ink::PAPER, .96f);
      float half = b.w;
      if (b.flags & PILL) {
        ink.box(b.x - b.w * .5f, b.y - b.h * .5f, b.w, b.h, b.h * .5f, face, {0, 0, 0, -1}, 2.2f, edge);
        half = b.w * .5f;
      } else
        ink.disc(b.x, b.y, b.w, face, 2.2f, edge);
      if (b.icon >= 0)
        ink.icon(b.icon, b.x, b.y, half * 1.15f, ink_);
      else if (b.label) {
        const float size = b.flags & PILL ? b.h * .42f : clampf(half * .46f, 13, 27);
        ink.fit(FN_CAPS, (b.label[1] ? size : size * 1.7f), b.x, b.y, ink_, b.label, half * 1.72f, 0);
      } else if (b.code == pad::P) {
        ink.box(b.x - 9, b.y - 11, 6, 22, 2, ink_);
        ink.box(b.x + 3, b.y - 11, 6, 22, 2, ink_);
      }
    }
    if (where == MAP || where == TAPE || hero.dead || hero.busted || missions.talking()) return;
    const Finger *stick = nullptr;
    for (const auto &f : fingers)
      if (f.role == Finger::STICK && !f.up) stick = &f;
    const float cx = stick ? sx : 186, cy = stick ? sy : ink.H - 150;
    float kx = 0, ky = 0;
    if (stick) {
      kx = stick->x - sx;
      ky = stick->y - sy;
      const float d = hypotf(kx, ky);
      if (d > REACH) kx *= REACH / d, ky *= REACH / d;
    }
    Ink::Dim d(ink, stick ? 1.f : .55f);
    if (steering()) {  // a slider with arrows: only left and right count
      ky = 0;
      ink.box(cx - REACH - 34, cy - 42, 2 * REACH + 68, 84, 42, C(Ink::NIGHT, .38f), {0, 0, 0, -1}, 2.2f, C(Ink::PAPER, .5f));
      ink.icon(IC_CHEV, cx - REACH - 4, cy, 26, C(Ink::PAPER, down[pad::A] ? 1 : .6f), Ink::Fx(), -PI / 2);
      ink.icon(IC_CHEV, cx + REACH + 4, cy, 26, C(Ink::PAPER, down[pad::D] ? 1 : .6f), Ink::Fx(), PI / 2);
    } else {
      ink.disc(cx, cy, REACH + 16, C(Ink::NIGHT, .30f), 2.2f, C(Ink::PAPER, .5f));
      static const float dir[4][3] = {{0, -1, 0}, {1, 0, PI / 2}, {0, 1, PI}, {-1, 0, -PI / 2}};
      for (const auto &q : dir) ink.icon(IC_CHEV, cx + q[0] * (REACH - 4), cy + q[1] * (REACH - 4), 20, C(Ink::PAPER, .55f), Ink::Fx(), q[2]);
    }
    ink.disc(cx + kx, cy + ky, 38, C(down[pad::SHIFT] && stick ? Ink::CAB : Ink::PAPER, .72f), 2.4f, C(Ink::NIGHT, .8f));
  }
};
static Touch touch;

// The names on the buttons, for the keycaps in the game's own sentences.
std::string portKeyName(const std::string &k) {
  const int g = game.mode == Game::REPLAY ? GU_TAPE : Hud::guide(hero.mode, hero.veh) % GU_N;
  //                                 foot     board     bmx        moto        car       swim       tape
  static const char *SPACE_[GU_N] = {"JUMP", "OLLIE", "HOP", "SLIDE", "SLIDE", "OUT", "BACK"},
                    *SHIFT_[GU_N] = {"RUN", "MANUAL", "MANUAL", "WHEELIE", "RUN", "FASTER", "RUN"},
                    *F_[GU_N] = {"RIDE", "RIDE", "OFF", "OFF", "EXIT", "RIDE", "RIDE"},
                    *J_[GU_N] = {"HIT", "KICK", "BARSPIN", "CLICKER", "HIT", "HIT", "HIT"},
                    *K_[GU_N] = {"KICK", "HEEL", "WHIP", "NAC-NAC", "KICK", "KICK", "KICK"},
                    *L_[GU_N] = {"L", "SHOVE", "TABLE", "WHIP", "L", "L", "L"};
  const bool wheels = g == GU_BMX || g == GU_MOTO || g == GU_CAR;
  if (k == "SPACE") return missions.talking() ? "NEXT" : SPACE_[g];
  if (k == "SHIFT") return SHIFT_[g];
  if (k == "F") return F_[g];
  if (k == "J") return g == GU_FOOT && hero.weapon >= WP_PISTOL ? "FIRE" : J_[g];
  if (k == "K") return K_[g];
  if (k == "L") return L_[g];
  if (k == "W") return g == GU_BMX ? "PEDAL" : wheels ? "GAS" : "UP";
  if (k == "S") return wheels ? "BRAKE" : "DOWN";
  if (k == "A") return "<";
  if (k == "D") return ">";
  if (k == "G") return g == GU_BOARD ? "OFF" : "BOARD";
  if (k == "E") return g == GU_BOARD ? "GRAB" : "USE";
  if (k == "H") return g == GU_BMX ? "BELL" : "HORN";
  if (k == "Z") return g == GU_TAPE ? "ANGLE" : "REPLAY";
  static const std::pair<const char *, const char *> other[] = {{"WASD", "STICK"}, {"X", "CROUCH"}, {"C", "CAM"},   {"M", "MAP"},  {"R", "RESET"},
                                                               {"B", "RADIO"},    {"V", "REAR"},   {"Q", "AIM"},   {"T", "RETRY"}, {"P", "II"},
                                                               {"ESC", "BACK"},   {"ENTER", "OK"}, {"TAB", "?"}};
  for (const auto &q : other)
    if (k == q.first) return q.second;
  return k;
}
