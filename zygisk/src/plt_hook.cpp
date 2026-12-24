#include "plt_hook.h"

#include <android/log.h>
#include <cstdint>
#include <cstring>
#include <elf.h>
#include <link.h>
#include <sys/mman.h>
#include <unistd.h>

#define LOG_TAG "VoiceForgeZygisk"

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
constexpr uint32_t kRelAbs      = R_AARCH64_ABS64;
#elif defined(__arm__)
constexpr uint32_t kRelJumpSlot = R_ARM_JUMP_SLOT;
constexpr uint32_t kRelGlobDat  = R_ARM_GLOB_DAT;
constexpr uint32_t kRelAbs      = R_ARM_ABS32;
#elif defined(__x86_64__)
constexpr uint32_t kRelJumpSlot = R_X86_64_JUMP_SLOT;
constexpr uint32_t kRelGlobDat  = R_X86_64_GLOB_DAT;
constexpr uint32_t kRelAbs      = R_X86_64_64;
#elif defined(__i386__)
constexpr uint32_t kRelJumpSlot = R_386_JMP_SLOT;
constexpr uint32_t kRelGlobDat  = R_386_GLOB_DAT;
constexpr uint32_t kRelAbs      = R_386_32;
#else
constexpr uint32_t kRelJumpSlot = 0;
constexpr uint32_t kRelGlobDat  = 0;
constexpr uint32_t kRelAbs      = 0;
#endif

inline bool isInterestingRelType(uint32_t type) {
    return type == kRelJumpSlot || type == kRelGlobDat || type == kRelAbs;
}

inline bool shouldSkipLibrary(const char* name, const char* skipLibName) {
    if (!name || name[0] == '\0') return true;
    if (std::strstr(name, "libvoiceforge_zygisk") != nullptr) return true;
    if (std::strstr(name, "libzygisk") != nullptr) return true;
    if (std::strstr(name, "libc.so") != nullptr) return true;
    if (std::strstr(name, "libm.so") != nullptr) return true;
    if (std::strstr(name, "libdl.so") != nullptr) return true;
    if (std::strstr(name, "linker") != nullptr) return true;
    if (std::strstr(name, "libart.so") != nullptr) return true;
    if (std::strstr(name, "[vdso]") != nullptr) return true;
    if (skipLibName && std::strstr(name, skipLibName) != nullptr) return true;
    return false;
}

bool replaceSlot(void** slot, void* newFunc, void** origOut) {
    if (!slot || *slot == newFunc) return false;
    long pageSize = sysconf(_SC_PAGESIZE);
    if (pageSize <= 0) pageSize = 4096;
    uintptr_t addr = reinterpret_cast<uintptr_t>(slot);
    uintptr_t pageStart = addr & ~(static_cast<uintptr_t>(pageSize) - 1u);

    if (mprotect(reinterpret_cast<void*>(pageStart), static_cast<size_t>(pageSize),
                 PROT_READ | PROT_WRITE) != 0) {
        return false;
    }

    if (origOut && *origOut == nullptr && *slot != nullptr) {
        *origOut = *slot;
    }
    *slot = newFunc;
    __builtin___clear_cache(reinterpret_cast<char*>(slot), reinterpret_cast<char*>(slot + 1));
    return true;
}

template <typename RelType>
int patchRelTable(
    uintptr_t baseAddr,
    const RelType* rels,
    size_t relSizeBytes,
    const Elf_Sym* symTab,
    const char* strTab,
    const char* targetSym,
    void* newFunc,
    void** origOut
) {
    if (!rels || relSizeBytes == 0 || !symTab || !strTab) return 0;
    size_t count = relSizeBytes / sizeof(RelType);
    int patched = 0;

    for (size_t i = 0; i < count; ++i) {
        uint32_t symIdx = ELF_R_SYM(rels[i].r_info);
        uint32_t rType  = ELF_R_TYPE(rels[i].r_info);
        if (symIdx == 0 || !isInterestingRelType(rType)) continue;

        const char* symName = strTab + symTab[symIdx].st_name;
        if (std::strcmp(symName, targetSym) != 0) continue;

        auto** slot = reinterpret_cast<void**>(baseAddr + rels[i].r_offset);
        if (replaceSlot(slot, newFunc, origOut)) {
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
    // dlpi_addr is the exact load bias (slide) computed by Bionic linker for PIE/shared ELFs.
    uintptr_t loadBias = static_cast<uintptr_t>(info->dlpi_addr);
    const Elf_Dyn* dyn = nullptr;
    uintptr_t minVaddr = ~static_cast<uintptr_t>(0);

    for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i) {
        const auto& ph = info->dlpi_phdr[i];
        if (ph.p_type == PT_LOAD && ph.p_vaddr < minVaddr) {
            minVaddr = static_cast<uintptr_t>(ph.p_vaddr);
        } else if (ph.p_type == PT_DYNAMIC) {
            dyn = reinterpret_cast<const Elf_Dyn*>(loadBias + ph.p_vaddr);
        }
    }
    if (!dyn) return 0;

    // Convert a DT_* pointer entry safely (handles both absolute relocated and relative vaddr values)
    auto resolveDynPtr = [loadBias, minVaddr](uintptr_t val) -> uintptr_t {
        if (val == 0) return 0;
        if (loadBias != 0 && val >= loadBias + minVaddr) return val;
        return loadBias + val;
    };

    const Elf_Sym* symTab = nullptr;
    const char* strTab = nullptr;
    const void* jmprel = nullptr;
    size_t jmprelSize = 0;
    int pltRelType = 0;
    const Elf_Rel* rel = nullptr;
    size_t relSize = 0;
    const Elf_Rela* rela = nullptr;
    size_t relaSize = 0;

    for (const Elf_Dyn* d = dyn; d->d_tag != DT_NULL; ++d) {
        switch (d->d_tag) {
            case DT_SYMTAB:
                symTab = reinterpret_cast<const Elf_Sym*>(resolveDynPtr(static_cast<uintptr_t>(d->d_un.d_ptr)));
                break;
            case DT_STRTAB:
                strTab = reinterpret_cast<const char*>(resolveDynPtr(static_cast<uintptr_t>(d->d_un.d_ptr)));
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

    if (!symTab || !strTab) return 0;

    int patched = 0;
    if (jmprel && jmprelSize > 0) {
        if (pltRelType == DT_RELA) {
            patched += patchRelTable(loadBias, static_cast<const Elf_Rela*>(jmprel),
                                     jmprelSize, symTab, strTab, targetSym, newFunc, origOut);
        } else if (pltRelType == DT_REL) {
            patched += patchRelTable(loadBias, static_cast<const Elf_Rel*>(jmprel),
                                     jmprelSize, symTab, strTab, targetSym, newFunc, origOut);
        }
    }
    if (rel && relSize > 0) {
        patched += patchRelTable(loadBias, rel, relSize, symTab, strTab, targetSym, newFunc, origOut);
    }
    if (rela && relaSize > 0) {
        patched += patchRelTable(loadBias, rela, relaSize, symTab, strTab, targetSym, newFunc, origOut);
    }

    return patched;
}

struct IterContext {
    const char* symbolName;
    const char* onlyLibPath;
    const char* skipLibName;
    void* newFunc;
    void** origOut;
    int totalPatched;
};

int phdrCallback(struct dl_phdr_info* info, size_t, void* data) {
    auto* ctx = static_cast<IterContext*>(data);
    const char* name = info->dlpi_name;
    if (shouldSkipLibrary(name, ctx->skipLibName)) return 0;
    if (ctx->onlyLibPath && std::strstr(name, ctx->onlyLibPath) == nullptr) return 0;

    ctx->totalPatched += patchDynamicObject(info, ctx->symbolName, ctx->newFunc, ctx->origOut);
    return 0;
}

} // namespace

int hookSymbolAllLoaded(
    const char* symbolName,
    void* newFunc,
    void** origOut,
    const char* skipLibName
) {
    IterContext ctx{symbolName, nullptr, skipLibName, newFunc, origOut, 0};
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
    IterContext ctx{symbolName, libPath, nullptr, newFunc, origOut, 0};
    dl_iterate_phdr(phdrCallback, &ctx);
    return ctx.totalPatched;
}

} // namespace vf_plt
