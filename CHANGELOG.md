# Changelog

All notable changes to this project are documented here.
The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses [Semantic Versioning](https://semver.org/).

## [2.0.0] — 2026-12-02

Thumbnails and the interactive 3D preview combined into one program, **A3D STEP Preview**.

### Added
- Interactive 3D preview in the Explorer preview pane (`step-preview-2.dll`, `IPreviewHandler`):
  drag to rotate with no tilt limit, wheel to zoom, double-click / Home to reset, arrow keys.
- `step-mesh.exe`: the STEP renderer in `--mesh` mode sends a triangle mesh to the preview DLL.
- `preview-test.exe`: stand-alone preview window and UI self-test (`--selftest`, `--registered`).
- One NSIS installer for both parts, per machine, in Russian, Ukrainian and English, with selectable
  components. It replaces the old stand-alone A3D STEP Thumbnails and the per-user experimental
  preview registration, and backs up / restores other programs' STEP handlers.
- Windows build scripts: `scripts\windows\build-all.cmd` (MSVC) and `installer\build.cmd`.

### Changed
- `build.sh` builds only the thumbnail binaries; the combined installer is built on Windows.

## [1.0.0] — 2026-11-18

First public release.

### Added
- Windows Explorer thumbnails for `.step` and `.stp` files (Windows 10/11, x64).
- Software renderer based on Open CASCADE 7.7.2: isometric view, anti-aliasing, edge lines, silhouette outline and transparent background.
- Automatic up-axis detection: Y-up for SolidWorks, Creo and Inventor exports; Z-up for everything else.
- Out-of-process rendering with a 45-second timeout and a job object, so Explorer never hangs.
- Installer that coexists with SolidWorks, Fusion and eDrawings, and backs up and restores any existing STEP thumbnail handler.
- GitHub Actions pipeline: cross-build on Linux, then install and test on Windows. Releases are published automatically from `v*` tags.
