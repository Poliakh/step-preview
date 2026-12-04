// preview-stress: drives the registered 3D preview handler the way File Explorer does,
// to find crashes of the preview host (prevhost.exe) without anyone clicking.
//
//   preview-stress.exe <file list (UTF-8, one path per line)> <log file> [options]
//     --low          run at low integrity, as Explorer's preview host does (relaunches itself)
//     --rounds N     go through the list N times (default 1)
//     --dwell MS     how long each file stays selected (default 2500; 0 = random 50..3000)
//     --seed N       random seed (default 1)
//
// Like Explorer, one handler object is created out of process (CLSCTX_LOCAL_SERVER, so
// Windows starts prevhost.exe) and reused: for each file Unload, Initialize(stream),
// SetWindow(host, empty rect), SetRect(real rect), DoPreview. While a file is shown the
// host window is resized, the model is dragged and zoomed and E toggles the edges.
// A call that fails with a "server died" error means the host crashed: it is counted,
// logged with the file, and a new handler is created. The exit code is the crash count.

#include <windows.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <sddl.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <string>
#include <vector>

static const CLSID cls = {0x3b967527, 0x0491, 0x4ced, {0x93, 0xa2, 0xe7, 0x9b, 0x30, 0x18, 0xc6, 0x12}};
static FILE* g_log = nullptr;

static void say(const char* fmt, ...) {
  char buf[2048];
  va_list a; va_start(a, fmt); vsnprintf(buf, sizeof(buf), fmt, a); va_end(a);
  SYSTEMTIME t; GetLocalTime(&t);
  fprintf(g_log, "%02d:%02d:%02d.%03d %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, buf);
  fflush(g_log);
}

static std::string utf8(const std::wstring& w) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
  return s;
}

static bool dead(HRESULT hr) {
  return hr == RPC_E_DISCONNECTED || hr == HRESULT_FROM_WIN32(RPC_S_SERVER_UNAVAILABLE) ||
         hr == HRESULT_FROM_WIN32(RPC_S_CALL_FAILED) || hr == RPC_E_SERVERFAULT ||
         hr == HRESULT_FROM_WIN32(RPC_S_CALL_FAILED_DNE) || hr == CO_E_OBJNOTCONNECTED;
}

// Restarts this program with the same arguments (minus --low) at low integrity.
static int relaunchLow() {
  HANDLE token = nullptr, low = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT, &token)) return 90;
  if (!DuplicateTokenEx(token, 0, nullptr, SecurityImpersonation, TokenPrimary, &low)) return 91;
  PSID sid = nullptr;
  ConvertStringSidToSidW(L"S-1-16-4096", &sid);
  TOKEN_MANDATORY_LABEL tml{};
  tml.Label.Attributes = SE_GROUP_INTEGRITY; tml.Label.Sid = sid;
  if (!SetTokenInformation(low, TokenIntegrityLevel, &tml, sizeof(tml) + GetLengthSid(sid))) return 92;
  std::wstring cmd = GetCommandLineW();
  size_t p = cmd.find(L" --low");
  if (p != std::wstring::npos) cmd.erase(p, 6);
  STARTUPINFOW si{sizeof(si)}; PROCESS_INFORMATION pi{};
  if (!CreateProcessAsUserW(low, nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return 93;
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 94; GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread); CloseHandle(pi.hProcess); CloseHandle(low); CloseHandle(token); LocalFree(sid);
  return (int)code;
}

static LRESULT CALLBACK hostProc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }

// Runs the message loop for `ms` milliseconds (the preview's timer and paint run in prevhost,
// but our host window still needs its messages handled).
static void pump(DWORD ms) {
  ULONGLONG end = GetTickCount64() + ms;
  while (GetTickCount64() < end) {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 15, QS_ALLINPUT);
  }
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int) {
  int argc = 0; wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argc < 3) return 2;
  std::wstring listPath = argv[1], logPath = argv[2];
  int rounds = 1, dwell = 2500; unsigned seed = 1; bool low = false, storm = false;
  for (int i = 3; i < argc; ++i) {
    std::wstring a = argv[i];
    if (a == L"--low") low = true;
    else if (a == L"--paintstorm") storm = true;
    else if (a == L"--rounds" && i + 1 < argc) rounds = _wtoi(argv[++i]);
    else if (a == L"--dwell" && i + 1 < argc) dwell = _wtoi(argv[++i]);
    else if (a == L"--seed" && i + 1 < argc) seed = (unsigned)_wtoi(argv[++i]);
  }
  if (low) return relaunchLow();
  g_log = _wfopen(logPath.c_str(), L"ab");
  if (!g_log) return 3;

  std::vector<std::wstring> files;
  {
    std::ifstream in(listPath, std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
      if (line.size() >= 3 && (unsigned char)line[0] == 0xEF) line.erase(0, 3);
      if (line.empty()) continue;
      int n = MultiByteToWideChar(CP_UTF8, 0, line.c_str(), (int)line.size(), nullptr, 0);
      std::wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, line.c_str(), (int)line.size(), w.data(), n);
      files.push_back(w);
    }
  }
  say("start: %zu files, %d rounds, dwell %d, seed %u", files.size(), rounds, dwell, seed);

  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  WNDCLASSW wc{}; wc.lpfnWndProc = hostProc; wc.hInstance = inst; wc.lpszClassName = L"A3DPreviewStressHost";
  wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1); RegisterClassW(&wc);
  HWND host = CreateWindowExW(0, wc.lpszClassName, L"A3D preview stress test", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                              40, 40, 620, 760, nullptr, nullptr, inst, nullptr);
  ShowWindow(host, SW_SHOWNOACTIVATE);
  std::mt19937 rng(seed);
  auto rnd = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng); };

  IPreviewHandler* ph = nullptr;
  int crashes = 0, shown = 0;
  auto create = [&]() -> bool {
    if (ph) { ph->Release(); ph = nullptr; }
    HRESULT hr = CoCreateInstance(cls, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&ph));
    if (FAILED(hr)) { say("CoCreateInstance failed %08lx", (unsigned long)hr); return false; }
    return true;
  };
  if (!create()) return 4;

  for (int round = 0; round < rounds; ++round) {
    for (size_t fi = 0; fi < files.size(); ++fi) {
      const std::wstring& file = files[fi];
      HRESULT hr = ph->Unload();
      if (dead(hr)) { ++crashes; say("CRASH detected at Unload before %s", utf8(file).c_str()); if (!create()) return 100 + crashes; }
      IInitializeWithStream* init = nullptr;
      hr = ph->QueryInterface(IID_PPV_ARGS(&init));
      if (dead(hr)) { ++crashes; say("CRASH detected at QueryInterface before %s", utf8(file).c_str()); if (!create()) return 100 + crashes; ph->QueryInterface(IID_PPV_ARGS(&init)); }
      if (!init) { say("no IInitializeWithStream"); continue; }
      IStream* stream = nullptr;
      if (FAILED(SHCreateStreamOnFileEx(file.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &stream))) {
        say("cannot open %s", utf8(file).c_str()); init->Release(); continue;
      }
      hr = init->Initialize(stream, STGM_READ); stream->Release(); init->Release();
      if (dead(hr)) { ++crashes; say("CRASH detected at Initialize %s", utf8(file).c_str()); create(); continue; }
      RECT zero{0, 0, 0, 0};
      hr = ph->SetWindow(host, &zero);
      RECT rc; GetClientRect(host, &rc);
      if (!dead(hr)) hr = ph->SetRect(&rc);
      if (!dead(hr)) hr = ph->DoPreview();
      if (dead(hr)) { ++crashes; say("CRASH detected at DoPreview %s", utf8(file).c_str()); create(); continue; }
      ++shown;
      const int stay = dwell > 0 ? dwell : rnd(50, 3000);
      say("show %s (%d ms)", utf8(file).c_str(), stay);
      ULONGLONG end = GetTickCount64() + stay;
      while (GetTickCount64() < end) {
        if (storm) {  // repaint the view every frame for a while, as a busy Explorer window can
          ULONGLONG stop = GetTickCount64() + (ULONGLONG)rnd(200, 1500);
          while (GetTickCount64() < stop) {
            HWND pane = GetWindow(host, GW_CHILD);
            HWND view = pane ? FindWindowExW(pane, nullptr, L"A3DModelView", nullptr) : nullptr;
            if (HWND target = view ? view : pane) RedrawWindow(target, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            pump(8);
          }
        } else {
          pump((DWORD)rnd(30, 250));
        }
        // Input goes to the model view (step-mesh.exe) once it is there, else to the preview window.
        HWND pane = GetWindow(host, GW_CHILD);
        HWND view = pane ? FindWindowExW(pane, nullptr, L"A3DModelView", nullptr) : nullptr;
        HWND child = view ? view : pane;
        switch (rnd(0, 6)) {
          case 0: {  // the user drags the splitter: resize the pane
            int w = rnd(120, 900), h = rnd(120, 900);
            SetWindowPos(host, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            GetClientRect(host, &rc);
            hr = ph->SetRect(&rc);
            break;
          }
          case 1:
            if (child) {
              int x = rnd(10, 300), y = rnd(10, 300);
              SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
              SendMessageW(child, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x + rnd(-80, 80), y + rnd(-80, 80)));
              SendMessageW(child, WM_LBUTTONUP, 0, MAKELPARAM(x, y));
            }
            break;
          case 2: if (child) SendMessageW(child, WM_MOUSEWHEEL, MAKEWPARAM(0, rnd(0, 1) ? 120 : -120), 0); break;
          case 3: if (child) SendMessageW(child, WM_KEYDOWN, 'E', 0); break;
          case 4: if (child) InvalidateRect(child, nullptr, FALSE); break;
          case 5: {  // keyboard focus moves into the pane and back, as with Tab
            MSG m{}; m.hwnd = child; m.message = WM_KEYDOWN; m.wParam = VK_RIGHT;
            hr = ph->TranslateAccelerator(&m);
            break;
          }
          default: hr = ph->SetFocus(); break;
        }
        if (dead(hr)) break;
        // A dead host also shows up as our child window vanishing.
      }
      if (dead(hr)) { ++crashes; say("CRASH detected while showing %s", utf8(file).c_str()); create(); continue; }
      {
        HWND pane = GetWindow(host, GW_CHILD);
        wchar_t title[64] = L"";
        if (pane) GetWindowTextW(pane, title, 64);
        say("  state: %s%s", utf8(title).c_str(), pane && FindWindowExW(pane, nullptr, L"A3DModelView", nullptr) ? " (view)" : "");
      }
      // Probe: a cheap cross-process call fails once prevhost is gone.
      RECT probe; GetClientRect(host, &probe);
      hr = ph->SetRect(&probe);
      if (dead(hr)) { ++crashes; say("CRASH detected after showing %s", utf8(file).c_str()); create(); }
    }
  }
  if (ph) { ph->Unload(); ph->Release(); }
  say("done: %d files shown, %d host crashes", shown, crashes);
  DestroyWindow(host);
  CoUninitialize();
  fclose(g_log);
  return crashes;
}
