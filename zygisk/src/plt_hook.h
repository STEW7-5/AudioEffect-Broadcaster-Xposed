#pragma once

#include <cstddef>

namespace vf_plt {

/**
 * Installs a GOT/PLT hook for [symbolName] across all currently loaded ELF shared objects
 * (excluding system libraries in [skipSelf] and [skipLibName] when provided).
 *
 * Writes the first discovered original target address into [origOut] (if non-null and currently null).
 * Returns the number of GOT/PLT entries patched.
 */
int hookSymbolAllLoaded(
    const char* symbolName,
    void* newFunc,
    void** origOut,
    const char* skipLibName = nullptr
);

/**
 * Hooks [symbolName] inside a single ELF library whose base address and pathname match [libPath].
 */
int hookSymbolInLibrary(
    const char* libPath,
    const char* symbolName,
    void* newFunc,
    void** origOut
);

} // namespace vf_plt
