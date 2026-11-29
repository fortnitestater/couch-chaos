// Real props, modelled at real-world size (metres) from their actual shapes:
// a woven tennis net, a strung racket, a seamed tennis ball, lathe-turned bowling pins / curling stones / bats,
// hockey goals with mesh netting, and a crowd of spectators merged into one mesh (one draw call).
#pragma once
#include "cc.h"
#include <functional>

struct MeshBuilder {
  std::vector<float> v, n, t; std::vector<unsigned char> c;
  // crowd tags (BuildCrowd + the lit shader's crowd mode): texcoord = (which fan, which part), colour alpha < 255 = a light (a phone's flash)
  float tagId = 0, tagRole = 0; unsigned char tagA = 255;
  void Vert(Vector3 p, Vector3 nn, Color col) { v.insert(v.end(), { p.x, p.y, p.z }); n.insert(n.end(), { nn.x, nn.y, nn.z }); t.insert(t.end(), { tagId, tagRole }); c.insert(c.end(), { col.r, col.g, col.b, tagA }); }
  int Count() const { return (int)v.size() / 3; }
  void Tri(Vector3 a, Vector3 b, Vector3 d, Vector3 na, Vector3 nb, Vector3 nd, Color col) { Vert(a, na, col); Vert(b, nb, col); Vert(d, nd, col); }
  // revolve a profile (x = radius, y = height) around the Y axis; colour picked per profile point
  void Lathe(const std::vector<Vector2>& prof, int seg, std::function<Color(float y, int i)> col, Matrix xf = MatrixIdentity());
  // a round tube along a path (racket frames, cords, goal posts, wires)
  void Tube(const std::vector<Vector3>& path, float r, int sides, Color col, bool closed = false);
  void Sphere(Vector3 c, float r, Color col, int rings = 8, int segs = 12, Vector3 scale = { 1, 1, 1 });
  void Box(Vector3 c, Vector3 size, Color col);
  // append another mesh (indexed or not), moved by xf and tinted by col (its own vertex colours are kept): many static parts become one draw
  void Add(const Mesh& m, Matrix xf, Color col = WHITE);
  Mesh Build();
  Mesh BuildGPU();   // upload straight from the builder's arrays and keep no CPU copy (a stadium crowd is millions of vertices; WebAssembly memory never shrinks)
};
struct RealProps {
  bool ready = false;
  Mesh tennisNet{}, racketFrame{}, racketRest{}, tennisBall{}, pin{}, stone{}, stoneHandle{}, bat{}, hockeyGoal{}, baseball{}, hockeyStick{}, torsoShirt{}, torsoShorts{}, head{}, limb{}, dome{}, pine{}, pineSnow{};
  void Init();
};
extern RealProps props;
// draw a prop mesh with a transform (vertex colours are kept; tint multiplies them)
void DrawProp(const Mesh& m, Matrix xf, Color tint = WHITE);
// a racket placed from grip to head direction: grip at 'hand', pointing along 'dir', strings facing 'face'
Matrix RacketXf(Vector3 hand, Vector3 dir, Vector3 face, float scale = 1);
// spectators sitting on the given seats (x, y, z, facing yaw) — returns one merged mesh
Mesh BuildCrowd(const std::vector<Vector4>& seats, unsigned seed);
// a palm tree (base at the origin, about `height` tall) and a cumulus cloud (about 50 m across, base at y = 0)
Mesh BuildPalm(unsigned seed, float height);
Mesh BuildCloud(unsigned seed);
