// A3D STEP Thumbnails — Windows Shell thumbnail handler (IThumbnailProvider).
//
// The DLL itself is tiny and has no CAD code. For each requested thumbnail it
// starts "stepthumb-render.exe" (located next to this DLL), pipes the STEP data
// to its stdin and reads a 32-bit TGA back from its stdout. Heavy work and any
// crash stay in that child process; it is killed after a timeout.
//
// Finished pictures are kept in a cache of our own (see "cache" below). Explorer asks for
// one file at a time; the files after it are drawn into the cache meanwhile (read_ahead.h).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlwapi.h>
#include <thumbcache.h>
#include <shlobj.h>
#include <bcrypt.h>
#include <compressapi.h>
#include <propsys.h>
#include <new>
#include <string>
#include <vector>
#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <set>
#include "read_ahead.h"

// {AE41D446-CE3B-42C7-9539-7513CF65E803}
static const CLSID CLSID_StepThumb = {0xae41d446, 0xce3b, 0x42c7, {0x95, 0x39, 0x75, 0x13, 0xcf, 0x65, 0xe8, 0x03}};

// IID_IThumbnailProvider is missing from MinGW's libuuid, so define it here.
static const IID IID_IThumbnailProvider_ = {0xe357fccd, 0xa995, 0x4576, {0xb0, 0x1f, 0x23, 0x46, 0x30, 0x15, 0x4e, 0x96}};
static HINSTANCE g_hInst = nullptr;
static LONG g_cRef = 0;
void ModuleAddRef() { InterlockedIncrement(&g_cRef); }
void ModuleRelease() { InterlockedDecrement(&g_cRef); }

static const DWORD kTimeoutMs = 45000;                 // per thumbnail
static const LONG kMaxRenderers = 4;                   // more gains nothing, memory becomes the limit
static const ULONGLONG kMaxInput = 512ull * 1024 * 1024;  // 512 MB

static std::wstring ModuleDir() {
  wchar_t buf[MAX_PATH * 2];
  DWORD n = GetModuleFileNameW(g_hInst, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
  std::wstring p(buf, n);
  size_t s = p.find_last_of(L"\\/");
  return s == std::wstring::npos ? L"." : p.substr(0, s);
}

static HRESULT ReadAllStream(IStream* stm, std::vector<char>& out) {
  STATSTG st = {};
  if (SUCCEEDED(stm->Stat(&st, STATFLAG_NONAME)) && st.cbSize.QuadPart > kMaxInput) return E_OUTOFMEMORY;
  LARGE_INTEGER zero = {};
  stm->Seek(zero, STREAM_SEEK_SET, nullptr);
  out.clear();
  if (st.cbSize.QuadPart) out.reserve((size_t)st.cbSize.QuadPart);
  std::vector<char> buf(1 << 20);
  for (;;) {
    ULONG got = 0;
    HRESULT hr = stm->Read(buf.data(), (ULONG)buf.size(), &got);
    if (FAILED(hr)) return hr;
    if (got == 0) break;
    out.insert(out.end(), buf.data(), buf.data() + got);
    if (out.size() > kMaxInput) return E_OUTOFMEMORY;
    if (hr == S_FALSE) break;
  }
  return out.empty() ? E_FAIL : S_OK;
}

struct PipeIO {
  HANDLE h;
  const std::vector<char>* in;
  std::vector<char>* out;
};

static DWORD WINAPI WriterThread(LPVOID p) {
  PipeIO* io = (PipeIO*)p;
  size_t off = 0;
  while (off < io->in->size()) {
    DWORD chunk = (DWORD)std::min<size_t>(io->in->size() - off, 1 << 20), wr = 0;
    if (!WriteFile(io->h, io->in->data() + off, chunk, &wr, nullptr) || wr == 0) break;
    off += wr;
  }
  CloseHandle(io->h);  // EOF for the child
  io->h = nullptr;
  return 0;
}

static DWORD WINAPI ReaderThread(LPVOID p) {
  PipeIO* io = (PipeIO*)p;
  char buf[1 << 16];
  DWORD rd = 0;
  while (ReadFile(io->h, buf, sizeof(buf), &rd, nullptr) && rd) io->out->insert(io->out->end(), buf, buf + rd);
  return 0;
}

// Lets kMaxRenderers threads through at a time.
class RenderSlot {
 public:
  RenderSlot() { WaitForSingleObject(sem(), INFINITE); }
  ~RenderSlot() { ReleaseSemaphore(sem(), 1, nullptr); }
 private:
  static HANDLE sem() {
    static HANDLE h = CreateSemaphoreW(nullptr, kMaxRenderers, kMaxRenderers, nullptr);
    return h;
  }
};

// Sizes Explorer asks for; the renderer sends them along with the one wanted now.
static const char kSizes[] = "48,96,256,1024";

static HRESULT RunRenderer(const std::vector<char>& step, UINT size, std::vector<char>& tga) {
  std::wstring exe = ModuleDir() + L"\\stepthumb-render.exe";
  wchar_t cmd[MAX_PATH * 3];
  wsprintfW(cmd, L"\"%s\" - - %u %S", exe.c_str(), size, kSizes);

  SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
  HANDLE inR = nullptr, inW = nullptr, outR = nullptr, outW = nullptr;
  if (!CreatePipe(&inR, &inW, &sa, 1 << 20)) return HRESULT_FROM_WIN32(GetLastError());
  if (!CreatePipe(&outR, &outW, &sa, 1 << 20)) {
    CloseHandle(inR); CloseHandle(inW);
    return HRESULT_FROM_WIN32(GetLastError());
  }
  SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
  // Children inherit every inheritable handle of this process, and several may be started at
  // once. Only our three are passed on, or a renderer would keep another one's pipe open.
  HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

  STARTUPINFOEXW sx = {};
  STARTUPINFOW& si = sx.StartupInfo;
  si.cb = sizeof(sx);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = inR;
  si.hStdOutput = outW;
  si.hStdError = nul != INVALID_HANDLE_VALUE ? nul : outW;
  HANDLE pass[3] = {inR, outW, nul};
  SIZE_T attrSize = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
  std::vector<char> attr(attrSize);
  sx.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)attr.data();
  if (!InitializeProcThreadAttributeList(sx.lpAttributeList, 1, 0, &attrSize) ||
      !UpdateProcThreadAttribute(sx.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, pass,
                                 (nul != INVALID_HANDLE_VALUE ? 3 : 2) * sizeof(HANDLE), nullptr, nullptr)) {
    const DWORD e = GetLastError();
    CloseHandle(inR); CloseHandle(inW); CloseHandle(outR); CloseHandle(outW);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    return HRESULT_FROM_WIN32(e);
  }
  PROCESS_INFORMATION pi = {};

  // Job object: the renderer dies together with the thumbnail host.
  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  if (job) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof(li));
  }

  // Normal priority. With a lower one, any program that keeps a few cores busy leaves the
  // renderer waiting for its turn most of the time, on a 16-thread processor too: 40 small
  // models took 11 minutes while another program used 3.5 of them.
  BOOL ok = CreateProcessW(exe.c_str(), cmd, nullptr, nullptr, TRUE,
                           CREATE_NO_WINDOW | NORMAL_PRIORITY_CLASS | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
                           nullptr, nullptr, &si, &pi);
  DWORD err = GetLastError();
  DeleteProcThreadAttributeList(sx.lpAttributeList);
  CloseHandle(inR);
  CloseHandle(outW);
  if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
  if (!ok) {
    CloseHandle(inW); CloseHandle(outR);
    if (job) CloseHandle(job);
    return HRESULT_FROM_WIN32(err);
  }
  if (job) AssignProcessToJobObject(job, pi.hProcess);
  ResumeThread(pi.hThread);

  PipeIO wio = {inW, &step, nullptr};
  PipeIO rio = {outR, nullptr, &tga};
  HANDLE tw = CreateThread(nullptr, 0, WriterThread, &wio, 0, nullptr);
  HANDLE tr = CreateThread(nullptr, 0, ReaderThread, &rio, 0, nullptr);

  DWORD wait = WaitForSingleObject(pi.hProcess, kTimeoutMs);
  DWORD code = 1;
  if (wait != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 1);
  WaitForSingleObject(pi.hProcess, 5000);
  GetExitCodeProcess(pi.hProcess, &code);

  if (tw) { WaitForSingleObject(tw, 5000); CloseHandle(tw); }
  if (tr) { WaitForSingleObject(tr, 5000); CloseHandle(tr); }
  if (wio.h) CloseHandle(wio.h);
  CloseHandle(outR);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  if (job) CloseHandle(job);

  if (wait != WAIT_OBJECT_0) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
  if (code != 0 || tga.size() < 18) return E_FAIL;
  return S_OK;
}

static HRESULT TgaToBitmap(const std::vector<char>& tga, HBITMAP* phbmp) {
  const unsigned char* h = (const unsigned char*)tga.data();
  if (h[2] != 2 || h[16] != 32) return E_FAIL;
  int w = h[12] | (h[13] << 8), ht = h[14] | (h[15] << 8);
  size_t need = 18 + (size_t)h[0] + (size_t)w * ht * 4;
  if (w <= 0 || ht <= 0 || tga.size() < need) return E_FAIL;
  bool topDown = (h[17] & 0x20) != 0;
  const unsigned char* px = h + 18 + h[0];

  BITMAPINFO bmi = {};
  bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bmi.bmiHeader.biWidth = w;
  bmi.bmiHeader.biHeight = -ht;  // top-down DIB
  bmi.bmiHeader.biPlanes = 1;
  bmi.bmiHeader.biBitCount = 32;
  bmi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bmp) return E_OUTOFMEMORY;
  for (int y = 0; y < ht; ++y) {
    int sy = topDown ? y : (ht - 1 - y);
    memcpy((unsigned char*)bits + (size_t)y * w * 4, px + (size_t)sy * w * 4, (size_t)w * 4);
  }
  *phbmp = bmp;
  return S_OK;
}

// ------------------------------------------------------------------ cache
// Windows has its own thumbnail cache, but it forgets everything when the disk is cleaned up,
// and it knows a file by its path and date: a copied, moved or renamed file is drawn again, and
// so is every new icon size. Ours goes by the contents of the file:
//   %LOCALAPPDATA%Low\A3D STEP Preview\thumbs\<hash of contents>-<renderer build>-<size>.tmb
// Each file is a TGA from the renderer, compressed. Any error here only means "not cached".
static const ULONGLONG kCacheMax = 200ull << 20, kCacheKeep = 150ull << 20;  // bytes

static const std::wstring& CacheDir() {
  static const std::wstring dir = [] {
    std::wstring d;
    PWSTR base = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppDataLow, 0, nullptr, &base))) {
      d = std::wstring(base) + L"\\A3D STEP Preview";
      CreateDirectoryW(d.c_str(), nullptr);
      d += L"\\thumbs";
      if (!CreateDirectoryW(d.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) d.clear();
    }
    CoTaskMemFree(base);
    return d;
  }();
  return dir;
}

// "<folder>\\<hash>-<build>-", to be followed by the size; empty when there is no cache.
static std::wstring CacheKey(const std::vector<char>& step) {
  if (CacheDir().empty()) return std::wstring();
  // A new renderer draws anew: its date and size are part of the name.
  WIN32_FILE_ATTRIBUTE_DATA fa = {};
  if (!GetFileAttributesExW((ModuleDir() + L"\\stepthumb-render.exe").c_str(), GetFileExInfoStandard, &fa)) return std::wstring();
  unsigned char h[32];
  if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (PUCHAR)step.data(), (ULONG)step.size(), h, sizeof(h)) < 0) return std::wstring();
  wchar_t hex[64];
  for (int i = 0; i < 16; ++i) wsprintfW(hex + i * 2, L"%02x", h[i]);
  wsprintfW(hex + 32, L"-%08x-", fa.ftLastWriteTime.dwLowDateTime ^ fa.ftLastWriteTime.dwHighDateTime ^ fa.nFileSizeLow);
  return CacheDir() + L"\\" + hex;
}

static std::wstring CacheFile(const std::wstring& key, UINT size) { return key + std::to_wstring(size) + L".tmb"; }

static bool CacheLoad(const std::wstring& key, UINT size, std::vector<char>& tga) {
  if (key.empty()) return false;
  HANDLE f = CreateFileW(CacheFile(key, size).c_str(), GENERIC_READ | FILE_WRITE_ATTRIBUTES,
                         FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  const size_t full = 18 + (size_t)size * size * 4;
  LARGE_INTEGER len = {};
  std::vector<char> raw;
  bool ok = GetFileSizeEx(f, &len) && len.QuadPart > 0 && len.QuadPart <= (LONGLONG)full + 65536;
  if (ok) {
    raw.resize((size_t)len.QuadPart);
    DWORD got = 0;
    ok = ReadFile(f, raw.data(), (DWORD)raw.size(), &got, nullptr) && got == raw.size();
  }
  DECOMPRESSOR_HANDLE d = nullptr;
  SIZE_T out = 0;
  if (ok) {
    tga.resize(full);
    ok = CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &d) &&
         Decompress(d, raw.data(), raw.size(), tga.data(), tga.size(), &out) && out == full;
    if (d) CloseDecompressor(d);
  }
  if (ok) {  // the date is that of the last use: the oldest go first
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    SetFileTime(f, nullptr, nullptr, &now);
  } else {
    tga.clear();
  }
  CloseHandle(f);
  return ok;
}

static void CachePrune() {
  struct Item { std::wstring name; ULONGLONG time, size; };
  std::vector<Item> items;
  ULONGLONG total = 0;
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW((CacheDir() + L"\\*.tmb").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    const ULONGLONG size = ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
    items.push_back({fd.cFileName, ((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime, size});
    total += size;
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  if (total <= kCacheMax) return;
  std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.time < b.time; });
  for (const Item& it : items) {
    if (total <= kCacheKeep) break;
    if (DeleteFileW((CacheDir() + L"\\" + it.name).c_str())) total -= it.size;
  }
}

static void CacheStore(const std::wstring& key, UINT size, const char* tga, size_t n) {
  if (key.empty()) return;
  static LONG stored = 0;
  if (InterlockedIncrement(&stored) % 64 == 1) CachePrune();
  COMPRESSOR_HANDLE c = nullptr;
  if (!CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &c)) return;
  std::vector<char> out(n + 65536);
  SIZE_T used = 0;
  const BOOL ok = Compress(c, tga, n, out.data(), out.size(), &used);
  CloseCompressor(c);
  if (!ok) return;
  // Written under a temporary name first, so that nobody ever reads half a file.
  const std::wstring name = CacheFile(key, size);
  const std::wstring tmp = name + L"." + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetCurrentThreadId()) + L".tmp";
  HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  DWORD wr = 0;
  const bool written = WriteFile(f, out.data(), (DWORD)used, &wr, nullptr) && wr == used;
  CloseHandle(f);
  if (!written || !MoveFileExW(tmp.c_str(), name.c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(tmp.c_str());
}

// Stores every picture in the renderer's output, except those of a model cut short.
static void CacheStoreAll(const std::wstring& key, const std::vector<char>& tga) {
  for (size_t at = 0; at + 18 <= tga.size();) {
    const unsigned char* h = (const unsigned char*)tga.data() + at;
    const UINT w = h[12] | (h[13] << 8), ht = h[14] | (h[15] << 8);
    const size_t n = 18 + (size_t)w * ht * 4;
    if (h[2] != 2 || h[16] != 32 || w != ht || !w || at + n > tga.size() || h[8]) return;
    CacheStore(key, w, tga.data() + at, n);
    at += n;
  }
}

// The picture for a file: from the cache, or drawn now. When another thread is already
// drawing the same model, waits for it instead of doing the work twice: Explorer likes to
// ask for two sizes at once, and the renderer sends the other sizes along.
static HRESULT GetPicture(const std::vector<char>& step, UINT size, std::vector<char>& tga) {
  static std::mutex& m = *new std::mutex;
  static std::condition_variable& cv = *new std::condition_variable;
  static std::set<std::wstring>& busy = *new std::set<std::wstring>;
  const std::wstring key = CacheKey(step);
  if (CacheLoad(key, size, tga)) return S_OK;
  if (!key.empty()) {
    std::unique_lock<std::mutex> l(m);
    cv.wait(l, [&] { return !busy.count(key); });
    if (CacheLoad(key, size, tga)) return S_OK;
    busy.insert(key);
  }
  HRESULT hr;
  {
    RenderSlot slot;
    hr = RunRenderer(step, size, tga);
  }
  if (SUCCEEDED(hr)) CacheStoreAll(key, tga);
  if (!key.empty()) {
    { std::lock_guard<std::mutex> l(m); busy.erase(key); }
    cv.notify_all();
  }
  return hr;
}

static void DrawAhead(const wchar_t* path, UINT size) {
  IStream* stm = nullptr;
  if (FAILED(SHCreateStreamOnFileEx(path, STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &stm))) return;
  std::vector<char> step, tga;
  const HRESULT hr = ReadAllStream(stm, step);
  stm->Release();  // the file is not held open while it is drawn
  if (SUCCEEDED(hr)) GetPicture(step, size, tga);
}

// ------------------------------------------------------------------ provider
class StepThumbProvider final : public IInitializeWithStream, public IThumbnailProvider {
 public:
  StepThumbProvider() : ref_(1), stream_(nullptr) { InterlockedIncrement(&g_cRef); }

  IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IInitializeWithStream) *ppv = static_cast<IInitializeWithStream*>(this);
    else if (riid == IID_IThumbnailProvider_) *ppv = static_cast<IThumbnailProvider*>(this);
    else { *ppv = nullptr; return E_NOINTERFACE; }
    AddRef();
    return S_OK;
  }
  IFACEMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&ref_); }
  IFACEMETHODIMP_(ULONG) Release() {
    LONG r = InterlockedDecrement(&ref_);
    if (!r) delete this;
    return r;
  }

  IFACEMETHODIMP Initialize(IStream* stm, DWORD) {
    if (stream_) return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
    if (!stm) return E_INVALIDARG;
    stream_ = stm;
    stream_->AddRef();
    return S_OK;
  }

  IFACEMETHODIMP GetThumbnail(UINT cx, HBITMAP* phbmp, WTS_ALPHATYPE* pdwAlpha) {
    if (!phbmp || !pdwAlpha) return E_POINTER;
    *phbmp = nullptr;
    if (!stream_) return E_UNEXPECTED;
    std::vector<char> step, tga;
    HRESULT hr = ReadAllStream(stream_, step);
    if (FAILED(hr)) return hr;
    UINT size = cx < 16 ? 16 : (cx > 1024 ? 1024 : cx);
    STATSTG st = {};
    if (SUCCEEDED(stream_->Stat(&st, STATFLAG_DEFAULT)) && st.pwcsName) {
      ReadAhead(st.pwcsName, step.size(), size, DrawAhead);
      CoTaskMemFree(st.pwcsName);
    }
    hr = GetPicture(step, size, tga);
    if (FAILED(hr)) return hr;
    hr = TgaToBitmap(tga, phbmp);
    if (SUCCEEDED(hr)) *pdwAlpha = WTSAT_ARGB;
    return hr;
  }

 private:
  ~StepThumbProvider() {
    if (stream_) stream_->Release();
    InterlockedDecrement(&g_cRef);
  }
  LONG ref_;
  IStream* stream_;
};

// ------------------------------------------------------------------ factory
class ClassFactory : public IClassFactory {
 public:
  IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IClassFactory) { *ppv = this; AddRef(); return S_OK; }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  IFACEMETHODIMP_(ULONG) AddRef() { return 2; }
  IFACEMETHODIMP_(ULONG) Release() { return 1; }
  IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) {
    if (outer) return CLASS_E_NOAGGREGATION;
    StepThumbProvider* p = new (std::nothrow) StepThumbProvider();
    if (!p) return E_OUTOFMEMORY;
    HRESULT hr = p->QueryInterface(riid, ppv);
    p->Release();
    return hr;
  }
  IFACEMETHODIMP LockServer(BOOL lock) {
    if (lock) InterlockedIncrement(&g_cRef); else InterlockedDecrement(&g_cRef);
    return S_OK;
  }
};
static ClassFactory g_factory;

// ------------------------------------------------------------------ exports
extern "C" {

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) { g_hInst = h; DisableThreadLibraryCalls(h); }
  return TRUE;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv) {
  if (!ppv) return E_POINTER;
  *ppv = nullptr;
  if (clsid != CLSID_StepThumb) return CLASS_E_CLASSNOTAVAILABLE;
  return g_factory.QueryInterface(riid, ppv);
}

STDAPI DllCanUnloadNow() { return g_cRef > 0 ? S_FALSE : S_OK; }

}  // extern "C"
