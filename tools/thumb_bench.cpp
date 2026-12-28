// thumb-bench: asks Windows for thumbnails the way Explorer does (through the shell's
// thumbnail cache and its host process) and times it. Development tool, not installed.
//
//   thumb-bench <threads> <size> <file> [file...]
//
// Prints the time per file and the largest number of renderers seen running at once.
// Windows keeps the pictures in its cache, so use fresh copies of the files to time
// the first display.
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

static int renderers() {
  HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  PROCESSENTRY32W e = {sizeof(e)};
  int n = 0;
  for (BOOL ok = Process32FirstW(s, &e); ok; ok = Process32NextW(s, &e))
    if (!_wcsicmp(e.szExeFile, L"stepthumb-render.exe")) ++n;
  CloseHandle(s);
  return n;
}

int wmain(int argc, wchar_t** argv) {
  if (argc < 4) return 2;
  const int threads = _wtoi(argv[1]), size = _wtoi(argv[2]);
  using clk = std::chrono::steady_clock;
  auto secs = [](clk::time_point a) { return std::chrono::duration<double>(clk::now() - a).count(); };
  std::atomic<int> next{3}, failed{0}, peak{0};
  std::atomic<bool> done{false};
  std::vector<double> took(argc, 0);
  std::vector<HRESULT> results(argc, S_OK);
  const auto t0 = clk::now();
  std::thread watch([&] {
    while (!done) { peak = (std::max)(peak.load(), renderers()); Sleep(15); }
  });
  std::vector<std::thread> pool;
  for (int t = 0; t < threads; ++t)
    pool.emplace_back([&] {
      CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
      for (int i; (i = next++) < argc;) {
        const auto t1 = clk::now();
        IShellItemImageFactory* f = nullptr;
        HRESULT hr = SHCreateItemFromParsingName(argv[i], nullptr, IID_PPV_ARGS(&f));
        HBITMAP bmp = nullptr;
        if (SUCCEEDED(hr)) hr = f->GetImage({size, size}, SIIGBF_THUMBNAILONLY, &bmp);
        if (f) f->Release();
        if (bmp) DeleteObject(bmp);
        results[i] = hr;
        if (FAILED(hr)) ++failed;
        took[i] = secs(t1);
      }
      CoUninitialize();
    });
  for (auto& t : pool) t.join();
  const double total = secs(t0);
  done = true;
  watch.join();
  for (int i = 3; i < argc; ++i)
    if (FAILED(results[i])) std::printf("failed 0x%08lx, file %d\n", (unsigned long)results[i], i - 2);
  std::printf("%d files, %d threads: %.2f s, at most %d renderers at once, %d failed\n", argc - 3, threads, total, peak.load(), failed.load());
  return failed ? 1 : 0;
}
