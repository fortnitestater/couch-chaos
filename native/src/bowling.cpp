// STRIKE BOWLING, in a real bowling alley: eleven lanes, other people bowling on theirs, a birthday party on one lane and
// a buffet on another. You throw from your phone (slide, flick, curl the end of the flick for a hook; once it's thrown it's out of your hands).
// The physics is real-ish: a ball on an oiled lane that skids and then grips (the hook comes late), and ten pins that are
// separate bodies: struck, they tip over an edge or wobble back, slide, and knock each other down.
#include "classic.h"
#include "kit.h"
#include "mesh.h"
#include "rlgl.h"
#include <cstring>

namespace {
using kit::I;
constexpr float PITCH = 1.85f, HEAD_Z = 18.29f, PIT_Z = 19.5f, BACK_Z = 20.3f;   // BACK_Z: the pit curtain (balls and pins stop against it)
constexpr float PIN_R = 0.0605f, PIN_M = 1.55f, BALL_R = 0.1085f, BALL_M = 6.35f;
constexpr int LMIN = -5, LMAX = 5, BIRTHDAY = -4, FOOD = 4;   // the party and the buffet are easter eggs, way over on the sides
// the intro (seconds): a flyover of the alley, a bowler walks up and throws, the ball hits, a pin flies at the lens, black, fade in
constexpr float I_WALK = 2.45f, I_REL = 3.45f, I_BLACK_HOLD = 0.5f, I_FADE = 0.9f;
// a throw: the bowler walks up for W_WALK, swings for W_SWING and lets go W_LET into the swing
constexpr float W_WALK = 0.7f, W_SWING = 0.7f, W_LET = 0.3f, W_REL = W_WALK + W_LET;
// bumpers: padded rails over the gutters (inner face BUMP_IN from the lane's centre line, running BUMP_END down the lane). The ball bounces off
// them, so its centre can never get closer than BUMP_X. The phone draws and predicts exactly the same rails, 1:1.
constexpr float BUMP_IN = 0.54f, BUMP_W = 0.14f, BUMP_H = 0.13f, BUMP_END = 17.9f, BUMP_X = BUMP_IN - BALL_R, BUMP_E = 0.45f;
constexpr float RES_T = 1.0f;   // after a ball the result sits on screen this long, then the bowler's reaction
constexpr float AMAX = 0.9f;   // m/s^2 of sideways grip on the dry boards at full hook
inline float LaneX(int k) { return k * PITCH; }
// the oil: slick for the first 11 m, then the back end grabs
inline float Prof(float z) { float t = Clamp((z - 11.5f) / 4.0f, 0.f, 1.f); return 0.12f + 0.88f * t * t * (3 - 2 * t); }
// sideways displacement from hooking, at depth z, for hook h and a ball doing vz m/s:  AMAX * h * HookI(z) / vz^2
float HookI(float z) { float s = 0; const float st = 0.1f; for (float u = 0; u < z; u += st) s += (z - u - st * 0.5f) * Prof(u + st * 0.5f) * st; return s; }

struct Ball { float x = 0, z = 0, vx = 0, vz = 0, y = BALL_R, rot = 0, ax = 0; bool on = false, bump = true, bumped = false, gut = false, gutNew = false; };   // bump: the bumpers are up · gut: in the gutter
struct PinB { float x = 0, z = 0, vx = 0, vz = 0, tilt = 0, w = 0, dx = 0, dz = 1, y = 0, vy = 0, wobA = 0, wobT = 0, pitT = 0; int st = 0; bool inPit = false; };   // st: 0 standing, 1 falling, 2 lying, 3 gone

struct PinSet {
  PinB p[10]; int hits = 0; float bigHit = 0; bool thump = false;
  static void Home(int i, float& x, float& z) { int r = 0, k = i; while (k > r) { r++; k -= r; } x = -(k - r / 2.f) * 0.3048f; z = HEAD_Z + r * 0.264f; }   // world +x is the TV's LEFT, so this puts the 7-pin (i=6) on the left and the 10-pin on the right, exactly like the phone draws them
  void Reset(int mask = 1023) { for (int i = 0; i < 10; i++) { PinB q; Home(i, q.x, q.z); q.st = ((mask >> i) & 1) ? 0 : 3; p[i] = q; } hits = 0; bigHit = 0; }
  bool Up(int i) const { const PinB& q = p[i]; return q.st == 0 && !q.inPit && q.tilt < 0.14f && fabsf(q.x) < 0.56f && q.z < PIT_Z - 0.03f; }
  int Mask() const { int m = 0; for (int i = 0; i < 10; i++) if (Up(i)) m |= 1 << i; return m; }
  int NotYetHit() const { int c = 0; for (auto& q : p) if (q.st == 0 && !q.inPit) c++; return c; }
  bool Moving() const {
    for (auto& q : p) { if (q.st == 3) continue; if (q.st == 1) return true; if (q.inPit && q.pitT < 1.6f) return true; if (q.vx * q.vx + q.vz * q.vz > 0.004f) return true; if (q.st == 0 && q.wobT > 0.3f) return true; }   // (a pin that wobbled and then went over is not 'wobbling' any more)
    return false;
  }
  // a standing pin is one circle; a pin that is going over (or lying) is a row of circles along its length
  static int Circles(const PinB& a, float* cx, float* cz, float* cr) {
    if (a.st == 0) { cx[0] = a.x; cz[0] = a.z; cr[0] = PIN_R; return 1; }
    float L = 0.38f * sinf(Clamp(a.tilt, 0.f, 1.5708f));
    for (int k = 0; k < 3; k++) { float f = 0.2f + 0.3f * k; cx[k] = a.x + a.dx * L * f; cz[k] = a.z + a.dz * L * f; cr[k] = 0.052f; }
    return 3;
  }
  // an impulse from the side at 'h' metres up: spin it. Hard enough and it goes over; softer and it wobbles and settles
  void Nudge(PinB& q, float dvx, float dvz, float h) {
    if (q.st != 0) return; float s = hypotf(dvx, dvz); if (s < 0.03f) return;
    float w0 = 3.25f * s * (h / 0.11f); q.dx = dvx / s; q.dz = dvz / s; if (w0 > q.w) q.w = w0;
    if (q.w > 2.4f) { q.st = 1; q.tilt = 0.03f; } else { q.wobT = 1.4f; q.wobA = fminf(0.2f, q.w * 0.06f); }
  }
  void BallHit(Ball& b) {
    if (!b.on || b.z < HEAD_Z - 0.5f || b.z > PIT_Z + 0.2f) return;
    for (auto& q : p) {
      if (q.st == 3 || q.inPit) continue; float cx[3], cz[3], cr[3]; int n = Circles(q, cx, cz, cr);
      for (int k = 0; k < n; k++) {
        float dx = cx[k] - b.x, dz = cz[k] - b.z, d = hypotf(dx, dz), R = BALL_R + cr[k]; if (d >= R || d < 1e-5f) continue;
        float nx = dx / d, nz = dz / d, vrel = (q.vx - b.vx) * nx + (q.vz - b.vz) * nz;
        if (vrel < 0) { float j = -(1 + 0.62f) * vrel / (1 / BALL_M + 1 / PIN_M); b.vx -= nx * j / BALL_M; b.vz -= nz * j / BALL_M; q.vx += nx * j / PIN_M; q.vz += nz * j / PIN_M; Nudge(q, nx * j / PIN_M, nz * j / PIN_M, 0.11f); hits++; bigHit = fmaxf(bigHit, -vrel); }
        float pen = R - d; q.x += nx * pen; q.z += nz * pen;
      }
    }
  }
  void PinPin() {
    for (int i = 0; i < 10; i++) for (int j = i + 1; j < 10; j++) {
      PinB &A = p[i], &B = p[j]; if (A.st == 3 || B.st == 3 || A.inPit || B.inPit) continue;
      bool mov = A.st == 1 || B.st == 1 || A.vx * A.vx + A.vz * A.vz > 0.003f || B.vx * B.vx + B.vz * B.vz > 0.003f; if (!mov) continue;
      float ax[3], az[3], ar[3], bx[3], bz[3], br[3]; int na = Circles(A, ax, az, ar), nb = Circles(B, bx, bz, br);
      for (int x = 0; x < na; x++) for (int y = 0; y < nb; y++) {
        float dx = bx[y] - ax[x], dz = bz[y] - az[x], d = hypotf(dx, dz), R = ar[x] + br[y]; if (d >= R || d < 1e-5f) continue;
        float nx = dx / d, nz = dz / d, vrel = (B.vx - A.vx) * nx + (B.vz - A.vz) * nz;
        if (vrel < 0) {   // an inelastic-ish bounce with a little scatter, so no two racks fall the same way
          float dv = -(1 + 0.62f) * vrel / 2 * (1 + frand(-0.1f, 0.1f)), sj = frand(-0.12f, 0.12f) * dv, tx = -nz, tz = nx;
          A.vx -= nx * dv + tx * sj; A.vz -= nz * dv + tz * sj; B.vx += nx * dv + tx * sj; B.vz += nz * dv + tz * sj;
          Nudge(A, -nx * dv, -nz * dv, 0.12f); Nudge(B, nx * dv, nz * dv, 0.12f); hits++; bigHit = fmaxf(bigHit, -vrel); }
        float pen = (R - d) * 0.5f; A.x -= nx * pen; A.z -= nz * pen; B.x += nx * pen; B.z += nz * pen;
      }
    }
  }
  void Integrate(float h) {
    for (auto& q : p) {
      if (q.st == 3) continue;
      if (q.inPit) {   // fallen off the back of the deck into the pit
        q.vy -= 9.8f * h; q.y += q.vy * h; q.x += q.vx * h; q.z += q.vz * h; q.pitT += h; q.tilt = fminf(1.5708f, q.tilt + 3 * h);
        if (fabsf(q.x) > 0.72f) { q.x = copysignf(0.72f, q.x); q.vx *= -0.25f; }   // the pit has kickback walls too
        if (q.z > BACK_Z - 0.08f) { q.z = BACK_Z - 0.08f; q.vz *= -0.15f; } if (q.y < -0.35f) { q.y = -0.35f; q.vy = 0; q.vx *= 0.92f; q.vz *= 0.92f; }
        if (q.pitT > 2.4f) q.st = 3; continue;
      }
      float sp = hypotf(q.vx, q.vz), fr = q.st == 0 ? 2.2f : q.st == 1 ? 0.8f : 2.3f;
      if (sp > 1e-4f) { float k = fmaxf(0.f, sp - fr * h) / sp; q.vx *= k; q.vz *= k; }
      q.x += q.vx * h; q.z += q.vz * h;
      if (q.st == 1) { q.tilt += q.w * h; q.w += 40.6f * sinf(q.tilt) * h; if (q.tilt >= 1.5708f) { q.tilt = 1.5708f; q.st = 2; q.w = 0; thump = true; } }
      else if (q.st == 0 && q.wobT > 0) q.wobT -= h;
      float ax = fabsf(q.x);   // the sides: past the deck a pin drops into the gutter, past the dividers it bounces off
      if (ax > 0.55f) { q.y += (-0.1f - q.y) * fminf(1.f, 12 * h); if (q.st == 0) { q.st = 1; q.tilt = 0.4f; q.w = 2; q.dx = copysignf(1.f, q.x); q.dz = 0; } }
      if (ax > 0.76f) { q.x = copysignf(0.76f, q.x); q.vx *= -0.25f; }
      if (q.z > PIT_Z) { q.inPit = true; q.vy = -0.4f; q.vz = fmaxf(q.vz, 0.8f); }
    }
  }
  void Step(float h) { PinPin(); Integrate(h); }
};
void StepPins(PinSet& ps, float dt) { int n = std::max(1, std::min(16, (int)ceilf(dt * 240.f))); for (int i = 0; i < n; i++) ps.Step(dt / n); }
void RollStep(Ball& b, PinSet& ps, float dt, float steer) {
  (void)steer;
  int n = std::max(1, std::min(16, (int)ceilf(dt * 240.f))); float h = dt / n;
  for (int i = 0; i < n; i++) {
    if (b.z < HEAD_Z) b.vx += b.ax * Prof(b.z) * h;   // the hook comes only from the spin put on at the release (steering after it is gone)
    b.x += b.vx * h; b.z += b.vz * h; b.rot += b.vz * h / BALL_R;
    if (b.bump) {   // the bumper rails: the ball hits the padded face, loses most of its sideways speed and rebounds
      if (b.z < BUMP_END && fabsf(b.x) > BUMP_X) { float sg = copysignf(1.f, b.x); b.x = sg * BUMP_X; if (b.vx * sg > 0) { b.vx *= -BUMP_E; b.vz *= 0.985f; b.bumped = true; } }
    } else if (!b.gut && b.z < PIT_Z - 0.3f && fabsf(b.x) > 0.5f) { b.gut = true; b.gutNew = true; }   // no bumpers: over the edge and into the gutter
    if (b.gut) { float sg = copysignf(1.f, b.x); b.vx = 0; b.x += (sg * 0.65f - b.x) * fminf(1.f, 14.f * h); b.y = fmaxf(BALL_R - 0.13f, b.y - 1.2f * h); }
    ps.BallHit(b); ps.Step(h);
    { const float wall = 0.76f - BALL_R; if (fabsf(b.x) > wall) { float sg = copysignf(1.f, b.x); b.x = sg * wall; if (b.vx * sg > 0) b.vx *= -0.3f; } }   // the gutter's outer wall and the kickbacks: a ball never crosses into the next lane
    if (b.z > PIT_Z) { b.y = fmaxf(BALL_R - 0.35f, b.y - 2.5f * h); b.vz *= fmaxf(0.f, 1 - 5 * h); if (b.z > BACK_Z) { b.z = BACK_Z; b.vz = 0; } }
  }
}

// ----- the pinsetter's cycle, timed like a real machine (AMF 82-70 / Brunswick A-2), a little brisker -----
// RESPOT, after a first ball that leaves pins standing: the rake drops in front of the deck as a guard; the setting table comes down and its tongs
//   close on the necks of the standing pins; the table lifts them; the rake sweeps the deadwood back into the pit and comes forward again; the table
//   sets the same pins back on their spots, lets go and goes back up; the rake lifts.
// NEW RACK, after a strike or a second ball: the rake drops, sweeps everything (pins left standing too) into the pit and comes back; the table
//   comes down with ten fresh pins in its cups, sets them, goes back up; the rake lifts.
struct PinCycle {
  float t = -1; int mode = 0;   // t: seconds into the cycle (-1: parked); mode 0 respot, 1 new rack
  static constexpr float TP = 0.95f, LP = 0.62f;   // the table parked up in the machine (behind the masking); how high it holds pins while the deck is swept
  static float E(float t, float a, float b) { float u = Clamp((t - a) / (b - a), 0.f, 1.f); return u * u * (3 - 2 * u); }
  bool On() const { return t >= 0; }
  float End() const { return mode ? 2.45f : 3.3f; }
  float SetAt() const { return mode ? 1.8f : 2.65f; }      // the pins stand on the deck again
  float GripAt() const { return mode ? 1.3f : 0.75f; }     // respot: the tongs close on the standing pins; new rack: the fresh rack starts down
  float SweepFrom() const { return mode ? 0.4f : 1.3f; }
  float SweepTo() const { return mode ? 0.95f : 1.85f; }
  // the rake: (height of its bottom edge, where it is along the lane). Parked up behind the masking; it drops forward to its guard spot in front of the head pin
  Vector2 Rake() const {
    const float PY = 1.0f, PZ = 18.2f, GY = 0.05f, GZ = 17.92f, BZ = 19.62f;
    if (t < 0) return { PY, PZ };
    float dn = E(t, 0, 0.4f), up = E(t, mode ? 2.1f : 2.95f, End()), y = Lerp(Lerp(PY, GY, dn), PY, up), z = Lerp(PZ, GZ, dn);
    float s0 = SweepFrom(), s1 = SweepTo(), r1 = s1 + 0.45f;
    if (t > s0 && t < r1) z = t < s1 ? Lerp(GZ, BZ, E(t, s0, s1)) : Lerp(BZ, GZ, E(t, s1, r1));
    if (up > 0) z = Lerp(GZ, PZ, up);
    return { y, z };
  }
  // the table: its height over the grip point of a pin standing on the deck (0: its tongs are round the necks)
  float Table() const {
    if (t < 0) return TP;
    if (mode == 0) {
      if (t < 0.9f) return Lerp(TP, 0, E(t, 0.25f, 0.75f));
      if (t < 2.25f) return Lerp(0, LP, E(t, 0.9f, 1.3f));
      if (t < 2.78f) return Lerp(LP, 0, E(t, 2.25f, 2.65f));
      return Lerp(0, TP, E(t, 2.78f, 3.15f));
    }
    if (t < 1.93f) return Lerp(TP, 0, E(t, 1.3f, 1.8f));
    return Lerp(0, TP, E(t, 1.93f, 2.3f));
  }
  bool Holding() const { return t >= GripAt() && t < SetAt(); }   // the standing pins ride with the table
  float PinsUp() const { return Holding() ? Table() : 0.f; }
  float Tongs() const { if (t < 0) return 0; return mode == 0 ? E(t, 0.75f, 0.88f) * (1 - E(t, 2.65f, 2.78f)) : 1 - E(t, 1.8f, 1.93f); }   // 0 open .. 1 closed
};

// ----- the people in the alley -----
struct Lane {
  int k = 0, kind = 0;   // kind: 0 a regular lane, 1 the buffet, 2 the birthday party
  PinSet pins; Ball ball;
  // the bowler on this lane
  int ph = 0; float t = 0, wait = 2, sx = 0, nz = -3.9f, slope = 0, hookN = 0, vz = 8; bool rel = false, cheer = false; float cheerT = 0, sfxT = 0; int downN = 0;
  unsigned hsh = 0; Color shirt = WHITE; Color ballCol = WHITE;
  bool bump = true;          // its bumpers (a kids' party has them up; a league bowler doesn't)
  PinCycle cy;   // its pinsetter
};

// ---- cameras: a shot is where the camera is, what it looks at, and its lens
struct Shot { Vector3 p{}, t{}; float f = 55; };
inline float Sm(float t) { t = Clamp(t, 0.f, 1.f); return t * t * (3 - 2 * t); }
inline Shot ShotLerp(const Shot& a, const Shot& b, float u) { return { Vector3Lerp(a.p, b.p, u), Vector3Lerp(a.t, b.t, u), Lerp(a.f, b.f, u) }; }
const Shot DECK = { { 1.3f, 1.2f, 16.0f }, { -0.05f, 0.2f, 19.3f }, 38 };   // the pin deck, seen from the side after a ball
const Shot CYC = { { 1.2f, 0.95f, 15.45f }, { -0.08f, 0.44f, 18.85f }, 43 };   // the pinsetter at work: the deck, the rake and the table with the pins it holds
// the bowler walks up: you step out of your own head, back and up, to a view over their shoulder from behind
inline Shot WindShot(float x, float wt) { float e = Clamp(wt / 1.4f, 0.f, 1.f); return { { x + 0.6f - 0.2f * e, 1.95f - 0.35f * e, -6.2f + 1.5f * e }, { x - 0.05f, 0.95f, 0.5f }, 50 }; }
// the ball is let go: a low tracking shot right behind it with a lens punch and a slow sway, swinging out to the pin deck as it arrives
inline Shot RollShot(const Ball& b, float rt, float x0, float wt, float& bank) {
  Shot w = WindShot(x0, wt), c; float e = EaseOut(rt / 0.6f), z = b.z;
  c.p = { b.x * 0.8f + 1.1f * (1 - Sm((z - 1.0f) / 5.5f)), 0.5f + 1.9f * (1 - Sm((z - 1.0f) / 5.0f)), z - 1.9f };
  c.t = { b.x * 0.85f, 0.14f, z + 6.f }; c.f = 50 + 18 * expf(-rt * 3.2f);   // a crane move: up and over the bowler's head and the ball returns, then down behind the ball
  Shot s = ShotLerp(w, c, e); s.t = Vector3Lerp(w.t, c.t, EaseOut(rt / 0.3f)); float d = Sm((z - 12.f) / 4.5f);   // the camera looks down the lane almost at once, even while it is still flying over the bowler
  bank = 0.055f * sinf(rt * 3.f) * (1 - d) * Clamp(rt * 2.f, 0.f, 1.f);
  return ShotLerp(s, DECK, d);
}
// the flyover that opens the game: over the party, along the lanes, past the buffet, then in behind the first bowler
inline Shot IntroKey(float t) {
  Shot K[6] = { { { 3.6f, 2.7f, -13.0f }, { -2.5f, 1.0f, 6.0f }, 64 }, { { -10.3f, 2.6f, -8.2f }, { -6.0f, 1.4f, -0.8f }, 56 }, { { -8.4f, 2.7f, -7.8f }, { -5.2f, 1.5f, 0.6f }, 56 },
                { { -2.6f, 2.4f, -7.8f }, { -1.0f, 1.1f, 6.0f }, 64 }, { { 4.8f, 2.3f, -7.6f }, { 6.2f, 1.2f, -1.2f }, 54 }, WindShot(0, 0.55f) };
  float s = t < 1.0f ? t : 1 + (t - 1.0f) / 0.5f; s = Clamp(s, 0.f, 5.f); int i = std::min((int)s, 4); float u = s - i;   // a slow dolly over the seats for the first second, then the quick review
  auto cr = [&](float a, float b, float c, float d) { return 0.5f * (2 * b + (-a + c) * u + (2 * a - 5 * b + 4 * c - d) * u * u + (-a + 3 * b - 3 * c + d) * u * u * u); };
  const Shot &A = K[std::max(i - 1, 0)], &B = K[i], &C = K[i + 1], &D = K[std::min(i + 2, 5)];
  Shot r; r.p = { cr(A.p.x, B.p.x, C.p.x, D.p.x), cr(A.p.y, B.p.y, C.p.y, D.p.y), cr(A.p.z, B.p.z, C.p.z, D.p.z) }; r.t = { cr(A.t.x, B.t.x, C.t.x, D.t.x), cr(A.t.y, B.t.y, C.t.y, D.t.y), cr(A.t.z, B.t.z, C.t.z, D.t.z) };
  r.f = cr(A.f, B.f, C.f, D.f); return r;
}

struct Bowling : Classic {
  std::vector<Lane> lanes; Texture2D carpet{}, banner{}, neon{}, ads{}, masking{};
  // the phone's plan for this ball: where it starts (bxn, -1..1 screen-right), its slope (baimN), its late curve (bhookN), how hard (bpowN)
  float bxn = 0, bxs = 0, baimN = 0, bhookN = 0, bpowN = 0.7f, sendT = 0; bool aimLive = false; std::string res;
  std::vector<int> order, pts, strikes, streak; int ti = -1, cur = 0, roll = 0, firstDown = 0, frames = 3, frameNo = 1, startMask = 1023;
  std::string phase = "aim", pop; Color popC = WHITE; float wait = 0, rollT = 0, aim = 0, camZ = -3, ts = 1, popT = 0, partyT = 3; bool again = false, fin = false, shot = false, crash = false;
  // a throw in progress: the bowler walks up and swings (windT), and lets go at W_REL
  float windT = 0, wx = 0, wslope = 0, wvz = 8, whk = 0; bool wlet = false; Shot camFrom{};   // bumpers: up on every lane (any bowler can switch them with the button on their phone)
  // the intro
  float introT = 0, fadeA = 0, fadeSpd = 1.1f, blackT = 0, impT = -1, camX = 0; int introWho = 0; bool introBlack = false, introFade = false, introThrown = false, introHit = false, introRose = false; int cues = 0;
  struct HeroPin { bool on = false; Vector3 p{}, q{}; float t = 0, ang = 0; } hero;
  float showT = 0, cycAt = 0; int cycMode = 0; bool cycGo = false;   // the pinsetter after this ball: when it starts (after the reaction) and which cycle
  int reactKind = 0; float reactDur = 1; bool reactCut = false, heroDraw = false, hideHud = false;   // reactKind: 1 strike, 2 spare, 3 nothing at all, 4 a few pins
  float personY = 0;   // hideHud: the scoreboard and captions stay off while the screen fades up from black
  Lane& Mine() { return lanes[-LMIN]; }
  // bumpers are each bowler's own choice: the button on your phone sets yours, and the next bowler gets theirs back
  std::vector<char> bumpOf;
  bool Bump() const { return cur >= 0 && cur < (int)bumpOf.size() ? bumpOf[cur] != 0 : true; }
  ~Bowling() { for (Texture2D* t : { &carpet, &banner, &neon, &ads, &masking }) if (t->id) UnloadTexture(*t);
    for (Mesh* m : { &endsMesh[0], &endsMesh[1], &sweepMesh, &tableMesh, &rackMesh, &returnsMesh, &cappingMesh }) if (m->vertexCount) UnloadMesh(*m); Sfx("bowlRollOff"); Sfx("bowlGutterOff"); Sfx("bowlAmbienceOff"); }

  void Start() override {
    InitCam(58); g_cineK = 0; frames = N() > 4 ? 2 : 3; pts.assign(N(), 0); strikes.assign(N(), 0); streak.assign(N(), 0); bumpOf.assign(N(), 1);
    for (int f = 0; f < frames; f++) for (int i = 0; i < N(); i++) order.push_back(i);
    for (int k = LMIN; k <= LMAX; k++) {
      Lane L; L.k = k; L.kind = k == BIRTHDAY ? 2 : k == FOOD ? 1 : 0; L.pins.Reset(); L.hsh = 5 + (unsigned)(k + 9) * 7; L.wait = frand(0.5f, 6.0f);
      L.bump = k == BIRTHDAY || (unsigned)(k * 37 + 11) % 5 < 2;   // the other lanes: some have the bumpers up, most don't
      const unsigned SH[] = { 0xe03131, 0x1c7ed6, 0x2f9e44, 0xf08c00, 0x9c36b5, 0x0b7285, 0xd6336c, 0x495057 }; L.shirt = Hex(SH[(k + 9) % 8]); L.ballCol = Hex(SH[(k + 13) % 8]);
      lanes.push_back(L);
    }
    Layout(-1, kit::Msg("🎳", "Strike night!", "Watch the TV…"));
    Sfx("musicOff"); BeginIntro();   // (the alley's own noise comes in after the intro: introSwell)
  }
  // ---------------------------------------------------------------- the intro: the alley, a throw, a pin in your face
  void BeginIntro() {
    phase = "intro"; introT = -0.45f; introWho = order.empty() ? 0 : order[0]; cur = introWho; fadeA = 0; fadeSpd = 1.f / I_FADE; blackT = 0; impT = -1;
    introBlack = introFade = introThrown = introHit = introRose = false; cues = 0; hero = HeroPin(); Mine().ball = Ball(); Mine().pins.Reset(); rig.Cut();
  }
  void StartBlack() {   // a pin fills the lens: everything goes black; behind it the lane is set up for the game
    introBlack = true; hideHud = true; fadeA = 1; blackT = 0; hero.on = false; Lane& L = Mine(); L.ball = Ball(); L.pins.Reset(); Sfx("introBlack");
  }
  void UpdateIntro(float dt) {
    introT += dt; Lane& L = Mine();
    if (!introRose && introT >= 0) { introRose = true; Sfx("introRise"); }   // the music and the announcer start with the flyover
    if (!introBlack && introT > 1.2f) for (int i = 0; i < N(); i++) if (!P(i).bot && P(i).a && !P(i).pa) { StartBlack(); blackT = I_BLACK_HOLD; Sfx("introStop"); break; }   // skip
    if (introBlack) {
      blackT += dt;
      if (blackT >= I_BLACK_HOLD && !introFade) {   // lights up: the first bowler's turn begins under the fade
        introFade = true; rig.Cut(); NextTurn(); fadeA = 1; fadeSpd = 1.f / I_FADE; Sfx("introSwell"); conf.Spawn({ 0, 3.0f, 3 }, 90, 2.0f, 4); conf.Spawn({ 0, 3.4f, 9 }, 80, 2.0f, 4);
      }
      return;
    }
    static const float CU[] = { 0.5f, 1.15f, 1.75f, 2.35f };   // whooshes on the cuts of the flyover
    if (cues < 4 && introT >= CU[cues]) { Sfx("introWhoosh"); cues++; }
    if (!introThrown && introT >= I_REL) {   // the ball goes: fast, straight at the pocket
      introThrown = true; L.ball = Ball(); L.ball.bump = Bump(); L.ball.x = 0; L.ball.z = -0.1f; L.ball.vz = 12.5f; L.ball.vx = 0.0038f * 12.5f; L.ball.on = true; Sfx("introThrow"); Shake(2);
    }
    if (introThrown && !introHit && (L.pins.hits > 0 || introT > I_REL + 2.4f)) {   // contact: one pin leaves the deck, straight for the camera
      introHit = true; impT = introT; L.pins.hits = 0; L.pins.bigHit = 0;
      hero.on = true; hero.t = 0; hero.ang = 0; hero.q = { 0.0f, 0.3f, HEAD_Z + 0.05f }; hero.p = hero.q;
      Sfx("introImpact"); Shake(14); fx.Burst({ 0, 0.4f, 18.3f }, 46, WHITE, 6, 0.8f, 0.04f, 3); fx.Burst({ 0, 0.4f, 18.3f }, 30, Hex(0xffd43b), 5, 0.6f, 0.04f, 3);
    }
    if (hero.on) {
      hero.t += dt; float s = Clamp(hero.t / 0.62f, 0.f, 1.f), e = powf(s, 1.25f);
      Vector3 f = Vector3Normalize(Vector3Subtract(cam.target, cam.position)), tg = Vector3Add(cam.position, Vector3Scale(f, 0.1f));
      hero.p = Vector3Lerp(hero.q, tg, e); hero.p.y += 0.55f * sinf(PI * s) * (1 - s); hero.ang += dt * (11 + 12 * s);
      if (s >= 0.97f) StartBlack();
    }
  }
  void Pop(const std::string& s, Color c) { pop = s; popC = c; popT = 2.2f; }
  void NextTurn() {
    ti++;
    if (ti >= (int)order.size()) {
      phase = "end"; wait = 3.9f; auto o = Sorted([&](int i) { return pts[i] * 10.f + strikes[i]; }); Sfx("win"); conf.Spawn({ 0, 2, 3 }, 140, 3, 5); Banner(P(o[0]).name + " WINS!", 2400, kit::Hx(P(o[0]).color).c_str());
      cur = o[0]; Mine().ball.on = false; Mine().pins.Reset();
      cine::Shot s; s.kind = cine::WIN; s.at = { 0, 0.95f, -1.7f }; s.size = 0.85f; s.c = P(o[0]).color; s.face = { 0.3f, 0, 1 }; s.floorY = 0; s.hero = true; cine::Play(s);
      return;
    }
    cur = order[ti]; roll = 0; Mine().pins.Reset(); frameNo = ti / N() + 1; AimPhase();
  }
  std::vector<int> away;   // a bowler who let the clock throw for them: their next balls go after 6 s, not 20, until they touch the phone again
  bool Away(int p) { return p >= 0 && p < (int)away.size() && away[p]; }
  void Back(int p) { if (Away(p)) { away[p] = 0; Banner("👋 " + P(p).name + " is back!", 1400, "#8ce99a"); } }
  void AimPhase() {
    bool cut = phase == "show";   // back to your own eyes: a straight cut, through a quick dip to black
    phase = "aim"; wait = P(cur).bot ? frand(1.8f, 2.8f) : Away(cur) ? 6 : 20; Mine().ball.on = false; camZ = -3.4f; shot = false; crash = false; startMask = Mine().pins.Mask();
    if (cut) { rig.Cut(); fadeA = 0.8f; fadeSpd = 1.f / 0.4f; }
    bxn = bxs = baimN = bhookN = 0; bpowN = 0.7f; aimLive = false; aim = 0;
    for (int i = 0; i < N(); i++) if (!P(i).bot) Layout(i, BowlL(i == cur));
    Pop(P(cur).name + (roll == 0 ? " · FRAME " + I(frameNo) + "/" + I(frames) : " · 2ND BALL"), P(cur).color);
  }
  std::string BowlL(bool mine) {
    char b[320]; snprintf(b, sizeof b, "{\"name\":\"bowl\",\"mine\":%s,\"who\":%s,\"frame\":%d,\"frames\":%d,\"ball\":%d,\"pins\":%d,\"bump\":%d,\"ph\":\"aim\"}", mine ? "true" : "false", kit::Q(P(cur).name).c_str(), std::min(frameNo, frames), frames, roll + 1, Mine().pins.Mask(), Bump() ? 1 : 0);
    return b;
  }
  void SendBowl(const char* ph, const std::string& msg = "") {   // every phone gets the lane live
    Lane& L = Mine(); char b[260]; snprintf(b, sizeof b, "{\"t\":\"bowl\",\"ph\":\"%s\",\"x\":%.3f,\"z\":%.2f,\"pins\":%d,\"bump\":%d,\"msg\":%s}", ph, -L.ball.x, L.ball.on ? L.ball.z : 0.3f, L.pins.Mask(), Bump() ? 1 : 0, kit::Q(msg).c_str());
    for (int i = 0; i < N(); i++) if (!P(i).bot) Send(i, b);
  }
  // The throw. xn: where on the foul line (-1..1, screen-right +) · aimN: the straight part of the line · hookN: how late it curves · power 0..1
  void Throw(float xn, float aimN, float hookN, float power) {
    if (phase != "aim") return;
    Lane& L = Mine(); const float Ln = HEAD_Z;
    float x = -Clamp(xn, -1.f, 1.f) * 0.42f, vz = 6.5f + power * 4.5f, slope = -Clamp(aimN, -1.f, 1.f) * 0.035f, hk = -Clamp(hookN, -1.f, 1.f);
    float xi = x + slope * Ln + AMAX * hk * HookI(Ln) / (vz * vz);
    // a gentle assist: a ball that would arrive near the head pin is nudged toward the nearest pocket
    if (fabsf(xi) < 0.26f) { float tgt = copysignf(0.075f, xi == 0 ? 1.f : xi); float xi2 = xi + (tgt - xi) * 0.4f; slope += (xi2 - xi) / Ln; }
    // the bowler walks up and swings; the ball leaves their hand at W_REL (LetGo)
    wx = x; wslope = slope; wvz = vz; whk = hk; wlet = false; windT = 0; camFrom = { rig.p, rig.t, rig.f };
    L.ball = Ball(); L.ball.x = x; L.ball.z = 0.3f; L.ball.on = false;
    phase = "windup"; rollT = 0; sendT = 0; SendBowl("roll");
  }
  void LetGo() {
    Lane& L = Mine(); FinishCycle(L); L.ball = Ball(); L.ball.bump = Bump(); L.ball.x = wx; L.ball.z = -0.1f; L.ball.vx = wslope * wvz; L.ball.vz = wvz; L.ball.on = true; L.ball.ax = AMAX * whk;
    L.pins.hits = 0; L.pins.bigHit = 0;   // knocks left over from the last ball settling are not this ball's (no pin sound at release, the strike cheat waits for contact)
    DbgPins("letgo");
    wlet = true; phase = "roll"; rollT = 0; Sfx("bowlRelease"); Sfx("bowlRollOn"); Shake(3); sendT = 0; SendBowl("roll");
  }
  void DbgPins(const char* tag) {   // debug (cc_dbg 36): where the game thinks every pin is
    if (g_dbg != 36) return; Lane& L = Mine(); char buf[700]; int n = snprintf(buf, sizeof buf, "BOWL %s ball x=%.2f z=%.2f vx=%.2f pins:", tag, L.ball.x, L.ball.z, L.ball.vx);
    for (int i = 0; i < 10 && n < 640; i++) { const PinB& q = L.pins.p[i]; if (q.st != 3) n += snprintf(buf + n, sizeof buf - n, " %d[st%d %.2f,%.2f%s]", i + 1, q.st, q.x, q.z, q.inPit ? " pit" : ""); }
    fprintf(stderr, "%s%c", buf, 10);
  }
  void BotThrow() {
    float xn = Clamp(bxn, -0.6f, 0.6f), x = -xn * 0.42f, tgt = frand(0, 1) < 0.5f ? -0.075f : 0.075f;
    float aimN = -((tgt - x) / HEAD_Z) / 0.035f + frand(-0.22f, 0.22f);
    Throw(xn, aimN, frand(-0.25f, 0.25f), frand(0.4f, 1));
  }
  void Release(float power) { Throw(Clamp(aim, -1.f, 1.f), 0, 0, power); }
  bool cheatStrike = false; int cheatPid = -1;
  void Cheat(int pid, const std::string& n) override { if (n == "strike") { cheatStrike = true; cheatPid = pid; } }   // the owner's next ball takes every pin
  void Act(int p, const std::string& k, int n, float pw) override {
    Back(p);
    if (p != cur) return;
    if (k == "bumpers") { if (phase == "aim" && p >= 0 && p < (int)bumpOf.size()) { bumpOf[p] = n != 0; SendBowl("aim"); Sfx("tink"); } return; }
    float a = 0, b = 0, c = 0;
    if (k.rfind("bowlaim:", 0) == 0) { if (sscanf(k.c_str() + 8, "%f|%f|%f", &a, &b, &c) == 3) { bxn = Clamp(a, -1.f, 1.f); baimN = Clamp(b, -1.f, 1.f); bhookN = Clamp(c, -1.f, 1.f); bpowN = pw; aimLive = true; } return; }
    if (k.rfind("bowl:", 0) == 0) { if (sscanf(k.c_str() + 5, "%f|%f|%f", &a, &b, &c) == 3) Throw(a, b, c, Clamp(pw, 0.18f, 1.f)); return; }
    if (k.rfind("swing", 0) == 0) Release(Clamp(pw > 0 ? pw : 0.6f, 0.25f, 1.f));
  }
  void StrikeShot(bool st) { cine::Shot s; s.kind = cine::STRIKE; s.at = { 0, 0.25f, 19.0f }; s.size = 0.55f; s.c = st ? Hex(0xffd43b) : Hex(0x51cf66); s.caption = !st ? "SPARE!" : streak[cur] == 1 ? "DOUBLE!" : streak[cur] >= 2 ? "TURKEY!" : "STRIKE!"; s.sub = P(cur).name; s.floorY = 0; s.face = { 0, 0, -1 }; s.yaw = -1.0f; s.elev = 0.2f; cine::Play(s); }
  void DebugShot(int k) override {   // debug: a ball straight into the pocket
    if (k != cine::STRIKE) return;
    Lane& L = Mine(); phase = "roll"; roll = 0; shot = false; crash = false; rollT = 0.7f; windT = 2; wx = 0; wlet = true; startMask = 1023; firstDown = 0; L.pins.Reset(); L.ball = Ball(); L.ball.x = 0.07f; L.ball.z = 15.5f; L.ball.vz = 9; L.ball.on = true;
  }
  void Score() {
    DbgPins("score");
    Lane& L = Mine(); ts = 1; int endMask = L.pins.Mask(), newly = 0; for (int i = 0; i < 10; i++) if (((startMask >> i) & 1) && !((endMask >> i) & 1)) newly++;
    int before = roll == 0 ? 0 : firstDown, down = before + newly, gain = newly; again = false; res = "";
    if (roll == 0 && down == 10) {   // strikes in a row pay more: a DOUBLE (+10), then a TURKEY (+15)
      streak[cur]++; int bonus = streak[cur] == 2 ? 10 : streak[cur] >= 3 ? 15 : 0; res = streak[cur] == 2 ? "DOUBLE!" : streak[cur] >= 3 ? "TURKEY!" : "STRIKE!"; gain = 20 + bonus;
      Pop(res + "  +" + I(gain), Hex(0xffd43b)); strikes[cur]++; Sfx("cheer"); conf.Spawn({ 0, 1.5f, 19 }, 120 + 30 * (streak[cur] - 1), 1.5f, 4); Shake(10 + 3 * (streak[cur] - 1));
      if (streak[cur] >= 3) { Banner(P(cur).name + ": TURKEY! Three strikes in a row", 2200, "#ffd43b"); Sfx("applause"); }
    }
    else if (roll == 1 && down == 10) { streak[cur] = 0; res = "SPARE!"; gain = 15 - before; Pop("SPARE  +" + I(gain), Hex(0x51cf66)); Sfx("applause"); fx.Burst({ 0, 1, 19 }, 60, Hex(0x51cf66), 5, 1, 0.05f, 3); }
    else {   streak[cur] = 0; res = newly == 0 ? "MISS" : I(newly) + (newly == 1 ? " PIN" : " PINS"); Pop(down == 0 && roll == 0 ? "OOPS… 0" : I(newly) + " PIN" + (newly == 1 ? "" : "S"), WHITE); if (roll == 0) { again = true; firstDown = down; } if (newly == 0) Sfx("ooh"); }
    if (g_dbg == 36) fprintf(stderr, "BOWL ball=%d newly=%d down=%d ballAt x=%.2f y=%.2f z=%.2f gut=%d t=%.1f%c", roll, newly, down, L.ball.x, L.ball.y, L.ball.z, (int)L.ball.gut, rollT, 10);   // debug: print every result
    pts[cur] += gain; if (again) roll = 1;
    Sfx("bowlRollOff"); Sfx("bowlGutterOff"); Sfx("bowlReturn");   // the rumble stops and the ball comes back up the return
    phase = "show"; showT = 0; reactKind = (roll == 0 && down == 10) ? 1 : (roll == 1 && down == 10) ? 2 : newly == 0 ? 3 : 4; reactDur = reactKind == 1 ? 2.2f : reactKind == 2 ? 1.8f : reactKind == 3 ? 1.7f : 1.1f; reactCut = false;
    cycMode = again ? 0 : 1; cycAt = RES_T + reactDur + 0.05f; cycGo = false;   // after the reaction we watch the machine: respot the standing pins, or clear the deck and set a fresh rack
    wait = cycAt + (cycMode ? 1.8f : 2.65f) + 0.3f; SendBowl("show", res);   // the next ball is lined up once the pins stand again (the table and rake finish going up behind it)
  }

  // ---------------------------------------------------------------- update
  void Update(float dt) override {
    time += dt; fx.Update(dt); conf.Update(dt); popT -= dt;
    if (phase != "intro" && fadeA > 0) fadeA = fmaxf(0.f, fadeA - dt * fadeSpd);
    if (hideHud && phase != "intro" && fadeA < 0.3f) hideHud = false;
    UpdateWorld(dt);
    cine::room = phase == "roll" || phase == "show" ? Vector4{ -0.8f, 0.8f, 8.f, 18.9f } : Vector4{ 0, 0, 0, 0 };   // the strike shot stays on the lane, in front of the pinsetter
    if (phase == "intro") { UpdateIntro(dt); return; }
    if (phase == "end") { wait -= dt; if (wait <= 0 && !fin) { fin = true; FinishOrder(Sorted([&](int i) { return pts[i] * 10.f + strikes[i]; }), [&](int i) { return I(pts[i]) + " pts" + (strikes[i] ? " · " + I(strikes[i]) + " strikes" : ""); }); } return; }
    Lane& L = Mine();
    if (phase == "aim") {
      if (P(cur).bot) bxn += (sinf(time * 1.3f) * 0.5f - bxn) * fminf(1.f, dt * 3);
      else if (!aimLive) { aim += (Clamp(P(cur).stick.x, -1.f, 1.f) - aim) * fminf(1.f, dt * 12); bxn = aim; }
      bxs += (bxn - bxs) * fminf(1.f, dt * 14);
      if (!P(cur).bot && P(cur).a && !P(cur).pa) { Back(cur); Release(0.6f); }
      wait -= dt; if (wait <= 0) { if (P(cur).bot) BotThrow(); else { if ((int)away.size() < N()) away.resize(N(), 0); if (!away[cur]) { away[cur] = 1; Banner("💤 " + P(cur).name + " is away — the ball goes by itself", 2200, "#adb5bd"); } Throw(bxn, baimN, bhookN, 0.55f); } }
      return;
    }
    if (phase == "windup") { windT += dt; if (windT >= W_REL) LetGo(); return; }
    if (phase == "roll") {
      rollT += dt; windT += dt; float sdt = dt * ts; Ball& b = L.ball;
      RollStep(b, L.pins, sdt, P(cur).bot ? 0.f : P(cur).stick.x);
      if (b.bumped) { b.bumped = false; Sfx("bowlBumper"); }   // a thump off the padded rail
      if (b.gutNew) { b.gutNew = false; Sfx("bowlGutterOn"); }   // over the edge, into the gutter
      if (L.pins.hits > 0) { Sfx("bowlRollOff"); if (cheatStrike && cur == cheatPid) { cheatStrike = false; for (int i = 0; i < 10; i++) { PinB& q = L.pins.p[i]; if (q.st == 0) { float a = frand(0, 6.28f); L.pins.Nudge(q, cosf(a) * 2.4f, sinf(a) * 2.4f + 1.5f, 0.11f); } } L.pins.bigHit = fmaxf(L.pins.bigHit, 2.f); } if (!crash && L.pins.bigHit > 1.2f) { crash = true; Sfx("bowlCrash"); Shake(6); } else Sfx("bowlPin"); if (L.pins.hits > 1 && frand(0, 1) < 0.5f) fx.Burst({ LaneX(0) + frand(-0.3f, 0.3f), 0.3f, 18.8f }, 3, WHITE, 2, 0.4f, 0.03f, 3); L.pins.hits = 0; L.pins.bigHit = 0; }
      if (!shot && crash && L.pins.NotYetHit() == 0) { shot = true; StrikeShot(roll == 0); if (g_dbg == 36) fprintf(stderr, "BOWL cine %s%c", roll == 0 ? "STRIKE" : "SPARE", 10); }
      sendT -= dt; if (sendT <= 0) { sendT = 0.07f; SendBowl("roll"); }
      bool near = b.z > 16.5f && b.z < 19.5f && roll == 0; ts += ((near ? 0.4f : 1.f) - ts) * fminf(1.f, dt * 8);
      if ((b.z > PIT_Z + 0.4f && !L.pins.Moving()) || rollT > 9) Score();
    }
    if (phase == "show") { windT += dt; showT += dt; if (!cycGo && showT >= cycAt) { cycGo = true; Mine().cy.t = 0; Mine().cy.mode = cycMode; } wait -= dt; if (wait <= 0) { if (again) AimPhase(); else NextTurn(); } }
  }
  // the whole alley carries on: the pins on every lane, and the other bowlers
  // a lane's pinsetter, one step: the pins go where the machine puts them (and on your own lane you hear it)
  void StepCycle(Lane& L, float dt, bool main) {
    PinCycle& c = L.cy; if (c.t < 0) return;
    float t0 = c.t; c.t += dt; float t1 = c.t; auto at = [&](float x) { return t0 < x && t1 >= x; };
    PinSet& ps = L.pins;
    if (c.mode == 0 && at(c.GripAt())) for (int i = 0; i < 10; i++) if (ps.Up(i)) { PinB& q = ps.p[i]; PinSet::Home(i, q.x, q.z); q.vx = q.vz = 0; q.wobT = 0; }   // the tongs centre every pin on its spot
    if (c.mode == 1 && at(c.GripAt())) ps.Reset();   // ten fresh pins in the table's cups, on their way down
    if (t1 > c.SweepFrom() && t0 < c.SweepTo()) SweepPins(ps, c.Rake().y, c.mode == 1);
    if (main && at(0.02f)) Sfx("bowlSweep");
    if (main && at(c.SetAt() - 0.1f)) Sfx("bowlRack");
    if (t1 >= c.End()) { for (int i = 0; i < 10; i++) if (!ps.Up(i)) ps.p[i].st = 3; c.t = -1; }   // the pit's belt has carried the deadwood away
  }
  void FinishCycle(Lane& L) { for (int n = 0; n < 200 && L.cy.On(); n++) StepCycle(L, 0.05f, false); }
  // the rake pushes everything that is down (on a new rack: everything) back into the pit
  static void SweepPins(PinSet& ps, float rz, bool all) {
    float bz = rz + 0.05f;
    for (int i = 0; i < 10; i++) {
      PinB& q = ps.p[i]; if (q.st == 3 || q.inPit || (!all && ps.Up(i))) continue;
      if (q.z < bz + 0.12f) { q.z = bz + 0.12f; q.vx = q.vz = 0; if (q.st == 0) { q.st = 2; q.tilt = 1.5f; q.dx = 0; q.dz = 1; } }
      if (q.z > PIT_Z + 0.02f) { q.inPit = true; q.vy = -1.2f; q.vz = 0.6f; }
    }
  }
  void UpdateWorld(float dt) {
    for (auto& L : lanes) {
      if (std::abs(L.k) == 5) continue;   // the far lanes are just scenery
      StepCycle(L, dt, L.k == 0);
      if (L.k == 0) { if (L.ball.on && phase != "roll") RollStep(L.ball, L.pins, dt, 0); else if (phase != "roll" && L.pins.Moving()) StepPins(L.pins, dt); continue; }
      if (L.ball.on) RollStep(L.ball, L.pins, dt, 0); else if (L.pins.Moving()) StepPins(L.pins, dt);
      L.sfxT -= dt; if (L.pins.hits > 0) { if (L.sfxT <= 0 && L.pins.bigHit > 1.2f) { Sfx("pinsFar"); L.sfxT = 0.45f; } L.pins.hits = 0; L.pins.bigHit = 0; }
      L.cheerT -= dt; UpdateBowler(L, dt);
    }
    partyT -= dt; if (partyT <= 0) { partyT = frand(4, 8); conf.Spawn({ LaneX(BIRTHDAY) + frand(-0.6f, 0.6f), 3.2f, frand(-1.5f, 1.0f) }, 36, 1.5f, 2); }
  }
  void UpdateBowler(Lane& L, float dt) {
    if (L.kind == 1) return;   // the buffet lane has no bowler
    L.t += dt;
    switch (L.ph) {
      case 0: if (L.t > L.wait) { L.ph = 1; L.t = 0; L.sx = frand(-0.3f, 0.3f); L.rel = false; L.vz = frand(6.8f, 9.6f); L.hookN = frand(-0.55f, 0.55f);
          float tgt = frand(0, 1) < 0.5f ? -0.075f : 0.075f; L.slope = (tgt - L.sx - AMAX * L.hookN * HookI(HEAD_Z) / (L.vz * L.vz)) / HEAD_Z + frand(-0.007f, 0.007f); } break;
      case 1: L.nz = Lerp(-3.9f, -0.7f, Clamp(L.t / 1.7f, 0.f, 1.f)); if (L.t > 1.7f) { L.ph = 2; L.t = 0; } break;
      case 2:
        if (!L.rel && L.t > 0.3f) { L.rel = true; L.ball = Ball(); L.ball.bump = L.bump; L.ball.x = L.sx; L.ball.z = -0.1f; L.ball.vx = L.slope * L.vz; L.ball.vz = L.vz; L.ball.on = true; L.ball.ax = AMAX * L.hookN; }
        if (L.t > 0.7f) { L.ph = 3; L.t = 0; } break;
      case 3:
        if ((L.ball.z > PIT_Z + 0.4f && !L.pins.Moving()) || L.t > 8) {
          L.downN = 10 - __builtin_popcount(L.pins.Mask()); L.ph = 4; L.t = 0; L.ball.on = false;
          if (L.downN >= 8) { L.cheer = true; L.cheerT = 2.2f; if (L.kind == 2) conf.Spawn({ LaneX(L.k), 2.6f, 0 }, 60, 1.6f, 3); } else L.cheer = false;
        } break;
      case 4: if (L.t >= 0.3f && L.t - dt < 0.3f) { L.cy.t = 0; L.cy.mode = 1; }   // their pinsetter clears the deck and sets a fresh rack
        if (L.t > 0.3f + 2.5f) { L.ph = 5; L.t = 0; } break;
      case 5: L.nz = Lerp(-0.7f, -3.9f, Clamp(L.t / 1.8f, 0.f, 1.f)); if (L.t > 1.8f) { L.ph = 0; L.t = 0; L.wait = frand(1.5f, 6.0f); L.cheer = false; } break;
    }
  }

  // ---------------------------------------------------------------- drawing helpers
  void LoadTex() {
    if (!carpet.id && HaveFile("carpet.png")) { carpet = LoadTexture("carpet.png"); if (carpet.id) { GenTextureMipmaps(&carpet); SetTextureFilter(carpet, TEXTURE_FILTER_TRILINEAR); SetTextureWrap(carpet, TEXTURE_WRAP_REPEAT); } }
    if (!banner.id && HaveFile("banner.png")) { banner = LoadTexture("banner.png"); if (banner.id) { SetTextureFilter(banner, TEXTURE_FILTER_BILINEAR); } }
    if (!neon.id && HaveFile("neon.png")) { neon = LoadTexture("neon.png"); if (neon.id) SetTextureFilter(neon, TEXTURE_FILTER_BILINEAR); }
    if (!masking.id && HaveFile("masking.png")) { masking = LoadTexture("masking.png"); if (masking.id) { GenTextureMipmaps(&masking); SetTextureFilter(masking, TEXTURE_FILTER_TRILINEAR); } }
    if (!ads.id && HaveFile("ads.png")) { ads = LoadTexture("ads.png"); if (ads.id) { GenTextureMipmaps(&ads); SetTextureFilter(ads, TEXTURE_FILTER_TRILINEAR); } }
  }
  // a textured panel standing on the line a→b (a = its left end as seen from the front), or lying flat when flat is set
  void Quad(Texture2D tx, Vector3 a, Vector3 b, float y0, float y1, float u0 = 0, float u1 = 1, float v0 = 0, float v1 = 1, Color tint = WHITE) {
    rlSetTexture(tx.id); rlBegin(RL_QUADS); rlColor4ub(tint.r, tint.g, tint.b, tint.a);
    rlTexCoord2f(u0, v1); rlVertex3f(a.x, y0, a.z); rlTexCoord2f(u1, v1); rlVertex3f(b.x, y0, b.z); rlTexCoord2f(u1, v0); rlVertex3f(b.x, y1, b.z); rlTexCoord2f(u0, v0); rlVertex3f(a.x, y1, a.z);
    rlEnd(); rlSetTexture(0);
  }
  void Floor(Texture2D tx, float x0, float x1, float z0, float z1, float y, float tile, Color tint) {
    rlSetTexture(tx.id); rlBegin(RL_QUADS); rlColor4ub(tint.r, tint.g, tint.b, 255);
    rlTexCoord2f(0, 0); rlVertex3f(x0, y, z0); rlTexCoord2f(0, (z1 - z0) / tile); rlVertex3f(x0, y, z1); rlTexCoord2f((x1 - x0) / tile, (z1 - z0) / tile); rlVertex3f(x1, y, z1); rlTexCoord2f((x1 - x0) / tile, 0); rlVertex3f(x1, y, z0);
    rlEnd(); rlSetTexture(0);
  }
  void DrawPins(const PinSet& ps, float lx, bool casters, bool skip0 = false, float lift = 0) {
    for (int i = 0; i < 10; i++) {
      const PinB& q = ps.p[i]; if (q.st == 3 || (skip0 && i == 0)) continue;
      float up = (q.st == 0 && !q.inPit) ? lift : 0;   // only pins that are standing are lifted
      float wob = 0; if (q.st == 0 && q.wobT > 0) { float a = 1.4f - q.wobT; wob = q.wobA * sinf(40 * a) * expf(-2.2f * a); }
      float tl = q.st == 0 ? wob : q.tilt; Vector3 ax = { q.dz, 0, -q.dx }; if (q.st == 0 && q.wobT <= 0) ax = { 1, 0, 0 };
      Matrix m = MatrixMultiply(MatrixRotate(ax, tl), MatrixTranslate(lx + q.x, q.y + up + (q.st == 0 ? 0.f : 0.058f * sinf(q.tilt)), q.z));
      DrawProp(props.pin, m);
      if (casters && q.st == 0) lit.Caster({ lx + q.x, 0, q.z }, 0.07f);
    }
  }
  void DrawBall(const Ball& b, float lx, Color c, bool caster) {
    Matrix bm = MatrixMultiply(MatrixRotateX(b.rot), MatrixTranslate(lx + b.x, b.y, b.z));
    lit.Draw(prim.sphere, MatrixMultiply(MatrixScale(BALL_R * 2, BALL_R * 2, BALL_R * 2), bm), c);
    const Vector3 H[3] = { { 0.03f, 0.06f, -0.085f }, { -0.03f, 0.06f, -0.085f }, { 0, 0.0f, -0.1f } };
    for (auto& h : H) { Vector3 w = Vector3Transform(h, bm); lit.Draw(prim.sphere, TRS(w, { 0, 0, 0 }, { 0.03f, 0.03f, 0.03f }), Hex(0x111111)); }
    if (caster) lit.Caster({ lx + b.x, 0, b.z }, 0.1f);
  }
  int slotN = 4;   // every person in the alley gets their own mesh, in the order they are drawn
  void Person(float x, float z, float yaw, const char* clip, float t, unsigned hsh, Color shirt, const char* clip2 = nullptr, float t2 = 0, float mix = 0, bool scrub2 = false, Color hat = BLANK, const Ball* carry = nullptr, Color ballCol = WHITE, bool scrub = false) {
    if (g_dbg == 37) return;   // debug: no people (to time them)
    PersonPose q; q.slot = heroDraw ? 62 : std::min(slotN++, 61); q.lowRate = !heroDraw; q.pos = { x, personY, z }; q.yaw = yaw; q.c = shirt; q.hsh = hsh; q.height = 1.72f + (hsh % 5) * 0.025f; q.clip = clip; q.t = t; q.scrub = scrub; q.clip2 = clip2; q.t2 = t2; q.scrub2 = scrub2; q.mix = mix;
    Matrix wm = MatrixIdentity(), hm = MatrixIdentity(); q.wrist = &wm; q.headM = &hm;
    if (!DrawPersonPose(q)) return;
    if (hat.a) { Vector3 o = { hm.m12, hm.m13, hm.m14 }; lit.Draw(prim.cone, TRS({ o.x, o.y + 0.07f, o.z }, { 0, 0, 0 }, { 0.15f, 0.27f, 0.15f }), hat); lit.Draw(prim.sphere, TRS({ o.x, o.y + 0.35f, o.z }, { 0, 0, 0 }, { 0.05f, 0.05f, 0.05f }), WHITE); }
    if (carry) { Vector3 o = { wm.m12, wm.m13 - 0.1f, wm.m14 }; lit.Draw(prim.sphere, TRS(o, { 0, 0, 0 }, { BALL_R * 2, BALL_R * 2, BALL_R * 2 }), ballCol); }
  }
  void Balloons(float x, float z, int n, float seed) {
    const unsigned C[] = { 0xff4d6d, 0xffd43b, 0x4dabf7, 0x51cf66, 0xcc5de8, 0xff922b };
    for (int i = 0; i < n; i++) {
      float a = seed + i * 1.7f, bx = x + sinf(a * 2.1f) * 0.45f, bz = z + cosf(a * 1.3f) * 0.3f, by = 2.05f + (i % 3) * 0.28f + 0.05f * sinf(time * 1.3f + a);
      lit.Draw(prim.sphere, TRS({ bx, by, bz }, { 0, 0, 0 }, { 0.27f, 0.33f, 0.27f }), Hex(C[i % 6]));
      lit.Draw(prim.cone, TRS({ bx, by - 0.2f, bz }, { PI, 0, 0 }, { 0.05f, 0.05f, 0.05f }), Hex(C[i % 6]));
      Limb({ bx, by - 0.2f, bz }, { x + sinf(a) * 0.08f, 0.62f, z }, 0.004f, Hex(0xe9ecef));
    }
  }

  // a real bumper: a grey rail with a chrome top bar over each gutter on a dark base, with posts. The ball meets its inner face at BUMP_IN: that is the edge the physics uses.
  void DrawBumper(float lx, int sd, bool posts) {
    float cx = lx + sd * (BUMP_IN + 0.045f), zc = BUMP_END / 2;
    lit.Draw(prim.cube, TRS({ cx, 0.07f, zc }, { 0, 0, 0 }, { 0.09f, 0.14f, BUMP_END }), Hex(0x9aa2b0));                           // the rail
    lit.Draw(prim.cyl, TRS({ cx, 0.145f, zc }, { PI / 2, 0, 0 }, { 0.05f, BUMP_END, 0.05f }), Hex(0xeef1f6));                       // the chrome bar on top
    if (!posts) return;   // the far lanes are only a rail and a bar
    lit.Draw(prim.cube, TRS({ cx, -0.035f, zc }, { 0, 0, 0 }, { 0.13f, 0.06f, BUMP_END }), Hex(0x1c1e26));                           // the base, down in the gutter
    lit.Draw(prim.cube, TRS({ lx + sd * (BUMP_IN - 0.002f), 0.045f, zc }, { 0, 0, 0 }, { 0.008f, 0.04f, BUMP_END }), Hex(0x23262f));   // a dark band along its inner face
    if (std::abs((lx / PITCH)) <= 2.1f) for (float z = 0.5f; z < BUMP_END; z += 3.0f) lit.Draw(prim.cube, TRS({ cx, 0.07f, z }, { 0, 0, 0 }, { 0.105f, 0.15f, 0.06f }), Hex(0x2f333d));   // the posts
  }
  void RackBall(float x, float y, float z, Color c, bool holes) {
    lit.Draw(prim.sphere, TRS({ x, y, z }, { 0, 0, 0 }, { BALL_R * 2, BALL_R * 2, BALL_R * 2 }), c);
    if (holes) for (const Vector3 h : { Vector3{ 0.03f, 0.06f, -0.085f }, Vector3{ -0.03f, 0.06f, -0.085f }, Vector3{ 0, 0.0f, -0.1f } }) lit.Draw(prim.sphere, TRS({ x + h.x, y + h.y, z + h.z }, { 0, 0, 0 }, { 0.03f, 0.03f, 0.03f }), Hex(0x111111));
  }
  // the ball return: a beige hood with a dark mouth where the balls come out, and a rack of two purple tubes that holds them, with a chrome hand rail beside it
  void DrawBallReturn(float bx, int k) {
    const float hz = -0.95f, rz = hz - 0.36f; const Color hood = Hex(0xdcd6c6), rim = Hex(0xc4bdab), dark = Hex(0x17151c), tube = Hex(0x7d2b86), chrome = Hex(0xe3e7ee);
    lit.Draw(prim.cube, TRS({ bx, 0.37f, hz }, { 0, 0, 0 }, { 0.52f, 0.74f, 0.66f }), hood);
    lit.Draw(prim.cube, TRS({ bx, 0.755f, hz }, { 0, 0, 0 }, { 0.55f, 0.03f, 0.69f }), rim);
    lit.Draw(prim.cube, TRS({ bx, 0.5f, hz - 0.335f }, { 0, 0, 0 }, { 0.38f, 0.34f, 0.015f }), dark);
    for (int sd = -1; sd <= 1; sd += 2) {
      lit.Draw(prim.cyl, TRS({ bx + sd * 0.215f, 0.56f, rz - 0.45f }, { PI / 2, 0, 0 }, { 0.055f, 0.9f, 0.055f }), tube);       // the rack tubes
      lit.Draw(prim.cyl, TRS({ bx + sd * 0.215f, 0.28f, rz - 0.88f }, { 0, 0, 0 }, { 0.04f, 0.56f, 0.04f }), Hex(0x2a2a33));  // their legs
    }
    lit.Draw(prim.cyl, TRS({ bx, 0.56f, rz - 0.9f }, { 0, 0, PI / 2 }, { 0.055f, 0.48f, 0.055f }), tube);                        // the curved end of the rack
    lit.Draw(prim.cube, TRS({ bx, 0.5f, rz - 0.45f }, { 0, 0, 0 }, { 0.38f, 0.03f, 0.9f }), dark);
    const unsigned BC[] = { 0xc92a2a, 0x2b8a3e, 0x1c7ed6, 0x20c997, 0xd6336c, 0x7048e8, 0xf08c00 };
    for (int i = 0; i < 3; i++) for (int j = 0; j < 2; j++) RackBall(bx + (j ? 0.1085f : -0.1085f), 0.625f, rz - 0.13f - i * 0.25f, Hex(BC[(k + 8 + i * 2 + j) % 7]), std::abs(k) <= 1);
    lit.Draw(prim.cyl, TRS({ bx + 0.3f, 0.45f, hz + 0.25f }, { 0, 0, 0 }, { 0.03f, 0.9f, 0.03f }), chrome);                       // the hand rail
    lit.Draw(prim.cyl, TRS({ bx + 0.3f, 0.9f, hz - 0.22f }, { PI / 2, 0, 0 }, { 0.03f, 0.95f, 0.03f }), chrome);
  }
  // behind the approach (the flyover shows it): tables with red bases and cream tops, navy benches with green backs, score consoles on posts, and round racks of balls
  void DrawSeating() {
    const Color navy = Hex(0x232c47), green = Hex(0x8ec63f), cream = Hex(0xf1e9d8), red = Hex(0xb3262e), steel = Hex(0x30343f), black = Hex(0x15151b);
    for (int j = -2; j <= 3; j++) {
      float gx = -PITCH / 2 + 3.1f * j, gz = -9.0f;
      lit.Draw(prim.cube, TRS({ gx, 0.34f, gz }, { 0, 0, 0 }, { 0.5f, 0.68f, 0.25f }), red);
      lit.Draw(prim.cube, TRS({ gx, 0.70f, gz }, { 0, 0, 0 }, { 1.3f, 0.04f, 0.84f }), red);
      lit.Draw(prim.cube, TRS({ gx, 0.73f, gz }, { 0, 0, 0 }, { 1.24f, 0.03f, 0.78f }), cream);
      for (int sd = -1; sd <= 1; sd += 2) {
        float bx = gx + sd * 1.05f;
        lit.Draw(prim.cube, TRS({ bx, 0.2f, gz }, { 0, 0, 0 }, { 0.46f, 0.4f, 1.15f }), steel);
        lit.Draw(prim.cube, TRS({ bx, 0.44f, gz }, { 0, 0, 0 }, { 0.5f, 0.1f, 1.2f }), navy);
        lit.Draw(prim.cube, TRS({ bx + sd * 0.27f, 0.72f, gz }, { 0, 0, 0 }, { 0.12f, 0.6f, 1.2f }), navy);
        lit.Draw(prim.cube, TRS({ bx + sd * 0.27f, 1.04f, gz }, { 0, 0, 0 }, { 0.14f, 0.07f, 1.2f }), green);
        lit.Draw(prim.cube, TRS({ bx - sd * 0.255f, 0.44f, gz }, { 0, 0, 0 }, { 0.03f, 0.11f, 1.2f }), green);
      }
      float cz = -6.3f; lit.Draw(prim.cyl, TRS({ gx, 0.5f, cz }, { 0, 0, 0 }, { 0.07f, 1.0f, 0.07f }), black);   // a score console on its post
      lit.Draw(prim.cube, TRS({ gx, 1.05f, cz }, { -0.5f, 0, 0 }, { 0.46f, 0.3f, 0.08f }), black);
      lit.Draw(prim.cube, TRS({ gx, 1.05f, cz + 0.045f }, { -0.5f, 0, 0 }, { 0.38f, 0.22f, 0.01f }), Hex(0x3aa0ff));
    }
    for (int sd = -1; sd <= 1; sd += 2) {   // a tall round rack of balls at each end
      float rx = sd * 10.2f, rz = -8.5f; const unsigned BC[] = { 0xc92a2a, 0x2b8a3e, 0x1c7ed6, 0x20c997, 0xd6336c, 0x7048e8, 0xf08c00 };
      lit.Draw(prim.cyl, TRS({ rx, 0.75f, rz }, { 0, 0, 0 }, { 0.12f, 1.5f, 0.12f }), steel);
      for (int t = 0; t < 3; t++) {
        lit.Draw(prim.cyl, TRS({ rx, 0.35f + 0.45f * t, rz }, { 0, 0, 0 }, { 0.95f, 0.04f, 0.95f }), Hex(0xe9ecef));
        for (int b = 0; b < 7; b++) { float a = b * 0.8976f + t * 0.4f; RackBall(rx + cosf(a) * 0.34f, 0.35f + 0.45f * t + 0.02f + BALL_R, rz + sinf(a) * 0.34f, Hex(BC[(b + t + (sd > 0)) % 7]), false); }
      }
    }
  }

  Mesh sweepMesh{}, tableMesh{};
  void DrawSweepBar(float lx, Vector3 p) {   // p: the middle of the board's bottom edge
    if (!sweepMesh.vertexCount) { MeshBuilder mb;
      mb.Add(prim.rbox, TRS({ 0, 0.14f, 0 }, { 0, 0, 0 }, { 1.14f, 0.26f, 0.05f }), Hex(0x454c5c));        // the board
      mb.Add(prim.rbox, TRS({ 0, 0.02f, 0 }, { 0, 0, 0 }, { 1.15f, 0.04f, 0.07f }), Hex(0x15161c));        // its rubber edge
      mb.Add(prim.rbox, TRS({ 0, 0.2f, -0.028f }, { 0, 0, 0 }, { 1.0f, 0.05f, 0.01f }), Hex(0xe0b020));    // a yellow stripe
      sweepMesh = mb.Build(); }
    DrawProp(sweepMesh, MatrixTranslate(lx, p.y, p.z));
    for (int sd = -1; sd <= 1; sd += 2) lit.Draw(prim.cyl, Rod({ lx + sd * 0.53f, p.y + 0.24f, p.z }, { lx + sd * 0.6f, 1.62f, 20.42f }, 0.044f), Hex(0x9aa3b4));   // the arms, from the machine
  }
  // the setting table (the "deck" of a real machine): a steel frame with a cup over every spot, the pin's head goes up into it and a pair of tongs under
  // it closes on the neck. It comes straight down out of the machine, lifts the standing pins clear of the rake, puts them back, and lowers each fresh rack
  void DrawSetTable(float lx, float lift, float tongs) {
    if (lift > PinCycle::TP - 0.01f) return;   // parked up in the machine, behind the masking
    float y = 0.3f + lift;
    if (!tableMesh.vertexCount) { MeshBuilder mb;
      const Color plate = Hex(0xb6bdc9), dark = Hex(0x30343e), cup = Hex(0x6c7486), frame = Hex(0x9aa3b4);
      mb.Add(prim.rbox, TRS({ 0, 0, 18.68f }, { 0, 0, 0 }, { 1.02f, 0.035f, 1.0f }), plate);
      mb.Add(prim.rbox, TRS({ 0, 0.2f, 18.68f }, { 0, 0, 0 }, { 0.98f, 0.03f, 0.96f }), Hex(0x8d96a8));   // the upper deck the pins are loaded into
      for (int i = 0; i < 10; i++) { float hx, hz; PinSet::Home(i, hx, hz);
        mb.Add(prim.cyl, TRS({ hx, 0.012f, hz }, { 0, 0, 0 }, { 0.1f, 0.012f, 0.1f }), dark);                 // the hole the head goes up through
        mb.Add(prim.cyl, TRS({ hx, 0.02f, hz }, { 0, 0, 0 }, { 0.085f, 0.18f, 0.085f }), cup); }              // its cup, up to the upper deck
      for (int sd = -1; sd <= 1; sd += 2) {
        mb.Add(prim.rbox, TRS({ sd * 0.5f, 0.1f, 18.68f }, { 0, 0, 0 }, { 0.04f, 0.24f, 1.0f }), frame);       // the side frames
        mb.Add(prim.cyl, Rod({ sd * 0.45f, 0.2f, 19.12f }, { sd * 0.45f, 0.2f, 20.42f }, 0.04f), frame); }    // and the arms back into the machine
      mb.Add(prim.rbox, TRS({ 0, 0.2f, 18.19f }, { 0, 0, 0 }, { 0.98f, 0.035f, 0.02f }), Hex(0xe0b020));      // a yellow hazard edge along the upper deck
      tableMesh = mb.Build(); }
    DrawProp(tableMesh, MatrixTranslate(lx, y, 0));
    for (int sd = -1; sd <= 1; sd += 2) lit.Draw(prim.cyl, Rod({ lx + sd * 0.45f, y + 0.2f, 19.12f }, { lx + sd * 0.45f, 1.45f, 19.12f }, 0.045f), Hex(0x9aa3b4));   // the lift rods up into the machine
    if (tongs >= 0) {   // your lane, up close: the tongs under every cup open and close on the necks
      float o = Lerp(0.072f, 0.037f, tongs);
      for (int i = 0; i < 10; i++) { float hx, hz; PinSet::Home(i, hx, hz);
        for (int sd = -1; sd <= 1; sd += 2) lit.Draw(prim.cube, TRS({ lx + hx + sd * o, y - 0.035f, hz }, { 0, 0, 0 }, { 0.026f, 0.06f, 0.07f }), Hex(0x3b4150)); }
    }
  }
  // ten spare pins standing on the machine's own table, waiting to be set: one mesh, a lighter version of the real pin
  Mesh rackMesh{};
  const Mesh& RackMesh() {
    if (!rackMesh.vertexCount) {
      std::vector<Vector2> pr = { { 0, 0 }, { 0.026f, 0 }, { 0.04f, 0.02f }, { 0.058f, 0.09f }, { 0.0605f, 0.13f }, { 0.052f, 0.19f }, { 0.032f, 0.25f }, { 0.0235f, 0.28f }, { 0.029f, 0.32f }, { 0.032f, 0.35f }, { 0.024f, 0.375f }, { 0, 0.383f } };
      MeshBuilder mb;
      for (int i = 0; i < 10; i++) { float hx, hz; PinSet::Home(i, hx, hz);
        mb.Lathe(pr, 14, [](float y, int) { return (y > 0.24f && y < 0.29f) ? Color{ 214, 40, 50, 255 } : Color{ 250, 250, 246, 255 }; }, MatrixTranslate(hx * 0.95f, 0, (hz - HEAD_Z) * 0.95f)); }
      rackMesh = mb.Build();
    }
    return rackMesh;
  }
  // the end of a lane, built like a real one: the deck flanked by steel kickback plates, an open pit with its black cushion, and the pinsetter machine above it
  Mesh endsMesh[2] = {};   // [0] everything, [1] only what stands above the floor (for the lanes' reflection)
  const Mesh& EndsMesh(bool upper) {
    Mesh& em = endsMesh[upper ? 1 : 0];
    if (em.vertexCount) return em;
    const Color plate = Hex(0xa9b1c0), steel = Hex(0x8d96a8), inner = Hex(0x596172);
    MeshBuilder mb;
    for (int k = LMIN; k <= LMAX; k++) {
      float lx = LaneX(k);
      for (int sd = (k == LMIN ? -1 : 1); sd <= 1; sd += 2) {
        // the kickbacks: the walls between two pin decks. Low beside the front pins, full height from the back row to the machine,
        // so every deck is its own lit box (and a pin that flies sideways bounces back in)
        float x = lx + sd * PITCH / 2;
        const Color kb = Hex(0x262a38), trim = Hex(0x8d96a8);
        mb.Add(prim.rbox, TRS({ x, 0.21f, 18.175f }, { 0, 0, 0 }, { 0.08f, 0.58f, 0.85f }), kb);
        mb.Add(prim.rbox, TRS({ x, upper ? 0.49f : 0.315f, 19.475f }, { 0, 0, 0 }, { 0.08f, upper ? 0.98f : 1.33f, 1.75f }), kb);
        mb.Add(prim.rbox, TRS({ x, 0.51f, 18.175f }, { 0, 0, 0 }, { 0.1f, 0.03f, 0.87f }), trim);
        mb.Add(prim.rbox, TRS({ x, 0.99f, 19.475f }, { 0, 0, 0 }, { 0.1f, 0.03f, 1.77f }), trim);
        mb.Add(prim.rbox, TRS({ x, 0.75f, 18.6f }, { 0, 0, 0 }, { 0.1f, 0.5f, 0.03f }), trim);
      }
      if (!upper) {   // the pit: a short black belt that carries the pins back into the machine
        mb.Add(prim.cube, TRS({ lx, -0.375f, 19.925f }, { 0, 0, 0 }, { PITCH - 0.08f, 0.05f, 0.85f }), Hex(0x1c1d26));
        for (int r = 0; r < 6; r++) mb.Add(prim.cube, TRS({ lx, -0.345f, 19.56f + r * 0.14f }, { 0, 0, 0 }, { PITCH - 0.1f, 0.012f, 0.03f }), Hex(0x2a2c38));
      }
      {   // the pit curtain: heavy black padded drapes hanging from the machine to the pit floor, in folds
        for (int f = 0; f < 12; f++) { float fx = lx - (PITCH - 0.1f) / 2 + (f + 0.5f) * (PITCH - 0.1f) / 12;
          mb.Add(prim.rbox, TRS({ fx, upper ? 0.49f : 0.315f, 20.33f - (f % 2) * 0.03f }, { 0, 0, 0 }, { (PITCH - 0.1f) / 12 + 0.01f, upper ? 0.98f : 1.33f, 0.06f }), f % 2 ? Hex(0x1b1c24) : Hex(0x24252f)); }
      }
      // the pinsetter, built around an open front: a top block, a beam under the opening, a pillar each side, a lit back wall inside
      mb.Add(prim.rbox, TRS({ lx, 2.33f, 21.0f }, { 0, 0, 0 }, { PITCH - 0.03f, 1.05f, 1.3f }), steel);
      mb.Add(prim.rbox, TRS({ lx, 1.1f, 21.0f }, { 0, 0, 0 }, { PITCH - 0.03f, 0.25f, 1.3f }), steel);
      for (int sd = -1; sd <= 1; sd += 2) mb.Add(prim.rbox, TRS({ lx + sd * (0.57f + (PITCH / 2 - 0.57f) / 2), 1.5f, 21.0f }, { 0, 0, 0 }, { PITCH / 2 - 0.57f, 0.62f, 1.3f }), steel);
      mb.Add(prim.cube, TRS({ lx, 1.5f, 21.62f }, { 0, 0, 0 }, { 1.16f, 0.62f, 0.04f }), inner);
      mb.Add(prim.cube, TRS({ lx, 1.225f, 21.0f }, { 0, 0, 0 }, { 1.12f, 0.03f, 1.25f }), Hex(0xb6bdc9));   // the machine's table, with the next rack on it
      if (!upper && std::abs(k) <= 3) mb.Add(RackMesh(), MatrixTranslate(lx, 1.24f, 20.5f));
      mb.Add(prim.rbox, TRS({ lx, 1.235f, 20.34f }, { 0, 0, 0 }, { PITCH - 0.03f, 0.05f, 0.04f }), Hex(0xe0b020));   // a hazard stripe along the lip
      mb.Add(prim.rbox, TRS({ lx, 2.4f, 20.34f }, { 0, 0, 0 }, { 1.3f, 0.3f, 0.03f }), Hex(0x6a7283));                  // a vent panel
      for (int v = -5; v <= 5; v++) mb.Add(prim.cube, TRS({ lx + v * 0.11f, 2.4f, 20.32f }, { 0, 0, 0 }, { 0.05f, 0.22f, 0.01f }), Hex(0x3b4150));
    }
    em = mb.Build(); return em;
  }
  // a thin rod from a to b (one draw)
  static Matrix Rod(Vector3 a, Vector3 b, float d) {
    Vector3 v = Vector3Subtract(b, a); float L = Vector3Length(v); if (L < 1e-4f) return MatrixScale(0, 0, 0);
    Vector3 y = Vector3Scale(v, 1 / L), x = Vector3Normalize(Vector3CrossProduct(fabsf(y.y) < 0.99f ? Vector3{ 0, 1, 0 } : Vector3{ 1, 0, 0 }, y)), z = Vector3CrossProduct(x, y);
    return Matrix{ x.x * d, y.x * L, z.x * d, a.x, x.y * d, y.y * L, z.y * d, a.y, x.z * d, y.z * L, z.z * d, a.z, 0, 0, 0, 1 };
  }
  // the masking units: one mural across every lane, hanging just in front of the head pins (the machines sit behind it), as in a real centre:
  // the parked rake shows under its lower edge, the parked table is hidden behind it and comes down into view
  void DrawMasking() {
    const float PX = LaneX(LMAX) + PITCH / 2, MZ = 17.98f;
    lit.Draw(prim.cube, TRS({ 0, 2.0f, MZ + 0.06f }, { 0, 0, 0 }, { PX * 2, 1.62f, 0.1f }), Hex(0x0b0820));   // the frame behind it
    if (masking.id) Quad(masking, { PX, 0, MZ }, { -PX, 0, MZ }, 1.25f, 2.75f, 0, 1, 0, 1, Color{ 225, 222, 235, 255 });
    else lit.Draw(prim.cube, TRS({ 0, 2.0f, MZ }, { 0, 0, 0 }, { PX * 2, 1.5f, 0.02f }), Hex(0x3a1f6e));
    lit.Draw(prim.cube, TRS({ 0, 1.23f, MZ + 0.02f }, { 0, 0, 0 }, { PX * 2, 0.05f, 0.14f }), Hex(0x15121f));   // its bottom rail (the deck lights hide behind it)
  }
  // the capping between two lanes: a raised, glossy dark strip from the foul line to the pin deck (the ball return track runs under it)
  Mesh cappingMesh{};
  const Mesh& CappingMesh() {
    if (!cappingMesh.vertexCount) { MeshBuilder mb;
      for (int k = LMIN; k <= LMAX + 1; k++) { float x = LaneX(k) - PITCH / 2;
        mb.Add(prim.rbox, TRS({ x, 0.0f, 8.85f }, { 0, 0, 0 }, { 0.3f, 0.07f, 17.8f }), Hex(0x24262f)); }
      cappingMesh = mb.Build(); }
    return cappingMesh;
  }
  // the ball returns, at the back of the approach between two lanes: a rounded grey hood the balls come up through, its dark mouth,
  // and a chrome rack out toward the seats inside a black bumper loop, with a few balls waiting. All of them are one mesh (one draw)
  Mesh returnsMesh{};
  const Mesh& ReturnsMesh() {
    if (!returnsMesh.vertexCount) { MeshBuilder mb;
      const Color body = Hex(0x8f959e), base = Hex(0x2a2b31), dark = Hex(0x15161b), chrome = Hex(0xd9dee6), black = Hex(0x1d1e24);
      const unsigned BC[] = { 0xc92a2a, 0x2b8a3e, 0x1c7ed6, 0x20c997, 0xd6336c, 0x7048e8, 0xf08c00 };
      for (int k = LMIN; k < LMAX; k++) {
        float bx = LaneX(k) + PITCH / 2, hz = -5.0f, r0 = hz - 0.34f, r1 = hz - 1.2f, rw = 0.075f;
        mb.Add(prim.rbox, TRS({ bx, 0.07f, hz }, { 0, 0, 0 }, { 0.62f, 0.14f, 0.8f }), base);
        mb.Add(prim.rbox, TRS({ bx, 0.46f, hz + 0.04f }, { 0, 0, 0 }, { 0.54f, 0.66f, 0.72f }), body);
        mb.Add(prim.rbox, TRS({ bx, 0.82f, hz + 0.12f }, { 0.25f, 0, 0 }, { 0.5f, 0.2f, 0.6f }), body);        // the rounded top, sloping back
        mb.Add(prim.rbox, TRS({ bx, 0.56f, hz - 0.32f }, { 0, 0, 0 }, { 0.34f, 0.38f, 0.04f }), dark);          // the mouth the balls roll out of
        for (int sd = -1; sd <= 1; sd += 2) {
          mb.Add(prim.cyl, Rod({ bx + sd * rw, 0.52f, r0 }, { bx + sd * rw, 0.52f, r1 }, 0.035f), chrome);     // the rails the balls sit on
          mb.Add(prim.cyl, Rod({ bx + sd * 0.3f, 0.47f, r0 + 0.04f }, { bx + sd * 0.3f, 0.47f, r1 }, 0.05f), black);   // the bumper loop
          mb.Add(prim.cyl, Rod({ bx + sd * 0.2f, 0, r1 + 0.12f }, { bx + sd * 0.2f, 0.47f, r1 + 0.12f }, 0.04f), black); // its legs
        }
        for (int s = 0; s < 6; s++) { float a0 = PI * s / 6, a1 = PI * (s + 1) / 6;   // round the far end
          mb.Add(prim.cyl, Rod({ bx + cosf(a0) * rw, 0.52f, r1 - sinf(a0) * rw }, { bx + cosf(a1) * rw, 0.52f, r1 - sinf(a1) * rw }, 0.035f), chrome);
          mb.Add(prim.cyl, Rod({ bx + cosf(a0) * 0.3f, 0.47f, r1 - sinf(a0) * 0.3f }, { bx + cosf(a1) * 0.3f, 0.47f, r1 - sinf(a1) * 0.3f }, 0.05f), black); }
        for (int i = 0; i < 3; i++) { float z = r0 - 0.16f - i * 0.225f, y = 0.52f + 0.0175f + sqrtf(BALL_R * BALL_R - rw * rw);
          mb.Add(prim.sphere, TRS({ bx, y, z }, { 0, 0, 0 }, { BALL_R * 2, BALL_R * 2, BALL_R * 2 }), Hex(BC[(k + 8 + i * 2) % 7]));
          for (const Vector3 h : { Vector3{ 0.03f, 0.06f, -0.085f }, Vector3{ -0.03f, 0.06f, -0.085f }, Vector3{ 0, 0.0f, -0.1f } }) mb.Add(prim.sphere, TRS({ bx + h.x, y + h.y, z + h.z }, { 0, 0, 0 }, { 0.03f, 0.03f, 0.03f }), Hex(0x111111)); }
      }
      returnsMesh = mb.Build(); }
    return returnsMesh;
  }
  // what moves at the end of a lane: its rake and, when it is out of the machine, the setting table
  void DrawLaneEnd(float lx, const PinCycle& c, bool close) {
    Vector2 r = c.Rake(); DrawSweepBar(lx, { 0, r.x, r.y });
    DrawSetTable(lx, c.Table(), close && c.On() ? c.Tongs() : -1.f);
  }
  // ---------------------------------------------------------------- the building
  void DrawHall(Color) {
    // the floor outside the lanes is carpet with neon shapes; the approaches are polished wood
    if (carpet.id) {   // the carpet everywhere except the pits: those are open recesses behind the pin decks
      const float PX = LaneX(LMAX) + PITCH / 2; Color cc = Color{ 150, 150, 175, 255 };
      Floor(carpet, -24, -PX, -16, 28, -0.04f, 3.5f, cc); Floor(carpet, PX, 24, -16, 28, -0.04f, 3.5f, cc); Floor(carpet, -PX, PX, -16, -6.6f, -0.04f, 3.5f, cc); Floor(carpet, -PX, PX, 20.35f, 28, -0.04f, 3.5f, cc);
    } else lit.Draw(prim.plane, TRS({ 0, -0.04f, 6 }, { 0, 0, 0 }, { 48, 1, 44 }), Hex(0x1a1033));
    { const float PX = LaneX(LMAX) + PITCH / 2; lit.Draw(prim.cube, TRS({ 0, -0.13f, 9.75f }, { 0, 0, 0 }, { PX * 2, 0.04f, 19.5f }), Hex(0x0d0d14)); }   // the bed under the lanes (seen down the gutters)
    lit.Rough(0.12f); lit.Pattern(PAT_LANE); lit.Draw(prim.cube, TRS({ 0, -0.02f, -3.3f }, { 0, 0, 0 }, { PITCH * 11 + 0.6f, 0.04f, 6.6f }), Hex(0xcf9658)); lit.Pattern(PAT_NONE); lit.Rough(0.5f);
    for (float z : { -1.5f, -2.6f }) for (int k = LMIN; k <= LMAX; k++) for (int d = -1; d <= 1; d++) lit.Draw(prim.cyl, TRS({ LaneX(k) + d * 0.16f, 0.0f, z }, { 0, 0, 0 }, { 0.05f, 0.005f, 0.05f }), Hex(0x2b2b30));   // stance dots
    for (int k = LMIN; k <= LMAX; k++) {
      float lx = LaneX(k);
      lit.Rough(0.08f); lit.Pattern(PAT_LANE); lit.Draw(prim.cube, TRS({ lx, -0.01f, 9.75f }, { 0, 0, 0 }, { 1.05f, 0.02f, 19.5f }), Hex(0xe0a865)); lit.Pattern(PAT_NONE); lit.Rough(0.5f);
      for (int s = -1; s <= 1; s += 2) lit.Draw(prim.cube, TRS({ lx + s * 0.65f, -0.07f, 9.75f }, { 0, 0, 0 }, { 0.25f, 0.02f, 19.5f }), Hex(0x14141c));   // gutters
      lit.Draw(prim.cube, TRS({ lx, 0.003f, 0.0f }, { 0, 0, 0 }, { 1.05f, 0.012f, 0.05f }), Hex(0xd7263d));   // foul line
      if (k == 0 ? Bump() : lanes[k - LMIN].bump) for (int sd = -1; sd <= 1; sd += 2) DrawBumper(lx, sd, std::abs(k) <= 3);
      for (int i = -3; i <= 3; i++) lit.Draw(prim.cone, TRS({ lx + i * 0.12f, 0.005f, 4.6f + fabsf((float)i) * 0.3f }, { PI / 2, 0, 0 }, { 0.04f, 0.12f, 0.01f }), Hex(0x5b2d7a));   // the arrows
      { Lane& L = lanes[k - LMIN]; DrawLaneEnd(lx, L.cy, k == 0); if (k == LMIN) { lit.Rough(0.4f); DrawProp(EndsMesh(false), MatrixIdentity()); lit.Rough(0.5f); } }
      lit.Draw(prim.cube, TRS({ lx, 3.5f, 21.9f }, { 0, 0, 0 }, { PITCH, 1.2f, 0.3f }), Hex(0x0f0c22));      // the masking unit over the machine
      lit.Draw(prim.cube, TRS({ lx, 3.3f, 0.93f }, { 0, 0, 0 }, { 1.32f, 0.78f, 0.06f }), Hex(0x15161c));   // the overhead score screen (a flat TV)
      lit.Draw(prim.cyl, TRS({ lx, 3.69f, 0.96f }, { 0, 0, 0 }, { 0.05f, 1.5f, 0.05f }), Hex(0x2a2a36));   // on a pole from the ceiling
      if (k == LMIN) { DrawProp(ReturnsMesh(), MatrixIdentity()); lit.Rough(0.15f); DrawProp(CappingMesh(), MatrixIdentity()); lit.Rough(0.5f); DrawMasking(); }   // ball returns, cappings, masking
    }
    // walls and ceiling
    lit.Draw(prim.cube, TRS({ 0, 5.3f, 6 }, { 0, 0, 0 }, { 50, 0.3f, 44 }), Hex(0x0b0918));
    lit.Draw(prim.cube, TRS({ 0, 3, 24.5f }, { 0, 0, 0 }, { 50, 7, 0.4f }), Hex(0x0c0a1e));
    for (int s = -1; s <= 1; s += 2) lit.Draw(prim.cube, TRS({ s * 13.5f, 3, 6 }, { 0, 0, 0 }, { 0.4f, 7, 44 }), Hex(0x100c26));
    lit.Draw(prim.cube, TRS({ 0, 3, -13.5f }, { 0, 0, 0 }, { 50, 7, 0.4f }), Hex(0x100c26));
  }
  void DrawGlow() {   // everything self-lit: neon, screens, signs
    rlDrawRenderBatchActive(); BeginBlendMode(BLEND_ADDITIVE);
    for (int i = 0; i < 6; i++) { float z = -2 + i * 4.6f; Color c = ColorFromHSV(fmodf(time * 12 + i * 55, 360), 0.75f, 1); DrawCube({ 0, 5.1f, z }, 26, 0.06f, 0.12f, Fade(c, 0.9f)); DrawCube({ 0, 5.1f, z + 0.5f }, 26, 0.04f, 0.04f, Fade(WHITE, 0.55f)); }
    for (int s = -1; s <= 1; s += 2) for (int i = 0; i < 9; i++) DrawCube({ s * 13.25f, 2.6f, -9 + i * 3.8f }, 0.06f, 4.2f, 0.12f, Fade(ColorFromHSV(fmodf(i * 40 + time * 20, 360), 0.8f, 1), 0.7f));
    for (int k = LMIN; k <= LMAX; k++) {
      float lx = LaneX(k); Color sc = k == 0 ? Hex(0x4dabff) : ColorFromHSV(fmodf(k * 61 + time * 6, 360), 0.45f, 0.9f);
      DrawCube({ lx, 3.3f, 0.895f }, 1.22f, 0.68f, 0.02f, Fade(sc, 0.16f + 0.07f * sinf(time * 3 + k)));   // the overhead score screen
      { const PinSet& mp = lanes[k - LMIN].pins; for (int i = 0; i < 10; i++) { float hx, hz; PinSet::Home(i, hx, hz); int r = 0, q = i; while (q > r) { r++; q -= r; }
          DrawCube({ lx + hx * 0.75f, 3.08f + r * 0.13f, 0.885f }, 0.085f, 0.085f, 0.01f, mp.Up(i) ? Fade(WHITE, 0.95f) : Fade(sc, 0.18f)); } }   // the pins on the monitor, live: standing ones lit, fallen ones dark
      DrawCube({ lx, 2.98f + fmodf(time * 0.5f + k * 0.13f, 1.f) * 0.64f, 0.88f }, 1.2f, 0.012f, 0.005f, Fade(sc, 0.35f));   // a scan line
      DrawCube({ lx, 0.01f, 9.85f }, 1.0f, 0.002f, 19.6f, Color{ 255, 238, 200, 10 });         // a sheen of light down the boards
      DrawCube({ lx, 1.775f, 20.4f }, 1.08f, 0.03f, 0.05f, Color{ 255, 250, 235, 235 });         // the lamp bar inside the machine's open front
      { float x = lx + PITCH / 2; Color nc = Fade(ColorFromHSV(fmodf(time * 18 + k * 33, 360), 0.7f, 1), 0.85f);   // a neon edge along the top of each kickback
        DrawCube({ x, 1.01f, 19.475f }, 0.035f, 0.02f, 1.75f, nc); DrawCube({ x, 0.53f, 18.175f }, 0.035f, 0.02f, 0.85f, nc); if (k == LMIN) { DrawCube({ lx - PITCH / 2, 1.01f, 19.475f }, 0.035f, 0.02f, 1.75f, nc); DrawCube({ lx - PITCH / 2, 0.53f, 18.175f }, 0.035f, 0.02f, 0.85f, nc); } }
      DrawCube({ lx, 0.015f, 18.75f }, 1.0f, 0.004f, 1.3f, Color{ 255, 244, 220, 12 });          // it floods the pin deck with light
    }
    for (int i = 0; i < 70; i++) {   // the mirror ball sparkles: each mirror tile catches the light in turn
      float y = 1 - 2 * (i + 0.5f) / 70, rr = sqrtf(1 - y * y), th = i * 2.39996f + time * 0.4f; Vector3 d = { cosf(th) * rr, y, sinf(th) * rr };
      float tw = fmaxf(0.f, sinf(time * 3.1f + i * 1.9f)); DrawCube({ d.x * 0.46f, 4.5f + d.y * 0.46f, 8.5f + d.z * 0.46f }, 0.07f, 0.07f, 0.07f, Fade(ColorFromHSV(fmodf(i * 31.f, 360), 0.25f, 1), 0.2f + 0.7f * tw * tw));
    }
    for (int i = 0; i < 44; i++) {   // the mirror ball's spots of light wander over the floor
      float a = i * 2.39996f + time * 0.33f, e = 0.5f + 0.38f * sinf(i * 1.7f + time * 0.4f), t = (4.5f - 0.02f) / sinf(e);
      Vector3 h = { cosf(a) * cosf(e) * t, 0.02f, 8.5f + sinf(a) * cosf(e) * t }; if (fabsf(h.x) > 13.2f || h.z < -13 || h.z > 24) continue;
      DrawCube(h, 0.42f, 0.01f, 0.42f, Fade(ColorFromHSV(fmodf(i * 23 + time * 35, 360), 0.55f, 1), 0.3f * (1 - t / 24)));
    }
    rlDrawRenderBatchActive(); EndBlendMode(); BeginBlendMode(BLEND_ALPHA);
    if (ads.id) for (int k = LMIN; k <= LMAX; k++) { float lx = LaneX(k), u0 = ((k + 5 + (int)time / 6) % 8) / 8.f; Quad(ads, { lx + 0.7f, 0, 21.2f }, { lx - 0.7f, 0, 21.2f }, 3.05f, 3.55f, u0, u0 + 0.125f, 0.05f, 0.95f, Color{ 235, 235, 235, 255 }); }
    if (neon.id) { rlDrawRenderBatchActive(); BeginBlendMode(BLEND_ADDITIVE); Quad(neon, { 4.2f, 0, 24.2f }, { -4.2f, 0, 24.2f }, 1.6f, 5.0f); rlDrawRenderBatchActive(); EndBlendMode(); BeginBlendMode(BLEND_ALPHA); }
  }
  void DrawParty(Lane& L) {
    float lx = LaneX(L.k);
    // banner over the lane, balloons by the ball return and floating down the lane, a table with the cake, presents
    if (banner.id) Quad(banner, { lx + 2.2f, 0, 8.5f }, { lx - 2.2f, 0, 8.5f }, 2.4f, 3.75f, 0, 1, 0, 1, WHITE);
    Balloons(lx + 0.85f, -1.6f, 7, 0.3f); Balloons(lx - 0.85f, -2.2f, 6, 2.1f); Balloons(lx + 0.4f, 5.0f, 4, 4.0f); Balloons(lx - 0.5f, 11.0f, 4, 5.5f);
    lit.Draw(prim.cube, TRS({ lx + 0.5f, 0.38f, -1.15f }, { 0, 0, 0 }, { 1.5f, 0.76f, 0.8f }), Hex(0xf1f3f5)); lit.Draw(prim.cube, TRS({ lx + 0.5f, 0.77f, -1.15f }, { 0, 0, 0 }, { 1.6f, 0.04f, 0.9f }), Hex(0xff6b9d));
    DrawModel("cake.glb", { lx + 0.5f, 0.79f, -1.15f }, 0.4f, 0.34f);
    const unsigned GC[] = { 0xff4d6d, 0x4dabf7, 0xffd43b, 0x51cf66 };
    for (int i = 0; i < 4; i++) { float gx = lx - 0.55f + i * 0.34f; lit.Draw(prim.cube, TRS({ gx, 0.14f, -0.55f }, { 0, 0.3f * i, 0 }, { 0.26f, 0.26f, 0.26f }), Hex(GC[i])); lit.Draw(prim.cube, TRS({ gx, 0.14f, -0.55f }, { 0, 0.3f * i, 0 }, { 0.04f, 0.27f, 0.27f }), WHITE); }
    rlDrawRenderBatchActive(); BeginBlendMode(BLEND_ADDITIVE); DrawSphere({ lx + 0.5f, 1.2f, -1.15f }, 0.3f + 0.03f * sinf(time * 14), Color{ 255, 190, 90, 40 }); rlDrawRenderBatchActive(); EndBlendMode(); BeginBlendMode(BLEND_ALPHA);
    // the friends: party hats, cheering when the birthday kid does well
    const unsigned HC[] = { 0xff4d6d, 0x4dabf7, 0xffd43b, 0x51cf66, 0xcc5de8 };
    struct G { float dx, z, yaw; unsigned h; };
    const G gs[] = { { 1.35f, -1.9f, -2.3f, 11 }, { 1.7f, -0.9f, -1.9f, 14 }, { -1.0f, -1.0f, 0.5f, 22 }, { -1.5f, -2.0f, 0.9f, 31 }, { 0.5f, -2.3f, 3.1f, 40 } };
    for (int i = 0; i < 5; i++) {
      bool hop = L.cheerT > 0; Color shirt = Hex(HC[(i + 2) % 5]);
      if (hop) Person(lx + gs[i].dx, gs[i].z, gs[i].yaw, "Wave", time * 1.1f + i * 0.4f, gs[i].h, shirt, nullptr, 0, 0, false, Hex(HC[i]));
      else Person(lx + gs[i].dx, gs[i].z, gs[i].yaw, "Idle_Neutral", time + i, gs[i].h, shirt, "Interact", fmodf(time * 0.35f + i * 0.2f, 1.f) * 0.5f, 0.55f, true, Hex(HC[i]));
    }
  }
  void DrawFood(Lane& L) {
    float lx = LaneX(L.k);
    lit.Draw(prim.cube, TRS({ lx, 0.4f, -1.5f }, { 0, 0, 0 }, { 2.1f, 0.8f, 0.95f }), Hex(0xf3ede2)); lit.Draw(prim.cube, TRS({ lx, 0.81f, -1.5f }, { 0, 0, 0 }, { 2.2f, 0.04f, 1.05f }), Hex(0xc92a2a));
    for (int i = -3; i <= 3; i++) lit.Draw(prim.cube, TRS({ lx + i * 0.3f, 0.835f, -1.5f }, { 0, 0, 0 }, { 0.15f, 0.005f, 1.05f }), WHITE);   // a checked cloth
    DrawModel("pizzabox.glb", { lx - 0.65f, 0.83f, -1.5f }, 0.2f, 0.3f); DrawModel("pizza.glb", { lx - 0.65f, 0.85f, -1.5f }, 0.2f, 0.035f); DrawModel("pizzabox.glb", { lx - 0.05f, 0.83f, -1.65f }, -0.3f, 0.3f); DrawModel("pizza.glb", { lx - 0.05f, 0.85f, -1.65f }, 0.5f, 0.035f);
    for (int i = 0; i < 3; i++) DrawModel("burger.glb", { lx + 0.45f + i * 0.22f, 0.83f, -1.3f - 0.1f * (i % 2) }, i, 0.15f);
    for (int i = 0; i < 3; i++) DrawModel("fries.glb", { lx + 0.55f + i * 0.2f, 0.83f, -1.75f }, 0.2f * i, 0.2f);
    const unsigned CC[] = { 0xe03131, 0x1c7ed6, 0xfab005, 0x37b24d };
    for (int i = 0; i < 4; i++) { Vector3 c = { lx - 0.9f + i * 0.28f, 0.83f, -1.15f }; lit.Draw(prim.cone, TRS({ c.x, c.y, c.z }, { 0, 0, 0 }, { 0.08f, 0.2f, 0.08f }), Hex(CC[i])); lit.Draw(prim.cyl, TRS({ c.x, c.y + 0.2f, c.z }, { 0, 0, 0 }, { 0.09f, 0.02f, 0.09f }), WHITE); lit.Draw(prim.cyl, TRS({ c.x + 0.01f, c.y + 0.2f, c.z }, { 0.2f, 0, 0 }, { 0.012f, 0.14f, 0.012f }), Hex(0xff6b6b)); }
    // four people eating: one on each side, one at the end
    struct G { float dx, z, yaw; unsigned h; };
    const G gs[] = { { -0.5f, -2.35f, 0.0f, 9 }, { 0.6f, -2.35f, 0.0f, 17 }, { -1.55f, -1.5f, 1.57f, 26 }, { 1.55f, -1.5f, -1.57f, 33 } };
    const unsigned SC[] = { 0x3b5bdb, 0xd9480f, 0x2b8a3e, 0x862e9c };
    for (int i = 0; i < 4; i++) Person(lx + gs[i].dx, gs[i].z, gs[i].yaw, "Idle_Neutral", time + i * 1.3f, gs[i].h, Hex(SC[i]), "Interact", fmodf(time * 0.28f + i * 0.31f, 1.f) * 0.45f + 0.1f, 0.6f, true);
  }
  void DrawBowlers() {
    for (auto& L : lanes) {
      if (L.k == 0 || L.kind == 1 || std::abs(L.k) == 5) continue; float lx = LaneX(L.k);
      if (L.kind == 0 && std::abs(L.k) == 1) {   // a friend watching
        { float sd = L.k < 0 ? -1.f : 1.f; Person(lx + sd * 1.0f, -1.9f, sd * -2.5f, "Idle_Neutral", time + L.k, L.hsh + 3, Hex(0x37474f), L.cheerT > 0 ? "Wave" : nullptr, time * 1.2f, L.cheerT > 0 ? 1.f : 0.f); }
      }
      float bx = lx + L.sx; Color hat = L.kind == 2 ? Hex(0xffd43b) : BLANK;
      bool carry = L.ph <= 2 && !L.rel;
      if (L.ph == 0) Person(bx, L.nz, 0, "Idle_Neutral", time + L.k, L.hsh, L.shirt, nullptr, 0, 0, false, hat, &L.ball, L.ballCol);
      else if (L.ph == 1) Person(bx, L.nz, 0, "Walk", time * 1.15f, L.hsh, L.shirt, nullptr, 0, 0, false, hat, &L.ball, L.ballCol);
      else if (L.ph == 2) Person(bx, L.nz, 0, "Walk", 0.2f, L.hsh, L.shirt, "Sword_Slash", 0.22f + Clamp(L.t / 0.7f, 0.f, 1.f) * 0.5f, 1.f, true, hat, carry ? &L.ball : nullptr, L.ballCol);
      else if (L.ph == 3) Person(bx, L.nz, 0, "Idle_Neutral", time + L.k, L.hsh, L.shirt, nullptr, 0, 0, false, hat);
      else if (L.ph == 4) { if (L.cheer) Person(bx, L.nz, 0, "Wave", time * 1.3f, L.hsh, L.shirt, nullptr, 0, 0, false, hat); else Person(bx, L.nz, 0, "Idle_Neutral", time + 2, L.hsh, L.shirt, nullptr, 0, 0, false, hat); }
      else Person(bx, L.nz, PI, "Walk", time * 1.1f, L.hsh, L.shirt, nullptr, 0, 0, false, hat);
    }
  }

  // ---------------------------------------------------------------- the frame
  void Draw() override { g_toonK = 1; DrawScene(); g_toonK = 1.4f; }
  void DrawScene() {
    LoadTex();
    Lane& M = Mine();
    // the camera is your eyes while you line the ball up: standing at the back of the approach, looking down your lane.
    // Then you step out of your head: the bowler walks up and throws, and the camera tracks the ball down the lane
    float bxw = -Clamp(bxs, -1.f, 1.f) * 0.42f, k = 3.0f, bank = 0; Shot S; bool direct = true;
    if (phase == "intro") S = introT < I_REL ? (introT < 3.0f ? IntroKey(introT) : WindShot(0, introT - I_WALK)) : RollShot(M.ball, introT - I_REL, 0, introT - I_WALK, bank);
    else if (phase == "windup") { Shot w = WindShot(wx, windT); S = ShotLerp(camFrom, w, EaseOut(windT / 0.5f)); }
    else if (phase == "roll") S = RollShot(M.ball, rollT, wx, windT, bank);
    else { direct = false; if (phase == "show") {
      float rs = showT - RES_T;
      if (rs >= 0 && rs < reactDur) { float u = Sm(rs / reactDur); S = { { wx + 0.95f - 0.15f * u, 1.35f, -3.75f + 0.45f * u }, { wx, 1.12f, -0.9f }, 46 }; direct = true; reactCut = true; }   // in front of the bowler, who has turned round
      else { S = rs < 0 ? DECK : CYC; k = 2.4f; if (reactCut) { rig.Cut(); reactCut = false; } }   // after the reaction: the machine at work
    } else S = { { bxw * 0.85f, 1.62f, -5.5f }, { bxw * 0.35f, 0.5f, 15.0f }, 56 }; }
    if (g_dbg == 31) { S = { { LaneX(BIRTHDAY) + 2.6f, 1.55f, -5.2f }, { LaneX(BIRTHDAY) - 0.2f, 1.1f, -1.2f }, 50 }; k = 9; direct = false; }      // debug: the birthday lane
    if (g_dbg == 32) { S = { { LaneX(FOOD) - 2.6f, 1.55f, -5.2f }, { LaneX(FOOD) + 0.2f, 1.0f, -1.5f }, 50 }; k = 9; direct = false; }               // debug: the buffet
    if (g_dbg == 34) { S = { { 0.15f, 1.15f, 16.6f }, { 0.0f, 0.55f, 20.5f }, 52 }; k = 9; direct = false; }   // debug: the pit and the pinsetter
    if (g_dbg == 33) { S = { { LaneX(1) + 0.9f, 1.55f, -5.5f }, { LaneX(1), 1.0f, 2.0f }, 50 }; k = 9; direct = false; }                              // debug: a neighbour bowling
    if (direct) { rig.p = S.p; rig.t = S.t; rig.f = S.f; rig.vp = rig.vt = {}; rig.vf = 0; rig.on = true; cam.position = S.p; cam.target = S.t; cam.fovy = S.f; }   // scripted: the rig follows along so a cut back to a spring shot is seamless
    else { Camera3D rc = rig.Go(S.p, S.t, S.f, k); cam.position = rc.position; cam.target = rc.target; cam.fovy = rc.fovy; }
    cam.up = { sinf(bank), cosf(bank), 0 };
    UI::Sky(Hex(0x0b0620), Hex(0x1a0b3a));
    lit.Begin(cam, { 0.05f, 0.04f, 0.11f }, 0.011f);
    // the mood: a dark neon hall. Light comes from the pin decks, warm spots over the approach and pink / violet neon
    lit.Mood(0.22f, { 0.75f, 0.7f, 0.85f }, { 0.15f, -1.0f, 0.4f }, 0.05f); lit.Sky({ 0.45f, 0.36f, 0.7f });
    lit.Light({ 0, 3.0f, 18.6f }, { 1.8f, 1.72f, 1.58f }, 3.2f);   // the pin deck
    lit.Light({ 0, 4.2f, 2.0f }, { 1.9f, 1.45f, 1.0f }, 4.2f);     // over the approach
    lit.Light({ 0, 3.6f, 10.0f }, { 1.4f, 1.1f, 0.85f }, 4.0f);    // half way down the lane
    lit.Light({ -5.5f, 3.0f, 6.0f }, { 1.5f, 0.35f, 1.1f }, 4.0f); // neon pink
    lit.Light({ 5.5f, 3.0f, 6.0f }, { 0.55f, 0.4f, 1.7f }, 4.0f);  // neon violet
    if (ReflectBegin(cam)) {   // what the polished lanes mirror: the neon and lamps, every pin deck and machine, the pins and the balls
      bool nr = lit.noRec; lit.noRec = true;
      DrawProp(EndsMesh(true), MatrixIdentity()); DrawMasking();
      for (auto& L : lanes) { float lx = LaneX(L.k); DrawLaneEnd(lx, L.cy, false); if (std::abs(L.k) <= 2) DrawPins(L.pins, lx, false, L.k == 0 && hero.on, L.cy.PinsUp()); if (L.ball.on && std::abs(L.k) <= 2) DrawBall(L.ball, lx, L.k == 0 ? P(cur).color : L.ballCol, false); }
      if (phase == "aim") { Ball b; b.x = bxw; b.z = 0.35f; b.y = BALL_R; DrawBall(b, 0, P(cur).color, false); }
      lit.Draw(prim.sphere, TRS({ 0, 4.5f, 8.5f }, { 0, time * 0.4f, 0 }, { 0.9f, 0.9f, 0.9f }), Hex(0xe4e8f4));
      DrawGlow();
      lit.noRec = nr; ReflectEnd();
    }
    BeginMode3D(cam);
    lit.noRec = true; DrawHall(WHITE);   // the alley around you is a backdrop: it doesn't need to cast shadows
    lit.Draw(prim.cyl, TRS({ 0, 4.95f, 8.5f }, { 0, 0, 0 }, { 0.04f, 0.8f, 0.04f }), Hex(0x555566)); lit.Draw(prim.sphere, TRS({ 0, 4.5f, 8.5f }, { 0, time * 0.4f, 0 }, { 0.9f, 0.9f, 0.9f }), Hex(0xe4e8f4));   // the mirror ball
    if (phase == "intro") DrawSeating();   // the seats behind the approach are only in view during the flyover
    for (auto& L : lanes) { float lx = LaneX(L.k); lit.noRec = L.k != 0; DrawPins(L.pins, lx, L.k == 0, L.k == 0 && hero.on, L.cy.PinsUp()); if (L.k != 0 && L.ball.on) DrawBall(L.ball, lx, L.ballCol, false); }
    lit.noRec = false;
    // your ball: on the foul line while you line it up, in the bowler's hand while they walk up, then rolling
    Color bc = P(cur).color;
    if (phase == "aim") { Ball b; b.x = bxw; b.z = 0.35f; b.y = BALL_R; DrawBall(b, 0, bc, true); }
    else if (M.ball.on || phase == "roll") DrawBall(M.ball, 0, bc, true);
    // the bowler you are watching: walks up with the ball, swings, lets go
    if (phase == "show" && showT >= RES_T - 0.2f && showT < RES_T + reactDur + 0.2f) DrawReaction(cur, wx, fmaxf(0.f, showT - RES_T));
    else if (phase == "windup" || phase == "roll" || phase == "show") DrawBowler(cur, wx, windT, !wlet, bc);
    else if (phase == "intro" && introT >= I_WALK - 0.05f && !introBlack) DrawBowler(introWho, 0, introT - I_WALK, !introThrown, P(introWho).color);
    if (hero.on) {   // the pin that comes for the lens
      Vector3 ax = Vector3Normalize({ 0.8f, 0.25f, 0.55f });
      DrawProp(props.pin, MatrixMultiply(MatrixMultiply(MatrixTranslate(0, -0.19f, 0), MatrixRotate(ax, hero.ang)), MatrixTranslate(hero.p.x, hero.p.y, hero.p.z)));
    }
    if (phase == "aim") for (int i = 0; i < 24; i++) {   // the plan: the line your ball will follow, curve and all
      float z = 0.9f + i * 0.74f, vz = 6.5f + bpowN * 4.5f, px = bxw - baimN * 0.035f * z - AMAX * bhookN * HookI(z) / (vz * vz) * 1.f;
      lit.Draw(prim.cyl, TRS({ px, 0.006f, z }, { 0, 0, 0 }, { 0.05f, 0.005f, 0.05f }), Fade(bc, 0.9f * (1 - i / 28.f) * (0.6f + 0.4f * sinf(time * 8 - i * 0.6f))));
    }
    slotN = 4; lit.noRec = true; DrawBowlers();
    for (auto& L : lanes) { if (L.kind == 2) DrawParty(L); if (L.kind == 1) DrawFood(L); }
    lit.noRec = false;
    // (the players waiting for their turn are not in the picture: you only ever see whoever is bowling)
    if (phase == "end") DrawToon({ 0, 0, -1.7f }, 0, P(cur).color, time, 0, 1, 1.0f);
    fx.Draw(); conf.Draw();
    DrawGlow();
    EndMode3D();
    if (phase == "intro") DrawIntroHud();
    else if (!hideHud) Board("FRAME " + I(std::min(frameNo, frames)) + "/" + I(frames), Sorted([&](int i) { return (float)pts[i]; }), [&](int i) { return I(pts[i]); });
    if (phase != "intro" && !hideHud && popT > 0) {
      float a = fminf(1.f, popT * 2), kk = EaseBack(fminf(1.f, (2.2f - popT) * 3)), fs = 44, w = Measure(pop, fs, TS_DISPLAY) + 90;
      UI::Box({ 800 - w / 2, 96 - 8 * (1 - kk), w, 76 }, 38, Hex(0x0b1020, (unsigned char)(200 * a)));
      DrawCircle((int)(800 - w / 2 + 40), (int)(134 - 8 * (1 - kk)), 12, Fade(popC, a));
      Text(800 + 14, 134 - 8 * (1 - kk), fs, Fade(WHITE, a), pop, 0, TS_DISPLAY | TS_SHADOW);
    }
    if (phase != "intro" && !hideHud) {   // is the lane's bumper rail up?
      UI::Box({ 1340, 24, 236, 46 }, 23, Hex(0x0b1020, 190)); DrawCircle(1368, 47, 8, Bump() ? Hex(0xffd43b) : Hex(0x6b7280));
      Text(1462, 48, 24, Bump() ? WHITE : Hex(0xaab2c5), Bump() ? "BUMPERS ON" : "BUMPERS OFF", 0, TS_DISPLAY | TS_SHADOW);
    }
    if (phase == "aim" && !hideHud) Hint(P(cur).bot ? P(cur).name + " is aiming…" : P(cur).name + ": slide the ball, flick it up, curl the end of the flick to spin it!", P(cur).color);
    if (fadeA > 0.001f) DrawRectangle(0, 0, W, H, Fade(BLACK, Clamp(fadeA, 0.f, 1.f)));   // the black of the intro (and a quick dip when the view cuts back to your eyes)
  }
  // the broadcast graphics of the intro: cinema bars, the line-up, the title
  void DrawIntroHud() {
    float t = introT, bar = 62 * EaseOut(t / 0.45f) * (introBlack ? 0.f : 1.f);
    DrawRectangle(0, 0, W, (int)bar, BLACK); DrawRectangle(0, H - (int)bar, W, (int)bar + 1, BLACK);
    if (introBlack) return;
    if (t > 0.35f && t < 2.8f) {   // tonight's line-up
      float a = fminf(1.f, (t - 0.35f) * 4) * fminf(1.f, (2.8f - t) * 4); std::string s; for (int i = 0; i < N(); i++) s += (i ? "   ·   " : "") + P(i).name;
      Text(800, H - bar - 40, 34, Fade(Hex(0xffd43b), a), "TONIGHT'S BOWLERS", 0, TS_DISPLAY | TS_SHADOW | TS_SPACED);
      Text(800, H - bar - 4, 40, Fade(WHITE, a), s, 0, TS_DISPLAY | TS_SHADOW);
    }
    if (t > 2.85f && t < 4.6f) {   // the title slams in on "STRIKE NIGHT!"
      float u = t - 2.85f, a = fminf(1.f, u * 8) * fminf(1.f, (4.6f - t) * 5), sc = 1 + 0.55f * (1 - EaseBack(u * 3.2f));
      Text(800, 250, 150 * sc, Fade(WHITE, a), "STRIKE NIGHT", 0, TS_DISPLAY | TS_GOLD | TS_SHADOW);
    }
  }
  // the bowler turns round to the camera and reacts: a fist pump and a jump for a strike, a wave for a spare, a faint for nothing at all, a shrug for a few pins
  void DrawReaction(int who, float x, float rs) {
    heroDraw = true; Color sh = P(who).color; unsigned h = PersonHash(sh); float y = 0;
    {
      const char* c2 = "Interact"; float t2 = Clamp(rs / reactDur, 0.f, 1.f);
      if (reactKind == 3) { c2 = "HitRecieve"; t2 = Clamp(rs / 1.1f, 0.f, 1.f); }   // nothing at all: a recoil, "oh no!" (not dropping dead on the approach)
      if (reactKind == 1) { c2 = "Punch_Right"; t2 = fmodf(rs * 0.8f, 1.f); y = 0.18f * fabsf(sinf(rs * 8.f)); }
      else if (reactKind == 2) { c2 = "Wave"; t2 = fmodf(rs * 0.7f, 1.f); y = 0.05f * fabsf(sinf(rs * 7.f)); }
      personY = y; Person(x, -0.9f, PI, "Idle_Neutral", time, h, sh, c2, t2, 1.f, true);
    }
    personY = 0; heroDraw = false;
  }
  // a bowler: walks up with the ball in hand, swings, and the ball leaves at W_REL (it follows the hand until then)
  void DrawBowler(int who, float x, float wt, bool carry, Color ballCol) {
    heroDraw = true; Color sh = P(who).color; unsigned h = PersonHash(sh); Ball dummy;
    if (wt < W_WALK) Person(x, Lerp(-3.1f, -0.9f, Clamp(wt / W_WALK, 0.f, 1.f)), 0, "Walk", wt * 2.1f + 0.3f, h, sh, nullptr, 0, 0, false, BLANK, carry ? &dummy : nullptr, ballCol);
    else Person(x, -0.9f, 0, "Walk", 0.2f, h, sh, "Sword_Slash", 0.22f + Clamp((wt - W_WALK) / W_SWING, 0.f, 1.f) * 0.5f, 1.f, true, BLANK, carry ? &dummy : nullptr, ballCol);
    heroDraw = false;
  }
};
}  // namespace

static RegGame s1("bowling", [] { return std::unique_ptr<Game>(new Bowling); });
