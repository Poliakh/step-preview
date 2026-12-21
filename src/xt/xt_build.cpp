// XT -> Open CASCADE conversion. See xt_build.h.
#include "xt_build.h"

#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepTools.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <IMeshTools_Parameters.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Iterator.hxx>
#include <BRep_Tool.hxx>
#include <ElCLib.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomFill_Pipe.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Circle.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Ellipse.hxx>
#include <Geom_Line.hxx>
#include <Geom_OffsetSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_SurfaceOfLinearExtrusion.hxx>
#include <Geom_SurfaceOfRevolution.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <Precision.hxx>
#include <ShapeFix_Face.hxx>
#include <Standard_Failure.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColStd_Array2OfReal.hxx>
#include <TColStd_HArray1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array1OfPnt2d.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax3.hxx>
#include <gp_Trsf.hxx>

#ifdef _MSC_VER
#include <excpt.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace xt {
namespace {

// XT node type numbers used here.
enum {
  T_ASSEMBLY = 10, T_INSTANCE = 11, T_BODY = 12, T_SHELL = 13, T_FACE = 14, T_LOOP = 15, T_EDGE = 16,
  T_FIN = 17, T_VERTEX = 18, T_POINT = 29, T_LINE = 30, T_CIRCLE = 31, T_ELLIPSE = 32,
  T_INTERSECTION = 38, T_PLANE = 50, T_CYLINDER = 51, T_CONE = 52, T_SPHERE = 53, T_TORUS = 54,
  T_BLENDED_EDGE = 56, T_OFFSET_SURF = 60, T_SWEPT_SURF = 67, T_SPUN_SURF = 68,
  T_POINTER_LIS_BLOCK = 74, T_TRANSFORM = 100, T_B_SURFACE = 124, T_TRIMMED_CURVE = 133,
  T_B_CURVE = 134, T_SP_CURVE = 137,
};

const double kPi = 3.14159265358979323846;

// Face healing runs OCCT code that can crash on unusual input. On MSVC an access
// violation there is caught with structured exception handling and only that face is
// dropped (C++ exceptions pass through the filter untouched).
struct FixJob {
  const TopoDS_Face* in;
  TopoDS_Shape out;
  bool ok = false;
};
// Healing a face whose boundary meets the surface seam a hair's breadth from a vertex can cut
// a sliver of an edge off into a wire of its own, a few micrometres long; the face
// then cannot be meshed and disappears (HN4207: the wall of a counterbore). Such wires
// bound nothing and are left out.
TopoDS_Face dropSlivers(const TopoDS_Face& f) {
  if (f.IsNull()) return f;
  std::vector<TopoDS_Wire> keep;
  bool dropped = false;
  for (TopoDS_Iterator it(f); it.More(); it.Next()) {
    if (it.Value().ShapeType() != TopAbs_WIRE) continue;
    const TopoDS_Wire& w = TopoDS::Wire(it.Value());
    // Size from points on the edge curves (a bounding box would include the tolerances).
    int edges = 0;
    Bnd_Box b;
    for (TopoDS_Iterator e(w); e.More(); e.Next()) {
      ++edges;
      double t0, t1;
      Handle(Geom_Curve) c = BRep_Tool::Curve(TopoDS::Edge(e.Value()), t0, t1);
      if (c.IsNull()) { b.SetWhole(); break; }
      for (int k = 0; k <= 4; ++k) b.Add(c->Value(t0 + (t1 - t0) * k / 4));
    }
    if (edges <= 2 && !b.IsVoid() && !b.IsWhole() && b.SquareExtent() < 1e-5 * 1e-5) { dropped = true; continue; }
    keep.push_back(w);
  }
  if (!dropped || keep.empty()) return f;
  TopoDS_Face out = TopoDS::Face(f.EmptyCopied());
  BRep_Builder bb;
  for (const TopoDS_Wire& w : keep) bb.Add(out, w);
  return out;
}

void runFix(void* p) {
  FixJob& j = *static_cast<FixJob*>(p);
  try {
    ShapeFix_Face fix(*j.in);
    fix.SetPrecision(1e-7);
    fix.SetMaxTolerance(1e-3);
    fix.Perform();
    j.out = fix.Face();
    TopoDS_Face trimmed = j.out.IsNull() ? TopoDS_Face() : dropSlivers(TopoDS::Face(j.out));
    if (!trimmed.IsNull() && !trimmed.IsSame(j.out)) {  // heal again: the cut left the rest of the boundary unconnected
      ShapeFix_Face again(trimmed);
      again.SetPrecision(1e-7);
      again.SetMaxTolerance(1e-3);
      again.Perform();
      j.out = again.Face();
    }
    j.ok = !j.out.IsNull();
  } catch (const Standard_Failure&) {
    j.ok = false;
  }
}
#ifdef _MSC_VER
int sehFilter(unsigned long code) { return code == 0xE06D7363UL ? 0 /*continue search*/ : 1 /*handle*/; }
bool guarded(void (*fn)(void*), void* ctx) {
  __try {
    fn(ctx);
    return true;
  } __except (sehFilter(GetExceptionCode())) {
    return false;
  }
}
#else
bool guarded(void (*fn)(void*), void* ctx) { fn(ctx); return true; }
#endif

static void dumpFace(const TopoDS_Face& F) {          
  double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
  try { BRepTools::UVBounds(F, u0, u1, v0, v1); } catch (const Standard_Failure&) {}
  std::fprintf(stderr, "   uv %g..%g x %g..%g\n", u0, u1, v0, v1);
  for (TopExp_Explorer w(F, TopAbs_WIRE); w.More(); w.Next()) {
    std::fprintf(stderr, "   wire\n");
    for (TopExp_Explorer e(w.Current(), TopAbs_EDGE); e.More(); e.Next()) {
      const TopoDS_Edge& E = TopoDS::Edge(e.Current());
      double a0, a1;
      Handle(Geom_Curve) c3 = BRep_Tool::Curve(E, a0, a1);
      double b0, b1;
      Handle(Geom2d_Curve) c2 = BRep_Tool::CurveOnSurface(E, F, b0, b1);
      gp_Pnt2d p0, p1;
      if (!c2.IsNull()) { p0 = c2->Value(b0); p1 = c2->Value(b1); }
      gp_Pnt q0, q1;
      if (!c3.IsNull()) { q0 = c3->Value(a0); q1 = c3->Value(a1); }
      if (!c3.IsNull()) { gp_Pnt m = c3->Value((a0 + a1) / 2); std::fprintf(stderr, "    mid (%g %g %g)\n", m.X(), m.Y(), m.Z()); }
      std::fprintf(stderr, "    %s %s %s t %g..%g 3d (%g %g %g)-(%g %g %g) uv (%g %g)-(%g %g) tol %g seam %d\n",
                   E.Orientation() == TopAbs_REVERSED ? "R" : "F", c3.IsNull() ? "no3d" : c3->DynamicType()->Name(),
                   c2.IsNull() ? "no2d" : c2->DynamicType()->Name(), a0, a1, q0.X(), q0.Y(), q0.Z(), q1.X(), q1.Y(), q1.Z(),
                   p0.X(), p0.Y(), p1.X(), p1.Y(), BRep_Tool::Tolerance(E), (int)BRep_Tool::IsClosed(E, F));
    }
  }
}

struct NurbsData {
  int degree = 0, nPoles = 0, dim = 0;  // dim: coordinates per pole, without the weight
  bool rational = false;
  std::vector<double> poles;            // nPoles * dim, already divided by the weight
  std::vector<double> weights;          // empty when not rational
  std::vector<double> knots;
  std::vector<int> mults;
};

// How a point given in XT surface parameters maps to the OCCT surface parameters.
enum UvMode { UV_SAME, UV_SWAP, UV_CONE, UV_LEMON, UV_NONE };

struct Surf {
  Handle(Geom_Surface) s;
  bool flip = false;     // OCCT natural normal is opposite to the XT natural normal
  UvMode uv = UV_SAME;
  double vScale = 1;     // UV_CONE: v_occt = v_xt * vScale
};

using Clock = std::chrono::steady_clock;

class Builder {
 public:
  Builder(const File& f, BuildStats& st, double seconds) : f_(f), st_(st) {
    if (seconds > 0) end_ = Clock::now() + std::chrono::milliseconds((long long)(seconds * 1000));
  }

  bool run(TopoDS_Shape& out, std::string& err) {
    // Faces of each body, via face -> shell -> body.
    for (int idx : f_.order) {
      const Node* n = f_.get(idx);
      if (!n || n->type != T_FACE) continue;
      const Node* sh = f_.get(n->ptr("shell"));
      int body = sh ? sh->ptr("body") : 0;
      bodyFaces_[body].push_back(idx);
    }
    // Surfaces first, probing B-surface pole order with the face vertices.
    const auto tSurf = Clock::now();
    for (auto& bf : bodyFaces_)
      for (int fi : bf.second) {
        const Node& fn = *f_.get(fi);
        std::vector<gp_Pnt> probe;
        faceVertexPoints(fn, probe);
        try { surface(fn.ptr("surface"), &probe); } catch (const Standard_Failure&) {}
      }
    if (std::getenv("XT_TIMING"))
      std::fprintf(stderr, "surfaces: %.2fs\n", std::chrono::duration<double>(Clock::now() - tSurf).count());

    TopoDS_Compound all;
    B_.MakeCompound(all);
    const Node* root = f_.get(1);
    bool any = false;
    if (root && (root->type == T_BODY || root->type == T_ASSEMBLY)) {
      TopoDS_Shape s = part(1, 0);
      if (!s.IsNull()) { B_.Add(all, s); any = true; }
    } else if (root && root->type == T_POINTER_LIS_BLOCK) {
      for (int k = 0; k < root->count("entries") && !late(); ++k) {
        TopoDS_Shape s = part(root->ptr("entries", k), 0);
        if (!s.IsNull()) { B_.Add(all, s); any = true; }
      }
    }
    if (!any) {  // unknown root: show every body
      for (auto& bf : bodyFaces_) {
        if (late()) break;
        TopoDS_Shape s = body(bf.first);
        if (!s.IsNull()) { B_.Add(all, s); any = true; }
      }
    }
    if (!any) { err = "no faces could be built"; return false; }
    out = all;
    return true;
  }

 private:
  const File& f_;
  BuildStats& st_;
  BRep_Builder B_;
  std::map<int, std::vector<int>> bodyFaces_;
  std::unordered_map<int, Handle(Geom_Curve)> curves_;
  std::unordered_set<int> badCurves_;
  std::unordered_map<int, Surf> surfs_;
  std::unordered_set<int> badSurfs_;
  std::unordered_map<int, TopoDS_Vertex> verts_;
  std::unordered_map<int, TopoDS_Edge> edges_;
  std::unordered_set<int> badEdges_;
  std::unordered_map<int, TopoDS_Shape> parts_;
  int bsOrder_ = 0;  // B-surface pole order: 0 undecided, 1 v varies fastest, 2 u varies fastest
  Clock::time_point end_ = Clock::time_point::max();

  bool late() {
    if (Clock::now() <= end_) return false;
    st_.timedOut = true;
    return true;
  }

  const Node* node(int idx, int type = 0) const {
    const Node* n = f_.get(idx);
    return n && (type == 0 || n->type == type) ? n : nullptr;
  }
  static std::string typeName(const Node* n) {
    return n ? (n->def && !n->def->name.empty() ? n->def->name : "type " + std::to_string(n->type)) : "null";
  }
  static bool P(const Node& n, const char* f, gp_Pnt& p) {
    double v[3];
    if (!n.vec(f, v)) return false;
    p.SetCoord(v[0], v[1], v[2]);
    return true;
  }
  static bool D(const Node& n, const char* f, gp_Dir& d) {
    double v[3];
    if (!n.vec(f, v)) return false;
    double l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (!(l > 1e-300)) return false;
    d.SetCoord(v[0], v[1], v[2]);
    return true;
  }

  // ------------------------------------------------------------ B-spline data
  bool nurbs(int idx, NurbsData& nd) const {
    const Node* n = node(idx);
    if (!n) return false;
    nd.degree = (int)n->num("degree");
    nd.nPoles = (int)n->num("n_vertices");
    int vdim = (int)n->num("vertex_dim");
    nd.rational = n->num("rational") != 0;
    nd.dim = nd.rational ? vdim - 1 : vdim;
    const Node* bv = node(n->ptr("bspline_vertices"));
    if (!bv || nd.degree < 1 || nd.nPoles < 2 || nd.dim < 2 || bv->count("vertices") < nd.nPoles * vdim) return false;
    for (int i = 0; i < nd.nPoles; ++i) {
      double w = nd.rational ? bv->num("vertices", i * vdim + vdim - 1) : 1.0;
      if (nd.rational) { if (!(w > 0)) return false; nd.weights.push_back(w); }
      for (int c = 0; c < nd.dim; ++c) nd.poles.push_back(bv->num("vertices", i * vdim + c) / w);
    }
    return knots(n->ptr("knot_mult"), n->ptr("knots"), (int)n->num("n_knots"), nd.knots, nd.mults) &&
           sumMults(nd.mults) == nd.nPoles + nd.degree + 1;
  }
  // Knot arrays may have spare capacity: only the first nKnots entries are used.
  bool knots(int multIdx, int knotIdx, int nKnots, std::vector<double>& k, std::vector<int>& m) const {
    const Node* mn = node(multIdx);
    const Node* kn = node(knotIdx);
    if (!mn || !kn) return false;
    int n = std::min(mn->count("mult"), kn->count("knots"));
    if (nKnots > 0) n = std::min(n, nKnots);
    for (int i = 0; i < n; ++i) {
      double kv = kn->num("knots", i), mv = mn->num("mult", i);
      if (std::isnan(kv) || !(mv >= 1)) break;
      k.push_back(kv);
      m.push_back((int)mv);
    }
    return k.size() >= 2;
  }
  static int sumMults(const std::vector<int>& m) { int s = 0; for (int v : m) s += v; return s; }
  template <class A> static void fillKnots(const NurbsData& nd, A& k, TColStd_Array1OfInteger& m) {
    for (size_t i = 0; i < nd.knots.size(); ++i) { k((int)i + 1) = nd.knots[i]; m((int)i + 1) = nd.mults[i]; }
  }

  Handle(Geom_BSplineCurve) bspline3d(int nurbsIdx) const {
    NurbsData nd;
    if (!nurbs(nurbsIdx, nd) || nd.dim != 3) return nullptr;
    TColgp_Array1OfPnt poles(1, nd.nPoles);
    for (int i = 0; i < nd.nPoles; ++i) poles(i + 1) = gp_Pnt(nd.poles[3 * i], nd.poles[3 * i + 1], nd.poles[3 * i + 2]);
    TColStd_Array1OfReal k(1, (int)nd.knots.size());
    TColStd_Array1OfInteger m(1, (int)nd.knots.size());
    fillKnots(nd, k, m);
    if (nd.rational) {
      TColStd_Array1OfReal w(1, nd.nPoles);
      for (int i = 0; i < nd.nPoles; ++i) w(i + 1) = nd.weights[i];
      return new Geom_BSplineCurve(poles, w, k, m, nd.degree);
    }
    return new Geom_BSplineCurve(poles, k, m, nd.degree);
  }
  Handle(Geom2d_BSplineCurve) bspline2d(int nurbsIdx) const {
    NurbsData nd;
    if (!nurbs(nurbsIdx, nd) || nd.dim != 2) return nullptr;
    TColgp_Array1OfPnt2d poles(1, nd.nPoles);
    for (int i = 0; i < nd.nPoles; ++i) poles(i + 1) = gp_Pnt2d(nd.poles[2 * i], nd.poles[2 * i + 1]);
    TColStd_Array1OfReal k(1, (int)nd.knots.size());
    TColStd_Array1OfInteger m(1, (int)nd.knots.size());
    fillKnots(nd, k, m);
    if (nd.rational) {
      TColStd_Array1OfReal w(1, nd.nPoles);
      for (int i = 0; i < nd.nPoles; ++i) w(i + 1) = nd.weights[i];
      return new Geom2d_BSplineCurve(poles, w, k, m, nd.degree);
    }
    return new Geom2d_BSplineCurve(poles, k, m, nd.degree);
  }

  // NURBS_SURF -> OCCT; vFastest selects the pole order in the vertex array.
  Handle(Geom_BSplineSurface) bsplineSurface(const Node& n, bool vFastest) const {
    int ud = (int)n.num("u_degree"), vd = (int)n.num("v_degree");
    int nu = (int)n.num("n_u_vertices"), nv = (int)n.num("n_v_vertices");
    int vdim = (int)n.num("vertex_dim");
    bool rational = n.num("rational") != 0;
    const Node* bv = node(n.ptr("bspline_vertices"));
    if (!bv || nu < 2 || nv < 2 || vdim != (rational ? 4 : 3) || bv->count("vertices") < nu * nv * vdim) return nullptr;
    std::vector<double> uk, vk;
    std::vector<int> um, vm;
    if (!knots(n.ptr("u_knot_mult"), n.ptr("u_knots"), (int)n.num("n_u_knots"), uk, um) ||
        !knots(n.ptr("v_knot_mult"), n.ptr("v_knots"), (int)n.num("n_v_knots"), vk, vm))
      return nullptr;
    if (sumMults(um) != nu + ud + 1 || sumMults(vm) != nv + vd + 1) return nullptr;
    TColgp_Array2OfPnt poles(1, nu, 1, nv);
    TColStd_Array2OfReal w(1, nu, 1, nv);
    for (int i = 0; i < nu; ++i)
      for (int j = 0; j < nv; ++j) {
        int k = vFastest ? i * nv + j : j * nu + i;
        double wt = rational ? bv->num("vertices", k * 4 + 3) : 1.0;
        if (!(wt > 0)) return nullptr;
        poles(i + 1, j + 1) = gp_Pnt(bv->num("vertices", k * vdim) / wt, bv->num("vertices", k * vdim + 1) / wt,
                                     bv->num("vertices", k * vdim + 2) / wt);
        w(i + 1, j + 1) = wt;
      }
    TColStd_Array1OfReal UK(1, (int)uk.size()), VK(1, (int)vk.size());
    TColStd_Array1OfInteger UM(1, (int)uk.size()), VM(1, (int)vk.size());
    for (size_t i = 0; i < uk.size(); ++i) { UK((int)i + 1) = uk[i]; UM((int)i + 1) = um[i]; }
    for (size_t i = 0; i < vk.size(); ++i) { VK((int)i + 1) = vk[i]; VM((int)i + 1) = vm[i]; }
    Handle(Geom_BSplineSurface) s = rational ? new Geom_BSplineSurface(poles, w, UK, VK, UM, VM, ud, vd)
                                             : new Geom_BSplineSurface(poles, UK, VK, UM, VM, ud, vd);
    // A surface that closes on itself (a sheet swept all round a part, say) is made periodic:
    // healing then adds the seam a face around it needs. Without it a ring-shaped face on
    // such a surface was built as the region inside its inner loop, and a rounded band all
    // round a part went missing.
    try {
      if (s->IsUClosed() && !s->IsUPeriodic()) s->SetUPeriodic();
    } catch (const Standard_Failure&) {
    }
    try {
      if (s->IsVClosed() && !s->IsVPeriodic()) s->SetVPeriodic();
    } catch (const Standard_Failure&) {
    }
    return s;
  }

  // ------------------------------------------------------------ curves
  Handle(Geom_Curve) curve(int idx) {
    if (idx <= 0) return nullptr;
    auto it = curves_.find(idx);
    if (it != curves_.end()) return it->second;
    if (badCurves_.count(idx)) return nullptr;
    Handle(Geom_Curve) c;
    const Node* n = node(idx);
    try {
      if (n) c = makeCurve(*n);
    } catch (const Standard_Failure& ex) {
      if (std::getenv("XT_DEBUG")) {
        std::fprintf(stderr, "  curve %d %s threw %s: %s\n", idx, typeName(n).c_str(), ex.DynamicType()->Name(), ex.GetMessageString());
        const Node* bc = n && n->type == T_SP_CURVE ? node(n->ptr("b_curve")) : nullptr;
        NurbsData nd;
        if (bc && nurbs(bc->ptr("nurbs"), nd)) {
          std::fprintf(stderr, "    degree %d poles %d dim %d rational %d mults:", nd.degree, nd.nPoles, nd.dim, (int)nd.rational);
          for (size_t i = 0; i < nd.mults.size(); ++i) std::fprintf(stderr, " %g/%d", nd.knots[i], nd.mults[i]);
          std::fprintf(stderr, "\n");
        }
      }
      c.Nullify();
    }
    if (c.IsNull()) {
      badCurves_.insert(idx);
      std::string why = typeName(n);
      if (n && n->type == T_SP_CURVE) why += " on " + typeName(node(n->ptr("surface")));
      if (n && n->type == T_TRIMMED_CURVE) why += " of " + typeName(node(n->ptr("basis_curve")));
      st_.missingCurves[why]++;
      return nullptr;
    }
    curves_[idx] = c;
    return c;
  }

  Handle(Geom_Curve) makeCurve(const Node& n) {
    gp_Pnt p;
    gp_Dir d, x;
    switch (n.type) {
      case T_LINE:
        if (P(n, "pvec", p) && D(n, "direction", d)) return new Geom_Line(p, d);
        return nullptr;
      case T_CIRCLE:
        if (P(n, "centre", p) && D(n, "normal", d) && D(n, "x_axis", x))
          return new Geom_Circle(gp_Ax2(p, d, x), n.num("radius"));
        return nullptr;
      case T_ELLIPSE: {
        if (!(P(n, "centre", p) && D(n, "normal", d) && D(n, "x_axis", x))) return nullptr;
        double a = n.num("major_radius"), b = n.num("minor_radius");
        if (a >= b) return new Geom_Ellipse(gp_Ax2(p, d, x), a, b);
        return nullptr;
      }
      case T_B_CURVE: return bspline3d(n.ptr("nurbs"));
      case T_TRIMMED_CURVE: return curve(n.ptr("basis_curve"));
      case T_INTERSECTION: return intersection(n);
      case T_SP_CURVE: return spCurve(n);
    }
    return nullptr;
  }

  // Interpolating B-spline through points, skipping near duplicates.
  // closed: the points run round a ring (the last equals the first) and the curve is made
  // periodic, so an edge on it can pass over the point where the ring starts.
  static Handle(Geom_Curve) through(const std::vector<gp_Pnt>& in, const std::vector<double>* params = nullptr, bool closed = false) {
    std::vector<gp_Pnt> pts;
    std::vector<double> prm;
    for (size_t i = 0; i < in.size(); ++i) {
      if (!pts.empty() && pts.back().Distance(in[i]) < 1e-9) continue;
      pts.push_back(in[i]);
      if (params) prm.push_back((*params)[i]);
    }
    if (closed) {
      while (pts.size() > 1 && pts.back().Distance(pts.front()) < 1e-9) pts.pop_back();
      if (pts.size() < 3) closed = false;
    }
    if (pts.size() < 2) return nullptr;
    Handle(TColgp_HArray1OfPnt) arr = new TColgp_HArray1OfPnt(1, (int)pts.size());
    for (size_t i = 0; i < pts.size(); ++i) arr->SetValue((int)i + 1, pts[i]);
    try {
      std::unique_ptr<GeomAPI_Interpolate> ip;
      if (params) {
        Handle(TColStd_HArray1OfReal) pa = new TColStd_HArray1OfReal(1, (int)prm.size());
        for (size_t i = 0; i < prm.size(); ++i) pa->SetValue((int)i + 1, prm[i]);
        ip.reset(new GeomAPI_Interpolate(arr, pa, closed, 1e-9));
      } else {
        ip.reset(new GeomAPI_Interpolate(arr, closed, 1e-9));
      }
      ip->Perform();
      if (ip->IsDone()) return ip->Curve();
    } catch (const Standard_Failure&) {
    }
    try {
      GeomAPI_PointsToBSpline ap(arr->Array1(), 3, 8, GeomAbs_C2, 1e-6);
      if (ap.IsDone()) return ap.Curve();
    } catch (const Standard_Failure&) {
    }
    return nullptr;
  }

  Handle(Geom_Curve) intersection(const Node& n) {
    const Node* chart = node(n.ptr("chart"));
    if (!chart) return nullptr;
    int cnt = chart->count("hvec") / 3;
    std::vector<gp_Pnt> pts;
    for (int i = 0; i < cnt; ++i) {
      double x = chart->num("hvec", 3 * i), y = chart->num("hvec", 3 * i + 1), z = chart->num("hvec", 3 * i + 2);
      if (std::isnan(x) || std::isnan(y) || std::isnan(z)) continue;
      pts.emplace_back(x, y, z);
    }
    // A closed intersection (a ring round a cylinder, say) is built periodic: as an open
    // curve, an edge that runs over the ring's start point would take the other part of the
    // ring (HN4207: a 90-degree slot wall came out as 270 degrees).
    const bool closed = pts.size() > 3 && pts.front().Distance(pts.back()) < 1e-9;
    return through(pts, nullptr, closed);
  }

  gp_Pnt2d mapUV(const Surf& s, double u, double v) const {
    switch (s.uv) {
      case UV_SWAP: return gp_Pnt2d(v, u);
      case UV_CONE: return gp_Pnt2d(u, v * s.vScale);
      case UV_LEMON: return gp_Pnt2d(u + kPi, kPi - v);
      default: return gp_Pnt2d(u, v);
    }
  }

  Handle(Geom_Curve) spCurve(const Node& n) {
    const Surf* s = surface(n.ptr("surface"), nullptr);
    const Node* bc = node(n.ptr("b_curve"), T_B_CURVE);
    if ((!s || s->uv == UV_NONE || !bc) && std::getenv("XT_DEBUG")) {
      std::string fl;
      for (const auto& fd : n.def->fields) fl += fd.name + ",";
      std::fprintf(stderr, "  sp-curve: surf=%d(%s) ok=%d b_curve=%d(%s) fields=%s\n", n.ptr("surface"), typeName(node(n.ptr("surface"))).c_str(),
                   s != nullptr, n.ptr("b_curve"), typeName(node(n.ptr("b_curve"))).c_str(), fl.c_str());
    }
    if (!s || s->uv == UV_NONE || !bc) return nullptr;
    Handle(Geom2d_BSplineCurve) c2 = bspline2d(bc->ptr("nurbs"));
    if (c2.IsNull() && std::getenv("XT_DEBUG")) {
      const Node* nn = node(bc->ptr("nurbs"));
      NurbsData nd;
      bool ok = nn && nurbs(bc->ptr("nurbs"), nd);
      std::fprintf(stderr, "  sp-curve nurbs: ok=%d degree=%g n=%g vdim=%g rational=%g periodic=%g nknots=%g summult=%d dim=%d\n", (int)ok,
                   nn ? nn->num("degree") : -1, nn ? nn->num("n_vertices") : -1, nn ? nn->num("vertex_dim") : -1,
                   nn ? nn->num("rational") : -1, nn ? nn->num("periodic") : -1, nn ? nn->num("n_knots") : -1, sumMults(nd.mults), nd.dim);
    }
    if (c2.IsNull()) return nullptr;
    // Sample every knot span; keep the 2D curve's parameterisation.
    std::vector<gp_Pnt> pts;
    std::vector<double> prm;
    const int per = 8;
    for (int k = c2->FirstUKnotIndex(); k < c2->LastUKnotIndex(); ++k) {
      double a = c2->Knot(k), b = c2->Knot(k + 1);
      if (b - a < 1e-12) continue;
      for (int i = 0; i < per; ++i) {
        double t = a + (b - a) * i / per;
        gp_Pnt2d uv = c2->Value(t);
        gp_Pnt2d m = mapUV(*s, uv.X(), uv.Y());
        pts.push_back(s->s->Value(m.X(), m.Y()));
        prm.push_back(t);
      }
    }
    double t = c2->LastParameter();
    gp_Pnt2d uv = c2->Value(t);
    gp_Pnt2d m = mapUV(*s, uv.X(), uv.Y());
    pts.push_back(s->s->Value(m.X(), m.Y()));
    prm.push_back(t);
    Handle(Geom_Curve) res = through(pts, &prm);
    if (res.IsNull() && std::getenv("XT_DEBUG")) {
      double len = 0;
      for (size_t i = 1; i < pts.size(); ++i) len += pts[i].Distance(pts[i - 1]);
      std::fprintf(stderr, "  sp-curve sampling failed: %zu pts, length %g, t %g..%g, uv0 %g %g\n", pts.size(), len, c2->FirstParameter(),
                   c2->LastParameter(), c2->Value(c2->FirstParameter()).X(), c2->Value(c2->FirstParameter()).Y());
    }
    return res;
  }

  // ------------------------------------------------------------ surfaces
  const Surf* surface(int idx, const std::vector<gp_Pnt>* probe) {
    if (idx <= 0) return nullptr;
    auto it = surfs_.find(idx);
    if (it != surfs_.end()) return &it->second;
    if (badSurfs_.count(idx)) return nullptr;
    const Node* n = node(idx);
    Surf s;
    bool ok = false;
    try {
      ok = n && makeSurface(*n, probe, s) && !s.s.IsNull();
    } catch (const Standard_Failure&) {
      ok = false;
    }
    if (!ok) { badSurfs_.insert(idx); return nullptr; }
    return &(surfs_[idx] = s);
  }

  bool makeSurface(const Node& n, const std::vector<gp_Pnt>* probe, Surf& s) {
    gp_Pnt p;
    gp_Dir a, x;
    switch (n.type) {
      case T_PLANE:
        if (!(P(n, "pvec", p) && D(n, "normal", a) && D(n, "x_axis", x))) return false;
        s.s = new Geom_Plane(gp_Ax3(p, a, x));
        return true;
      case T_CYLINDER:
        if (!(P(n, "pvec", p) && D(n, "axis", a) && D(n, "x_axis", x))) return false;
        s.s = new Geom_CylindricalSurface(gp_Ax3(p, a, x), n.num("radius"));
        return true;
      case T_CONE: {
        // Measured on real files: the radius grows along +A (vertices of chamfer cones lie
        // on P + tA + (r + t tan a)(X cos u + Y sin u)), i.e. the OCCT cone on axes (P, A, X).
        // So the parameterisation is R = P + vA + (X cos u + Y sin u)(r + v tan a):
        // v_occt = v / cos a, same natural normal.
        if (!(P(n, "pvec", p) && D(n, "axis", a) && D(n, "x_axis", x))) return false;
        double sa = n.num("sin_half_angle"), ca = n.num("cos_half_angle");
        if (!(ca > 1e-12)) return false;
        s.s = new Geom_ConicalSurface(gp_Ax3(p, a, x), std::atan2(sa, ca), n.num("radius"));
        s.uv = UV_CONE;
        s.vScale = 1.0 / ca;
        return true;
      }
      case T_SPHERE:
        if (!(P(n, "centre", p) && D(n, "axis", a) && D(n, "x_axis", x))) return false;
        s.s = new Geom_SphericalSurface(gp_Ax3(p, a, x), n.num("radius"));
        return true;
      case T_TORUS: {
        if (!(P(n, "centre", p) && D(n, "axis", a) && D(n, "x_axis", x))) return false;
        double R = n.num("major_radius"), r = n.num("minor_radius");
        if (R < 0) {  // lemon: u' = u + pi, v' = pi - v, normal flips
          s.s = new Geom_ToroidalSurface(gp_Ax3(p, a, x), -R, r);
          s.uv = UV_LEMON;
          s.flip = true;
        } else {
          s.s = new Geom_ToroidalSurface(gp_Ax3(p, a, x), R, r);
        }
        return true;
      }
      case T_SWEPT_SURF: {
        Handle(Geom_Curve) c = curve(n.ptr("section"));
        if (c.IsNull() || !D(n, "sweep", a)) return false;
        s.s = new Geom_SurfaceOfLinearExtrusion(c, a);
        return true;
      }
      case T_SPUN_SURF: {
        // XT u = profile parameter, v = angle; OCCT has them the other way round.
        Handle(Geom_Curve) c = curve(n.ptr("profile"));
        if (c.IsNull() || !P(n, "base", p) || !D(n, "axis", a)) return false;
        s.s = new Geom_SurfaceOfRevolution(c, gp_Ax1(p, a));
        s.uv = UV_SWAP;
        s.flip = true;
        return true;
      }
      case T_OFFSET_SURF: {
        const Surf* b = surface(n.ptr("surface"), nullptr);
        const Node* bn = node(n.ptr("surface"));
        if (!b || !bn) return false;
        double off = n.num("offset");
        if (bn->chr("sense") == '-') off = -off;
        if (b->flip) off = -off;
        s.s = new Geom_OffsetSurface(b->s, off);
        s.flip = b->flip;
        s.uv = b->uv;
        s.vScale = b->vScale;
        return true;
      }
      case T_BLENDED_EDGE: {
        // Rolling ball: a tube of radius |range| around the spine. Its parameters do not
        // match the XT blend parameters, so SP-curves on it cannot be mapped.
        Handle(Geom_Curve) spine = curve(n.ptr("spine"));
        double r = std::fabs(n.num("range", 0));
        if (spine.IsNull() || !(r > 1e-9)) return false;
        GeomFill_Pipe pipe(spine, r);
        pipe.Perform(Standard_False, Standard_False);
        s.s = pipe.Surface();
        s.uv = UV_NONE;
        return !s.s.IsNull();
      }
      case T_B_SURFACE: {
        const Node* nn = node(n.ptr("nurbs"));
        if (!nn) return false;
        if (bsOrder_ == 0 && probe && probe->size() >= 3) {
          Handle(Geom_BSplineSurface) sv = bsplineSurface(*nn, true), su = bsplineSurface(*nn, false);
          double dv = probeDistance(sv, *probe), du = probeDistance(su, *probe);
          s.s = dv <= du ? (Handle(Geom_Surface))sv : (Handle(Geom_Surface))su;
          if (dv * 20 < du) st_.bsurfVFastest++;
          else if (du * 20 < dv) st_.bsurfUFastest++;
          if (st_.bsurfVFastest >= 3 && st_.bsurfUFastest == 0) bsOrder_ = 1;
          if (st_.bsurfUFastest >= 3 && st_.bsurfVFastest == 0) bsOrder_ = 2;
          return !s.s.IsNull();
        }
        s.s = bsplineSurface(*nn, bsOrder_ != 2);
        return !s.s.IsNull();
      }
    }
    return false;
  }

  static double probeDistance(const Handle(Geom_BSplineSurface)& s, const std::vector<gp_Pnt>& pts) {
    if (s.IsNull()) return 1e300;
    double worst = 0;
    for (const gp_Pnt& p : pts) {
      GeomAPI_ProjectPointOnSurf pr(p, s);
      worst = std::max(worst, pr.NbPoints() > 0 ? pr.LowerDistance() : 1e300);
    }
    return worst;
  }

  // ------------------------------------------------------------ topology
  bool pointOf(int vertexIdx, gp_Pnt& p) const {
    const Node* v = node(vertexIdx, T_VERTEX);
    const Node* pt = v ? node(v->ptr("point")) : nullptr;
    return pt && P(*pt, "pvec", p);
  }

  // A cone closed at its apex, such as the tip of a drilled hole: one wire (the rim) and a
  // loop that is only the apex vertex. Healing cannot close such a face, so it is made
  // from the cone's own parameters, from the apex to the rim. Null when that does not fit.
  TopoDS_Shape coneToApex(const TopoDS_Face& F, const Node& fn, const Surf* s) const {
    std::vector<gp_Pnt> apex;
    faceVertexPoints(fn, apex);
    if (apex.size() != 1) return TopoDS_Shape();
    try {
      TopExp_Explorer ex(F, TopAbs_EDGE);
      if (!ex.More()) return TopoDS_Shape();
      double a = 0, b = 0;
      Handle(Geom_Curve) c = BRep_Tool::Curve(TopoDS::Edge(ex.Current()), a, b);
      if (c.IsNull()) return TopoDS_Shape();
      gp_Pnt rim = c->Value(0.5 * (a + b));
      GeomAPI_ProjectPointOnSurf pa(apex[0], s->s), pr(rim, s->s);
      if (!pa.NbPoints() || !pr.NbPoints()) return TopoDS_Shape();
      const double size = apex[0].Distance(rim);
      if (!(size > 0) || pa.LowerDistance() > 1e-3 * size || pr.LowerDistance() > 1e-3 * size) return TopoDS_Shape();
      double ua = 0, va = 0, ur = 0, vr = 0;
      pa.LowerDistanceParameters(ua, va);
      pr.LowerDistanceParameters(ur, vr);
      if (std::abs(vr - va) < 1e-12) return TopoDS_Shape();
      BRepBuilderAPI_MakeFace mf(s->s, 0, 2 * M_PI, std::min(va, vr), std::max(va, vr), 1e-7);
      if (!mf.IsDone()) return TopoDS_Shape();
      return mf.Face();
    } catch (const Standard_Failure&) {
      return TopoDS_Shape();
    }
  }

  void faceVertexPoints(const Node& face, std::vector<gp_Pnt>& out) const {
    std::unordered_set<int> seen;
    for (int li = face.ptr("loop"), guard = 0; li && guard < 100000; ++guard) {
      const Node* l = node(li, T_LOOP);
      if (!l) break;
      int f0 = l->ptr("halfedge"), fi = f0, g2 = 0;
      while (fi && g2++ < 100000) {
        const Node* fin = node(fi, T_FIN);
        if (!fin) break;
        int vx = fin->ptr("vertex");
        gp_Pnt p;
        if (vx && !seen.count(vx) && pointOf(vx, p)) { seen.insert(vx); out.push_back(p); }
        fi = fin->ptr("forward");
        if (fi == f0) break;
      }
      li = l->ptr("next");
    }
    if (out.size() > 12) {  // a spread-out subset is plenty
      std::vector<gp_Pnt> sub;
      for (size_t i = 0; i < 12; ++i) sub.push_back(out[i * out.size() / 12]);
      out.swap(sub);
    }
  }

  TopoDS_Vertex vertex(int idx) {
    auto it = verts_.find(idx);
    if (it != verts_.end()) return it->second;
    TopoDS_Vertex v;
    gp_Pnt p;
    if (!pointOf(idx, p)) return v;
    const Node* n = node(idx);
    double tol = n->num("tolerance");
    B_.MakeVertex(v, p, std::isnan(tol) ? 1e-7 : std::max(tol, 1e-7));
    verts_[idx] = v;
    return v;
  }

  static double param(const Handle(Geom_Curve)& c, const gp_Pnt& p) {
    Handle(Geom_Line) ln = Handle(Geom_Line)::DownCast(c);
    if (!ln.IsNull()) return ElCLib::Parameter(ln->Lin(), p);
    Handle(Geom_Circle) ci = Handle(Geom_Circle)::DownCast(c);
    if (!ci.IsNull()) return ElCLib::Parameter(ci->Circ(), p);
    GeomAPI_ProjectPointOnCurve pr(p, c);
    if (pr.NbPoints() > 0) return pr.LowerDistanceParameter();
    // Endpoint fallback.
    double a = c->FirstParameter(), b = c->LastParameter();
    return c->Value(a).Distance(p) <= c->Value(b).Distance(p) ? a : b;
  }

  void growTolerance(const TopoDS_Vertex& v, const gp_Pnt& onCurve) {
    double d = BRep_Tool::Pnt(v).Distance(onCurve);
    if (d > BRep_Tool::Tolerance(v)) B_.UpdateVertex(v, d * 1.05);
  }

  // The OCCT edge, oriented along the XT edge direction.
  bool edge(int idx, TopoDS_Edge& out) {
    auto it = edges_.find(idx);
    if (it != edges_.end()) { out = it->second; return true; }
    if (badEdges_.count(idx)) return false;
    st_.edges++;
    bool ok = false;
    try {
      ok = makeEdge(idx, out);
    } catch (const Standard_Failure&) {
      ok = false;
    }
    if (!ok) { badEdges_.insert(idx); st_.edgesFailed++; return false; }
    edges_[idx] = out;
    return true;
  }

  bool makeEdge(int idx, TopoDS_Edge& out) {
    const Node* e = node(idx, T_EDGE);
    if (!e) return false;
    static const bool dbgE = std::getenv("XT_DEBUG") != nullptr;
    if (dbgE) { const Node* cn = node(e->ptr("curve")); std::fprintf(stderr, "  edge %d curve %s\n", idx, typeName(cn).c_str()); std::fflush(stderr); }
    const Node* fp = node(e->ptr("halfedge"), T_FIN);
    const Node* fo = fp ? node(fp->ptr("other"), T_FIN) : nullptr;
    // Tolerant edges have no curve of their own: use whichever fin SP-curve converts.
    int ci = 0;
    Handle(Geom_Curve) c;
    for (int cand : {e->ptr("curve"), fp ? fp->ptr("curve") : 0, fo ? fo->ptr("curve") : 0}) {
      if (!cand) continue;
      c = curve(cand);
      if (!c.IsNull()) { ci = cand; break; }
      if (cand == e->ptr("curve")) break;  // the edge's own curve is authoritative
    }
    if (c.IsNull()) return false;
    const bool fwd = node(ci)->chr("sense") != '-';

    if (dbgE && fp)
      std::fprintf(stderr, "   fin %d sense %c vertex %d | other %d sense %c vertex %d\n", e->ptr("halfedge"), fp->chr("sense"), fp->ptr("vertex"),
                   fo ? fp->ptr("other") : 0, fo ? fo->chr("sense") : '?', fo ? fo->ptr("vertex") : 0);
    // The positive fin's vertex ends the edge, the other fin's vertex starts it.
    int vEnd = fp ? fp->ptr("vertex") : 0;
    int vStart = fo ? fo->ptr("vertex") : 0;
    if (!vStart) vStart = vEnd;
    if (!vEnd) vEnd = vStart;
    TopoDS_Vertex Vs, Ve;
    if (vStart) Vs = vertex(vStart);
    if (vEnd) Ve = vertex(vEnd);

    double tol = e->num("tolerance");
    tol = std::isnan(tol) ? 1e-7 : std::max(tol, 1e-7);
    TopoDS_Vertex V0 = fwd ? Vs : Ve, V1 = fwd ? Ve : Vs;  // along the curve's own direction
    double t0, t1;
    bool flipped = false;
    const bool periodic = c->IsPeriodic();
    const Node* cn = node(ci);
    // Trimmed curve whose basis we build with the XT parameterisation: the interval is
    // explicit, so take it and attach the vertices by proximity. This avoids guessing the
    // direction on periodic bases. (Interpolated intersection curves are parameterised
    // differently, so their trims cannot be used.)
    const Node* basis = cn->type == T_TRIMMED_CURVE ? node(cn->ptr("basis_curve")) : nullptr;
    const bool sameParam = basis && (basis->type == T_LINE || basis->type == T_CIRCLE || basis->type == T_ELLIPSE ||
                                     basis->type == T_B_CURVE || basis->type == T_SP_CURVE);
    double p1 = sameParam ? cn->num("parm_1") : NAN, p2 = sameParam ? cn->num("parm_2") : NAN;
    // parm_1 > parm_2 occurs (Geomagic): the trim is still the interval between them.
    if (!std::isnan(p1) && !std::isnan(p2) && p2 < p1) std::swap(p1, p2);
    if (!std::isnan(p1) && !std::isnan(p2) && !periodic) {
      const double eps = 1e-9 * (1 + std::fabs(p2 - p1));
      if (p1 < c->FirstParameter() - eps || p2 > c->LastParameter() + eps) p1 = p2 = NAN;  // not ours: fall back
      else { p1 = std::max(p1, c->FirstParameter()); p2 = std::min(p2, c->LastParameter()); }
    }
    if (!std::isnan(p1) && !std::isnan(p2) && !Vs.IsNull() && !Ve.IsNull()) {
      t0 = p1;
      t1 = p2;
      if (periodic) while (t1 <= t0 + 1e-12) t1 += c->Period();
      if (!(t1 > t0)) return false;
      const gp_Pnt a = c->Value(t0);
      const bool sFirst = Vs.IsSame(Ve) || BRep_Tool::Pnt(Vs).Distance(a) <= BRep_Tool::Pnt(Ve).Distance(a);
      V0 = sFirst ? Vs : Ve;
      V1 = sFirst ? Ve : Vs;
      TopoDS_Edge E;
      B_.MakeEdge(E, c, tol);
      B_.Add(E, V0.Oriented(TopAbs_FORWARD));
      B_.Add(E, V1.Oriented(TopAbs_REVERSED));
      B_.Range(E, t0, t1);
      growTolerance(V0, c->Value(t0));
      growTolerance(V1, c->Value(t1));
      // Along the XT edge when it starts at Vs; for closed edges fall back to the sense.
      const bool along = Vs.IsSame(Ve) ? fwd : sFirst;
      out = along ? E : TopoDS::Edge(E.Reversed());
      if (dbgE) {
        Bnd_Box bb;
        BRepBndLib::Add(E, bb, Standard_False);
        double dg = bb.IsVoid() ? 0 : std::sqrt(bb.SquareExtent());
        if (dg > 1.0)
          std::fprintf(stderr, "  BIG trimmed edge %d basis %s p=%g..%g t=%g..%g diag=%g vdist=%g major=%g minor=%g\n", idx, typeName(basis).c_str(),
                       cn->num("parm_1"), cn->num("parm_2"), t0, t1, dg, BRep_Tool::Pnt(Vs).Distance(BRep_Tool::Pnt(Ve)),
                       basis->num("major_radius"), basis->num("minor_radius"));
      }
      return true;
    }
    if (V0.IsNull() || V1.IsNull()) {  // ring edge without vertices
      t0 = c->FirstParameter();
      t1 = periodic ? t0 + c->Period() : c->LastParameter();
      if (Precision::IsInfinite(t0) || Precision::IsInfinite(t1)) return false;
      B_.MakeVertex(V0, c->Value(t0), tol);
      V1 = V0;
    } else {
      t0 = param(c, BRep_Tool::Pnt(V0));
      t1 = param(c, BRep_Tool::Pnt(V1));
      const bool closed = V0.IsSame(V1);
      if (periodic) {
        const double T = c->Period();
        if (closed) t1 = t0 + T;
        else {
          while (t1 <= t0 + 1e-12) t1 += T;
          while (t1 - t0 > T) t1 -= T;
        }
      } else if (closed) {
        t0 = c->FirstParameter();
        t1 = c->LastParameter();
      } else if (t1 < t0) {  // direction disagrees with the curve: trust the geometry
        std::swap(t0, t1);
        std::swap(V0, V1);
        flipped = true;
        st_.edgesInverted++;
      }
      if (std::fabs(t1 - t0) < 1e-12) return false;
    }
    if (dbgE)
      std::fprintf(stderr, "   curve %g..%g%s ends %g apart, t %g..%g fwd %d flipped %d\n", c->FirstParameter(), c->LastParameter(),
                   periodic ? " periodic" : "", c->Value(c->FirstParameter()).Distance(c->Value(c->LastParameter())), t0, t1, (int)fwd, (int)flipped);
    TopoDS_Edge E;
    B_.MakeEdge(E, c, tol);
    B_.Add(E, V0.Oriented(TopAbs_FORWARD));
    B_.Add(E, V1.Oriented(TopAbs_REVERSED));
    B_.Range(E, t0, t1);
    growTolerance(V0, c->Value(t0));
    growTolerance(V1, c->Value(t1));
    out = (fwd != flipped) ? E : TopoDS::Edge(E.Reversed());
    if (dbgE) {
      Bnd_Box bb;
      BRepBndLib::Add(E, bb, Standard_False);
      double dg = bb.IsVoid() ? 0 : std::sqrt(bb.SquareExtent());
      if (dg > 1.0)
        std::fprintf(stderr, "  BIG edge %d curve %s t=%g..%g diag=%g V0=(%g %g %g) V1=(%g %g %g)\n", idx, typeName(node(ci)).c_str(), t0, t1, dg,
                     BRep_Tool::Pnt(V0).X(), BRep_Tool::Pnt(V0).Y(), BRep_Tool::Pnt(V0).Z(), BRep_Tool::Pnt(V1).X(), BRep_Tool::Pnt(V1).Y(), BRep_Tool::Pnt(V1).Z());
    }
    return true;
  }

  TopoDS_Shape face(int idx) {
    const Node& fn = *node(idx, T_FACE);
    const Node* sn = node(fn.ptr("surface"));
    std::string kind = typeName(sn);
    BuildStats::Count& cnt = st_.faces[kind];
    cnt.total++;
    const Surf* s = surface(fn.ptr("surface"), nullptr);
    static const bool dbg = std::getenv("XT_DEBUG") != nullptr;
    if (dbg) {
      std::vector<gp_Pnt> pts;
      faceVertexPoints(fn, pts);
      double worst = -1;
      if (s)
        for (const gp_Pnt& p : pts) {
          GeomAPI_ProjectPointOnSurf pr(p, s->s);
          worst = std::max(worst, pr.NbPoints() ? pr.LowerDistance() : 1e9);
        }
      std::fprintf(stderr, "face %d %s surf=%s verts=%zu maxdist=%g", idx, kind.c_str(), s ? "ok" : "FAIL", pts.size(), worst);
      if (sn && sn->type == T_CONE) {
        std::fprintf(stderr, " r=%g sin=%g cos=%g", sn->num("radius"), sn->num("sin_half_angle"), sn->num("cos_half_angle"));
      }
      std::fprintf(stderr, "\n");
      std::fflush(stderr);
    }
    if (!s) return TopoDS_Shape();
    if (const char* only = std::getenv("XT_ONLY")) {  // diagnostics: build only these faces
      if ((std::string(",") + only + ",").find("," + std::to_string(idx) + ",") == std::string::npos) return TopoDS_Shape();
    }

    // Face normal follows the natural normal when face and surface senses agree.
    const bool sameNatural = (fn.chr("sense") == '-') == (sn->chr("sense") == '-');
    const bool occtSame = sameNatural != s->flip;
    double tol = fn.num("tolerance");
    tol = std::isnan(tol) ? 1e-7 : std::max(tol, 1e-7);

    TopoDS_Face F;
    B_.MakeFace(F, s->s, tol);
    int xtLoops = 0, wires = 0;
    for (int li = fn.ptr("loop"), guard = 0; li && guard < 100000; ++guard) {
      ++xtLoops;
      const Node* l = node(li, T_LOOP);
      if (!l) break;
      TopoDS_Wire W;
      B_.MakeWire(W);
      int nEdges = 0;
      int f0 = l->ptr("halfedge"), fi = f0, g2 = 0;
      while (fi && g2++ < 100000) {
        const Node* fin = node(fi, T_FIN);
        if (!fin) break;
        TopoDS_Edge E;
        if (dbg && std::getenv("XT_FACE") && std::atoi(std::getenv("XT_FACE")) == idx) std::fprintf(stderr, "  fin %d edge %d\n", fi, fin->ptr("edge"));
        if (fin->ptr("edge") && edge(fin->ptr("edge"), E)) {
          B_.Add(W, fin->chr("sense") == '-' ? E.Reversed() : E);
          ++nEdges;
        }
        fi = fin->ptr("forward");
        if (fi == f0) break;
      }
      if (nEdges) {
        if (!occtSame) W.Reverse();
        B_.Add(F, W);
        ++wires;
      }
      li = l->ptr("next");
    }
    // A face that lost all its boundaries would be healed into the whole (possibly
    // unbounded) surface; only spheres and tori are complete without any loop.
    if (wires == 0 && (xtLoops > 0 || (sn->type != T_SPHERE && sn->type != T_TORUS))) return TopoDS_Shape();
    TopoDS_Shape result;
    if (dbg) { std::fprintf(stderr, "  loops=%d wires=%d occtSame=%d -> ShapeFix\n", xtLoops, wires, (int)occtSame); std::fflush(stderr); }
    if (dbg && std::getenv("XT_FACE") && std::atoi(std::getenv("XT_FACE")) == idx) dumpFace(F);
    if (const char* skip = std::getenv("XT_NOFIX")) {  // diagnostics: faces to leave unhealed
      if (std::string(",") + skip + "," == "," + std::to_string(idx) + "," || std::string(skip) == "*") {
        cnt.built++;
        st_.builtFaces.emplace_back(F, kind);
        return occtSame ? TopoDS_Shape(F) : TopoDS_Shape(F.Reversed());
      }
    }
    FixJob job{&F};
    if (guarded(runFix, &job) && job.ok) {
      if (dbg) { std::fprintf(stderr, "  healed\n"); std::fflush(stderr); }
      result = job.out;
    } else if (sn->type == T_CONE && wires == 1 && xtLoops == 2) {
      result = coneToApex(F, fn, s);
      if (result.IsNull()) return TopoDS_Shape();
      if (dbg) { std::fprintf(stderr, "  built from apex to rim\n"); std::fflush(stderr); }
    } else {
      return TopoDS_Shape();
    }
    if (!occtSame) result.Reverse();
    cnt.built++;
    st_.builtFaces.emplace_back(result, kind);
    return result;
  }

  // Healing can give a face on a periodic surface boundary curves that wind over
  // dozens or thousands of periods, and meshing such a face never ends. A real face stays
  // near the surface bounds and spans at most one period (two, allowing for the seam), except
  // on a cylinder or cone, where a thread may wind many turns.
  static bool saneUV(const TopoDS_Face& f) {
    double u0, u1, v0, v1;
    try {
      BRepTools::UVBounds(f, u0, u1, v0, v1);
    } catch (const Standard_Failure&) {
      return false;
    }
    if (std::isnan(u0) || std::isnan(u1) || std::isnan(v0) || std::isnan(v1)) return false;
    if (u1 < u0 || v1 < v0) return true;  // no boundary curves: left to the mesher
    Handle(Geom_Surface) s = BRep_Tool::Surface(f);
    if (s.IsNull()) return false;
    double su0, su1, sv0, sv1;
    s->Bounds(su0, su1, sv0, sv1);
    const bool helix = s->IsKind(STANDARD_TYPE(Geom_CylindricalSurface)) || s->IsKind(STANDARD_TYPE(Geom_ConicalSurface));
    const double turns = helix ? 1000 : 2;
    auto ok = [turns](double a, double b, bool periodic, double period, double lo, double hi) {
      if (periodic) return b - a <= turns * period;
      if (Precision::IsInfinite(lo) || Precision::IsInfinite(hi)) return true;
      const double room = hi - lo;
      return a >= lo - room && b <= hi + room;
    };
    return ok(u0, u1, s->IsUPeriodic(), s->IsUPeriodic() ? s->UPeriod() : 0, su0, su1) &&
           ok(v0, v1, s->IsVPeriodic(), s->IsVPeriodic() ? s->VPeriod() : 0, sv0, sv1);
  }

  void dropFace(size_t k, int& reason) {
    reason++;
    st_.facesDropped++;
    st_.faces[st_.builtFaces[k].second].built--;
    st_.builtFaces[k].first.Nullify();
  }

  TopoDS_Shape body(int idx) {
    auto it = bodyFaces_.find(idx);
    if (it == bodyFaces_.end()) return TopoDS_Shape();
    std::vector<std::pair<TopoDS_Shape, size_t>> faces;  // face, index in st_.builtFaces
    static const bool timing = std::getenv("XT_TIMING") != nullptr;
    for (int fi : it->second) {
      if (late()) break;
      const auto t0 = Clock::now();
      TopoDS_Shape s = face(fi);
      if (timing) {
        const double dt = std::chrono::duration<double>(Clock::now() - t0).count();
        if (dt > 0.2) std::fprintf(stderr, "  slow face %d (%s): %.2fs\n", fi, typeName(node(node(fi)->ptr("surface"))).c_str(), dt);
      }
      if (s.IsNull()) continue;
      if (!saneUV(TopoDS::Face(s))) {
        if (timing) {
          double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
          try { BRepTools::UVBounds(TopoDS::Face(s), u0, u1, v0, v1); } catch (const Standard_Failure&) {}
          Handle(Geom_Surface) gs = BRep_Tool::Surface(TopoDS::Face(s));
          double a, b, c, d;
          gs->Bounds(a, b, c, d);
          std::fprintf(stderr, "  bad uv face %d (%s, %s): u %g..%g v %g..%g, surface u %g..%g%s v %g..%g%s\n", fi,
                       typeName(node(node(fi)->ptr("surface"))).c_str(), gs->DynamicType()->Name(), u0, u1, v0, v1,
                       a, b, gs->IsUPeriodic() ? " periodic" : "", c, d, gs->IsVPeriodic() ? " periodic" : "");
        }
        dropFace(st_.builtFaces.size() - 1, st_.droppedUV);
        continue;
      }
      faces.emplace_back(s, st_.builtFaces.size() - 1);
    }
    if (faces.empty()) return TopoDS_Shape();
    TopoDS_Compound all;
    B_.MakeCompound(all);
    for (auto& f : faces) B_.Add(all, f.first);

    // Extent of the body from its edge curves (reliable, unlike healed face bounds).
    Bnd_Box eb;
    for (TopExp_Explorer ex(all, TopAbs_EDGE); ex.More(); ex.Next()) {
      try {
        Bnd_Box one;
        BRepBndLib::Add(ex.Current(), one, Standard_False);
        eb.Add(one);
      } catch (const Standard_Failure& e) {
        if (std::getenv("XT_DEBUG")) std::fprintf(stderr, "body %d: edge bounds failed: %s\n", idx, e.GetMessageString());
      }
    }
    if (eb.IsVoid()) return all;
    const double diag = std::sqrt(eb.SquareExtent());
    // Mesh here with the renderer's settings (it reuses this triangulation), then drop
    // faces whose triangles run far outside the body: healing artefacts.
    // Faces are meshed one at a time: the time limit is checked after each (the mesher
    // itself does not stop when asked to), and on big bodies this is also faster than
    // OCCT's parallel mode (a 30 000-face test assembly: 58 s against 74 s). Faces left over when time
    // is up have no triangulation and are dropped below.
    try {
      IMeshTools_Parameters mp;
      mp.Deflection = std::max(diag, 1e-6) * 0.0015;
      mp.Angle = 0.35;
      mp.InParallel = Standard_False;
      static const bool meshDebug = std::getenv("XT_MESHDEBUG") != nullptr;
      const auto t0 = Clock::now();
      for (auto& f : faces) {
        if (late()) break;
        const auto t1 = Clock::now();
        BRepMesh_IncrementalMesh(f.first, mp);
        const double dt = std::chrono::duration<double>(Clock::now() - t1).count();
        if (meshDebug && dt > 0.05)
          std::fprintf(stderr, "  mesh %s face %zu: %.2fs\n", st_.builtFaces[f.second].second.c_str(), f.second, dt);
      }
      if (timing) {
        const double dt = std::chrono::duration<double>(Clock::now() - t0).count();
        if (dt > 0.2) std::fprintf(stderr, "  slow mesh of body %d (%zu faces): %.2fs\n", idx, faces.size(), dt);
      }
    } catch (const Standard_Failure&) {
      return all;
    }
    Bnd_Box lim = eb;
    lim.Enlarge(std::max(diag, 1e-6));
    if (std::getenv("XT_DEBUG")) std::fprintf(stderr, "body %d: %zu faces, edge box diag %g\n", idx, faces.size(), diag);
    TopoDS_Compound c;
    B_.MakeCompound(c);
    bool any = false;
    for (auto& f : faces) {
      // A face the mesher could not triangulate is dropped too: meshing it again later
      // (the renderer meshes the whole shape) can loop for minutes inside OCCT.
      TopLoc_Location loc;
      if (BRep_Tool::Triangulation(TopoDS::Face(f.first), loc).IsNull()) {
        if (std::getenv("XT_DEBUG")) {
          std::fprintf(stderr, "body %d: face %zu (%s) not meshed\n", idx, f.second, st_.builtFaces[f.second].second.c_str());
          dumpFace(TopoDS::Face(f.first));
        }
        dropFace(f.second, st_.droppedUnmeshed);
        continue;
      }
      Bnd_Box fb;
      BRepBndLib::Add(f.first, fb);  // uses the triangulation
      double a0, b0, c0, a1, b1, c1;
      if (!fb.IsVoid()) {
        fb.Get(a0, b0, c0, a1, b1, c1);
        if (lim.IsOut(gp_Pnt(a0, b0, c0)) || lim.IsOut(gp_Pnt(a1, b1, c1))) {
          dropFace(f.second, st_.droppedRunaway);
          continue;
        }
      }
      B_.Add(c, f.first);
      any = true;
    }
    return any ? TopoDS_Shape(c) : TopoDS_Shape();
  }

  bool transform(int idx, gp_Trsf& t) const {
    const Node* n = node(idx, T_TRANSFORM);
    if (!n || n->count("rotation_matrix") < 9) return false;
    double r[9], v[3] = {0, 0, 0};
    for (int i = 0; i < 9; ++i) r[i] = n->num("rotation_matrix", i);
    n->vec("translation_vector", v);
    if (std::getenv("XT_TRANSPOSE")) {  // diagnostics: try the other matrix layout
      std::swap(r[1], r[3]); std::swap(r[2], r[6]); std::swap(r[5], r[7]);
    }
    try {
      t.SetValues(r[0], r[1], r[2], v[0], r[3], r[4], r[5], v[1], r[6], r[7], r[8], v[2]);
      double sc = n->num("scale");
      if (!std::isnan(sc) && std::fabs(sc - 1) > 1e-12 && sc > 0) {
        gp_Trsf s;
        s.SetScale(gp_Pnt(0, 0, 0), sc);
        t = s * t;
      }
    } catch (const Standard_Failure&) {
      return false;
    }
    return true;
  }

  // Body or assembly, built once and shared between instances.
  TopoDS_Shape part(int idx, int depth) {
    if (depth > 32) return TopoDS_Shape();
    auto it = parts_.find(idx);
    if (it != parts_.end()) return it->second;
    TopoDS_Shape res;
    const Node* n = node(idx);
    if (n && n->type == T_BODY) res = body(idx);
    else if (n && n->type == T_ASSEMBLY) {
      TopoDS_Compound c;
      B_.MakeCompound(c);
      bool any = false;
      for (int ii = n->ptr("sub_instance"), guard = 0; ii && guard < 100000; ++guard) {
        const Node* in = node(ii, T_INSTANCE);
        if (!in) break;
        if (late()) break;
        TopoDS_Shape s = part(in->ptr("part"), depth + 1);
        if (!s.IsNull()) {
          gp_Trsf t;
          if (transform(in->ptr("transform"), t)) s = s.Moved(TopLoc_Location(t));
          B_.Add(c, s);
          any = true;
        }
        ii = in->ptr("next_in_part");
      }
      if (any) res = c;
    }
    parts_[idx] = res;
    return res;
  }
};

}  // namespace

bool hasTriangulation(const TopoDS_Shape& shape) {
  bool any = false;
  for (TopExp_Explorer ex(shape, TopAbs_FACE); ex.More(); ex.Next()) {
    TopLoc_Location loc;
    if (BRep_Tool::Triangulation(TopoDS::Face(ex.Current()), loc).IsNull()) return false;
    any = true;
  }
  return any;
}

bool build(const File& file, TopoDS_Shape& out, BuildStats& stats, std::string& err, double seconds) {
  try {
    Builder b(file, stats, seconds);
    return b.run(out, err);
  } catch (const Standard_Failure& e) {
    err = std::string("OCCT: ") + e.GetMessageString();
  } catch (const std::exception& e) {
    err = e.what();
  }
  return false;
}

}  // namespace xt
