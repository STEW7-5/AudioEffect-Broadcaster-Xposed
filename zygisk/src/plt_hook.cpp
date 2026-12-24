#include "plt_hook.h"

#include <android/log.h>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <sys/mman.h>
#include <unistd.h>

namespace vf_plt {

namespace {

#if defined(__LP64__)
using Elf_Ehdr = Elf64_Ehdr;
using Elf_Phdr = Elf64_Phdr;
using Elf_Dyn  = Elf64_Dyn;
using Elf_Sym  = Elf64_Sym;
using Elf_Rel  = Elf64_Rel;
using Elf_Rela = Elf64_Rela;
#define ELF_R_SYM(i)  ELF64_R_SYM(i)
#define ELF_R_TYPE(i) ELF64_R_TYPE(i)
#else
using Elf_Ehdr = Elf32_Ehdr;
using Elf_Phdr = Elf32_Phdr;
using Elf_Dyn  = Elf32_Dyn;
using Elf_Sym  = Elf32_Sym;
using Elf_Rel  = Elf32_Rel;
using Elf_Rela = Elf32_Rela;
#define ELF_R_SYM(i)  ELF32_R_SYM(i)
#define ELF_R_TYPE(i) ELF32_R_TYPE(i)
#endif

#if defined(__aarch64__)
constexpr uint32_t kRelJumpSlot = R_AARCH64_JUMP_SLOT;
constexpr uint32_t kRelGlobDat  = R_AARCH64_GLOB_DAT;
#elif defined(__arm__)
constexpr uint32_t kRelJumpSlot = R_ARM_JUMP_SLOT;
constexpr uint32_t kRelGlobDat  = R_ARM_GLOB_DAT;
#elif defined(__x86_64__)
constexpr uint32_t kRelJumpSlot = R_X86_64_JUMP_SLOT;
constexpr uint32_t kRelGlobDat  = R_X86_64_GLOB_DAT;
#elif defined(__i386__)
constexpr uint32_t kRelJumpSlot = R_386_JMP_SLOT;
constexpr uint32_t kRelGlobDat  = R_386_GLOB_DAT;
#else
constexpr uint32_t kRelJumpSlot = 0;
constexpr uint32_t kRelGlobDat  = 0;
#endif

// Only hook PLT/GOT entries — never R_*_ABS* which can live in RX/RO sections or carry addends.
inline bool isInterestingRelType(uint32_t type) {
    return type == kRelJumpSlot || type == kRelGlobDat;
}

void* getSelfBaseAddress() {
    static void* cached = []() -> void* {
        Dl_info info{};
        if (dladdr(reinterpret_cast<void*>(&getSelfBaseAddress), &info) != 0) {
            return info.dli_fbase;
        }
        return nullptr;
    }();
    return cached;
}

inline bool isSystemLibraryPath(const char* name) {
    if (!name || name[0] == '\0') return true;
    return std::strncmp(name, "/system/", 8) == 0 ||
           std::strncmp(name, "/vendor/", 8) == 0 ||
           std::strncmp(name, "/product/", 9) == 0 ||
           std::strncmp(name, "/system_ext/", 12) == 0 ||
           std::strncmp(name, "/apex/", 6) == 0 ||
           std::strncmp(name, "/odm/", 5) == 0;
}

inline bool shouldSkipLibrary(const dl_phdr_info* info, const char* skipLibName, bool appLibsOnly) {
    const char* name = info->dlpi_name;
    // Always skip our own Zygisk module by actual mapped base address (works for arm64-v8a.so / memfd:!)
    void* selfBase = getSelfBaseAddress();
    if (selfBase != nullptr && reinterpret_cast<void*>(info->dlpi_addr) == selfBase) {
        return true;
    }
    if (!name || name[0] == '\0') return true;
    if (appLibsOnly && isSystemLibraryPath(name)) return true;
    if (std::strstr(name, "libvoiceforge_zygisk") != nullptr) return true;
    if (std::strstr(name, "libzygisk") != nullptr) return true;
    if (std::strstr(name, "libc.so") != nullptr) return true;
    if (std::strstr(name, "libm.so") != nullptr) return true;
    if (std::strstr(name, "libdl.so") != nullptr) return true;
    if (std::strstr(name, "linker") != nullptr) return true;
    if (std::strstr(name, "libart.so") != nullptr) return true;
    if (std::strstr(name, "libnativeloader.so") != nullptr) return true;
    if (std::strstr(name, "libandroid_runtime.so") != nullptr) return true;
    if (std::strstr(name, "libopenjdk") != nullptr) return true;
    if (std::strstr(name, "libhwui.so") != nullptr) return true;
    if (std::strstr(name, "libbinder") != nullptr) return true;
    if (std::strstr(name, "libGLES") != nullptr) return true;
    if (std::strstr(name, "libEGL") != nullptr) return true;
    if (std::strstr(name, "libvulkan") != nullptr) return true;
    if (std::strstr(name, "libllvm") != nullptr) return true;
    if (std::strstr(name, "libaaudio.so") != nullptr) return true;
    if (std::strstr(name, "libOpenSLES.so") != nullptr) return true;
    if (std::strstr(name, "libwilhelm.so") != nullptr) return true;
    if (std::strstr(name, "[vdso]") != nullptr) return true;
    if (skipLibName && std::strstr(name, skipLibName) != nullptr) return true;
    return false;
}

struct AddrRange {
    uintptr_t start;
    uintptr_t end;
    int prot;
};

int getOriginalProtForAddress(const dl_phdr_info* info, uintptr_t addr, bool& inRelro, bool& isExec) {
    uintptr_t loadBias = static_cast<uintptr_t>(info->dlpi_addr);
    inRelro = false;
    isExec = false;
    int prot = PROT_READ | PROT_WRITE;
    bool foundLoad = false;

    for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i) {
        const auto& ph = info->dlpi_phdr[i];
        uintptr_t start = loadBias + static_cast<uintptr_t>(ph.p_vaddr);
        uintptr_t end = start + static_cast<uintptr_t>(ph.p_memsz);
        if (addr >= start && addr + sizeof(void*) <= end) {
            if (ph.p_type == PT_LOAD) {
                foundLoad = true;
                prot = 0;
                if (ph.p_flags & PF_R) prot |= PROT_READ;
                if (ph.p_flags & PF_W) prot |= PROT_WRITE;
                if (ph.p_flags & PF_X) { prot |= PROT_EXEC; isExec = true; }
            } else if (ph.p_type == PT_GNU_RELRO) {
                inRelro = true;
            }
        }
    }
    if (!foundLoad) return -1;
    if (inRelro) {
        prot = PROT_READ; // RELRO pages are sealed read-only after relocation
    }
    return prot;
}

bool replaceSlot(const dl_phdr_info* info, void** slot, void* newFunc, void** origOut) {
    if (!slot) return false;
    uintptr_t addr = reinterpret_cast<uintptr_t>(slot);
    bool inRelro = false;
    bool isExec = false;
    int origProt = getOriginalProtForAddress(info, addr, inRelro, isExec);
    // Never touch unmapped/XOM/executable segments
    if (origProt < 0 || isExec || (origProt & PROT_READ) == 0) return false;

    void* current = __atomic_load_n(slot, __ATOMIC_ACQUIRE);
    if (current == newFunc) return false;

    long pageSize = sysconf(_SC_PAGESIZE);
    if (pageSize <= 0) pageSize = 4096;
    uintptr_t mask = static_cast<uintptr_t>(pageSize) - 1u;
    uintptr_t pageStart = addr & ~mask;
    uintptr_t pageEnd = (addr + sizeof(void*) + mask) & ~mask;
    size_t len = static_cast<size_t>(pageEnd - pageStart);

    bool needMprotect = (origProt & PROT_WRITE) == 0;
    if (needMprotect) {
        if (mprotect(reinterpret_cast<void*>(pageStart), len, origProt | PROT_WRITE) != 0) {
            return false;
        }
    }

    if (origOut && *origOut == nullptr && current != nullptr) {
        *origOut = current;
    }
    __atomic_store_n(slot, newFunc, __ATOMIC_RELEASE);

    if (needMprotect) {
        mprotect(reinterpret_cast<void*>(pageStart), len, origProt);
    }
    return true;
}

template <typename RelType>
int patchRelTable(
    const dl_phdr_info* info,
    uintptr_t loadBias,
    const RelType* rels,
    size_t relSizeBytes,
    const Elf_Sym* symTab,
    const char* strTab,
    size_t strSz,
    const char* targetSym,
    void* newFunc,
    void** origOut
) {
    if (!rels || relSizeBytes == 0 || !symTab || !strTab || strSz == 0) return 0;
    size_t count = relSizeBytes / sizeof(RelType);
    int patched = 0;

    for (size_t i = 0; i < count; ++i) {
        uint32_t symIdx = ELF_R_SYM(rels[i].r_info);
        uint32_t rType  = ELF_R_TYPE(rels[i].r_info);
        if (symIdx == 0 || !isInterestingRelType(rType)) continue;

        uint32_t nameOff = symTab[symIdx].st_name;
        if (static_cast<size_t>(nameOff) >= strSz) continue;

        const char* symName = strTab + nameOff;
        if (std::strcmp(symName, targetSym) != 0) continue;

        auto** slot = reinterpret_cast<void**>(loadBias + static_cast<uintptr_t>(rels[i].r_offset));
        if (replaceSlot(info, slot, newFunc, origOut)) {
            ++patched;
        }
    }
    return patched;
}

int patchDynamicObject(
    const dl_phdr_info* info,
    const char* targetSym,
    void* newFunc,
    void** origOut
) {
    uintptr_t loadBias = static_cast<uintptr_t>(info->dlpi_addr);
    const Elf_Dyn* dyn = nullptr;
    size_t dynMemSz = 0;
    uintptr_t minVaddr = ~static_cast<uintptr_t>(0);
    bool hasLoad = false;

    for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i) {
        const auto& ph = info->dlpi_phdr[i];
        if (ph.p_type == PT_LOAD) {
            hasLoad = true;
            if (static_cast<uintptr_t>(ph.p_vaddr) < minVaddr) {
                minVaddr = static_cast<uintptr_t>(ph.p_vaddr);
            }
        } else if (ph.p_type == PT_DYNAMIC) {
            dyn = reinterpret_cast<const Elf_Dyn*>(loadBias + static_cast<uintptr_t>(ph.p_vaddr));
            dynMemSz = static_cast<size_t>(ph.p_memsz);
        }
    }
    if (!hasLoad || !dyn || dynMemSz < sizeof(Elf_Dyn)) return 0;

    auto resolveDynPtr = [loadBias, minVaddr](uintptr_t val) -> uintptr_t {
        if (val == 0) return 0;
        if (loadBias != 0 && val >= loadBias + minVaddr) return val;
        return loadBias + val;
    };

    const Elf_Sym* symTab = nullptr;
    const char* strTab = nullptr;
    size_t strSz = 0;
    const void* jmprel = nullptr;
    size_t jmprelSize = 0;
    int pltRelType = 0;
    const Elf_Rel* rel = nullptr;
    size_t relSize = 0;
    const Elf_Rela* rela = nullptr;
    size_t relaSize = 0;

    const Elf_Dyn* dynEnd = dyn + (dynMemSz / sizeof(Elf_Dyn));
    for (const Elf_Dyn* d = dyn; d < dynEnd && d->d_tag != DT_NULL; ++d) {
        switch (d->d_tag) {
            case DT_SYMTAB:
                symTab = reinterpret_cast<const Elf_Sym*>(resolveDynPtr(static_cast<uintptr_t>(d->d_un.d_ptr)));
                break;
            case DT_STRTAB:
                strTab = reinterpret_cast<const char*>(resolveDynPtr(static_cast<uintptr_t>(d->d_un.d_ptr)));
                break;
            case DT_STRSZ:
                strSz = static_cast<size_t>(d->d_un.d_val);
                break;
            case DT_JMPREL:
                jmprel = reinterpret_cast<const void*>(resolveDynPtr(static_cast<uintptr_t>(d->d_un.d_ptr)));
                break;
            case DT_PLTRELSZ:
                jmprelSize = static_cast<size_t>(d->d_un.d_val);
                break;
            case DT_PLTREL:
                pltRelType = static_cast<int>(d->d_un.d_val);
                break;
            case DT_REL:
                rel = reinterpret_cast<const Elf_Rel*>(resolveDynPtr(static_cast<uintptr_t>(d->d_un.d_ptr)));
                break;
            case DT_RELSZ:
                relSize = static_cast<size_t>(d->d_un.d_val);
                break;
            case DT_RELA:
                rela = reinterpret_cast<const Elf_Rela*>(resolveDynPtr(static_cast<uintptr_t>(d->d_un.d_ptr)));
                break;
            case DT_RELASZ:
                relaSize = static_cast<size_t>(d->d_un.d_val);
                break;
            default:
                break;
        }
    }

    if (!symTab || !strTab || strSz == 0) return 0;

    int patched = 0;
    if (jmprel && jmprelSize > 0) {
        if (pltRelType == DT_RELA) {
            patched += patchRelTable(info, loadBias, static_cast<const Elf_Rela*>(jmprel),
                                     jmprelSize, symTab, strTab, strSz, targetSym, newFunc, origOut);
        } else if (pltRelType == DT_REL) {
            patched += patchRelTable(info, loadBias, static_cast<const Elf_Rel*>(jmprel),
                                     jmprelSize, symTab, strTab, strSz, targetSym, newFunc, origOut);
        }
    }
    if (rel && relSize > 0) {
        patched += patchRelTable(info, loadBias, rel, relSize, symTab, strTab, strSz, targetSym, newFunc, origOut);
    }
    if (rela && relaSize > 0) {
        patched += patchRelTable(info, loadBias, rela, relaSize, symTab, strTab, strSz, targetSym, newFunc, origOut);
    }

    return patched;
}

struct IterContext {
    const char* symbolName;
    const char* onlyLibPath;
    const char* skipLibName;
    bool appLibsOnly;
    void* newFunc;
    void** origOut;
    int totalPatched;
};

int phdrCallback(struct dl_phdr_info* info, size_t, void* data) {
    auto* ctx = static_cast<IterContext*>(data);
    if (shouldSkipLibrary(info, ctx->skipLibName, ctx->appLibsOnly)) return 0;
    if (ctx->onlyLibPath && std::strstr(info->dlpi_name, ctx->onlyLibPath) == nullptr) return 0;

    ctx->totalPatched += patchDynamicObject(info, ctx->symbolName, ctx->newFunc, ctx->origOut);
    return 0;
}

} // namespace

int hookSymbolAllLoaded(
    const char* symbolName,
    void* newFunc,
    void** origOut,
    const char* skipLibName,
    bool appLibsOnly
) {
    IterContext ctx{symbolName, nullptr, skipLibName, appLibsOnly, newFunc, origOut, 0};
    dl_iterate_phdr(phdrCallback, &ctx);
    return ctx.totalPatched;
}

int hookSymbolInLibrary(
    const char* libPath,
    const char* symbolName,
    void* newFunc,
    void** origOut
) {
    if (!libPath) return 0;
    IterContext ctx{symbolName, libPath, nullptr, false, newFunc, origOut, 0};
    dl_iterate_phdr(phdrCallback, &ctx);
    return ctx.totalPatched;
}

} // namespace vf_plt
