// A3D STEP 3D Preview — interactive preview pane handler for .step / .stp and Parasolid .x_t / .x_b files.
//
// Registered as IPreviewHandler (CLSID {3B967527-0491-4CED-93A2-E79B3018C612}) and
// hosted by Windows in prevhost.exe. The DLL contains no CAD and no 3D code: it creates
// a window in the preview pane, streams the model file to step-mesh.exe (separate process
// with a 60 s load timeout, 2 GiB memory limit and 128 MiB input limit) and passes it that
// window. step-mesh.exe converts the model and shows it in an OpenGL child window
// (src/renderer/mesh_view.cpp). Keeping OpenGL out of prevhost.exe means a fault in the
// graphics driver ends only step-mesh.exe: the preview host, File Explorer and the
// previews of other file types keep running, and this window shows a message instead.

#include <windows.h>
#include <windowsx.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <cstdarg>
#include <cstdio>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// A separate CLSID leaves the installed thumbnail provider intact.
static const CLSID CLSID_Preview = {0x3b967527,0x0491,0x4ced,{0x93,0xa2,0xe7,0x9b,0x30,0x18,0xc6,0x12}};
static HINSTANCE module;
static std::atomic<long> objects{0};

// ---- Diagnostic log, off unless the folder %USERPROFILE%\AppData\LocalLow\A3D STEP Preview
// exists (prevhost.exe runs at low integrity and can write only there). Each line:
// time, process and thread id, event. Kept under 1 MiB by starting over.
static std::wstring tracePath(){
  static const std::wstring dir=[]{
    PWSTR base=nullptr;std::wstring p;
    if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppDataLow,0,nullptr,&base)))p=std::wstring(base)+L"\\A3D STEP Preview";
    CoTaskMemFree(base);return p;
  }();
  DWORD a=dir.empty()?INVALID_FILE_ATTRIBUTES:GetFileAttributesW(dir.c_str());
  return (a!=INVALID_FILE_ATTRIBUTES && (a&FILE_ATTRIBUTE_DIRECTORY))?dir+L"\\preview.log":std::wstring();
}
static void trace(const char* format,...){
  const std::wstring path=tracePath();if(path.empty())return;
  static std::mutex lock;std::lock_guard<std::mutex> guard(lock);
  char text[1024];va_list args;va_start(args,format);vsnprintf(text,sizeof(text),format,args);va_end(args);
  SYSTEMTIME t;GetLocalTime(&t);char line[1200];
  int n=snprintf(line,sizeof(line),"%02d:%02d:%02d.%03d %5lu %5lu %s\r\n",t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,GetCurrentProcessId(),GetCurrentThreadId(),text);
  WIN32_FILE_ATTRIBUTE_DATA info{};bool big=GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&info) && (info.nFileSizeHigh || info.nFileSizeLow>1024*1024);
  HANDLE f=CreateFileW(path.c_str(),big?GENERIC_WRITE:FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,big?CREATE_ALWAYS:OPEN_ALWAYS,0,nullptr);
  if(f==INVALID_HANDLE_VALUE)return;DWORD w;WriteFile(f,line,(DWORD)std::max(0,std::min(n,(int)sizeof(line)-1)),&w,nullptr);CloseHandle(f);
}
static std::string narrow(const std::wstring& w){std::string s;for(wchar_t c:w)s+=(c<128?(char)c:'?');return s;}

struct Handle {
  HANDLE h = nullptr;
  Handle() = default; explicit Handle(HANDLE value):h(value){}
  ~Handle(){if(h && h!=INVALID_HANDLE_VALUE) CloseHandle(h);}
  Handle(const Handle&)=delete; Handle& operator=(const Handle&)=delete;
  void close(){if(h && h!=INVALID_HANDLE_VALUE) CloseHandle(h); h=nullptr;}
};
// step-mesh.exe is always taken from the folder this DLL was loaded from.
static std::wstring helperPath(){
  wchar_t buf[32768]; DWORD n=GetModuleFileNameW(module,buf,32768);
  if(!n || n>=32768) return L"";
  std::wstring p(buf,n); return p.substr(0,p.find_last_of(L'\\')+1)+L"step-mesh.exe";
}
// Message for a step-mesh.exe exit code (see src/renderer/step_render.cpp and mesh_view.h).
static std::wstring exitMessage(DWORD code){
  switch(code){
    case 3: return L"Cannot read this model file.";
    case 4: case 7: return L"The model is empty or too complex to preview.";
    case 5: case 8: return L"Model conversion failed.";
    case 9: return L"OpenGL initialization failed.";
    default:
      if(code>=0xC0000000){wchar_t b[160];swprintf(b,160,L"The 3D view stopped unexpectedly (error 0x%08lX). Select the file again.",code);return b;}
      wchar_t b[96];swprintf(b,96,L"Model conversion stopped (code %lu).",code);return b;
  }
}

// ---- The preview handler itself.
// Explorer calls Initialize(stream) with the selected file, then SetWindow/SetRect and
// DoPreview, and reuses the object for the next file after Unload. The file data goes to
// step-mesh.exe on a worker thread; step-mesh.exe puts its view inside our window and says
// "ready" on its stdout. The worker then waits for it to end, so a crash is noticed.
class Preview final:public IPreviewHandler,public IInitializeWithStream,public IObjectWithSite,public IOleWindow {
  std::atomic<ULONG> refs{1}; IStream* stream=nullptr; IUnknown* site=nullptr;
  HWND parent=nullptr, window=nullptr; RECT rect{};
  std::thread worker; std::mutex mutex; HANDLE child=nullptr;
  enum State {Loading, Shown, Failed}; std::atomic<int> state{Loading}; std::atomic<bool> cancel{false};
  std::wstring error; std::atomic<ULONGLONG> started{0}; bool timedOut=false; int shownState=-1;
  HWND view()const{return window?FindWindowExW(window,nullptr,L"A3DModelView",nullptr):nullptr;}
  static LRESULT CALLBACK windowProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    Preview* p=(Preview*)GetWindowLongPtrW(hwnd,GWLP_USERDATA);
    if(msg==WM_NCCREATE){p=(Preview*)((CREATESTRUCTW*)lp)->lpCreateParams;SetWindowLongPtrW(hwnd,GWLP_USERDATA,(LONG_PTR)p);}
    if(!p)return DefWindowProcW(hwnd,msg,wp,lp);
    switch(msg){
      case WM_ERASEBKGND:return 1;
      case WM_SIZE:{
        // Asynchronous: a busy or hung step-mesh.exe must not block the preview host.
        if(HWND v=p->view())SetWindowPos(v,nullptr,0,0,LOWORD(lp),HIWORD(lp),SWP_NOZORDER|SWP_NOACTIVATE|SWP_ASYNCWINDOWPOS);
        InvalidateRect(hwnd,nullptr,FALSE);return 0;
      }
      case WM_PAINT:p->paint();return 0;
      case WM_SETFOCUS:if(HWND v=p->view())::SetFocus(v);return 0;
      case WM_TIMER:p->tick();return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
  }
  void tick(){
    int s=state;
    if(s!=shownState){
      shownState=s;
      if(s==Shown){SetWindowTextW(window,L"Model ready");if(HWND v=view()){RECT r;GetClientRect(window,&r);SetWindowPos(v,nullptr,0,0,r.right,r.bottom,SWP_NOZORDER|SWP_NOACTIVATE|SWP_ASYNCWINDOWPOS);}}
      if(s==Failed){SetWindowTextW(window,L"Preview error");trace("failed: '%s'",narrow(error).c_str());}
      InvalidateRect(window,nullptr,FALSE);
    }
    if(s==Loading && !timedOut && GetTickCount64()-started>60000){timedOut=true;trace("timed out");kill();}
  }
  void kill(){cancel=true;std::lock_guard<std::mutex> lock(mutex);if(child)TerminateProcess(child,9);}
  void load(std::vector<char> bytes){
    trace("worker: %zu bytes",bytes.size());
    // A crash or a failed read is tried again: on some PCs memory copies are now and then
    // corrupted (seen as random parse errors and graphics driver crashes), and a second run
    // usually succeeds. A file that really cannot be read fails the same way three times.
    for(int attempt=1;attempt<=3;++attempt){
      error.clear();
      bool retry=false;
      try{retry=run(bytes);}catch(...){error=L"Unable to load this model.";}
      if(!retry||cancel||attempt==3)break;
      trace("retrying (attempt %d)",attempt+1);
      if(state==Shown){started=GetTickCount64();state=Loading;if(window)PostMessageW(window,WM_TIMER,1,0);}
    }
    if(cancel && error.empty())error=timedOut?L"Model loading timed out (60 seconds).":L"Model loading cancelled.";
    trace("worker: done, error '%s'",narrow(error).c_str());
    state=Failed;
    if(window)PostMessageW(window,WM_TIMER,1,0);
  }
  // Returns true when the failure is worth another run (see load).
  bool run(const std::vector<char>& bytes){
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE}; Handle inputR,inputW,outputR,outputW;
    if(!CreatePipe(&inputR.h,&inputW.h,&sa,0)||!CreatePipe(&outputR.h,&outputW.h,&sa,0)){error=L"Cannot create renderer pipes.";return false;}
    SetHandleInformation(inputW.h,HANDLE_FLAG_INHERIT,0);SetHandleInformation(outputR.h,HANDLE_FLAG_INHERIT,0);
    Handle nul(CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr));
    if(nul.h==INVALID_HANDLE_VALUE){error=L"Cannot open renderer output.";return false;}
    STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput=inputR.h;si.StartupInfo.hStdOutput=outputW.h;si.StartupInfo.hStdError=nul.h;
    SIZE_T attrSize=0;InitializeProcThreadAttributeList(nullptr,1,0,&attrSize);
    std::vector<char> attr(attrSize);si.lpAttributeList=(LPPROC_THREAD_ATTRIBUTE_LIST)attr.data();
    if(!InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&attrSize)){error=L"Cannot initialize renderer.";return false;}
    HANDLE handles[]={inputR.h,outputW.h,nul.h};
    if(!UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr)){
      DeleteProcThreadAttributeList(si.lpAttributeList);error=L"Cannot isolate renderer handles.";return false;
    }
    // The job lives as long as this function: leaving it (Unload, error, crash) ends step-mesh.exe.
    Handle job(CreateJobObjectW(nullptr,nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE|JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.ProcessMemoryLimit=SIZE_T(2)*1024*1024*1024;
    if(!job.h || !SetInformationJobObject(job.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits))){DeleteProcThreadAttributeList(si.lpAttributeList);error=L"Cannot limit renderer resources.";return false;}
    std::wstring exe=helperPath(),cmd=L"\""+exe+L"\" - --view "+std::to_wstring((unsigned long long)(uintptr_t)window); PROCESS_INFORMATION pi{};
    BOOL ok=FALSE;
    {
      std::lock_guard<std::mutex> lock(mutex);
      if(!cancel)ok=CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW|CREATE_SUSPENDED|BELOW_NORMAL_PRIORITY_CLASS,nullptr,nullptr,&si.StartupInfo,&pi);
      if(ok)child=pi.hProcess;
    }
    DeleteProcThreadAttributeList(si.lpAttributeList);
    inputR.close();outputW.close();nul.close();
    if(!ok){if(!cancel){trace("CreateProcess '%s' failed: %lu",narrow(exe).c_str(),GetLastError());error=L"Cannot start step-mesh.exe.";}return false;}
    Handle process(pi.hProcess),thread(pi.hThread);
    // Clear the shared process pointer before closing the owned handle, on all exits.
    struct Clear {Preview* self;~Clear(){std::lock_guard<std::mutex> lock(self->mutex);self->child=nullptr;}} clear{this};
    if(!AssignProcessToJobObject(job.h,process.h)){TerminateProcess(process.h,9);error=L"Cannot isolate renderer process.";return false;}
    ResumeThread(thread.h);
    trace("step-mesh started, pid %lu",pi.dwProcessId);
    size_t offset=0;
    while(offset<bytes.size() && !cancel){DWORD n=0;if(!WriteFile(inputW.h,bytes.data()+offset,(DWORD)std::min<size_t>(65536,bytes.size()-offset),&n,nullptr)||!n)break;offset+=n;}
    inputW.close();
    char status[8]{};DWORD got=0,n=0;
    while(got<6 && ReadFile(outputR.h,status+got,6-got,&n,nullptr) && n)got+=n;
    if(got==6 && !memcmp(status,"ready\n",6) && !cancel){state=Shown;trace("view ready");if(window)PostMessageW(window,WM_TIMER,1,0);}
    WaitForSingleObject(process.h,INFINITE);
    DWORD code=1;GetExitCodeProcess(process.h,&code);
    trace("step-mesh exit code %lu (0x%08lx)",code,code);
    if(cancel)return false;
    if(state==Shown && code==0){error=L"The 3D view closed.";return false;}
    error=exitMessage(code);
    return code==3||code==5||code==8||code>=0xC0000000;
  }
  void paint(){
    PAINTSTRUCT ps;BeginPaint(window,&ps);RECT r;GetClientRect(window,&r);
    HBRUSH bg=CreateSolidBrush(RGB(242,245,250));FillRect(ps.hdc,&r,bg);DeleteObject(bg);
    SetBkMode(ps.hdc,TRANSPARENT);SetTextColor(ps.hdc,RGB(55,65,80));
    int s=state;
    const wchar_t* text=s==Loading?L"Loading model...":s==Failed?error.c_str():L"";
    RECT box=r;InflateRect(&box,-12,-12);
    DrawTextW(ps.hdc,text,-1,&box,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
    EndPaint(window,&ps);
  }
public:
  Preview(){++objects;}~Preview(){Unload();if(site)site->Release();if(--objects==0)UnregisterClassW(L"A3DInteractivePreviewV1",module);}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{
    if(!out)return E_POINTER;*out=nullptr;
    if(id==IID_IUnknown || id==__uuidof(IPreviewHandler))*out=static_cast<IPreviewHandler*>(this);
    else if(id==__uuidof(IInitializeWithStream))*out=static_cast<IInitializeWithStream*>(this);
    else if(id==IID_IObjectWithSite)*out=static_cast<IObjectWithSite*>(this);
    else if(id==IID_IOleWindow)*out=static_cast<IOleWindow*>(this);
    else return E_NOINTERFACE;AddRef();return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override{return ++refs;}ULONG STDMETHODCALLTYPE Release() override{ULONG n=--refs;if(!n)delete this;return n;}
  HRESULT STDMETHODCALLTYPE Initialize(IStream* s,DWORD) override{trace("Initialize on %p",(void*)this);if(!s)return E_INVALIDARG;if(stream)return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);stream=s;s->AddRef();return S_OK;}
  HRESULT STDMETHODCALLTYPE SetWindow(HWND hwnd,const RECT* bounds) override{
    trace("SetWindow(%p, %ldx%ld)",(void*)hwnd,bounds?bounds->right-bounds->left:0,bounds?bounds->bottom-bounds->top:0);
    if(!hwnd||!bounds)return E_INVALIDARG;parent=hwnd;rect=*bounds;if(window){SetParent(window,parent);return SetRect(bounds);}return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetRect(const RECT* bounds) override{if(!bounds)return E_POINTER;rect=*bounds;if(window)MoveWindow(window,rect.left,rect.top,std::max(0L,rect.right-rect.left),std::max(0L,rect.bottom-rect.top),TRUE);return S_OK;}
  HRESULT STDMETHODCALLTYPE DoPreview() override{
    trace("DoPreview: stream %p parent %p window %p",(void*)stream,(void*)parent,(void*)window);
    if(!stream || !parent || window)return E_UNEXPECTED;
    try{
      STATSTG stat{};if(FAILED(stream->Stat(&stat,STATFLAG_NONAME))||stat.cbSize.QuadPart>128ull*1024*1024){trace("Stat failed or file too large");return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);}
      LARGE_INTEGER zero{};stream->Seek(zero,STREAM_SEEK_SET,nullptr);std::vector<char> bytes;char buffer[65536];ULONG count;
      for(;;){HRESULT hr=stream->Read(buffer,sizeof(buffer),&count);if(FAILED(hr)){trace("stream Read failed: %08lx",(unsigned long)hr);return hr;}if(!count)break;if(bytes.size()+count>128ull*1024*1024)return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);bytes.insert(bytes.end(),buffer,buffer+count);}
      WNDCLASSW wc{};wc.lpfnWndProc=windowProc;wc.hInstance=module;wc.lpszClassName=L"A3DInteractivePreviewV1";wc.hCursor=LoadCursor(nullptr,IDC_ARROW);RegisterClassW(&wc);
      window=CreateWindowW(wc.lpszClassName,L"3D model preview",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_CLIPCHILDREN,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,parent,nullptr,module,this);
      if(!window){trace("CreateWindow failed: %lu",GetLastError());return E_FAIL;}
      cancel=false;state=Loading;shownState=-1;timedOut=false;error.clear();started=GetTickCount64();SetTimer(window,1,100,nullptr);
      worker=std::thread([this,bytes=std::move(bytes)]()mutable{load(std::move(bytes));});return S_OK;
    }catch(...){trace("DoPreview: exception");return E_OUTOFMEMORY;}
  }
  HRESULT STDMETHODCALLTYPE Unload() override{
    if(stream||window)trace("Unload on %p",(void*)this);
    kill();if(worker.joinable())worker.join();
    if(window){KillTimer(window,1);DestroyWindow(window);window=nullptr;}
    if(stream){stream->Release();stream=nullptr;}return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetFocus() override{if(window){HWND v=view();::SetFocus(v?v:window);}return S_OK;}
  HRESULT STDMETHODCALLTYPE QueryFocus(HWND* hwnd) override{if(!hwnd)return E_POINTER;*hwnd=GetFocus();return S_OK;}
  HRESULT STDMETHODCALLTYPE TranslateAccelerator(MSG* msg) override{
    if(!msg)return E_POINTER;
    if(msg->message==WM_KEYDOWN && (msg->wParam==VK_HOME||msg->wParam=='R'||msg->wParam=='E'||msg->wParam=='N'||msg->wParam=='P'||(msg->wParam>=VK_LEFT&&msg->wParam<=VK_DOWN))){
      if(HWND v=view()){PostMessageW(v,msg->message,msg->wParam,msg->lParam);return S_OK;}
    }
    IPreviewHandlerFrame* frame=nullptr;HRESULT hr=S_FALSE;if(site && SUCCEEDED(site->QueryInterface(IID_PPV_ARGS(&frame)))){hr=frame->TranslateAccelerator(msg);frame->Release();}return hr;
  }
  HRESULT STDMETHODCALLTYPE SetSite(IUnknown* value) override{if(value)value->AddRef();if(site)site->Release();site=value;return S_OK;}
  HRESULT STDMETHODCALLTYPE GetSite(REFIID id,void** out) override{if(!out)return E_POINTER;*out=nullptr;return site?site->QueryInterface(id,out):E_FAIL;}
  HRESULT STDMETHODCALLTYPE GetWindow(HWND* hwnd) override{if(!hwnd)return E_POINTER;*hwnd=window;return S_OK;}
  HRESULT STDMETHODCALLTYPE ContextSensitiveHelp(BOOL) override{return E_NOTIMPL;}
};
// ---- Class factory: creates Preview objects for CoCreateInstance.
class Factory final:public IClassFactory{
 std::atomic<ULONG> refs{1};
public:
 Factory(){++objects;}~Factory(){--objects;}
 HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{if(!out)return E_POINTER;*out=nullptr;if(id!=IID_IUnknown && id!=IID_IClassFactory)return E_NOINTERFACE;*out=this;AddRef();return S_OK;}
 ULONG STDMETHODCALLTYPE AddRef() override{return ++refs;}ULONG STDMETHODCALLTYPE Release() override{auto n=--refs;if(!n)delete this;return n;}
 HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer,REFIID id,void** out) override{if(outer)return CLASS_E_NOAGGREGATION;auto p=new(std::nothrow) Preview;if(!p)return E_OUTOFMEMORY;auto hr=p->QueryInterface(id,out);p->Release();return hr;}
 HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override{if(lock)++objects;else --objects;return S_OK;}
};
// ---- COM DLL exports: Windows (prevhost.exe) asks for the class factory by CLSID.
extern "C" BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,LPVOID){if(reason==DLL_PROCESS_ATTACH){module=instance;DisableThreadLibraryCalls(instance);}return TRUE;}
extern "C" HRESULT __stdcall DllGetClassObject(REFCLSID cls,REFIID id,void** out){trace("DllGetClassObject (built " __DATE__ " " __TIME__ ")");if(cls!=CLSID_Preview)return CLASS_E_CLASSNOTAVAILABLE;auto f=new(std::nothrow) Factory;if(!f)return E_OUTOFMEMORY;auto hr=f->QueryInterface(id,out);f->Release();return hr;}
extern "C" HRESULT __stdcall DllCanUnloadNow(){if(objects!=0)return S_FALSE;UnregisterClassW(L"A3DInteractivePreviewV1",module);return S_OK;}
