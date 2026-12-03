// Builds an Open CASCADE shape from a parsed Parasolid XT file (see xt_reader.h).
//
// Geometry is converted to the nearest OCCT equivalent (analytic surfaces and curves,
// NURBS, surfaces of revolution / extrusion, offsets). Intersection curves are
// interpolated through their chart points, SP-curves are sampled on their surface,
// rolling-ball blends become pipe surfaces. Topology is rebuilt with shared vertices
// and edges, then OCCT shape healing adds the parameter-space curves meshing needs.
// The result is meant for display (thumbnails, preview), not for modelling.
#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

#include <TopoDS_Shape.hxx>

#include "xt_reader.h"

namespace xt {

struct BuildStats {
  struct Count { int total = 0, built = 0; };
  std::map<std::string, Count> faces;  // by surface type name
  int edges = 0, edgesFailed = 0, edgesInverted = 0;
  int facesDropped = 0;  // built, then left out: the three reasons below
  int droppedUV = 0, droppedUnmeshed = 0, droppedRunaway = 0;
  bool timedOut = false;  // the time limit was reached: the shape is partial
  int bsurfUFastest = 0, bsurfVFastest = 0;  // pole order votes (diagnostics)
  std::map<std::string, int> missingCurves;  // curve types that could not be converted
  std::vector<std::pair<TopoDS_Shape, std::string>> builtFaces;  // face, surface type (diagnostics)
};

// Converts the whole transmit file (body, assembly or list of parts) to one shape.
// Every face of the result is already triangulated (each body with its own deflection);
// faces the mesher could not handle are left out. See hasTriangulation().
// seconds > 0 limits the work: once it is used up, the bodies done so far are returned.
bool build(const File& file, TopoDS_Shape& out, BuildStats& stats, std::string& err, double seconds = 0);

// True when every face of the shape has a triangulation. Meshing such a shape again is
// not needed, and is best avoided: see build().
bool hasTriangulation(const TopoDS_Shape& shape);

}  // namespace xt
