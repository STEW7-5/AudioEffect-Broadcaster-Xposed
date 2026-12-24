#pragma once

#include <cstddef>

namespace vf_plt {

/**
 * Installs a GOT/PLT hook for [symbolName] across loaded ELF shared objects.
 *
 * When [appLibsOnly] is true, strictly skips all OS/vendor/APEX libraries
 * (/system/, /vendor/, /product/, /system_ext/, /apex/, /odm/) so loader hooks
 * (dlsym, dlopen, android_dlopen_ext) NEVER interfere with HWUI, Binder, GPU drivers,
 * or system linker namespaces.
 *
 * Returns the number of GOT/PLT entries patched.
 */
int hookSymbolAllLoaded(
    const char* symbolName,
    void* newFunc,
    void** origOut,
    const char* skipLibName = nullptr,
    bool appLibsOnly = false
);

int hookSymbolInLibrary(
    const char* libPath,
    const char* symbolName,
    void* newFunc,
    void** origOut
);

} // namespace vf_plt
