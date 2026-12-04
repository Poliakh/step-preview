// A3D STEP 3D Preview — interactive preview pane handler for .step / .stp and Parasolid .x_t / .x_b files.
//
// Registered as IPreviewHandler (CLSID {3B967527-0491-4CED-93A2-E79B3018C612}) and
// hosted by Windows in prevhost.exe. The DLL contains no CAD code: it streams the
// model file to step-mesh.exe (Open CASCADE, separate process with a 60 s timeout,
// 2 GiB memory limit and 128 MiB input limit), reads back a triangle mesh in the
// "SMP1" format (see src/renderer/step_render.cpp, --mesh mode) and shows it in
// an OpenGL window that can be rotated and zoomed with the mouse.

#include <windows.h>
#include <windowsx.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <cstdarg>
#include <cstdio>
#include <GL/gl.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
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
  static std::wstring path=[]{
    PWSTR base=nullptr;std::wstring p;
    if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppDataLow,0,nullptr,&base))){p=std::wstring(base)+L"\\A3D STEP Preview";}
    CoTaskMemFree(base);
    DWORD a=p.empty()?INVALID_FILE_ATTRIBUTES:GetFileAttributesW(p.c_str());
    return (a!=INVALID_FILE_ATTRIBUTES && (a&FILE_ATTRIBUTE_DIRECTORY))?p+L"\\preview.log":std::wstring();
  }();
  return path;
}
static void trace(const char* format,...){
  const std::wstring& path=tracePath();if(path.empty())return;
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
struct Vertex {float x,y,z,nx,ny,nz;};
struct Point {float x,y,z;};
struct Model {std::vector<Vertex> vertices; std::vector<uint32_t> indices; std::vector<Point> edges; /* line segments: point pairs */
  std::vector<Point> tangent; std::vector<uint32_t> tangentLengths; /* polylines of tangent edges, drawn dash-dot */};
struct Rotation {
  double w=1,x=0,y=0,z=0;
  static Rotation axis(double degrees,double ax,double ay,double az){double h=degrees*3.14159265358979323846/360;double s=std::sin(h);return {std::cos(h),ax*s,ay*s,az*s};}
  Rotation operator*(const Rotation& b)const{return {w*b.w-x*b.x-y*b.y-z*b.z,w*b.x+x*b.w+y*b.z-z*b.y,w*b.y-x*b.z+y*b.w+z*b.x,w*b.z+x*b.y-y*b.x+z*b.w};}
  void normalize(){double n=std::sqrt(w*w+x*x+y*y+z*z);w/=n;x/=n;y/=n;z/=n;}
  void apply()const{double m[]={1-2*(y*y+z*z),2*(x*y+w*z),2*(x*z-w*y),0,2*(x*y-w*z),1-2*(x*x+z*z),2*(y*z+w*x),0,2*(x*z+w*y),2*(y*z-w*x),1-2*(x*x+y*y),0,0,0,0,1};glMultMatrixd(m);}
};
// step-mesh.exe is always taken from the folder this DLL was loaded from.
static std::wstring helperPath(){
  wchar_t buf[32768]; DWORD n=GetModuleFileNameW(module,buf,32768);
  if(!n || n>=32768) return L"";
  std::wstring p(buf,n); return p.substr(0,p.find_last_of(L'\\')+1)+L"step-mesh.exe";
}
// Reads exactly `size` bytes from the converter's pipe (false on EOF/error).
static bool readExact(HANDLE pipe,void* dst,size_t size){
  auto p=static_cast<char*>(dst);
  while(size){DWORD n=0; if(!ReadFile(pipe,p,(DWORD)std::min<size_t>(size,65536),&n,nullptr)||!n)return false;p+=n;size-=n;}
  return true;
}

// ---- The preview handler itself.
// Explorer calls Initialize(stream) with the selected file, then SetWindow/SetRect
// and DoPreview. The file data goes to step-mesh.exe on a worker thread; the mesh
// comes back over a pipe and is drawn with OpenGL in a child window. Mouse drag
// turns the model (quaternion orbit, no tilt limit), the wheel zooms, double-click
// or Home resets the view, arrow keys rotate in steps, E shows or hides the edges.
class Preview final:public IPreviewHandler,public IInitializeWithStream,public IObjectWithSite,public IOleWindow {
  std::atomic<ULONG> refs{1}; IStream* stream=nullptr; IUnknown* site=nullptr;
  HWND parent=nullptr, window=nullptr; RECT rect{}; HDC dc=nullptr; HGLRC gl=nullptr;
  std::thread worker; std::mutex mutex; HANDLE child=nullptr;
  std::atomic<bool> cancel{false},done{false}; Model pending, model; std::wstring error;
  ULONGLONG started=0; bool timedOut=false, dragging=false; POINT last{};
  Rotation orientation=Rotation::axis(-60,1,0,0)*Rotation::axis(45,0,0,1); double zoom=1; bool showEdges=true;
  void rotate(double horizontal,double vertical){orientation=Rotation::axis(horizontal,0,1,0)*Rotation::axis(vertical,1,0,0)*orientation;orientation.normalize();}
  static LRESULT CALLBACK windowProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    Preview* p=(Preview*)GetWindowLongPtrW(hwnd,GWLP_USERDATA);
    if(msg==WM_NCCREATE){p=(Preview*)((CREATESTRUCTW*)lp)->lpCreateParams;SetWindowLongPtrW(hwnd,GWLP_USERDATA,(LONG_PTR)p);}
    if(!p)return DefWindowProcW(hwnd,msg,wp,lp);
    switch(msg){
      case WM_ERASEBKGND:return 1;
      case WM_SIZE:InvalidateRect(hwnd,nullptr,FALSE);return 0;
      case WM_PAINT:p->paint();return 0;
      case WM_LBUTTONDOWN:p->dragging=true;p->last={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};::SetFocus(hwnd);SetCapture(hwnd);return 0;
      case WM_LBUTTONUP:p->dragging=false;ReleaseCapture();return 0;
      case WM_CAPTURECHANGED:p->dragging=false;return 0;
      case WM_MOUSEMOVE:if(p->dragging){int x=GET_X_LPARAM(lp),y=GET_Y_LPARAM(lp);p->rotate((x-p->last.x)*0.6,(y-p->last.y)*0.6);p->last={x,y};InvalidateRect(hwnd,nullptr,FALSE);}return 0;
      case WM_MOUSEWHEEL:p->zoom=std::clamp(p->zoom*std::pow(1.15,GET_WHEEL_DELTA_WPARAM(wp)/120.0),0.2,8.0);InvalidateRect(hwnd,nullptr,FALSE);return 0;
      case WM_LBUTTONDBLCLK:p->reset();return 0;
      case WM_KEYDOWN:
        if(wp==VK_HOME || wp=='R')p->reset();
        else if(wp==VK_LEFT)p->rotate(-10,0);else if(wp==VK_RIGHT)p->rotate(10,0);
        else if(wp==VK_UP)p->rotate(0,-10);else if(wp==VK_DOWN)p->rotate(0,10);
        else if(wp=='E')p->showEdges=!p->showEdges;
        else return DefWindowProcW(hwnd,msg,wp,lp);
        InvalidateRect(hwnd,nullptr,FALSE);return 0;
      case WM_TIMER:
        if(p->done){if(p->worker.joinable())p->worker.join();p->model=std::move(p->pending);KillTimer(hwnd,1);SetWindowTextW(hwnd,p->model.indices.empty()?L"Preview error":L"Model ready");InvalidateRect(hwnd,nullptr,FALSE);
          trace("loaded: %zu vertices, %zu indices, %zu edge points, %zu tangent-edge points, error '%s'",p->model.vertices.size(),p->model.indices.size(),p->model.edges.size(),p->model.tangent.size(),narrow(p->error).c_str());}
        else if(!p->timedOut && GetTickCount64()-p->started>60000){p->timedOut=true;trace("timed out");p->kill();}
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
  }
  void reset(){orientation=Rotation::axis(-60,1,0,0)*Rotation::axis(45,0,0,1);zoom=1;InvalidateRect(window,nullptr,FALSE);}
  void kill(){cancel=true;std::lock_guard<std::mutex> lock(mutex);if(child)TerminateProcess(child,9);}
  void load(std::vector<char> bytes){
    trace("worker: converting %zu bytes",bytes.size());
    try{loadInner(bytes);}catch(...){error=L"Unable to load this model.";}
    trace("worker: done, error '%s'",narrow(error).c_str());
    done=true;
  }
  void loadInner(const std::vector<char>& bytes){
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE}; Handle inputR,inputW,outputR,outputW;
    if(!CreatePipe(&inputR.h,&inputW.h,&sa,0)||!CreatePipe(&outputR.h,&outputW.h,&sa,0)){error=L"Cannot create renderer pipes.";return;}
    SetHandleInformation(inputW.h,HANDLE_FLAG_INHERIT,0);SetHandleInformation(outputR.h,HANDLE_FLAG_INHERIT,0);
    Handle nul(CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr));
    if(nul.h==INVALID_HANDLE_VALUE){error=L"Cannot open renderer output.";return;}
    STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput=inputR.h;si.StartupInfo.hStdOutput=outputW.h;si.StartupInfo.hStdError=nul.h;
    SIZE_T attrSize=0;InitializeProcThreadAttributeList(nullptr,1,0,&attrSize);
    std::vector<char> attr(attrSize);si.lpAttributeList=(LPPROC_THREAD_ATTRIBUTE_LIST)attr.data();
    if(!InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&attrSize)){error=L"Cannot initialize renderer.";return;}
    HANDLE handles[]={inputR.h,outputW.h,nul.h};
    if(!UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr)){
      DeleteProcThreadAttributeList(si.lpAttributeList);error=L"Cannot isolate renderer handles.";return;
    }
    Handle job(CreateJobObjectW(nullptr,nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE|JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.ProcessMemoryLimit=SIZE_T(2)*1024*1024*1024;
    if(!job.h || !SetInformationJobObject(job.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits))){DeleteProcThreadAttributeList(si.lpAttributeList);error=L"Cannot limit renderer resources.";return;}
    std::wstring exe=helperPath(),cmd=L"\""+exe+L"\" - --mesh"; PROCESS_INFORMATION pi{};
    BOOL ok=FALSE;
    {
      std::lock_guard<std::mutex> lock(mutex);
      if(!cancel)ok=CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW|CREATE_SUSPENDED|BELOW_NORMAL_PRIORITY_CLASS,nullptr,nullptr,&si.StartupInfo,&pi);
      if(ok)child=pi.hProcess;
    }
    DeleteProcThreadAttributeList(si.lpAttributeList);
    inputR.close();outputW.close();nul.close();
    if(!ok){trace("CreateProcess '%s' failed: %lu",narrow(exe).c_str(),GetLastError());error=L"Cannot start step-mesh.exe.";return;}
    trace("step-mesh started, pid %lu",pi.dwProcessId);
    Handle process(pi.hProcess),thread(pi.hThread);
    // Clear the shared process pointer before closing the owned handle, on all exits.
    struct Clear {Preview* self;~Clear(){std::lock_guard<std::mutex> lock(self->mutex);self->child=nullptr;}} clear{this};
    if(!AssignProcessToJobObject(job.h,process.h)){TerminateProcess(process.h,9);error=L"Cannot isolate renderer process.";return;}
    ResumeThread(thread.h);
    size_t offset=0;
    while(offset<bytes.size() && !cancel){DWORD n=0;if(!WriteFile(inputW.h,bytes.data()+offset,(DWORD)std::min<size_t>(65536,bytes.size()-offset),&n,nullptr)||!n)break;offset+=n;}
    inputW.close();
    uint32_t head[4]{};
    {bool got=!cancel && offset==bytes.size() && readExact(outputR.h,head,sizeof(head));trace("sent %zu of %zu bytes; header %s %08x %u %u %u",offset,bytes.size(),got?"read":"missing",head[0],head[1],head[2],head[3]);}
    if(cancel || offset!=bytes.size() || head[0]!=0x31504D53 || !head[1] || head[1]>2000000 || !head[2] || head[2]>12000000 || head[2]%3 || head[3]>7){error=L"Invalid, unsupported or overly complex model file.";return;}
    Model result;result.vertices.resize(head[1]);result.indices.resize(head[2]);
    if(!readExact(outputR.h,result.vertices.data(),result.vertices.size()*sizeof(Vertex))||!readExact(outputR.h,result.indices.data(),result.indices.size()*4)){error=L"Model conversion did not finish.";return;}
    // Optional block of B-rep edges: point count, then point pairs (one per line segment).
    if(head[3]&2){
      uint32_t count=0;
      if(!readExact(outputR.h,&count,4) || count>4000000 || count%2){error=L"Model conversion did not finish.";return;}
      result.edges.resize(count);
      if(count && !readExact(outputR.h,result.edges.data(),count*sizeof(Point))){error=L"Model conversion did not finish.";return;}
    }
    // Optional block of tangent edges: polyline count, point count, polyline lengths, points.
    if(head[3]&4){
      uint32_t th[2]{};
      if(!readExact(outputR.h,th,sizeof(th)) || th[1]>4000000 || th[0]>th[1]/2){error=L"Model conversion did not finish.";return;}
      result.tangentLengths.resize(th[0]);result.tangent.resize(th[1]);
      if((th[0] && !readExact(outputR.h,result.tangentLengths.data(),th[0]*4)) || (th[1] && !readExact(outputR.h,result.tangent.data(),th[1]*sizeof(Point)))){error=L"Model conversion did not finish.";return;}
      uint64_t sum=0;for(auto n:result.tangentLengths){if(n<2){sum=UINT64_MAX;break;}sum+=n;}
      if(sum!=th[1]){result.tangent.clear();result.tangentLengths.clear();}
    }
    if(WaitForSingleObject(process.h,5000)!=WAIT_OBJECT_0){error=L"Renderer did not exit.";return;}
    DWORD code=1;GetExitCodeProcess(process.h,&code);trace("step-mesh exit code %lu",code);if(code || cancel){error=L"Model conversion stopped.";return;}
    float lo[3]={FLT_MAX,FLT_MAX,FLT_MAX},hi[3]={-FLT_MAX,-FLT_MAX,-FLT_MAX};
    for(auto& v:result.vertices){
      float* f=&v.x;for(int j=0;j<6;++j)if(!std::isfinite(f[j])){error=L"Invalid model geometry.";return;}
      if(head[3]&1){std::swap(v.y,v.z);v.z=-v.z;std::swap(v.ny,v.nz);v.nz=-v.nz;}
      for(int j=0;j<3;++j){lo[j]=std::min(lo[j],f[j]);hi[j]=std::max(hi[j],f[j]);}
    }
    for(auto index:result.indices)if(index>=result.vertices.size()){error=L"Invalid mesh indices.";return;}
    double radius=0;for(int j=0;j<3;++j){double d=(double)hi[j]-lo[j];radius+=d*d;}radius=std::sqrt(radius)*0.5;
    if(!(radius>0) || !std::isfinite(radius)){error=L"Empty geometry.";return;}
    for(auto& v:result.vertices){float* f=&v.x;for(int j=0;j<3;++j)f[j]=(float)(((double)f[j]-((double)hi[j]+lo[j])*0.5)/radius);}
    for(auto& e:result.edges)if(!std::isfinite(e.x)||!std::isfinite(e.y)||!std::isfinite(e.z)){result.edges.clear();break;}
    for(auto& e:result.tangent)if(!std::isfinite(e.x)||!std::isfinite(e.y)||!std::isfinite(e.z)){result.tangent.clear();result.tangentLengths.clear();break;}
    for(auto* list:{&result.edges,&result.tangent})for(auto& e:*list){
      if(head[3]&1){std::swap(e.y,e.z);e.z=-e.z;}
      float* f=&e.x;for(int j=0;j<3;++j)f[j]=(float)(((double)f[j]-((double)hi[j]+lo[j])*0.5)/radius);
    }
    pending=std::move(result);
  }
  void paint(){
    PAINTSTRUCT ps;BeginPaint(window,&ps);RECT r;GetClientRect(window,&r);
    int width=std::max(1L,r.right),height=std::max(1L,r.bottom);
    if(gl && !model.indices.empty()){
      wglMakeCurrent(dc,gl);glViewport(0,0,width,height);glClearColor(0.95f,0.96f,0.98f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
      glMatrixMode(GL_PROJECTION);glLoadIdentity();double aspect=(double)width/height;
      double extent=1.25/zoom;glOrtho(-extent*std::max(1.0,aspect),extent*std::max(1.0,aspect),-extent*std::max(1.0,1/aspect),extent*std::max(1.0,1/aspect),-10,10);
      glMatrixMode(GL_MODELVIEW);glLoadIdentity();GLfloat light[]={-2,4,6,0};glLightfv(GL_LIGHT0,GL_POSITION,light);
      orientation.apply();
      glEnable(GL_DEPTH_TEST);glEnable(GL_LIGHTING);glEnable(GL_LIGHT0);glEnable(GL_NORMALIZE);glEnable(GL_COLOR_MATERIAL);
      GLfloat ambient[]={0.35f,0.35f,0.35f,1};glLightModelfv(GL_LIGHT_MODEL_AMBIENT,ambient);glLightModeli(GL_LIGHT_MODEL_TWO_SIDE,GL_TRUE);
      glColor3f(0.40f,0.42f,0.45f);glEnableClientState(GL_VERTEX_ARRAY);glEnableClientState(GL_NORMAL_ARRAY);
      glVertexPointer(3,GL_FLOAT,sizeof(Vertex),&model.vertices[0].x);glNormalPointer(GL_FLOAT,sizeof(Vertex),&model.vertices[0].nx);
      // Push the faces back a little so the edge lines drawn on them win the depth test.
      glEnable(GL_POLYGON_OFFSET_FILL);glPolygonOffset(1.0f,1.0f);
      glDrawElements(GL_TRIANGLES,(GLsizei)model.indices.size(),GL_UNSIGNED_INT,model.indices.data());
      glDisable(GL_POLYGON_OFFSET_FILL);glDisableClientState(GL_NORMAL_ARRAY);
      if(showEdges && !model.edges.empty()){
        glDisable(GL_LIGHTING);glColor3f(0.06f,0.07f,0.08f);glLineWidth(1.0f);
        glEnable(GL_LINE_SMOOTH);glHint(GL_LINE_SMOOTH_HINT,GL_NICEST);glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
        glVertexPointer(3,GL_FLOAT,sizeof(Point),&model.edges[0].x);
        glDrawArrays(GL_LINES,0,(GLsizei)model.edges.size());
        glDisable(GL_BLEND);glDisable(GL_LINE_SMOOTH);
      }
      if(showEdges && !model.tangent.empty()){
        // Tangent joins (fillet boundaries): dash-dot, one strip per edge so the pattern runs on.
        glDisable(GL_LIGHTING);glColor3f(0.27f,0.29f,0.32f);glLineWidth(1.0f);
        glEnable(GL_LINE_STIPPLE);glLineStipple(2,0x18FF);
        glVertexPointer(3,GL_FLOAT,sizeof(Point),&model.tangent[0].x);
        GLint first=0;for(auto n:model.tangentLengths){glDrawArrays(GL_LINE_STRIP,first,(GLsizei)n);first+=(GLint)n;}
        glDisable(GL_LINE_STIPPLE);
      }
      glDisableClientState(GL_VERTEX_ARRAY);SwapBuffers(dc);wglMakeCurrent(nullptr,nullptr);
    }else{FillRect(ps.hdc,&r,(HBRUSH)(COLOR_WINDOW+1));SetBkMode(ps.hdc,TRANSPARENT);SetTextColor(ps.hdc,RGB(55,65,80));
      const wchar_t* text=!gl?L"OpenGL initialization failed.":timedOut?L"Model loading timed out (60 seconds).":done?error.c_str():L"Loading model...";
      DrawTextW(ps.hdc,text,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
    }
    if(!model.indices.empty()){RECT hint{8,8,width-8,32};SetBkMode(ps.hdc,TRANSPARENT);SetTextColor(ps.hdc,RGB(45,55,70));DrawTextW(ps.hdc,L"Drag: rotate  |  Wheel: zoom  |  Double-click: reset  |  E: edges",-1,&hint,DT_LEFT|DT_SINGLELINE|DT_END_ELLIPSIS);}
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
    else{wchar_t g[64]={};StringFromGUID2(id,g,64);trace("QueryInterface %s: not supported",narrow(g).c_str());return E_NOINTERFACE;}AddRef();return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override{return ++refs;}ULONG STDMETHODCALLTYPE Release() override{ULONG n=--refs;if(!n)delete this;return n;}
  HRESULT STDMETHODCALLTYPE Initialize(IStream* s,DWORD mode) override{trace("Initialize(stream %p, mode %lu) on %p",(void*)s,mode,(void*)this);if(!s)return E_INVALIDARG;if(stream)return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);stream=s;s->AddRef();return S_OK;}
  HRESULT STDMETHODCALLTYPE SetWindow(HWND hwnd,const RECT* bounds) override{trace("SetWindow(%p, %ld,%ld %ldx%ld)",(void*)hwnd,bounds?bounds->left:0,bounds?bounds->top:0,bounds?bounds->right-bounds->left:0,bounds?bounds->bottom-bounds->top:0);if(!hwnd||!bounds)return E_INVALIDARG;parent=hwnd;rect=*bounds;if(window){SetParent(window,parent);return SetRect(bounds);}return S_OK;}
  HRESULT STDMETHODCALLTYPE SetRect(const RECT* bounds) override{if(bounds)trace("SetRect(%ld,%ld %ldx%ld)",bounds->left,bounds->top,bounds->right-bounds->left,bounds->bottom-bounds->top);if(!bounds)return E_POINTER;rect=*bounds;if(window)MoveWindow(window,rect.left,rect.top,std::max(0L,rect.right-rect.left),std::max(0L,rect.bottom-rect.top),TRUE);return S_OK;}
  HRESULT STDMETHODCALLTYPE DoPreview() override{
    trace("DoPreview: stream %p parent %p window %p",(void*)stream,(void*)parent,(void*)window);
    if(!stream || !parent || window)return E_UNEXPECTED;
    try{
      STATSTG stat{};if(FAILED(stream->Stat(&stat,STATFLAG_NONAME))||stat.cbSize.QuadPart>128ull*1024*1024){trace("Stat failed or file too large");return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);}
      LARGE_INTEGER zero{};stream->Seek(zero,STREAM_SEEK_SET,nullptr);std::vector<char> bytes;char buffer[65536];ULONG count;
      for(;;){HRESULT hr=stream->Read(buffer,sizeof(buffer),&count);if(FAILED(hr)){trace("stream Read failed: %08lx",(unsigned long)hr);return hr;}if(!count)break;if(bytes.size()+count>128ull*1024*1024)return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);bytes.insert(bytes.end(),buffer,buffer+count);}
      WNDCLASSW wc{};wc.style=CS_OWNDC|CS_DBLCLKS;wc.lpfnWndProc=windowProc;wc.hInstance=module;wc.lpszClassName=L"A3DInteractivePreviewV1";wc.hCursor=LoadCursor(nullptr,IDC_ARROW);RegisterClassW(&wc);
      window=CreateWindowW(wc.lpszClassName,L"3D model preview",WS_CHILD|WS_VISIBLE|WS_TABSTOP,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,parent,nullptr,module,this);
      if(!window){trace("CreateWindow failed: %lu",GetLastError());return E_FAIL;}dc=GetDC(window);PIXELFORMATDESCRIPTOR pfd{};pfd.nSize=sizeof(pfd);pfd.nVersion=1;pfd.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER;pfd.iPixelType=PFD_TYPE_RGBA;pfd.cColorBits=24;pfd.cDepthBits=24;
      int format=ChoosePixelFormat(dc,&pfd);if(format && SetPixelFormat(dc,format,&pfd))gl=wglCreateContext(dc);
      trace("window %p, pixel format %d, OpenGL context %p",(void*)window,format,(void*)gl);
      if(!gl){InvalidateRect(window,nullptr,FALSE);return S_OK;}
      cancel=false;done=false;timedOut=false;error.clear();started=GetTickCount64();SetTimer(window,1,100,nullptr);
      worker=std::thread([this,bytes=std::move(bytes)]()mutable{load(std::move(bytes));});return S_OK;
    }catch(...){trace("DoPreview: exception");return E_OUTOFMEMORY;}
  }
  HRESULT STDMETHODCALLTYPE Unload() override{
    if(stream||window)trace("Unload on %p",(void*)this);
    kill();if(worker.joinable())worker.join();pending={};model={};
    if(window){KillTimer(window,1);if(gl){wglMakeCurrent(nullptr,nullptr);wglDeleteContext(gl);gl=nullptr;}if(dc){ReleaseDC(window,dc);dc=nullptr;}DestroyWindow(window);window=nullptr;}
    if(stream){stream->Release();stream=nullptr;}return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetFocus() override{if(window)::SetFocus(window);return S_OK;}
  HRESULT STDMETHODCALLTYPE QueryFocus(HWND* hwnd) override{if(!hwnd)return E_POINTER;*hwnd=GetFocus();return S_OK;}
  HRESULT STDMETHODCALLTYPE TranslateAccelerator(MSG* msg) override{
    if(!msg)return E_POINTER;if(msg->message==WM_KEYDOWN && (msg->wParam==VK_HOME||msg->wParam=='R'||msg->wParam=='E'||(msg->wParam>=VK_LEFT&&msg->wParam<=VK_DOWN))){SendMessage(window,msg->message,msg->wParam,msg->lParam);return S_OK;}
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

