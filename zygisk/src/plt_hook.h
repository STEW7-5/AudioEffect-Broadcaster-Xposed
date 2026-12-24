#pragma once

#include <cstddef>

namespace vf_plt {

struct HookEntry {
    const char* symbolName;
    void* newFunc;
    void** origOut;
    int patchedCount;
};

/**
 * Installs GOT/PLT hooks for one or more symbols in a SINGLE dl_iterate_phdr pass.
 *
 * When [appLibsOnly] is true, uses a strict app-path allowlist
 * (/data/app/, /data/user/, /data/user_de/, /data/data/, /mnt/expand/)
 * while rejecting bare basenames, memfd:, /data/adb/, /system/*, /vendor/*,
 * /apex/*, Trichrome/WebView, and runtime/GPU/hooker libs so loader hooks
 * NEVER interfere with system linker namespaces, HWUI, Binder, or GPU drivers.
 *
 * Returns total number of GOT/PLT entries patched.
 */
int hookSymbolsAllLoaded(
    HookEntry* entries,
    size_t entryCount,
    const char* skipLibName = nullptr,
    bool appLibsOnly = true
);

int hookSymbolAllLoaded(
    const char* symbolName,
    void* newFunc,
    void** origOut,
    const char* skipLibName = nullptr,
    bool appLibsOnly = true
);

} // namespace vf_plt
