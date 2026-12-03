@echo off
rem Windows (MSVC) build of the Explorer handlers:
rem   build-msvc\step-preview-2.dll  - Explorer preview pane handler
rem   build-msvc\step-mesh.exe       - STEP / X_T / X_B -> triangle mesh converter (Open CASCADE)
rem   build-msvc\preview-test.exe    - stand-alone test window / self-test
rem   build-msvc\stepthumb.dll        - Explorer thumbnail handler
rem   build-msvc\stepthumb-render.exe - model -> thumbnail picture (same converter as step-mesh)
rem
rem Needs Visual Studio 2022+ (or Build Tools) with "Desktop development with C++"
rem (it includes CMake and Ninja). The first run downloads and builds a minimal static
rem Open CASCADE 7.7.2 into deps\ (takes a while); later runs reuse it.
setlocal
cd /d "%~dp0..\.."

for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio C++ tools not found & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1
set "PATH=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"

rem 1. Open CASCADE source (pinned archive, SHA-256 checked)
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\windows\download-deps.ps1 || exit /b 1

rem 2. Open CASCADE: static, only the STEP reader and the mesher
if not exist "deps\occt-msvc\inc\Standard.hxx" (
  cmake -S deps/OCCT-7_7_2 -B deps/occt-msvc-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 ^
    -DBUILD_LIBRARY_TYPE=Static -DINSTALL_DIR="%CD%/deps/occt-msvc" ^
    -DBUILD_MODULE_FoundationClasses=OFF -DBUILD_MODULE_ModelingData=OFF -DBUILD_MODULE_ModelingAlgorithms=OFF ^
    -DBUILD_MODULE_Visualization=OFF -DBUILD_MODULE_ApplicationFramework=OFF -DBUILD_MODULE_DataExchange=OFF ^
    -DBUILD_MODULE_Draw=OFF -DBUILD_MODULE_DETools=OFF "-DBUILD_ADDITIONAL_TOOLKITS=TKSTEP;TKMesh" ^
    -DUSE_FREETYPE=OFF -DUSE_TK=OFF -DUSE_OPENGL=OFF -DUSE_TBB=OFF -DUSE_VTK=OFF -DUSE_RAPIDJSON=OFF ^
    -DBUILD_DOC_Overview=OFF -DBUILD_WITH_DEBUG=OFF || exit /b 1
  cmake --build deps/occt-msvc-build --parallel --target install || exit /b 1
)

rem 3. The preview DLL, the converter and the test window
cmake -S . -B build-msvc -G Ninja -DCMAKE_BUILD_TYPE=Release -DOCCT_ROOT="%CD%/deps/occt-msvc" || exit /b 1
cmake --build build-msvc --parallel --target step-preview step-mesh preview-test stepthumb stepthumb-render || exit /b 1
echo.
echo Done: build-msvc\step-preview-2.dll, step-mesh.exe, preview-test.exe, stepthumb.dll, stepthumb-render.exe
