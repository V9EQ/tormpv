#define _WIN32_WINNT 0x0A00
#include <stdio.h>
#include <wchar.h>
#include <windows.h>

// Resolve the private runtime relative to the EXE, never to the dropped file or PATH.
static HMODULE load_player(void) {
    wchar_t path[32768];
    DWORD length = GetModuleFileNameW(NULL, path, ARRAYSIZE(path));
    if (!length || length >= ARRAYSIZE(path))
        return NULL;
    wchar_t* name = wcsrchr(path, L'\\');
    if (!name || wcscpy_s(name, ARRAYSIZE(path) - (name - path), L"\\runtime"))
        return NULL;
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_USER_DIRS | LOAD_LIBRARY_SEARCH_SYSTEM32) ||
        !AddDllDirectory(path))
        return NULL;
    return LoadLibraryW(L"tormpv-player.dll");
}

int wmain(int argc, wchar_t** argv) {
    typedef int (*entry_point)(int, wchar_t**);
    HMODULE player = load_player();
    entry_point run = player ? (entry_point)GetProcAddress(player, "tormpv_main") : NULL;
    if (!run) {
        fprintf(stderr,
                "tormpv: cannot load runtime (Windows error %lu). Extract the entire ZIP.\n",
                GetLastError());
        return 1;
    }
    return run(argc, argv);
}
