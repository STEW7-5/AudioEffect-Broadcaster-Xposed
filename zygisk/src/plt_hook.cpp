#include "plt_hook.h"

#include <android/log.h>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <mutex>
#include <sys/mman.h>
#include <unistd.h>

namespace vf_plt {

namespace {

#if defined(__LP64__)
using Elf_Phdr = Elf64_Phdr;
using Elf_Dyn  = Elf64_Dyn;
using Elf_Sym  = Elf64_Sym;
using Elf_Rel  = Elf64_Rel;
using Elf_Rela = Elf64_Rela;
#define ELF_R_SYM(i)  ELF64_R_SYM(i)
#define ELF_R_TYPE(i) ELF64_R_TYPE(i)
#else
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
constexpr uint32_t kRelGlobDat  = R_386_JMP_SLOT;
#else
constexpr uint32_t kRelJumpSlot = 0;
constexpr uint32_t kRelGlobDat  = 0;
#endif

#if defined(__i386__)
inline bool isInterestingRelType(uint32_t type) {
    return type == R_386_JMP_SLOT || type == R_386_GLOB_DAT;
}
#else
inline bool isInterestingRelType(uint32_t type) {
    return type == kRelJumpSlot || type == kRelGlobDat;
}
#endif

std::mutex g_slotMutex;

size_t getPageSize() {
    static const size_t cached = []() -> size_t {
        long p = sysconf(_SC_PAGESIZE);
        return (p > 0) ? static_cast<size_t>(p) : 4096u;
    }();
    return cached;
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

bool containsIgnoreCase(const char* haystack, const char* needle) {
    if (!haystack || !needle || !*needle) return false;
    size_t nlen = std::strlen(needle);
    for (const char* p = haystack; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               std::tolower(static_cast<unsigned char>(p[i])) ==
               std::tolower(static_cast<unsigned char>(needle[i]))) {
            ++i;
        }
        if (i == nlen) return true;
    }
    return false;
}

// Strict allowlist: ONLY real app-owned absolute paths under app storage partitions.
// Rejects bare basenames (Android 7), memfd:, /system*, /vendor*, /apex*, /data/adb/,
// /data/dalvik-cache/, symlinks with "..", and "//" tricks.
inline bool isAllowedAppLibraryPath(const char* name) {
    if (!name || name[0] != '/') return false;
    if (std::strstr(name, "..") != nullptr) return false;
    if (std::strstr(name, "//") != nullptr) return false;

    const bool underAppRoot =
        std::strncmp(name, "/data/app/", 10) == 0 ||
        std::strncmp(name, "/data/user/", 11) == 0 ||
        std::strncmp(name, "/data/user_de/", 14) == 0 ||
        std::strncmp(name, "/data/data/", 11) == 0 ||
        std::strncmp(name, "/mnt/expand/", 12) == 0;
    if (!underAppRoot) return false;

    // Exclude Trichrome/WebView libraries living under /data/app/
    if (containsIgnoreCase(name, "trichromelibrary") ||
        containsIgnoreCase(name, "libmonochrome") ||
        containsIgnoreCase(name, "libwebviewchromium")) {
        return false;
    }
    return true;
}

inline bool shouldSkipLibrary(const dl_phdr_info* info, const char* skipLibName, bool appLibsOnly) {
    void* selfBase = getSelfBaseAddress();
    if (selfBase != nullptr && reinterpret_cast<void*>(info->dlpi_addr) == selfBase) {
        return true;
    }
    const char* name = info->dlpi_name;
    if (!name || name[0] == '\0') return true;
    if (appLibsOnly && !isAllowedAppLibraryPath(name)) return true;

    // Match denylist strictly against the library basename (never full package path!)
    // so app libs like libmediaengine.so / libmediasoup.so are NOT falsely skipped!
    const char* slash = std::strrchr(name, '/');
    const char* base = slash ? (slash + 1) : name;
    static constexpr const char* kDeniedSubstrings[] = {
        "libvoiceforge_zygisk", "libzygisk", "liblsposed", "libdobby", "libbytehook",
        "libshadowhook", "libc.so", "libm.so", "libdl.so", "libdl_android",
        "linker", "libart.so", "libartd.so", "libartbase", "libnativeloader",
        "libandroid_runtime", "libopenjdk", "libhwui", "libbinder", "libhwbinder",
        "libgles", "libegl", "libvulkan", "vulkan.", "libvk_layer", "libllvm",
        "libmali", "libadreno", "libgralloc", "libdrm.so", "libcuda", "libopencl",
        "libneuralnetworks", "libnativebridge", "libhoudini", "libndk_translation",
        "libaaudio.so", "libopensles.so", "libwilhelm.so", "libaudioclient",
        "libaudiotrack", "libaaudio_internal", "libmedia.so", "libmediandk.so",
        "libstagefright", "libhidl", "libvndksupport", "[vdso]"
    };
    for (const char* sub : kDeniedSubstrings) {
        if (containsIgnoreCase(base, sub)) return true;
    }
    if (skipLibName && std::strstr(name, skipLibName) != nullptr) return true;
    return false;
}

// Overflow-safe check that [addr, addr + size) lies entirely within a PF_R PT_LOAD segment
bool isRangeInReadableLoad(const dl_phdr_info* info, uintptr_t addr, size_t size, int* protOut = nullptr) {
    if (addr == 0 || size == 0) return false;
    uintptr_t endAddr = 0;
    if (__builtin_add_overflow(addr, size, &endAddr)) return false;

    uintptr_t loadBias = static_cast<uintptr_t>(info->dlpi_addr);
    for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i) {
        const auto& ph = info->dlpi_phdr[i];
        if (ph.p_type != PT_LOAD || (ph.p_flags & PF_R) == 0) continue;
        uintptr_t segStart = 0;
        uintptr_t segEnd = 0;
        if (__builtin_add_overflow(loadBias, static_cast<uintptr_t>(ph.p_vaddr), &segStart)) continue;
        if (__builtin_add_overflow(segStart, static_cast<uintptr_t>(ph.p_memsz), &segEnd)) continue;
        if (addr >= segStart && endAddr <= segEnd) {
            if (protOut) {
                int p = PROT_READ;
                if (ph.p_flags & PF_W) p |= PROT_WRITE;
                if (ph.p_flags & PF_X) p |= PROT_EXEC;
                *protOut = p;
            }
            return true;
        }
    }
    return false;
}

// Query actual OS page protection from /proc/self/maps so 16 KB boundary pages
// sharing RELRO + live RW .data/.got.plt are NEVER sealed read-only!
int queryActualPageProt(uintptr_t pageStart) {
    FILE* fp = std::fopen("/proc/self/maps", "r");
    if (!fp) return -1;
    char line[512];
    int foundProt = -1;
    while (std::fgets(line, sizeof(line), fp)) {
        unsigned long long s = 0, e = 0;
        char perms[8] = {};
        if (std::sscanf(line, "%llx-%llx %4s", &s, &e, perms) == 3) {
            if (pageStart >= static_cast<uintptr_t>(s) && pageStart < static_cast<uintptr_t>(e)) {
                int p = 0;
                if (perms[0] == 'r') p |= PROT_READ;
                if (perms[1] == 'w') p |= PROT_WRITE;
                if (perms[2] == 'x') p |= PROT_EXEC;
                foundProt = p;
                break;
            }
        }
    }
    std::fclose(fp);
    return foundProt;
}

bool replaceSlot(const dl_phdr_info* info, void** slot, void* newFunc, void** origOut) {
    if (!slot) return false;
    uintptr_t addr = reinterpret_cast<uintptr_t>(slot);
    if ((addr & (alignof(void*) - 1u)) != 0u) return false;

    int segProt = 0;
    if (!isRangeInReadableLoad(info, addr, sizeof(void*), &segProt)) return false;
    if ((segProt & PROT_EXEC) != 0) return false; // Never patch executable pages

    std::lock_guard<std::mutex> lock(g_slotMutex);

    void* current = __atomic_load_n(slot, __ATOMIC_ACQUIRE);
    if (current == newFunc) return false;

    const size_t pageSize = getPageSize();
    const uintptr_t mask = static_cast<uintptr_t>(pageSize) - 1u;
    const uintptr_t pageStart = addr & ~mask;
    const uintptr_t pageEnd = (addr + sizeof(void*) + mask) & ~mask;
    const size_t len = static_cast<size_t>(pageEnd - pageStart);

    int origProt = queryActualPageProt(pageStart);
    if (origProt < 0) origProt = segProt;
    if ((origProt & PROT_READ) == 0 || (origProt & PROT_EXEC) != 0) return false;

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
        (void)mprotect(reinterpret_cast<void*>(pageStart), len, origProt);
    }
    return true;
}

size_t computeSymCount(
    const dl_phdr_info* info,
    uintptr_t dtHash,
    uintptr_t dtGnuHash,
    const Elf_Sym* symTab
) {
    // 1. Prefer DT_HASH (nchain directly gives symbol count)
    if (dtHash != 0 && (dtHash & (alignof(uint32_t) - 1u)) == 0u &&
        isRangeInReadableLoad(info, dtHash, 2u * sizeof(uint32_t))) {
        const auto* h = reinterpret_cast<const uint32_t*>(dtHash);
        uint32_t nchain = h[1];
        if (nchain > 0 && nchain <= 1u << 22) {
            return static_cast<size_t>(nchain);
        }
    }
    // 2. Fallback to DT_GNU_HASH
    if (dtGnuHash != 0 && (dtGnuHash & (alignof(uint32_t) - 1u)) == 0u &&
        isRangeInReadableLoad(info, dtGnuHash, 4u * sizeof(uint32_t))) {
        const auto* gh = reinterpret_cast<const uint32_t*>(dtGnuHash);
        uint32_t nbuckets = gh[0];
        uint32_t symoffset = gh[1];
        uint32_t bloomSize = gh[2];
        if (nbuckets > 0 && nbuckets <= (1u << 20) && bloomSize <= (1u << 20)) {
            size_t bloomBytes = static_cast<size_t>(bloomSize) * sizeof(ElfW(Addr));
            uintptr_t bucketsAddr = 0;
            size_t bucketsBytes = static_cast<size_t>(nbuckets) * sizeof(uint32_t);
            if (!__builtin_add_overflow(dtGnuHash + 4u * sizeof(uint32_t), bloomBytes, &bucketsAddr) &&
                isRangeInReadableLoad(info, bucketsAddr, bucketsBytes)) {
                const auto* buckets = reinterpret_cast<const uint32_t*>(bucketsAddr);
                uint32_t maxSym = 0;
                for (uint32_t i = 0; i < nbuckets; ++i) {
                    if (buckets[i] > maxSym) maxSym = buckets[i];
                }
                if (maxSym < symoffset) {
                    return static_cast<size_t>(symoffset);
                }
                uintptr_t chainsAddr = 0;
                if (!__builtin_add_overflow(bucketsAddr, bucketsBytes, &chainsAddr)) {
                    uint32_t idx = maxSym;
                    uint32_t limit = 0;
                    while (limit++ < (1u << 18)) {
                        uintptr_t entryAddr = 0;
                        if (__builtin_add_overflow(chainsAddr, static_cast<size_t>(idx - symoffset) * sizeof(uint32_t), &entryAddr)) break;
                        if (!isRangeInReadableLoad(info, entryAddr, sizeof(uint32_t))) break;
                        uint32_t val = *reinterpret_cast<const uint32_t*>(entryAddr);
                        ++idx;
                        if ((val & 1u) != 0u) return static_cast<size_t>(idx);
                    }
                }
            }
        }
    }
    (void)symTab;
    return 0; // Unknown — callers still check isRangeInReadableLoad on every symTab[symIdx]
}

template <typename RelType>
int patchRelTable(
    const dl_phdr_info* info,
    uintptr_t loadBias,
    const RelType* rels,
    size_t relSizeBytes,
    const Elf_Sym* symTab,
    size_t symCount,
    const char* strTab,
    size_t strSz,
    HookEntry* entries,
    size_t entryCount
) {
    if (!rels || relSizeBytes < sizeof(RelType) || !symTab || !strTab || strSz == 0) return 0;
    if ((reinterpret_cast<uintptr_t>(rels) & (alignof(RelType) - 1u)) != 0u) return 0;
    if (!isRangeInReadableLoad(info, reinterpret_cast<uintptr_t>(rels), relSizeBytes)) return 0;

    size_t count = relSizeBytes / sizeof(RelType);
    int patched = 0;

    for (size_t i = 0; i < count; ++i) {
        uint32_t symIdx = ELF_R_SYM(rels[i].r_info);
        uint32_t rType  = ELF_R_TYPE(rels[i].r_info);
        if (symIdx == 0 || !isInterestingRelType(rType)) continue;
        if (symCount > 0 && symIdx >= symCount) continue;

        uintptr_t symAddr = 0;
        if (__builtin_add_overflow(reinterpret_cast<uintptr_t>(symTab),
                                   static_cast<size_t>(symIdx) * sizeof(Elf_Sym), &symAddr)) {
            continue;
        }
        if (!isRangeInReadableLoad(info, symAddr, sizeof(Elf_Sym))) continue;

        uint32_t nameOff = symTab[symIdx].st_name;
        if (static_cast<size_t>(nameOff) >= strSz) continue;

        const char* symName = strTab + nameOff;
        size_t rem = strSz - static_cast<size_t>(nameOff);

        for (size_t e = 0; e < entryCount; ++e) {
            const char* target = entries[e].symbolName;
            size_t tlen = std::strlen(target);
            if (tlen >= rem || std::memcmp(symName, target, tlen + 1) != 0) continue;

            uintptr_t slotAddr = 0;
            if (__builtin_add_overflow(loadBias, static_cast<uintptr_t>(rels[i].r_offset), &slotAddr)) {
                continue;
            }
            if (replaceSlot(info, reinterpret_cast<void**>(slotAddr),
                            entries[e].newFunc, entries[e].origOut)) {
                entries[e].patchedCount += 1;
                ++patched;
            }
        }
    }
    return patched;
}

int patchDynamicObject(const dl_phdr_info* info, HookEntry* entries, size_t entryCount) {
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
            uintptr_t dynAddr = 0;
            if (!__builtin_add_overflow(loadBias, static_cast<uintptr_t>(ph.p_vaddr), &dynAddr) &&
                isRangeInReadableLoad(info, dynAddr, static_cast<size_t>(ph.p_memsz))) {
                dyn = reinterpret_cast<const Elf_Dyn*>(dynAddr);
                dynMemSz = static_cast<size_t>(ph.p_memsz);
            }
        }
    }
    if (!hasLoad || !dyn || dynMemSz < sizeof(Elf_Dyn)) return 0;

    uintptr_t baseFloor = 0;
    bool floorOk = !__builtin_add_overflow(loadBias, minVaddr, &baseFloor);
    auto resolveDynPtr = [loadBias, baseFloor, floorOk](uintptr_t val) -> uintptr_t {
        if (val == 0) return 0;
        if (loadBias != 0 && floorOk && val >= baseFloor) return val;
        uintptr_t out = 0;
        return __builtin_add_overflow(loadBias, val, &out) ? 0 : out;
    };

    const Elf_Sym* symTab = nullptr;
    const char* strTab = nullptr;
    size_t strSz = 0;
    size_t symEnt = 0, relEnt = 0, relaEnt = 0;
    uintptr_t dtHash = 0, dtGnuHash = 0;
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
            case DT_SYMENT:
                symEnt = static_cast<size_t>(d->d_un.d_val);
                break;
            case DT_STRTAB:
                strTab = reinterpret_cast<const char*>(resolveDynPtr(static_cast<uintptr_t>(d->d_un.d_ptr)));
                break;
            case DT_STRSZ:
                strSz = static_cast<size_t>(d->d_un.d_val);
                break;
            case DT_HASH:
                dtHash = resolveDynPtr(static_cast<uintptr_t>(d->d_un.d_ptr));
                break;
            case DT_GNU_HASH:
                dtGnuHash = resolveDynPtr(static_cast<uintptr_t>(d->d_un.d_ptr));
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
            case DT_RELENT:
                relEnt = static_cast<size_t>(d->d_un.d_val);
                break;
            case DT_RELA:
                rela = reinterpret_cast<const Elf_Rela*>(resolveDynPtr(static_cast<uintptr_t>(d->d_un.d_ptr)));
                break;
            case DT_RELASZ:
                relaSize = static_cast<size_t>(d->d_un.d_val);
                break;
            case DT_RELAENT:
                relaEnt = static_cast<size_t>(d->d_un.d_val);
                break;
            default:
                break;
        }
    }

    if (!symTab || !strTab || strSz == 0) return 0;
    if ((reinterpret_cast<uintptr_t>(symTab) & (alignof(Elf_Sym) - 1u)) != 0u) return 0;
    if (symEnt != 0 && symEnt != sizeof(Elf_Sym)) return 0;
    if (!isRangeInReadableLoad(info, reinterpret_cast<uintptr_t>(strTab), strSz)) return 0;

    if (pltRelType == 0) {
#if defined(__LP64__)
        pltRelType = DT_RELA;
#else
        pltRelType = DT_REL;
#endif
    }

    const size_t symCount = computeSymCount(info, dtHash, dtGnuHash, symTab);
    int patched = 0;

    if (jmprel && jmprelSize > 0) {
        if (pltRelType == DT_RELA && (relaEnt == 0 || relaEnt == sizeof(Elf_Rela))) {
            patched += patchRelTable(info, loadBias, static_cast<const Elf_Rela*>(jmprel),
                                     jmprelSize, symTab, symCount, strTab, strSz, entries, entryCount);
        } else if (pltRelType == DT_REL && (relEnt == 0 || relEnt == sizeof(Elf_Rel))) {
            patched += patchRelTable(info, loadBias, static_cast<const Elf_Rel*>(jmprel),
                                     jmprelSize, symTab, symCount, strTab, strSz, entries, entryCount);
        }
    }
    if (rel && relSize > 0 && (relEnt == 0 || relEnt == sizeof(Elf_Rel))) {
        patched += patchRelTable(info, loadBias, rel, relSize, symTab, symCount, strTab, strSz, entries, entryCount);
    }
    if (rela && relaSize > 0 && (relaEnt == 0 || relaEnt == sizeof(Elf_Rela))) {
        patched += patchRelTable(info, loadBias, rela, relaSize, symTab, symCount, strTab, strSz, entries, entryCount);
    }

    return patched;
}

struct IterContext {
    HookEntry* entries;
    size_t entryCount;
    const char* skipLibName;
    bool appLibsOnly;
    int totalPatched;
};

int phdrCallback(struct dl_phdr_info* info, size_t, void* data) {
    auto* ctx = static_cast<IterContext*>(data);
    if (shouldSkipLibrary(info, ctx->skipLibName, ctx->appLibsOnly)) return 0;
    ctx->totalPatched += patchDynamicObject(info, ctx->entries, ctx->entryCount);
    return 0;
}

} // namespace

int hookSymbolsAllLoaded(
    HookEntry* entries,
    size_t entryCount,
    const char* skipLibName,
    bool appLibsOnly
) {
    if (!entries || entryCount == 0) return 0;
    for (size_t i = 0; i < entryCount; ++i) entries[i].patchedCount = 0;
    IterContext ctx{entries, entryCount, skipLibName, appLibsOnly, 0};
    dl_iterate_phdr(phdrCallback, &ctx);
    return ctx.totalPatched;
}

int hookSymbolAllLoaded(
    const char* symbolName,
    void* newFunc,
    void** origOut,
    const char* skipLibName,
    bool appLibsOnly
) {
    HookEntry entry{symbolName, newFunc, origOut, 0};
    return hookSymbolsAllLoaded(&entry, 1, skipLibName, appLibsOnly);
}

} // namespace vf_plt
