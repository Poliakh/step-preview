// See read_ahead.h.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ole2.h>
#include <exdisp.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <algorithm>
#include <deque>
#include <mutex>
#include <set>
#include <string>
#include "read_ahead.h"

using Microsoft::WRL::ComPtr;

namespace {

const int kWorkers = 3;             // at most, plus the file Explorer itself waits for
const size_t kAhead = 60;           // files after the current one: a few screens of large icons
const size_t kAheadOnBattery = 12;
const int kMaxItems = 5000;         // folders beyond this are left alone
const ULONGLONG kMaxBytes = 150ull << 20;  // larger files wait until Explorer asks for them

struct State {
  std::mutex m;
  // Latest request, for the scout thread
  std::wstring name;
  ULONGLONG bytes = 0;
  bool pending = false, scouting = false;
  // Work found by the scout
  std::deque<std::wstring> queue;
  std::set<std::wstring> seen;       // path|cx already drawn or being drawn
  ComPtr<IWebBrowser2> window;       // where the queue came from, and what it showed
  std::wstring location;
  UINT cx = 0;
  int workers = 0;
  bool wantStep = false, wantXt = false;  // kinds of files Windows has asked us for
  DrawAheadFn draw = nullptr;
};
// Leaves most of a small processor to the user's programs.
int workerLimit() {
  static const int n = (std::max)(1, (std::min)(kWorkers, (int)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) / 4));
  return n;
}
State& S() { static State* s = new State; return *s; }  // never destroyed: threads may outlive statics

bool isStep(const wchar_t* p) {
  const wchar_t* e = PathFindExtensionW(p);
  return !_wcsicmp(e, L".step") || !_wcsicmp(e, L".stp");
}
bool isXt(const wchar_t* p) {
  const wchar_t* e = PathFindExtensionW(p);
  return !_wcsicmp(e, L".x_t") || !_wcsicmp(e, L".x_b") || !_wcsicmp(e, L".xmt_txt") || !_wcsicmp(e, L".xmt_bin");
}

// Size of a file that may be read ahead. No for online-only files (OneDrive and the like):
// opening one would download it.
bool usable(const wchar_t* path, ULONGLONG& bytes) {
  WIN32_FILE_ATTRIBUTE_DATA a;
  if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a)) return false;
  if (a.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE |
                            FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)) return false;
  bytes = ((ULONGLONG)a.nFileSizeHigh << 32) | a.nFileSizeLow;
  return bytes > 0;
}

std::wstring locationOf(IWebBrowser2* w) {
  BSTR b = nullptr;
  std::wstring s;
  if (SUCCEEDED(w->get_LocationURL(&b)) && b) s = b;
  SysFreeString(b);
  return s;
}

// Is there memory to spare for drawing a file of this size? The renderer takes up to about
// 150 MB for a 14 MB file and 900 MB for a 97 MB one.
bool memoryFor(ULONGLONG bytes) {
  MEMORYSTATUSEX ms = {sizeof(ms)};
  return GlobalMemoryStatusEx(&ms) && ms.ullAvailPhys > (512ull << 20) + bytes * 10;
}

// Full paths of the CAD files in the window, in the order shown; empty unless the window
// shows the file `name` of that size. `at` is its position.
std::deque<std::wstring> listWindow(IWebBrowser2* w, const std::wstring& name, ULONGLONG bytes, size_t& at) {
  std::deque<std::wstring> files;
  ComPtr<IServiceProvider> sp;
  ComPtr<IShellBrowser> browser;
  ComPtr<IShellView> view;
  ComPtr<IFolderView> fv;
  ComPtr<IShellItemArray> items;
  int count = 0;
  if (FAILED(w->QueryInterface(IID_PPV_ARGS(&sp))) ||
      FAILED(sp->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) ||
      FAILED(browser->QueryActiveShellView(&view)) || !view || FAILED(view.As(&fv)) ||
      FAILED(fv->ItemCount(SVGIO_ALLVIEW, &count)) || count < 2 || count > kMaxItems ||
      FAILED(fv->Items(SVGIO_ALLVIEW | SVGIO_FLAG_VIEWORDER, IID_PPV_ARGS(&items))))
    return files;
  DWORD n = 0;
  items->GetCount(&n);
  bool found = false;
  for (DWORD i = 0; i < n; ++i) {
    ComPtr<IShellItem> it;
    PWSTR p = nullptr;
    if (FAILED(items->GetItemAt(i, &it)) || FAILED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) continue;
    if (isStep(p) || isXt(p)) {
      ULONGLONG b = 0;
      if (!found && !_wcsicmp(PathFindFileNameW(p), name.c_str()) && usable(p, b) && b == bytes) {
        found = true;
        at = files.size();
      }
      files.push_back(p);
    }
    CoTaskMemFree(p);
  }
  if (!found) files.clear();
  return files;
}

DWORD WINAPI Worker(LPVOID) {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  State& s = S();
  for (;;) {
    std::wstring path, location;
    ComPtr<IWebBrowser2> window;
    UINT cx;
    {
      std::lock_guard<std::mutex> l(s.m);
      if (s.queue.empty()) { --s.workers; break; }
      path = s.queue.front();
      s.queue.pop_front();
      window = s.window;
      location = s.location;
      cx = s.cx;
      if (!s.seen.insert(path + L"|" + std::to_wstring(cx)).second) continue;
    }
    ULONGLONG b = 0;
    if (!window || locationOf(window.Get()) != location) {
      // The user went elsewhere: drop the rest.
      std::lock_guard<std::mutex> l(s.m);
      s.seen.erase(path + L"|" + std::to_wstring(cx));
      if (s.location == location) s.queue.clear();
      continue;
    }
    if (usable(path.c_str(), b) && b <= kMaxBytes && memoryFor(b)) s.draw(path.c_str(), cx);
  }
  CoUninitialize();
  ModuleRelease();
  return 0;
}

// Finds the window that shows the requested file and queues the files after it.
void Scout(const std::wstring& name, ULONGLONG bytes) {
  State& s = S();
  ComPtr<IShellWindows> windows;
  if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&windows)))) return;
  long n = 0;
  windows->get_Count(&n);
  for (long i = 0; i < n; ++i) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4;
    v.lVal = i;
    ComPtr<IDispatch> d;
    ComPtr<IWebBrowser2> w;
    if (windows->Item(v, &d) != S_OK || !d || FAILED(d.As(&w))) continue;
    const std::wstring location = locationOf(w.Get());
    size_t at = 0;
    std::deque<std::wstring> files = listWindow(w.Get(), name, bytes, at);
    if (files.empty()) continue;

    SYSTEM_POWER_STATUS ps = {};
    const size_t ahead = GetSystemPowerStatus(&ps) && ps.ACLineStatus == 0 ? kAheadOnBattery : kAhead;
    std::lock_guard<std::mutex> l(s.m);
    s.queue.clear();
    s.window = w;
    s.location = location;
    const std::wstring tail = L"|" + std::to_wstring(s.cx);
    s.seen.insert(files[at] + tail);  // Explorer is waiting for this one already
    for (size_t k = at + 1; k < files.size() && k <= at + ahead; ++k)
      if ((isStep(files[k].c_str()) ? s.wantStep : s.wantXt) && !s.seen.count(files[k] + tail)) s.queue.push_back(files[k]);
    while (s.workers < workerLimit() && s.workers < (int)s.queue.size()) {
      ModuleAddRef();
      HANDLE t = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
      if (!t) { ModuleRelease(); break; }
      CloseHandle(t);
      ++s.workers;
    }
    return;
  }
}

DWORD WINAPI ScoutThread(LPVOID) {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  State& s = S();
  for (;;) {
    std::wstring name;
    ULONGLONG bytes;
    {
      std::lock_guard<std::mutex> l(s.m);
      if (!s.pending) { s.scouting = false; break; }
      s.pending = false;
      name = s.name;
      bytes = s.bytes;
    }
    Scout(name, bytes);
    Sleep(250);  // requests come quickly when the cache answers them; one look serves many
  }
  CoUninitialize();
  ModuleRelease();
  return 0;
}

}  // namespace

void ReadAhead(const wchar_t* name, ULONGLONG bytes, UINT cx, DrawAheadFn draw) {
  if (!name || !*name) return;
  State& s = S();
  std::lock_guard<std::mutex> l(s.m);
  s.name = PathFindFileNameW(name);
  s.bytes = bytes;
  s.cx = cx;
  s.draw = draw;
  if (isStep(name)) s.wantStep = true;
  if (isXt(name)) s.wantXt = true;
  s.pending = true;
  if (s.scouting) return;
  ModuleAddRef();
  HANDLE t = CreateThread(nullptr, 0, ScoutThread, nullptr, 0, nullptr);
  if (!t) { ModuleRelease(); return; }
  CloseHandle(t);
  s.scouting = true;
}
