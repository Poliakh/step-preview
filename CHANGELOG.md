# Changelog

All notable changes to this project are documented here.
The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses [Semantic Versioning](https://semver.org/).

## [2.5.0] — 2026-12-28

Thumbnails appear several times faster.

### Added
- Read-ahead: Explorer asks for one thumbnail at a time, so the files after it in the window are
  now drawn meanwhile, up to four at once. It stops when the window is closed or shows another
  folder, and skips online-only files, files over 150 MB and those there is no free memory for.
- A thumbnail cache of our own in `%LOCALAPPDATA%Low\A3D STEP Preview\thumbs` (at most 200 MB, the
  longest unused pictures go first). It goes by the contents of a file, so copied, moved and
  renamed models, and all models after a disk cleanup, need no second drawing.

### Changed
- The renderer and the 3D preview run at normal priority. At the lower one the renderer hardly got
  any processor time while another program was busy: 40 small models took 11 minutes on a 16-thread
  processor of which 3.5 were in use.
- The renderer and the 3D preview leave Windows' power saving mode for background programs, which
  could double the time per file.
- `tools/thumb_bench.cpp` times thumbnails requested through Windows.

## [2.4.3] — 2026-12-23

Fixes X_T models in which a hole was covered by a stray surface or lost its wall.

### Fixed
- X_T: an edge on a closed intersection curve (a ring round a cylinder, say) that runs over the
  point where the ring starts took the other part of the ring. The faces on that edge were drawn
  wrongly or lost: in HN4207 a stray surface covered the middle counterbore. Closed intersection
  curves are now built periodic. Two more SolidWorks parts get back the faces they lost to this
  (five in one, one in the other).
- X_T: healing a cylinder face whose seam passes a few micrometres from a vertex could cut a sliver
  of an edge into a wire of its own, and the face could not be meshed (a hole wall in HN4207).
  Such slivers are dropped and the face is healed again.

## [2.4.2] — 2026-12-21

CAD navigation and rotation about the cursor work out of the box, and a gear menu turns them on
and off without keys.

### Added
- A gear in the top right corner of the 3D preview. A left click opens a menu with ticks for
  "CAD-style navigation" (`N`) and "Rotate about the cursor" (`P`); a choice there is stored as the
  keys store it. The right button over the gear still moves the model.

### Changed
- CAD navigation (right-drag moves the model, the wheel zooms toward the cursor) and rotation about
  the cursor are on by default. Both installer components are ticked, a silent install (`/S`) turns
  them on, and the 3D view takes them as on when `CadNavigation` or `OrbitAtCursor` is not stored.
- Updating from 2.4.1 or earlier turns both on once even if they are stored as 0: those versions
  stored 0 on every install, also when nobody chose it. The installer, the keys and the gear menu now
  also store `NavDefaultOn` = 1, and a 0 stored from then on is kept by later updates.

## [2.4.1] — 2026-12-04

The rounded band around some X_T parts that 2.4.0 meant to restore is now really there.

### Fixed
- X_T: a face shaped like a ring on a B-surface that closes on itself (a sheet swept all round
  the part) was built as the region inside its inner loop, so a rounded band around the part was
  missing and the inside of the part showed through. Such surfaces are now made periodic, so
  healing adds the seam the face needs.

### Removed
- The 2.4.0 rebuild of flat faces on curved B-surfaces on the plane of their boundary. It was based
  on a wrong reading of the same defect and no longer applies to any test file.

## [2.4.0] — 2026-12-04

Rotation about the point under the cursor, and flat faces of some X_T files no longer lose part
of their surface.

### Added
- Rotation about the cursor, off by default: a drag turns the model about the point of it under
  the cursor (marked while dragging) instead of about its centre; pressing over empty space still
  turns it about the centre. Turn it on or off with `P` in the preview pane or with the installer
  component "Rotate about the point under the cursor"; stored per user next to `CadNavigation`,
  value `OrbitAtCursor`.
- `preview-test.exe --selftest` also checks rotation about the cursor, and reads the frames the
  view draws from a file (`A3D_VIEW_CAPTURE`) instead of the screen, so it passes while the window
  is covered by a full-screen one.

### Fixed
- X_T: a flat face written on a curved B-surface (a ruled sheet that is flat only where the face
  is) came out with part of it missing, which looked like a lost fillet band around the part. Such
  a face is now built on the plane of its boundary when the surface inside stays within 0.1 % of
  the face size from that plane.
- X_T: a cone closed at its apex (the tip of a drilled hole) was dropped; it is now built from the
  apex to the rim.
- X_T: the model size reported by `xt-dump` no longer includes the untrimmed extent of B-surfaces.

## [2.3.0] — 2026-12-04

The 3D preview no longer takes the preview host down with it, and optional CAD-style navigation.

### Added
- CAD navigation, off by default: the right mouse button moves the model and the wheel zooms toward
  the point under the cursor. Turn it on or off with `N` in the preview pane or with the installer
  component "CAD-style navigation"; it is stored per user in
  `HKCU\Software\AppDataLow\A3D STEP Preview`, value `CadNavigation`.
- `preview-stress.exe` (developer tool): drives the registered preview handler in the real preview
  host the way File Explorer does (same object reused, resizes, mouse, keys, `--paintstorm`), at low
  integrity with `--low`, and counts host crashes.

### Changed
- The 3D view runs in `step-mesh.exe` (`--view <window>`), in a child window of the preview pane,
  instead of inside `prevhost.exe`. The preview DLL no longer uses OpenGL. A crash in the graphics
  driver now ends only `step-mesh.exe`; the preview host, File Explorer and the previews of other
  file types keep running.
- Dash-dot tangent edges are cut into plain line segments instead of using `glLineStipple`.

### Fixed
- File Explorer's preview host (`prevhost.exe`) crashed inside the NVIDIA OpenGL driver
  (`nvoglv64.dll`) a few seconds after a model was shown.
- On a PC where large memory copies are now and then corrupted (seen here: non-temporal stores
  lost, the same fault that crashed the graphics driver and the compiler), a file sometimes failed to
  load with "Cannot read this model file". `step-mesh.exe` now parses an X_T file up to three times,
  and the preview DLL runs `step-mesh.exe` again (up to three runs) after a failed read or a crash,
  also after the model was already shown.

## [2.2.0] — 2026-12-04

Edges in the 3D preview (tangent joins dash-dot), a dark grey model, and a fix for an empty preview pane after an update.

### Added
- The 3D preview draws the model edges: sharp edges and face boundaries as solid lines, edges where
  two faces meet tangentially (fillet boundaries) as thin, lighter dash-dot lines. `E` shows or hides
  them. Tangency is judged from the mesh normals on both sides of the edge (within 12°).
  `step-mesh.exe` sends the edges after the triangles (bits 1 and 2 of the header flags).
- Opt-in diagnostic log of the preview DLL: create `%USERPROFILE%\AppData\LocalLow\A3D STEP Preview`
  and `preview.log` there records the Explorer calls, the converter run and any error.

### Changed
- The model in the 3D preview is dark grey instead of blue; edges are drawn almost black.

### Fixed
- After the installer restarted the preview host, File Explorer windows that were already open showed
  an empty preview pane: they keep passing the stopped host's window, and the preview cannot create
  its own window in it (error 1400). The installer and the uninstaller now say to reopen those windows.

## [2.1.0] — 2026-12-03

Parasolid X_T / X_B files get the same thumbnails and 3D preview as STEP.

### Added
- Parasolid transmit-file reader (`src/xt`), written from the public *Parasolid XT Format Reference*.
  It needs no Parasolid, SolidWorks or schema files: the node layouts are a built-in table of format
  facts (`src/xt/xt_schema_data.inc`, made by `tools/gen_xt_schema.py`), plus the schema changes that
  newer files carry inside them.
  - Text `.x_t` / `.xmt_txt` and binary `.x_b` / `.xmt_bin`, Parasolid 8 and newer.
  - Bodies, assemblies and part lists; analytic surfaces and curves, NURBS, surfaces of revolution
    and extrusion, offsets, rolling-ball blends, intersection curves and SP-curves.
  - Topology is rebuilt with shared edges and healed with Open CASCADE before meshing.
  - Faces that healing leaves unusable (boundaries winding over many periods, triangles far
    outside the part, nothing to mesh) are left out instead of stalling the mesher.
  - A time limit (28 s for a thumbnail, 45 s for the preview): a very large file shows the bodies
    converted by then instead of nothing. Faces are meshed one at a time so the limit holds.
- Installer component **Parasolid X_T / X_B files**: registers both handlers on `.x_t`, `.x_b`,
  `.xmt_txt` and `.xmt_bin`, with the same backup and restore of other programs' handlers.
- `xt-dump.exe` (developer tool, not installed): reads X_T / X_B files and reports what was converted.
- MSVC targets for the thumbnail handler and renderer, so `scripts\windows\build-all.cmd` builds
  everything the installer needs.

### Changed
- `stepthumb-render.exe` and `step-mesh.exe` are now one program built from the same source with MSVC.
  The Visual C++ runtime is installed with the core files, since both need it.
- Preview pane messages no longer say "STEP", because they are shown for X_T files too.
- Install and uninstall stop the Windows preview hosts (`prevhost.exe`) that have the preview DLL
  loaded. A host can run for days and would keep serving the old DLL and converter after an update
  (seen here: X_T previews stayed empty while STEP worked).

### Known limits
- Variable-radius blends whose boundary curves are defined on the blend itself are not converted;
  such a face may show a small gap. It is rare (well under 1 % of faces in the files tested).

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
