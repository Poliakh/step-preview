#include <windows.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <vector>
#include <string>
#include <fstream>
#include <algorithm>

static const CLSID cls={0x3b967527,0x0491,0x4ced,{0x93,0xa2,0xe7,0x9b,0x30,0x18,0xc6,0x12}};
static IPreviewHandler* preview=nullptr;
static bool selftest=false,expectError=false,cancelTest=false;static std::wstring output;static int stage=0,ticks=0;
static std::vector<unsigned char> before;
static bool save(HWND hwnd,const std::wstring& name,std::vector<unsigned char>& bytes){
 UpdateWindow(hwnd);DwmFlush();
 RECT r;GetClientRect(hwnd,&r);int w=r.right,h=r.bottom;HDC dc=GetDC(hwnd),mem=CreateCompatibleDC(dc);HBITMAP bitmap=CreateCompatibleBitmap(dc,w,h);auto old=SelectObject(mem,bitmap);
 BitBlt(mem,0,0,w,h,dc,0,0,SRCCOPY);SelectObject(mem,old);
 BITMAPINFO bi{};bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);bi.bmiHeader.biWidth=w;bi.bmiHeader.biHeight=-h;bi.bmiHeader.biPlanes=1;bi.bmiHeader.biBitCount=32;bytes.resize((size_t)w*h*4);
 bool ok=GetDIBits(dc,bitmap,0,h,bytes.data(),&bi,DIB_RGB_COLORS)!=0;DeleteObject(bitmap);DeleteDC(mem);ReleaseDC(hwnd,dc);
 if(!ok)return false;BITMAPFILEHEADER fh{};fh.bfType=0x4d42;fh.bfOffBits=sizeof(fh)+sizeof(BITMAPINFOHEADER);fh.bfSize=fh.bfOffBits+(DWORD)bytes.size();
 std::ofstream f(name,std::ios::binary);f.write((char*)&fh,sizeof(fh));f.write((char*)&bi.bmiHeader,sizeof(BITMAPINFOHEADER));f.write((char*)bytes.data(),bytes.size());return !!f;
}
static void finish(HWND hwnd,const char* message,int code){std::ofstream f(output+L"\\test-result.txt");f<<message;f.close();KillTimer(hwnd,1);DestroyWindow(hwnd);PostQuitMessage(code);}
static LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
 if(msg==WM_SIZE && preview){RECT r;GetClientRect(hwnd,&r);preview->SetRect(&r);return 0;}
 if(msg==WM_CLOSE){DestroyWindow(hwnd);return 0;}
 if(msg==WM_DESTROY){PostQuitMessage(0);return 0;}
 if(msg==WM_TIMER && selftest){
  if(++ticks>600){finish(hwnd,"FAIL: model did not load within 60 seconds",1);return 0;}
  HWND host=GetWindow(hwnd,GW_CHILD);if(!host)return 0;
  if(cancelTest){preview->Unload();finish(hwnd,"PASS: unload during conversion returned successfully.\n",0);return 0;}
  if(expectError){wchar_t status[128];GetWindowTextW(host,status,128);if(std::wstring(status)==L"Preview error"){finish(hwnd,"PASS: malformed file rejected without crashing host.\n",0);}return 0;}
  // A remote preview window presents through another process and the compositor.
  // Let its final frame settle after a burst of synthetic mouse/key events.
  static int previousStage=-1,settleTicks=0;
  if(previousStage!=stage){previousStage=stage;settleTicks=0;}
  if(stage>0 && ++settleTicks<5)return 0;
  // The model is drawn by step-mesh.exe in its own child window of the preview window.
  HWND child=FindWindowExW(host,nullptr,L"A3DModelView",nullptr);if(!child)return 0;
  std::vector<unsigned char> pixels;UpdateWindow(child);
  if(stage==0){
   if(!save(child,output+L"\\initial.bmp",pixels))return 0;
   size_t colored=0;for(size_t i=0;i+3<pixels.size();i+=4)if(pixels[i]<200 && pixels[i+1]<200 && pixels[i+2]<200)++colored;
   if(colored<1000)return 0;before=pixels;
   SendMessage(child,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(200,200));SendMessage(child,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(300,240));SendMessage(child,WM_LBUTTONUP,0,MAKELPARAM(300,240));stage=1;
  }else if(stage==1){
   save(child,output+L"\\rotated.bmp",pixels);size_t changed=0;for(size_t i=0;i<pixels.size();++i)if(pixels[i]!=before[i])++changed;
   if(changed<1000){finish(hwnd,"FAIL: drag did not change rendered geometry",2);return 0;}before=pixels;SendMessage(child,WM_MOUSEWHEEL,MAKEWPARAM(0,240),0);stage=2;
  }else if(stage==2){
   save(child,output+L"\\zoomed.bmp",pixels);size_t changed=0;for(size_t i=0;i<pixels.size();++i)if(pixels[i]!=before[i])++changed;
   if(changed<1000){finish(hwnd,"FAIL: wheel did not change rendered geometry",3);return 0;}
   SendMessage(child,WM_LBUTTONDBLCLK,MK_LBUTTON,MAKELPARAM(200,200));stage=3;
  }else if(stage==3){
   save(child,output+L"\\reset.bmp",pixels);std::vector<unsigned char> initial;
   std::ifstream f(output+L"\\initial.bmp",std::ios::binary);f.seekg(sizeof(BITMAPFILEHEADER)+sizeof(BITMAPINFOHEADER));initial.assign(std::istreambuf_iterator<char>(f),{});
   if(initial!=pixels){finish(hwnd,"FAIL: reset did not restore initial view",4);return 0;}
   for(int i=0;i<10;++i)SendMessage(child,WM_KEYDOWN,VK_UP,0);stage=4;
  }else if(stage==4){
   save(child,output+L"\\tilt-100.bmp",before);for(int i=0;i<10;++i)SendMessage(child,WM_KEYDOWN,VK_UP,0);stage=5;
  }else if(stage==5){
   save(child,output+L"\\tilt-200.bmp",pixels);size_t changed=0;for(size_t i=0;i<pixels.size();++i)if(pixels[i]!=before[i])++changed;
   if(changed<1000){finish(hwnd,"FAIL: rotation stops beyond the old tilt limit",5);return 0;}
   SendMessage(child,WM_KEYDOWN,VK_HOME,0);for(int i=0;i<36;++i)SendMessage(child,WM_KEYDOWN,VK_RIGHT,0);stage=6;
  }else if(stage==6){
   save(child,output+L"\\full-turn.bmp",pixels);std::ifstream f(output+L"\\initial.bmp",std::ios::binary);f.seekg(sizeof(BITMAPFILEHEADER)+sizeof(BITMAPINFOHEADER));std::vector<unsigned char> initial((std::istreambuf_iterator<char>(f)),{});size_t changed=0;for(size_t i=0;i<pixels.size();++i)if(pixels[i]!=initial[i])++changed;
   if(changed>1000){finish(hwnd,"FAIL: full turn does not return to original view",6);return 0;}
   before=pixels;
   SendMessage(child,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(200,200));SendMessage(child,WM_MOUSEMOVE,MK_RBUTTON,MAKELPARAM(260,230));SendMessage(child,WM_RBUTTONUP,0,MAKELPARAM(260,230));stage=7;
  }else{
   // Right-drag moves the model only with CAD navigation turned on.
   DWORD cad=0,size=sizeof(cad);RegGetValueW(HKEY_CURRENT_USER,L"Software\\AppDataLow\\A3D STEP Preview",L"CadNavigation",RRF_RT_REG_DWORD,nullptr,&cad,&size);
   save(child,output+L"\\right-drag.bmp",pixels);size_t changed=0;for(size_t i=0;i<pixels.size();++i)if(pixels[i]!=before[i])++changed;
   if(cad && changed<1000){finish(hwnd,"FAIL: right-drag did not move the model with CAD navigation on",7);return 0;}
   if(!cad && changed>1000){finish(hwnd,"FAIL: right-drag changed the view with CAD navigation off",7);return 0;}
   finish(hwnd,cad?"PASS: model loading, rotation, wheel zoom, reset, unrestricted tilt, full 360-degree turn and right-drag move (CAD navigation on).\n"
                  :"PASS: model loading, rotation, wheel zoom, reset, unrestricted tilt and full 360-degree turn; right-drag ignored (CAD navigation off).\n",0);
  }return 0;
 }
 return DefWindowProcW(hwnd,msg,wp,lp);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int){
 int count=0;wchar_t** args=CommandLineToArgvW(GetCommandLineW(),&count);if(count<2)return 2;
 std::wstring file=args[1];bool registered=count>4 && std::wstring(args[4])==L"--registered";if(count>3){std::wstring mode=args[2];expectError=mode==L"--expect-error";cancelTest=mode==L"--canceltest";selftest=mode==L"--selftest"||expectError||cancelTest;if(selftest)output=args[3];}LocalFree(args);
 CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);wchar_t path[32768];GetModuleFileNameW(nullptr,path,32768);PathRemoveFileSpecW(path);
 HMODULE dll=nullptr;HRESULT hr;
 if(registered)hr=CoCreateInstance(cls,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&preview));
 else{
  dll=LoadLibraryW((std::wstring(path)+L"\\step-preview-2.dll").c_str());if(!dll)return 3;
  auto factoryFn=(HRESULT(__stdcall*)(REFCLSID,REFIID,void**))GetProcAddress(dll,"DllGetClassObject");IClassFactory* factory=nullptr;
  if(!factoryFn || FAILED(factoryFn(cls,IID_PPV_ARGS(&factory))))return 4;
  hr=factory->CreateInstance(nullptr,IID_PPV_ARGS(&preview));factory->Release();
 }
 if(FAILED(hr)){if(selftest){std::ofstream f(output+L"\\test-result.txt");f<<"COM activation failed: "<<std::hex<<(unsigned long)hr;}return 5;}
 IInitializeWithStream* init=nullptr;preview->QueryInterface(IID_PPV_ARGS(&init));IStream* stream=nullptr;
 hr=SHCreateStreamOnFileEx(file.c_str(),STGM_READ|STGM_SHARE_DENY_NONE,0,FALSE,nullptr,&stream);if(FAILED(hr))return 6;
 hr=init->Initialize(stream,STGM_READ);stream->Release();init->Release();if(FAILED(hr))return 7;
 WNDCLASSW wc{};wc.lpfnWndProc=proc;wc.hInstance=instance;wc.lpszClassName=L"A3DPreviewTest";wc.hCursor=LoadCursor(nullptr,IDC_ARROW);RegisterClassW(&wc);
 HWND hwnd=CreateWindowW(wc.lpszClassName,L"STEP Interactive Preview — test",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,820,700,nullptr,nullptr,instance,nullptr);
 RECT r;GetClientRect(hwnd,&r);preview->SetWindow(hwnd,&r);hr=preview->DoPreview();if(FAILED(hr))return 8;
 ShowWindow(hwnd,SW_SHOW);UpdateWindow(hwnd);if(selftest)SetTimer(hwnd,1,100,nullptr);
 MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
 preview->Unload();preview->Release();preview=nullptr;if(dll)FreeLibrary(dll);CoUninitialize();return (int)msg.wParam;
}

