// Interactive OpenGL view of a converted model (step-mesh.exe --view <hwnd>).
//
// The preview DLL (src/preview/preview.cpp) creates a window in the preview pane and starts
// step-mesh.exe with that window's handle. This file shows the model in a child window of
// it: mouse drag turns the model (quaternion orbit, no tilt limit), the wheel zooms,
// double-click or Home resets the view, arrow keys rotate in steps, E shows or hides the
// edges. With CAD navigation on (N key, or the installer option; stored per user in
// HKCU\Software\AppDataLow\A3D STEP Preview, value CadNavigation) the right button
// moves the model and the wheel zooms toward the point under the cursor. With rotation about
// the cursor on (P key, or the installer option; value OrbitAtCursor) a drag turns the model
// about the point of it under the cursor instead of about its centre.
// Sharp edges and boundaries are solid lines; tangent joins are dash-dot, cut into plain
// line segments here rather than with glLineStipple (a stippled line strip was followed by
// crashes inside a graphics driver).

#include "mesh_view.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <GL/gl.h>
#include <io.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

// Per-user setting. AppDataLow: this process runs at low integrity inside Explorer's
// preview host and may write only there.
const wchar_t kSettingsKey[] = L"Software\\AppDataLow\\A3D STEP Preview";

bool readSetting(const wchar_t* name) {
  DWORD value = 0, size = sizeof(value);
  return RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS &&
         value != 0;
}

void writeSetting(const wchar_t* name, bool on) {
  HKEY key = nullptr;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
    return;
  DWORD value = on ? 1 : 0;
  RegSetValueExW(key, name, 0, REG_DWORD, (const BYTE*)&value, sizeof(value));
  RegCloseKey(key);
}

struct Vertex { float x, y, z, nx, ny, nz; };
struct Point { float x, y, z; };
struct Model {
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
  std::vector<Point> edges;    // solid edge segments: point pairs
  std::vector<Point> tangent;  // dash-dot pieces of tangent edges: point pairs
};

struct Rotation {
  double w = 1, x = 0, y = 0, z = 0;
  static Rotation axis(double degrees, double ax, double ay, double az) {
    double h = degrees * 3.14159265358979323846 / 360; double s = std::sin(h);
    return {std::cos(h), ax * s, ay * s, az * s};
  }
  Rotation operator*(const Rotation& b) const {
    return {w * b.w - x * b.x - y * b.y - z * b.z, w * b.x + x * b.w + y * b.z - z * b.y,
            w * b.y - x * b.z + y * b.w + z * b.x, w * b.z + x * b.y - y * b.x + z * b.w};
  }
  void normalize() { double n = std::sqrt(w * w + x * x + y * y + z * z); w /= n; x /= n; y /= n; z /= n; }
  // The rotation applied to a point (model to view), and its inverse.
  void turn(const double p[3], double out[3], bool inverse = false) const {
    double s = inverse ? -1 : 1, qx = x * s, qy = y * s, qz = z * s;
    double tx = 2 * (qy * p[2] - qz * p[1]), ty = 2 * (qz * p[0] - qx * p[2]), tz = 2 * (qx * p[1] - qy * p[0]);
    out[0] = p[0] + w * tx + (qy * tz - qz * ty);
    out[1] = p[1] + w * ty + (qz * tx - qx * tz);
    out[2] = p[2] + w * tz + (qx * ty - qy * tx);
  }
  void apply() const {
    double m[] = {1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y), 0,
                  2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x), 0,
                  2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y), 0, 0, 0, 0, 1};
    glMultMatrixd(m);
  }
};

// ---- Reading the SMP1 blob (same checks the preview DLL used to make).
struct Reader {
  const std::string& s; size_t pos = 0;
  bool get(void* dst, size_t n) { if (pos + n > s.size()) return false; std::memcpy(dst, s.data() + pos, n); pos += n; return true; }
};

bool finite(const Point& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

// Cuts a polyline into dash-dot pieces (dash, gap, dot, gap; lengths in model units after
// normalising the model to radius 1), continuing the pattern along the whole polyline.
void dashDot(const std::vector<Point>& line, std::vector<Point>& out) {
  static const double pattern[] = {0.045, 0.016, 0.006, 0.016};
  int phase = 0; double left = pattern[0];
  for (size_t k = 1; k < line.size(); ++k) {
    Point a = line[k - 1], b = line[k];
    double dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
    double len = std::sqrt(dx * dx + dy * dy + dz * dz), t = 0;
    if (!(len > 0)) continue;
    while (t < len) {
      double step = std::min(left, len - t);
      if (phase % 2 == 0) {  // dash or dot: draw
        double t0 = t / len, t1 = (t + step) / len;
        out.push_back({(float)(a.x + dx * t0), (float)(a.y + dy * t0), (float)(a.z + dz * t0)});
        out.push_back({(float)(a.x + dx * t1), (float)(a.y + dy * t1), (float)(a.z + dz * t1)});
      }
      t += step; left -= step;
      if (left <= 1e-12) { phase = (phase + 1) % 4; left = pattern[phase]; }
    }
  }
}

bool parse(const std::string& blob, Model& m) {
  Reader r{blob};
  uint32_t head[4]{};
  if (!r.get(head, sizeof(head)) || head[0] != 0x31504D53 || !head[1] || head[1] > 2000000 || !head[2] ||
      head[2] > 12000000 || head[2] % 3 || head[3] > 7) return false;
  m.vertices.resize(head[1]); m.indices.resize(head[2]);
  if (!r.get(m.vertices.data(), m.vertices.size() * sizeof(Vertex)) || !r.get(m.indices.data(), m.indices.size() * 4)) return false;
  for (auto i : m.indices) if (i >= m.vertices.size()) return false;
  if (head[3] & 2) {
    uint32_t n = 0;
    if (!r.get(&n, 4) || n > 4000000 || n % 2) return false;
    m.edges.resize(n);
    if (!r.get(m.edges.data(), n * sizeof(Point))) return false;
  }
  std::vector<uint32_t> lens; std::vector<Point> tan;
  if (head[3] & 4) {
    uint32_t th[2]{};
    if (!r.get(th, sizeof(th)) || th[1] > 4000000 || th[0] > th[1] / 2) return false;
    lens.resize(th[0]); tan.resize(th[1]);
    if (!r.get(lens.data(), lens.size() * 4) || !r.get(tan.data(), tan.size() * sizeof(Point))) return false;
    uint64_t sum = 0;
    for (auto n : lens) { if (n < 2) { sum = UINT64_MAX; break; } sum += n; }
    if (sum != th[1]) { lens.clear(); tan.clear(); }
  }
  // Y-up files are turned to Z-up; then everything is centred and scaled to radius 1.
  float lo[3] = {FLT_MAX, FLT_MAX, FLT_MAX}, hi[3] = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
  for (auto& v : m.vertices) {
    float* f = &v.x;
    for (int j = 0; j < 6; ++j) if (!std::isfinite(f[j])) return false;
    if (head[3] & 1) { std::swap(v.y, v.z); v.z = -v.z; std::swap(v.ny, v.nz); v.nz = -v.nz; }
    for (int j = 0; j < 3; ++j) { lo[j] = std::min(lo[j], f[j]); hi[j] = std::max(hi[j], f[j]); }
  }
  double radius = 0;
  for (int j = 0; j < 3; ++j) { double d = (double)hi[j] - lo[j]; radius += d * d; }
  radius = std::sqrt(radius) * 0.5;
  if (!(radius > 0) || !std::isfinite(radius)) return false;
  auto place = [&](float* f) { for (int j = 0; j < 3; ++j) f[j] = (float)(((double)f[j] - ((double)hi[j] + lo[j]) * 0.5) / radius); };
  for (auto& v : m.vertices) place(&v.x);
  for (auto* list : {&m.edges, &tan}) {
    for (auto& p : *list) if (!finite(p)) { list->clear(); break; }
    for (auto& p : *list) { if (head[3] & 1) { std::swap(p.y, p.z); p.z = -p.z; } place(&p.x); }
  }
  if (tan.empty()) lens.clear();
  size_t at = 0;
  std::vector<Point> line;
  for (auto n : lens) {
    line.assign(tan.begin() + at, tan.begin() + at + n); at += n;
    dashDot(line, m.tangent);
  }
  if (m.tangent.size() > 8000000) m.tangent.clear();
  return true;
}

// ---- The window.
struct View {
  HWND parent = nullptr, hwnd = nullptr; HDC dc = nullptr; HGLRC gl = nullptr;
  Model model; bool dragging = false, panning = false, showEdges = true, cad = false, orbitAtCursor = false; POINT last{};
  Rotation orientation = home(); double zoom = 1;
  double centerX = 0, centerY = 0;  // view centre in view units (moved by panning or by turning about a pivot)
  bool hasPivot = false; double pivot[3]{};  // model point the current drag turns about
  static Rotation home() { return Rotation::axis(-60, 1, 0, 0) * Rotation::axis(45, 0, 0, 1); }
  void rotate(double horizontal, double vertical) {
    double before[3], after[3];
    if (hasPivot) orientation.turn(pivot, before);
    orientation = Rotation::axis(horizontal, 0, 1, 0) * Rotation::axis(vertical, 1, 0, 0) * orientation;
    orientation.normalize();
    if (hasPivot) {  // keep the pivot where it is on the screen
      orientation.turn(pivot, after);
      centerX += after[0] - before[0]; centerY += after[1] - before[1];
    }
  }
  void reset() { orientation = home(); zoom = 1; centerX = centerY = 0; hasPivot = false; InvalidateRect(hwnd, nullptr, FALSE); }
  // Half width and half height of the visible area, in view units.
  void extents(double& ex, double& ey) const {
    RECT r; GetClientRect(hwnd, &r);
    double aspect = (double)std::max(1L, r.right) / std::max(1L, r.bottom), extent = 1.25 / zoom;
    ex = extent * std::max(1.0, aspect); ey = extent * std::max(1.0, 1 / aspect);
  }
  // Wheel zoom; with CAD navigation the point under the cursor stays where it is.
  void zoomAt(double factor, POINT screen) {
    double ex, ey; extents(ex, ey);
    RECT r; GetClientRect(hwnd, &r);
    ScreenToClient(hwnd, &screen);
    double nx = 2.0 * screen.x / std::max(1L, r.right) - 1, ny = 1 - 2.0 * screen.y / std::max(1L, r.bottom);
    double px = centerX + nx * ex, py = centerY + ny * ey;
    zoom = std::clamp(zoom * factor, 0.2, 40.0);
    if (cad && std::abs(nx) <= 1 && std::abs(ny) <= 1) {
      extents(ex, ey);
      centerX = px - nx * ex; centerY = py - ny * ey;
    }
  }
  void pan(int dx, int dy) {
    double ex, ey; extents(ex, ey);
    RECT r; GetClientRect(hwnd, &r);
    centerX -= dx * 2 * ex / std::max(1L, r.right);
    centerY += dy * 2 * ey / std::max(1L, r.bottom);
  }
  void setupMatrices(int width, int height);
  void drawFaces();
  bool pick(POINT client, double out[3]);
  void paint();
};

void View::setupMatrices(int width, int height) {
  glViewport(0, 0, width, height);
  glMatrixMode(GL_PROJECTION); glLoadIdentity();
  double ex, ey; extents(ex, ey);
  glOrtho(centerX - ex, centerX + ex, centerY - ey, centerY + ey, -10, 10);
  glMatrixMode(GL_MODELVIEW); glLoadIdentity();
}

void View::drawFaces() {
  glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_NORMAL_ARRAY);
  glVertexPointer(3, GL_FLOAT, sizeof(Vertex), &model.vertices[0].x);
  glNormalPointer(GL_FLOAT, sizeof(Vertex), &model.vertices[0].nx);
  glDrawElements(GL_TRIANGLES, (GLsizei)model.indices.size(), GL_UNSIGNED_INT, model.indices.data());
  glDisableClientState(GL_NORMAL_ARRAY);
}

// The model point under a client-area point: the faces are drawn into the depth buffer
// only (nothing reaches the screen) and the depth there is read back. False over empty space.
bool View::pick(POINT client, double out[3]) {
  RECT r; GetClientRect(hwnd, &r);
  int width = std::max(1L, r.right), height = std::max(1L, r.bottom);
  if (client.x < 0 || client.y < 0 || client.x >= width || client.y >= height) return false;
  if (!wglMakeCurrent(dc, gl)) return false;
  setupMatrices(width, height);
  orientation.apply();
  glEnable(GL_DEPTH_TEST); glDepthMask(GL_TRUE); glDisable(GL_POLYGON_OFFSET_FILL);
  glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
  glClear(GL_DEPTH_BUFFER_BIT);
  drawFaces();
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  float depth = 1;
  glReadPixels(client.x, height - 1 - client.y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
  wglMakeCurrent(nullptr, nullptr);
  if (!(depth < 1.0f)) return false;
  double ex, ey; extents(ex, ey);
  // glOrtho(..., -10, 10): window depth d = (1 - z_view / 10) / 2.
  double view[3] = {centerX + (2.0 * (client.x + 0.5) / width - 1) * ex, centerY + (1 - 2.0 * (client.y + 0.5) / height) * ey,
                    10.0 * (1 - 2.0 * depth)};
  orientation.turn(view, out, true);
  return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}

// Test hook: preview-test sets A3D_VIEW_CAPTURE to a file path, and every frame is written
// there from the back buffer as a top-down 32-bit BMP. The test then does not depend on the
// compositor: a window covered by a full-screen one may get no new frames on the screen.
void captureFrame(int width, int height) {
  static const wchar_t* path = [] {
    static wchar_t buffer[MAX_PATH];
    return GetEnvironmentVariableW(L"A3D_VIEW_CAPTURE", buffer, MAX_PATH) - 1u < MAX_PATH - 1u ? buffer : nullptr;
  }();
  if (!path) return;
  std::vector<unsigned char> rgba((size_t)width * height * 4), bgra(rgba.size());
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  for (int y = 0; y < height; ++y) {
    const unsigned char* from = &rgba[(size_t)(height - 1 - y) * width * 4];
    unsigned char* to = &bgra[(size_t)y * width * 4];
    for (int x = 0; x < width; ++x) { to[4 * x] = from[4 * x + 2]; to[4 * x + 1] = from[4 * x + 1]; to[4 * x + 2] = from[4 * x]; to[4 * x + 3] = 255; }
  }
  BITMAPINFOHEADER bi{}; bi.biSize = sizeof(bi); bi.biWidth = width; bi.biHeight = -height; bi.biPlanes = 1; bi.biBitCount = 32;
  BITMAPFILEHEADER fh{}; fh.bfType = 0x4d42; fh.bfOffBits = sizeof(fh) + sizeof(bi); fh.bfSize = fh.bfOffBits + (DWORD)bgra.size();
  std::wstring temp = std::wstring(path) + L".tmp";
  if (FILE* f = _wfopen(temp.c_str(), L"wb")) {
    bool ok = std::fwrite(&fh, sizeof(fh), 1, f) == 1 && std::fwrite(&bi, sizeof(bi), 1, f) == 1 &&
              std::fwrite(bgra.data(), bgra.size(), 1, f) == 1;
    ok = std::fclose(f) == 0 && ok;
    if (ok) MoveFileExW(temp.c_str(), path, MOVEFILE_REPLACE_EXISTING);
  }
}

void View::paint() {
  PAINTSTRUCT ps; BeginPaint(hwnd, &ps);
  RECT r; GetClientRect(hwnd, &r);
  int width = std::max(1L, r.right), height = std::max(1L, r.bottom);
  wglMakeCurrent(dc, gl);
  setupMatrices(width, height);
  glClearColor(0.95f, 0.96f, 0.98f, 1);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  GLfloat light[] = {-2, 4, 6, 0}; glLightfv(GL_LIGHT0, GL_POSITION, light);
  orientation.apply();
  glEnable(GL_DEPTH_TEST); glEnable(GL_LIGHTING); glEnable(GL_LIGHT0); glEnable(GL_NORMALIZE); glEnable(GL_COLOR_MATERIAL);
  GLfloat ambient[] = {0.35f, 0.35f, 0.35f, 1};
  glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambient); glLightModeli(GL_LIGHT_MODEL_TWO_SIDE, GL_TRUE);
  glColor3f(0.40f, 0.42f, 0.45f);
  // Push the faces back a little so the edge lines drawn on them win the depth test.
  glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(1.0f, 1.0f);
  drawFaces();
  glDisable(GL_POLYGON_OFFSET_FILL);
  glEnableClientState(GL_VERTEX_ARRAY);
  if (showEdges) {
    glDisable(GL_LIGHTING); glLineWidth(1.0f);
    glEnable(GL_LINE_SMOOTH); glHint(GL_LINE_SMOOTH_HINT, GL_NICEST);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    if (!model.edges.empty()) {
      glColor3f(0.06f, 0.07f, 0.08f);
      glVertexPointer(3, GL_FLOAT, sizeof(Point), &model.edges[0].x);
      glDrawArrays(GL_LINES, 0, (GLsizei)model.edges.size());
    }
    if (!model.tangent.empty()) {
      glColor3f(0.27f, 0.29f, 0.32f);
      glVertexPointer(3, GL_FLOAT, sizeof(Point), &model.tangent[0].x);
      glDrawArrays(GL_LINES, 0, (GLsizei)model.tangent.size());
    }
    glDisable(GL_BLEND); glDisable(GL_LINE_SMOOTH);
  }
  glDisableClientState(GL_VERTEX_ARRAY);
  if (dragging && hasPivot) {  // the point the model turns about, drawn over everything
    glDisable(GL_LIGHTING); glDisable(GL_DEPTH_TEST);
    glPointSize(7.0f); glColor3f(0.85f, 0.35f, 0.10f);
    glBegin(GL_POINTS); glVertex3dv(pivot); glEnd();
    glPointSize(3.0f); glColor3f(1, 1, 1);
    glBegin(GL_POINTS); glVertex3dv(pivot); glEnd();
  }
  captureFrame(width, height);
  SwapBuffers(dc);
  wglMakeCurrent(nullptr, nullptr);
  RECT hint{8, 8, width - 8, 32};
  SetBkMode(ps.hdc, TRANSPARENT); SetTextColor(ps.hdc, RGB(45, 55, 70));
  std::wstring text = orbitAtCursor ? L"Drag: rotate about cursor" : L"Drag: rotate";
  text += cad ? L"  |  Right-drag: move  |  Wheel: zoom to cursor" : L"  |  Wheel: zoom";
  text += L"  |  Double-click: reset  |  E: edges";
  text += cad ? L"  |  N: CAD navigation on" : L"  |  N: CAD navigation off";
  text += orbitAtCursor ? L"  |  P: pivot at cursor on" : L"  |  P: pivot at cursor off";
  DrawTextW(ps.hdc, text.c_str(), -1, &hint, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
  EndPaint(hwnd, &ps);
}

LRESULT CALLBACK viewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  View* v = (View*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  if (msg == WM_NCCREATE) { v = (View*)((CREATESTRUCTW*)lp)->lpCreateParams; SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)v); }
  if (!v) return DefWindowProcW(hwnd, msg, wp, lp);
  switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_PAINT: v->paint(); return 0;
    case WM_MOUSEACTIVATE: return MA_ACTIVATE;
    case WM_LBUTTONDOWN:
      v->dragging = true; v->last = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      // Over empty space the model turns about its centre, as without the option.
      v->hasPivot = v->orbitAtCursor && v->pick(v->last, v->pivot);
      SetFocus(hwnd); SetCapture(hwnd);
      if (v->hasPivot) InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    case WM_LBUTTONUP:
      v->dragging = false; if (!v->panning) ReleaseCapture();
      if (v->hasPivot) { v->hasPivot = false; InvalidateRect(hwnd, nullptr, FALSE); }
      return 0;
    case WM_RBUTTONDOWN:
      if (v->cad) { v->panning = true; v->last = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; SetFocus(hwnd); SetCapture(hwnd); }
      return 0;
    case WM_RBUTTONUP: v->panning = false; if (!v->dragging) ReleaseCapture(); return 0;
    case WM_CONTEXTMENU: return 0;  // no menu, and none from the windows around us
    case WM_CAPTURECHANGED:
      if (v->hasPivot) InvalidateRect(hwnd, nullptr, FALSE);
      v->dragging = v->panning = v->hasPivot = false; return 0;
    case WM_MOUSEMOVE:
      if (v->dragging || v->panning) {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (v->dragging) v->rotate((x - v->last.x) * 0.6, (y - v->last.y) * 0.6);
        else v->pan(x - v->last.x, y - v->last.y);
        v->last = {x, y};
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    case WM_MOUSEWHEEL:
      v->zoomAt(std::pow(1.15, GET_WHEEL_DELTA_WPARAM(wp) / 120.0), {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
      InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_LBUTTONDBLCLK: v->reset(); return 0;
    case WM_KEYDOWN:
      if (wp == VK_HOME || wp == 'R') v->reset();
      else if (wp == VK_LEFT) v->rotate(-10, 0); else if (wp == VK_RIGHT) v->rotate(10, 0);
      else if (wp == VK_UP) v->rotate(0, -10); else if (wp == VK_DOWN) v->rotate(0, 10);
      else if (wp == 'E') v->showEdges = !v->showEdges;
      else if (wp == 'N') { v->cad = !v->cad; writeSetting(L"CadNavigation", v->cad); }
      else if (wp == 'P') { v->orbitAtCursor = !v->orbitAtCursor; writeSetting(L"OrbitAtCursor", v->orbitAtCursor); }
      else return DefWindowProcW(hwnd, msg, wp, lp);
      InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_TIMER:  // the preview window went away without telling us
      if (!IsWindow(v->parent)) DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

int runView(unsigned long long parentValue, const std::string& blob, int statusFd) {
  View view;
  view.parent = (HWND)(uintptr_t)parentValue;
  if (!IsWindow(view.parent)) return 0;
  if (!parse(blob, view.model)) return 8;
  view.cad = readSetting(L"CadNavigation");
  view.orbitAtCursor = readSetting(L"OrbitAtCursor");
  // Same DPI handling as the window we live in.
  using SetCtx = DPI_AWARENESS_CONTEXT(WINAPI*)(DPI_AWARENESS_CONTEXT);
  using GetCtx = DPI_AWARENESS_CONTEXT(WINAPI*)(HWND);
  HMODULE user = GetModuleHandleW(L"user32.dll");
  auto setCtx = (SetCtx)GetProcAddress(user, "SetThreadDpiAwarenessContext");
  auto getCtx = (GetCtx)GetProcAddress(user, "GetWindowDpiAwarenessContext");
  if (setCtx && getCtx) setCtx(getCtx(view.parent));
  SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS);

  WNDCLASSW wc{};
  wc.style = CS_OWNDC | CS_DBLCLKS; wc.lpfnWndProc = viewProc; wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"A3DModelView"; wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  RegisterClassW(&wc);
  RECT r{}; GetClientRect(view.parent, &r);
  view.hwnd = CreateWindowExW(0, wc.lpszClassName, L"3D model", WS_CHILD | WS_CLIPSIBLINGS | WS_TABSTOP, 0, 0,
                              std::max(1L, r.right), std::max(1L, r.bottom), view.parent, nullptr, wc.hInstance, &view);
  if (!view.hwnd) return 9;
  view.dc = GetDC(view.hwnd);
  PIXELFORMATDESCRIPTOR pfd{};
  pfd.nSize = sizeof(pfd); pfd.nVersion = 1; pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
  pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 24; pfd.cDepthBits = 24;
  int format = ChoosePixelFormat(view.dc, &pfd);
  if (format && SetPixelFormat(view.dc, format, &pfd)) view.gl = wglCreateContext(view.dc);
  if (!view.gl) { DestroyWindow(view.hwnd); return 9; }
  ShowWindow(view.hwnd, SW_SHOWNA);
  UpdateWindow(view.hwnd);
  SetTimer(view.hwnd, 1, 1000, nullptr);
  if (statusFd >= 0) { static const char ready[] = "ready\n"; _write(statusFd, ready, sizeof(ready) - 1); _close(statusFd); }
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
  wglMakeCurrent(nullptr, nullptr);
  wglDeleteContext(view.gl);
  return 0;
}
