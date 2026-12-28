// Draws the thumbnails Explorer is going to ask for next.
//
// Explorer asks for one thumbnail at a time and waits for it, so most of the processor is
// idle while a folder of models fills up. When a file is asked for, this looks up the
// Explorer window that shows it and draws the files after it, in the order on screen, on a
// few threads. The pictures go to the cache of thumb_handler.cpp, where Explorer's own
// request then finds them. Nothing is changed in the window.
#pragma once
#include <windows.h>

// Called on a background thread with the full path of a file to put into the cache.
typedef void (*DrawAheadFn)(const wchar_t* path, UINT cx);

// A thumbnail of the file `name` (no folder; `bytes` long) was just asked for. Returns at once.
void ReadAhead(const wchar_t* name, ULONGLONG bytes, UINT cx, DrawAheadFn draw);

// Keep the DLL loaded while background threads run (defined in thumb_handler.cpp).
void ModuleAddRef();
void ModuleRelease();
