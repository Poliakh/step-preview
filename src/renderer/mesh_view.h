// Interactive OpenGL view of a converted model, shown inside the preview pane.
#pragma once
#include <string>

// Shows the mesh `blob` (SMP1 format, see packMesh in step_render.cpp) in a child window of
// the window `parent` (the preview handler's window in prevhost.exe) and runs until that
// window goes away. Writes "ready\n" to `statusFd` once the model is on screen.
// Returns the process exit code: 0 when the parent closed, 8 for a bad mesh, 9 when no
// window or OpenGL context could be made.
//
// The view runs in step-mesh.exe, not in the preview DLL, so a fault in the graphics driver
// ends only this process: the preview host, File Explorer and other previews keep running.
int runView(unsigned long long parent, const std::string& blob, int statusFd);
