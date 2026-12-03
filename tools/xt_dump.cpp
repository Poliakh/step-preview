// xt-dump: reads Parasolid transmit files (.x_t, .x_b), converts them to Open CASCADE
// shapes, meshes them and reports how many faces of each surface type came through.
// Usage: xt-dump [--nodes] [--seconds N] <file> [...]
//   --nodes      also count the nodes of each type
//   --seconds N  time limit for the conversion, as the thumbnail renderer uses it
#include "../src/xt/xt_build.h"
#include "../src/xt/xt_reader.h"

#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepBndLib.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <Message_PrinterOStream.hxx>
#include <Poly_Triangulation.hxx>
#include <TopoDS.hxx>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <algorithm>
#include <map>

int wmain(int argc, wchar_t** argv) {
  Message::DefaultMessenger()->RemovePrinters(STANDARD_TYPE(Message_PrinterOStream));
  auto dirs = xt::schemaDirs("");
  bool showNodes = false;
  double seconds = 0;
  int bad = 0;
  for (int i = 1; i < argc; ++i) {
    if (std::wstring(argv[i]) == L"--nodes") { showNodes = true; continue; }
    if (std::wstring(argv[i]) == L"--seconds" && i + 1 < argc) { seconds = _wtof(argv[++i]); continue; }
    std::ifstream f(std::filesystem::path(argv[i]), std::ios::binary);
    std::string name = std::filesystem::path(argv[i]).filename().u8string();
    std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    auto t0 = std::chrono::steady_clock::now();
    auto lap = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    xt::File file;
    std::string err;
    bool ok = xt::read(data, dirs, file, err);
    std::printf("== %s\n   %s | parse: %s, %zu nodes, %.2fs\n", name.c_str(), file.schemaName.c_str(),
                ok ? "OK" : err.c_str(), file.nodes.size(), lap());
    if (!ok) { ++bad; continue; }
    if (showNodes) {
      std::map<std::string, int> counts;
      for (const auto& kv : file.nodes) counts[std::to_string(kv.second.type) + " " + kv.second.def->name]++;
      std::string line = "  ";
      for (const auto& c : counts) line += " " + c.first + "=" + std::to_string(c.second);
      std::printf("%s\n", line.c_str());
    }
    TopoDS_Shape shape;
    xt::BuildStats st;
    if (!xt::build(file, shape, st, err, seconds)) { std::printf("   build failed: %s\n", err.c_str()); ++bad; continue; }
    double tb = lap();
    Bnd_Box box;
    BRepBndLib::Add(shape, box);
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    double diag = std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0) + (z1 - z0) * (z1 - z0));
    if (!xt::hasTriangulation(shape)) {
      BRepMesh_IncrementalMesh mesh(shape, diag * 0.0015, Standard_False, 0.35, Standard_True);
    }
    std::map<std::string, std::pair<int, int>> meshed;  // type -> (meshed, built)
    int totalFaces = 0, totalMeshed = 0, tris = 0;
    for (const auto& bf : st.builtFaces) {
      if (bf.first.IsNull()) continue;
      TopLoc_Location loc;
      Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(TopoDS::Face(bf.first), loc);
      auto& m = meshed[bf.second];
      m.second++;
      if (!t.IsNull() && t->NbTriangles() > 0) { m.first++; totalMeshed++; tris += t->NbTriangles(); }
    }
    for (const auto& fc : st.faces) totalFaces += fc.second.total;
    std::printf("   build %.2fs, mesh %.2fs | size %.1f x %.1f x %.1f mm | faces meshed %d / %d (%.0f%%), %d triangles\n",
                tb, lap() - tb, (x1 - x0) * 1000, (y1 - y0) * 1000, (z1 - z0) * 1000, totalMeshed, totalFaces,
                totalFaces ? 100.0 * totalMeshed / totalFaces : 0.0, tris);
    std::string line = "   by surface:";
    for (const auto& fc : st.faces)
      line += " " + fc.first + " " + std::to_string(meshed[fc.first].first) + "/" + std::to_string(fc.second.total);
    std::printf("%s\n", line.c_str());
    if (st.timedOut) std::printf("   TIME LIMIT reached: partial shape\n");
    std::printf("   edges %d, failed %d, direction fixed %d | faces dropped %d (bad uv %d, not meshed %d, runaway %d) | B-surface pole order votes: v-fastest %d, u-fastest %d\n",
                st.edges, st.edgesFailed, st.edgesInverted, st.facesDropped, st.droppedUV, st.droppedUnmeshed, st.droppedRunaway, st.bsurfVFastest, st.bsurfUFastest);
    {  // faces with the largest bounding boxes (diagnostics for runaway geometry)
      std::vector<std::pair<double, std::string>> big;
      for (const auto& bf : st.builtFaces) {
        if (bf.first.IsNull()) continue;
        Bnd_Box fb;
        BRepBndLib::Add(bf.first, fb);
        if (fb.IsVoid()) continue;
        double a0, b0, c0, a1, b1, c1;
        fb.Get(a0, b0, c0, a1, b1, c1);
        big.emplace_back(std::sqrt((a1 - a0) * (a1 - a0) + (b1 - b0) * (b1 - b0) + (c1 - c0) * (c1 - c0)), bf.second);
      }
      std::sort(big.begin(), big.end(), [](auto& x, auto& y) { return x.first > y.first; });
      line = "   largest faces:";
      for (size_t k = 0; k < big.size() && k < 3; ++k) line += " " + big[k].second + " " + std::to_string((int)(big[k].first * 1000)) + "mm";
      std::printf("%s\n", line.c_str());
    }
    if (!st.missingCurves.empty()) {
      line = "   unconverted curves:";
      for (const auto& mc : st.missingCurves) line += " " + mc.first + "=" + std::to_string(mc.second);
      std::printf("%s\n", line.c_str());
    }
  }
  return bad;
}
