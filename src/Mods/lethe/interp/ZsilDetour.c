#include "ZsilDetour.h"
#include "zsil_hook.h"
#include "ZsilJit.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__) && defined(__aarch64__)
#include <dlfcn.h>
#include <libkern/OSCacheControl.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <mach/vm_region.h>
#include <pthread.h>
#include <sys/mman.h>
#endif

typedef struct ZsilDetourRecord {
    void *target;
    void *replacement;
    uint8_t *page;
    size_t pageSize;
    uint8_t original[ZSIL_DETOUR_MAX_OVERWRITE * 4];
    uint32_t overwriteCount;
    void *trampoline;
    void **slot;
    int applied;
    struct ZsilDetourRecord *next;
    uint8_t *stub;
    uint8_t *stubWritable;
    int patched;
    int deferred;
    void *restore;
} ZsilDetourRecord;

void **zs_hook_il2cpp_slot(const void *replacement);

static ZsilDetourRecord *gRecords;
static ZsilDetourLogFn gLogger;

#if defined(__APPLE__) && defined(__aarch64__)
static pthread_mutex_t gLock = PTHREAD_MUTEX_INITIALIZER;
#define DETOUR_LOCK() pthread_mutex_lock(&gLock)
#define DETOUR_UNLOCK() pthread_mutex_unlock(&gLock)
#else
#define DETOUR_LOCK() ((void)0)
#define DETOUR_UNLOCK() ((void)0)
#endif

static void detour_log(int level, const char *fmt, ...) {
    if (!gLogger) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    gLogger(level, buf);
}

void zsil_detour_set_logger(ZsilDetourLogFn fn) {
    gLogger = fn;
}

static ZsilDetourRecord *find_record(void *target) {
    for (ZsilDetourRecord *r = gRecords; r; r = r->next) {
        if (r->target == target) return r;
    }
    return NULL;
}

int zsil_detour_count(void) {
    int n = 0;
    for (ZsilDetourRecord *r = gRecords; r; r = r->next) n++;
    return n;
}

static uint32_t a64_word(uintptr_t address) {
    uint32_t word;
    memcpy(&word, (const void *)address, 4);
    return word;
}

static int a64_is_b(uint32_t w) { return (w & 0xFC000000u) == 0x14000000u; }
static int a64_is_bl(uint32_t w) { return (w & 0xFC000000u) == 0x94000000u; }

static int64_t a64_signed(uint64_t value, int bits) {
    uint64_t sign = 1ULL << (bits - 1);
    value &= (1ULL << bits) - 1;
    return (int64_t)(value ^ sign) - (int64_t)sign;
}

static uintptr_t a64_branch_target(uintptr_t at) {
    return at + (uintptr_t)(a64_signed(a64_word(at), 26) * 4);
}

static size_t a64_literal(uint32_t *out, size_t n, uint32_t reg, uint64_t value) {
    out[n++] = 0x58000040u | reg;
    out[n++] = 0x14000003u;
    out[n++] = (uint32_t)value;
    out[n++] = (uint32_t)(value >> 32);
    return n;
}

static size_t a64_conditional(uint32_t *out, size_t n, uint32_t retargeted, uint64_t destination) {
    out[n++] = retargeted;
    out[n++] = 0x14000006u;
    n = a64_literal(out, n, 17, destination);
    out[n++] = 0xD61F0220u;
    return n;
}

static size_t a64_relocate(const uint32_t *in, int count, uint64_t from, uint32_t *out) {
    size_t n = 0;
    for (int i = 0; i < count; i++) {
        uint32_t w = in[i];
        uint64_t pc = from + (uint64_t)i * 4;
        uint64_t destination = 0;
        int isBranch = 0;
        if (a64_is_b(w) || a64_is_bl(w)) {
            destination = pc + (uint64_t)(a64_signed(w, 26) * 4);
            isBranch = 1;
        } else if ((w & 0xFF000010u) == 0x54000000u || (w & 0x7E000000u) == 0x34000000u) {
            destination = pc + (uint64_t)(a64_signed(w >> 5, 19) * 4);
            isBranch = 1;
        } else if ((w & 0x7E000000u) == 0x36000000u) {
            destination = pc + (uint64_t)(a64_signed(w >> 5, 14) * 4);
            isBranch = 1;
        }
        if (isBranch && destination >= from && destination < from + (uint64_t)count * 4) return 0;

        if (a64_is_b(w) || a64_is_bl(w)) {
            n = a64_literal(out, n, 17, destination);
            out[n++] = a64_is_bl(w) ? 0xD63F0220u : 0xD61F0220u;
        } else if ((w & 0xFF000010u) == 0x54000000u || (w & 0x7E000000u) == 0x34000000u) {
            n = a64_conditional(out, n, (w & 0xFF00001Fu) | (2u << 5), destination);
        } else if ((w & 0x7E000000u) == 0x36000000u) {
            n = a64_conditional(out, n, (w & 0xFFF8001Fu) | (2u << 5), destination);
        } else if ((w & 0x1F000000u) == 0x10000000u) {
            int64_t imm = a64_signed((((w >> 5) & 0x7FFFFu) << 2) | ((w >> 29) & 3u), 21);
            uint64_t value = (w >> 31) ? (pc & ~0xFFFULL) + (uint64_t)(imm * 4096) : pc + (uint64_t)imm;
            if ((w & 31u) != 31u) n = a64_literal(out, n, w & 31u, value);
        } else if ((w & 0x3B000000u) == 0x18000000u) {
            static const uint32_t general[3] = { 0xB9400220u, 0xF9400220u, 0xB9800220u };
            static const uint32_t vector[3] = { 0xBD400220u, 0xFD400220u, 0x3DC00220u };
            uint32_t opc = w >> 30;
            int isVector = (w >> 26) & 1;
            if (opc == 3) {
                if (isVector) return 0;
                continue;
            }
            n = a64_literal(out, n, 17, pc + (uint64_t)(a64_signed(w >> 5, 19) * 4));
            out[n++] = (isVector ? vector[opc] : general[opc]) | (w & 31u);
        } else {
            out[n++] = w;
        }
    }
    uint64_t resume = from + (uint64_t)count * 4;
    out[n++] = 0x58000051u;
    out[n++] = 0xD61F0220u;
    out[n++] = (uint32_t)resume;
    out[n++] = (uint32_t)(resume >> 32);
    return n;
}

static int64_t a64_adrp_offset(uint32_t w) {
    return a64_signed((((w >> 5) & 0x7FFFFu) << 2) | ((w >> 29) & 3u), 21) * 4096;
}

static int a64_patched_site(uintptr_t function, uintptr_t *outCave, void ***outSlot) {
    uint32_t e0 = a64_word(function), e1 = a64_word(function + 4), e2 = a64_word(function + 8);
    if ((e0 & 0x9F00001Fu) != 0x90000010u || (e1 & 0xFFC003FFu) != 0x91000210u || e2 != 0xD61F0200u) return 0;
    uintptr_t cave = (function & ~(uintptr_t)0xFFF) + (uintptr_t)a64_adrp_offset(e0) + ((e1 >> 10) & 0xFFFu);
    uint32_t c0 = a64_word(cave), c1 = a64_word(cave + 4);
    if ((c0 & 0x9F00001Fu) != 0x90000010u || (c1 & 0xFFC003FFu) != 0xF9400210u) return 0;
    if (a64_word(cave + 8) != 0xB4000050u || a64_word(cave + 12) != 0xD61F0200u) return 0;
    uintptr_t slot = (cave & ~(uintptr_t)0xFFF) + (uintptr_t)a64_adrp_offset(c0) + (((c1 >> 10) & 0xFFFu) << 3);
    *outCave = cave;
    *outSlot = (void **)slot;
    return 1;
}

typedef struct {
    const uintptr_t *starts;
    size_t count;
} ZsilFunctions;

static size_t fn_index(const ZsilFunctions *functions, uintptr_t address) {
    size_t low = 0, high = functions->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (functions->starts[middle] <= address) low = middle + 1;
        else high = middle;
    }
    return low;
}

static size_t fn_size(const ZsilFunctions *functions, uintptr_t address) {
    size_t i = fn_index(functions, address);
    if (i == 0 || i >= functions->count || functions->starts[i - 1] != address) return 0;
    return functions->starts[i] - address;
}

static uintptr_t fn_follow(const ZsilFunctions *functions, uintptr_t address) {
    for (int hop = 0; hop < 8 && address; hop++) {
        size_t size = fn_size(functions, address);
        if (size == 0 || size > 8 || !a64_is_b(a64_word(address + size - 4))) break;
        address = a64_branch_target(address + size - 4);
    }
    return address;
}

static uintptr_t fn_first_call(const ZsilFunctions *functions, uintptr_t address) {
    size_t size = address ? fn_size(functions, address) : 0;
    for (size_t offset = 0; offset < size; offset += 4) {
        if (a64_is_bl(a64_word(address + offset))) return fn_follow(functions, a64_branch_target(address + offset));
    }
    return 0;
}

static uintptr_t fn_tail_call(const ZsilFunctions *functions, uintptr_t address) {
    size_t size = address ? fn_size(functions, address) : 0;
    uintptr_t found = 0;
    for (size_t offset = 0; offset < size; offset += 4) {
        if (!a64_is_b(a64_word(address + offset))) continue;
        uintptr_t target = a64_branch_target(address + offset);
        if (target >= address && target < address + size) continue;
        if (found && found != target) return 0;
        found = target;
    }
    return found ? fn_follow(functions, found) : 0;
}

static uintptr_t fn_call_with_stack_x1(const ZsilFunctions *functions, uintptr_t address) {
    size_t size = address ? fn_size(functions, address) : 0;
    for (size_t offset = 0; offset < size; offset += 4) {
        if (!a64_is_bl(a64_word(address + offset))) continue;
        for (size_t back = 4; back <= 12 && back <= offset; back += 4) {
            if ((a64_word(address + offset - back) & 0xFFC003FFu) == 0x910003E1u) {
                return fn_follow(functions, a64_branch_target(address + offset));
            }
        }
    }
    return 0;
}

static uintptr_t fn_packing_wrapper(const ZsilFunctions *functions, uintptr_t callee) {
    uintptr_t found = 0;
    for (size_t i = 0; callee && i + 1 < functions->count; i++) {
        uintptr_t start = functions->starts[i];
        size_t size = functions->starts[i + 1] - start;
        if (size > 64) continue;
        int pair = 0, third = 0, calls = 0;
        for (size_t offset = 0; offset < size; offset += 4) {
            uint32_t w = a64_word(start + offset);
            if ((w & 0xFFC07FFFu) == 0xA90007E0u) pair = 1;
            if ((w & 0xFFC003FFu) == 0xF90003E2u) third = 1;
            if (a64_is_bl(w) && a64_branch_target(start + offset) == callee) calls = 1;
        }
        if (pair && third && calls) {
            if (found) return 0;
            found = start;
        }
    }
    return found;
}

typedef uintptr_t (*ZsilExportLookup)(const char *name);

static uintptr_t il2cpp_locate(const ZsilFunctions *functions, ZsilExportLookup lookup, const char *name) {
    uintptr_t result = 0;
    if (strcmp(name, "Class_FromName") == 0) {
        result = fn_follow(functions, lookup("il2cpp_class_from_name"));
    } else if (strcmp(name, "Class_FromIl2CppType") == 0) {
        result = fn_follow(functions, lookup("il2cpp_class_from_il2cpp_type"));
    } else if (strcmp(name, "Class_Init") == 0) {
        result = fn_first_call(functions, fn_follow(functions, lookup("il2cpp_array_new_specific")));
    } else if (strncmp(name, "GenericMethod_GetMethod", 23) == 0) {
        uintptr_t virtualMethod = fn_follow(functions, lookup("il2cpp_object_get_virtual_method"));
        result = fn_first_call(functions, fn_tail_call(functions, virtualMethod));
        if (strcmp(name + 23, "_Arguments") == 0) result = fn_packing_wrapper(functions, result);
    } else if (strcmp(name, "MetadataCache_GetTypeInfoFromTypeDefinitionIndex") == 0) {
        uintptr_t imageClass = fn_follow(functions, lookup("il2cpp_image_get_class"));
        result = fn_tail_call(functions, fn_tail_call(functions, imageClass));
    } else if (strcmp(name, "Class_GetFieldDefaultValue") == 0) {
        uintptr_t staticGet = fn_follow(functions, lookup("il2cpp_field_static_get_value"));
        result = fn_call_with_stack_x1(functions, staticGet);
    }
    return result && fn_size(functions, result) >= ZSIL_DETOUR_MAX_OVERWRITE * 4 ? result : 0;
}

#if defined(__APPLE__) && defined(__aarch64__)

static uintptr_t il2cpp_export(const char *name) {
    return (uintptr_t)dlsym(RTLD_DEFAULT, name);
}

static int il2cpp_load_functions(ZsilFunctions *functions) {
    uintptr_t anchor = il2cpp_export("il2cpp_class_from_name");
    Dl_info info;
    if (!anchor || !dladdr((void *)anchor, &info) || !info.dli_fbase) return 0;
    const struct mach_header_64 *header = (const struct mach_header_64 *)info.dli_fbase;
    const struct segment_command_64 *text = NULL, *linkedit = NULL;
    const struct linkedit_data_command *starts = NULL;
    const uint8_t *cursor = (const uint8_t *)(header + 1);
    for (uint32_t i = 0; i < header->ncmds; i++) {
        const struct load_command *command = (const struct load_command *)cursor;
        if (command->cmd == LC_SEGMENT_64) {
            const struct segment_command_64 *segment = (const struct segment_command_64 *)cursor;
            if (strcmp(segment->segname, SEG_TEXT) == 0) text = segment;
            if (strcmp(segment->segname, SEG_LINKEDIT) == 0) linkedit = segment;
        } else if (command->cmd == LC_FUNCTION_STARTS) {
            starts = (const struct linkedit_data_command *)cursor;
        }
        cursor += command->cmdsize;
    }
    if (!text || !linkedit || !starts) return 0;
    uintptr_t slide = (uintptr_t)header - (uintptr_t)text->vmaddr;
    const uint8_t *data = (const uint8_t *)(slide + linkedit->vmaddr - linkedit->fileoff + starts->dataoff);
    uintptr_t *list = (uintptr_t *)malloc(sizeof(uintptr_t) * starts->datasize);
    if (!list) return 0;
    size_t count = 0;
    uintptr_t address = (uintptr_t)header;
    for (uint32_t i = 0; i < starts->datasize;) {
        uint64_t delta = 0;
        int shift = 0;
        uint8_t byte;
        do {
            byte = data[i++];
            delta |= (uint64_t)(byte & 0x7F) << shift;
            shift += 7;
        } while ((byte & 0x80) && i < starts->datasize);
        if (!delta) break;
        address += (uintptr_t)delta;
        list[count++] = address;
    }
    functions->starts = list;
    functions->count = count;
    return count != 0;
}

static void *il2cpp_locate_locked(const char *name) {
    static ZsilFunctions functions;
    static struct { char name[64]; void *address; } cache[16];
    static size_t cached;
    for (size_t i = 0; i < cached; i++) {
        if (strcmp(cache[i].name, name) == 0) return cache[i].address;
    }
    if (!functions.count && !il2cpp_load_functions(&functions)) return NULL;
    void *result = (void *)il2cpp_locate(&functions, il2cpp_export, name);
    if (result && cached < sizeof(cache) / sizeof(cache[0]) && strlen(name) < sizeof(cache[0].name)) {
        strcpy(cache[cached].name, name);
        cache[cached++].address = result;
    }
    return result;
}

#endif

__attribute__((visibility("default"), used)) void *zsil_il2cpp_locate(const char *name) {
#if defined(__APPLE__) && defined(__aarch64__)
    void *result = NULL;
    if (!name) return NULL;
    DETOUR_LOCK();
    result = il2cpp_locate_locked(name);
    DETOUR_UNLOCK();
    detour_log(result ? 1 : 2, "located %s at %p", name, result);
    return result;
#else
    (void)name;
    (void)il2cpp_locate;
    return NULL;
#endif
}

#if defined(__APPLE__) && defined(__aarch64__)

static uint8_t *detour_alloc_near(void *target, size_t size) {
    mach_port_t task = mach_task_self();
    uintptr_t targetAddr = (uintptr_t)target;
    size_t pageSize = (size_t)vm_page_size;
    if (pageSize == 0) pageSize = 0x4000;
    size = (size + pageSize - 1) & ~(pageSize - 1);
    const uintptr_t maxDistance = 0x07800000ULL;
    uintptr_t low = targetAddr > maxDistance ? targetAddr - maxDistance : 0x100000000ULL;
    uintptr_t high = targetAddr + maxDistance;
    low &= ~(uintptr_t)(pageSize - 1);
    uintptr_t cursor = low;
    for (int guard = 0; guard < 4096 && cursor < high; guard++) {
        vm_address_t regionAddr = (vm_address_t)cursor;
        vm_size_t regionSize = 0;
        vm_region_basic_info_data_64_t info;
        mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
        mach_port_t objectName = MACH_PORT_NULL;
        kern_return_t kr = vm_region_64(task, &regionAddr, &regionSize, VM_REGION_BASIC_INFO_64,
                                          (vm_region_info_t)&info, &count, &objectName);
        if (objectName != MACH_PORT_NULL) mach_port_deallocate(task, objectName);
        if (kr != KERN_SUCCESS || regionSize == 0) break;
        uintptr_t regionStart = (uintptr_t)regionAddr;
        uintptr_t regionEnd = regionStart + (uintptr_t)regionSize;
        if (regionStart > cursor) {
            uintptr_t gapStart = (cursor + pageSize - 1) & ~(uintptr_t)(pageSize - 1);
            uintptr_t gapEnd = regionStart & ~(uintptr_t)(pageSize - 1);
            if (gapEnd > gapStart && (gapEnd - gapStart) >= size) {
                vm_address_t addr = (vm_address_t)gapStart;
                if (vm_allocate(task, &addr, size, VM_FLAGS_FIXED) == KERN_SUCCESS) {
                    return (uint8_t *)addr;
                }
            }
        }
        if (regionEnd <= cursor) break;
        cursor = (regionEnd + pageSize - 1) & ~(uintptr_t)(pageSize - 1);
    }
    return NULL;
}

static int detour_patch_code(void *addr, const void *bytes, size_t length) {
    if (zsil_jit_can_patch()) return zsil_jit_patch_code(addr, bytes, length);
    if (zsil_jit_uses_pool()) return zsil_jit_write_code(addr, bytes, length);
    size_t pageSize = (size_t)vm_page_size;
    if (pageSize == 0) pageSize = 0x4000;
    vm_address_t page = (vm_address_t)(uintptr_t)addr & ~(vm_address_t)(pageSize - 1);
    kern_return_t kr = vm_protect(mach_task_self(), page, pageSize, FALSE, VM_PROT_READ | VM_PROT_WRITE);
    if (kr != KERN_SUCCESS) {
        if (mprotect((void *)(uintptr_t)page, pageSize, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
            detour_log(2, "could not make %p writable (kr=%d)", addr, kr);
            return 0;
        }
    }
    memcpy(addr, bytes, length);
    sys_icache_invalidate(addr, length);
    kr = vm_protect(mach_task_self(), page, pageSize, FALSE, VM_PROT_READ | VM_PROT_EXECUTE);
    if (kr != KERN_SUCCESS) {
        if (mprotect((void *)(uintptr_t)page, pageSize, PROT_READ | PROT_EXEC) != 0) {
            detour_log(2, "could not restore execute protection at %p (kr=%d)", addr, kr);
            return 0;
        }
    }
    return 1;
}

#define ZSIL_DETOUR_SLOT 256
#define ZSIL_DETOUR_STUB 192

static uint8_t *gSlotPage;
static uint8_t *gSlotWritable;
static size_t gSlotUsed = 0x4000;

static size_t detour_entry_jump(const ZsilDetourRecord *rec, uint32_t *jump) {
    uint64_t stub = (uint64_t)(uintptr_t)rec->stub;
    if (rec->overwriteCount >= ZSIL_DETOUR_MAX_OVERWRITE) {
        jump[0] = 0x58000051u;
        jump[1] = 0xD61F0220u;
        jump[2] = (uint32_t)stub;
        jump[3] = (uint32_t)(stub >> 32);
        return 16;
    }
    int64_t pages = ((int64_t)(stub & ~0xFFFULL) - (int64_t)((uint64_t)(uintptr_t)rec->target & ~0xFFFULL)) / 4096;
    if ((stub & 0xFFFULL) || pages < -(1LL << 20) || pages >= (1LL << 20)) return 0;
    uint32_t immediate = (uint32_t)pages & 0x1FFFFFu;
    jump[0] = 0x90000011u | ((immediate & 3u) << 29) | ((immediate >> 2) << 5);
    jump[1] = 0xD61F0220u;
    return 8;
}

static int detour_prepare_pool(void *target, void *replacement, void **outTrampoline) {
    uint32_t entry[ZSIL_DETOUR_MAX_OVERWRITE];
    memcpy(entry, target, sizeof(entry));
    int overwrite = ZSIL_DETOUR_MAX_OVERWRITE;
    for (int i = 0; i < ZSIL_DETOUR_MAX_OVERWRITE - 1; i++) {
        if (a64_is_b(entry[i]) || (entry[i] & 0xFFFFFC1Fu) == 0xD61F0000u || (entry[i] & 0xFFFFFC1Fu) == 0xD65F0000u) {
            overwrite = i + 1;
            break;
        }
    }
    if (overwrite < 2) {
        ZsilDetourRecord *inert = (ZsilDetourRecord *)calloc(1, sizeof(ZsilDetourRecord));
        if (!inert) return 0;
        inert->target = target;
        inert->replacement = replacement;
        inert->trampoline = target;
        inert->slot = &inert->restore;
        inert->next = gRecords;
        gRecords = inert;
        *outTrampoline = target;
        detour_log(2, "function at %p is a single instruction, leaving it unhooked", target);
        return 1;
    }
    uint32_t code[ZSIL_DETOUR_SLOT / 4];
    size_t words = a64_relocate(entry, overwrite, (uint64_t)(uintptr_t)target, code);
    if (!words || words * 4 > ZSIL_DETOUR_STUB) {
        detour_log(2, "could not relocate entry instructions at %p", target);
        return 0;
    }
    if (gSlotUsed + ZSIL_DETOUR_SLOT > 0x4000) {
        void *writable = NULL;
        uint8_t *page = (uint8_t *)zsil_jit_code_page(&writable);
        if (!page) {
            detour_log(2, "no pool page left for trampolines");
            return 0;
        }
        gSlotPage = page;
        gSlotWritable = (uint8_t *)writable;
        gSlotUsed = 0;
    }
    ZsilDetourRecord *rec = (ZsilDetourRecord *)calloc(1, sizeof(ZsilDetourRecord));
    if (!rec) return 0;
    uint8_t *trampoline = gSlotPage + gSlotUsed;
    memcpy(gSlotWritable + gSlotUsed, code, words * 4);
    sys_icache_invalidate(trampoline, words * 4);
    uint32_t stub[4] = { 0x58000051u, 0xD61F0220u, (uint32_t)(uintptr_t)trampoline, (uint32_t)((uint64_t)(uintptr_t)trampoline >> 32) };
    rec->stub = trampoline + ZSIL_DETOUR_STUB;
    rec->stubWritable = gSlotWritable + gSlotUsed + ZSIL_DETOUR_STUB;
    if (overwrite < ZSIL_DETOUR_MAX_OVERWRITE) {
        void *writable = NULL;
        rec->stub = (uint8_t *)zsil_jit_code_page(&writable);
        rec->stubWritable = (uint8_t *)writable;
        if (!rec->stub) {
            detour_log(2, "no pool page left for the short hook at %p", target);
            free(rec);
            return 0;
        }
    }
    memcpy(rec->stubWritable, stub, sizeof(stub));
    sys_icache_invalidate(rec->stub, sizeof(stub));
    gSlotUsed += ZSIL_DETOUR_SLOT;

    rec->target = target;
    rec->replacement = replacement;
    rec->overwriteCount = (uint32_t)overwrite;
    rec->trampoline = trampoline;
    memcpy(rec->original, entry, sizeof(entry));
    rec->next = gRecords;
    gRecords = rec;
    *outTrampoline = trampoline;
    detour_log(1, "prepared pool detour %p -> %p (trampoline %p)", target, replacement, (void *)trampoline);
    return 1;
}

static int detour_prepare_site(void *target, void *replacement, uintptr_t cave, void **slot, void **outTrampoline) {
    ZsilDetourRecord *rec = (ZsilDetourRecord *)calloc(1, sizeof(ZsilDetourRecord));
    if (!rec) return 0;
    rec->target = target;
    rec->replacement = replacement;
    rec->slot = slot;
    rec->trampoline = (void *)(cave + 16);
    rec->next = gRecords;
    gRecords = rec;
    *outTrampoline = rec->trampoline;
    detour_log(1, "prepared patched site %p -> %p (slot %p)", target, replacement, (void *)slot);
    return 1;
}

static int detour_prepare_own_hook(void *target, void *replacement, void **slot, void **outTrampoline) {
    ZsilDetourRecord *rec = (ZsilDetourRecord *)calloc(1, sizeof(ZsilDetourRecord));
    if (!rec) return 0;
    rec->target = target;
    rec->replacement = replacement;
    rec->slot = slot;
    rec->trampoline = target;
    rec->restore = target;
    rec->next = gRecords;
    gRecords = rec;
    *outTrampoline = target;
    detour_log(1, "prepared chained hook %p -> %p (slot %p)", target, replacement, (void *)slot);
    return 1;
}

static int detour_prepare_locked(void *target, void *replacement, void **outTrampoline) {
    uintptr_t cave = 0;
    void **slot = zs_hook_il2cpp_slot(target);
    if (slot) return detour_prepare_own_hook(target, replacement, slot, outTrampoline);
    if (a64_patched_site((uintptr_t)target, &cave, &slot)) {
        return detour_prepare_site(target, replacement, cave, slot, outTrampoline);
    }
    if (zsil_jit_uses_pool()) return detour_prepare_pool(target, replacement, outTrampoline);
    size_t pageSize = (size_t)vm_page_size;
    if (pageSize == 0) pageSize = 0x4000;
    uint8_t *page = detour_alloc_near(target, pageSize);
    if (!page) {
        detour_log(2, "no memory near %p for a detour page", target);
        return 0;
    }
    kern_return_t kr = vm_protect(mach_task_self(), (vm_address_t)(uintptr_t)page, (vm_size_t)pageSize,
                                   FALSE, VM_PROT_READ | VM_PROT_EXECUTE);
    if (kr != KERN_SUCCESS && mprotect(page, pageSize, PROT_READ | PROT_EXEC) != 0) {
        vm_deallocate(mach_task_self(), (vm_address_t)(uintptr_t)page, (vm_size_t)pageSize);
        detour_log(2, "could not make detour page executable (kr=%d)", kr);
        return 0;
    }

    uint32_t stub[4];
    uint64_t replacementAddr = (uint64_t)(uintptr_t)replacement;
    stub[0] = 0x58000050u;
    stub[1] = 0xD61F0200u;
    memcpy(&stub[2], &replacementAddr, sizeof(replacementAddr));
    memcpy(page, stub, sizeof(stub));

    int count = 0;
    if (zsil_a64_build_trampoline(page + 16, target, 1)) count = 1;
    else if (zsil_a64_build_trampoline(page + 16, target, 4)) count = 4;
    if (count == 0) {
        vm_deallocate(mach_task_self(), (vm_address_t)(uintptr_t)page, (vm_size_t)pageSize);
        detour_log(2, "could not relocate entry instructions at %p", target);
        return 0;
    }
    sys_icache_invalidate(page, pageSize);

    ZsilDetourRecord *rec = (ZsilDetourRecord *)calloc(1, sizeof(ZsilDetourRecord));
    if (!rec) {
        vm_deallocate(mach_task_self(), (vm_address_t)(uintptr_t)page, (vm_size_t)pageSize);
        return 0;
    }
    rec->target = target;
    rec->replacement = replacement;
    rec->page = page;
    rec->pageSize = pageSize;
    rec->overwriteCount = (uint32_t)count;
    rec->trampoline = page + 16;
    memcpy(rec->original, target, (size_t)count * 4);
    rec->next = gRecords;
    gRecords = rec;
    *outTrampoline = rec->trampoline;
    detour_log(1, "prepared detour %p -> %p (trampoline %p, %d insn)", target, replacement, rec->trampoline, count);
    return 1;
}

static char gManifestPath[1024];
static uintptr_t gImageBase;
static uintptr_t gImageSize;
static char gImageUuid[33];

static int detour_locate_image(void) {
    if (gImageBase) return 1;
    uint32_t count = _dyld_image_count();
    for (uint32_t i = 0; i < count; i++) {
        const char *name = _dyld_get_image_name(i);
        if (!name || !strstr(name, "/UnityFramework.framework/UnityFramework")) continue;
        const struct mach_header_64 *header = (const struct mach_header_64 *)_dyld_get_image_header(i);
        const uint8_t *cursor = (const uint8_t *)(header + 1);
        for (uint32_t c = 0; c < header->ncmds; c++) {
            const struct load_command *command = (const struct load_command *)cursor;
            if (command->cmd == LC_UUID) {
                const struct uuid_command *uuid = (const struct uuid_command *)command;
                for (int b = 0; b < 16; b++) snprintf(gImageUuid + b * 2, 3, "%02x", uuid->uuid[b]);
            } else if (command->cmd == LC_SEGMENT_64) {
                const struct segment_command_64 *segment = (const struct segment_command_64 *)command;
                if (strcmp(segment->segname, SEG_TEXT) == 0) gImageSize = (uintptr_t)segment->vmsize;
            }
            cursor += command->cmdsize;
        }
        gImageBase = (uintptr_t)header;
        return 1;
    }
    return 0;
}

static int detour_defer_locked(ZsilDetourRecord *rec) {
    uintptr_t offset = (uintptr_t)rec->target - gImageBase;
    if (!gManifestPath[0] || !gImageBase || offset >= gImageSize) return 0;
    FILE *file = fopen(gManifestPath, "a");
    if (!file) return 0;
    fprintf(file, "%llx\n", (unsigned long long)offset);
    fclose(file);
    detour_log(2, "hook at UnityFramework+0x%llx recorded, restart the game to activate it", (unsigned long long)offset);
    return 1;
}

static int detour_is_interop_site(void *target);

static int detour_apply_locked(ZsilDetourRecord *rec) {
    if (rec->stub) {
        if (!rec->patched && !zsil_jit_can_patch()) {
            if (!rec->deferred) rec->deferred = detour_defer_locked(rec);
            if (rec->deferred) return !detour_is_interop_site(rec->target);
        }
        if (!rec->patched) {
            uint32_t jump[4];
            size_t length = detour_entry_jump(rec, jump);
            if (!length || !detour_patch_code(rec->target, jump, length)) return 0;
            rec->patched = 1;
        }
        __atomic_store_n((uint64_t *)(rec->stubWritable + 8), (uint64_t)(uintptr_t)rec->replacement, __ATOMIC_RELEASE);
        rec->applied = 1;
        detour_log(1, "applied pool detour %p -> %p", rec->target, rec->replacement);
        return 1;
    }
    if (rec->applied) return 1;
    if (rec->slot) {
        __atomic_store_n(rec->slot, rec->replacement, __ATOMIC_RELEASE);
        rec->applied = 1;
        detour_log(1, "applied patched site %p -> %p", rec->target, rec->replacement);
        return 1;
    }
    int64_t delta = (int64_t)(uintptr_t)rec->page - (int64_t)(uintptr_t)rec->target;
    if (delta < -(128LL << 20) || delta >= (128LL << 20) || (delta & 3)) {
        detour_log(2, "detour page %p is out of branch range of %p", rec->page, rec->target);
        return 0;
    }
    uint32_t words[ZSIL_DETOUR_MAX_OVERWRITE];
    words[0] = 0x14000000u | ((uint32_t)(delta >> 2) & 0x03FFFFFFu);
    for (uint32_t i = 1; i < rec->overwriteCount; i++) words[i] = 0xD503201Fu;
    if (!detour_patch_code(rec->target, words, (size_t)rec->overwriteCount * 4)) return 0;
    rec->applied = 1;
    detour_log(1, "applied detour %p -> %p", rec->target, rec->replacement);
    return 1;
}

static const char *const kInteropHookSites[] = {
    "GenericMethod_GetMethod_Arguments",
    "MetadataCache_GetTypeInfoFromTypeDefinitionIndex",
    "Class_GetFieldDefaultValue",
    "Class_FromIl2CppType",
    "Class_FromName",
};

static int detour_is_interop_site(void *target) {
    for (size_t i = 0; i < sizeof(kInteropHookSites) / sizeof(kInteropHookSites[0]); i++) {
        if (il2cpp_locate_locked(kInteropHookSites[i]) == target) return 1;
    }
    return 0;
}

typedef struct {
    ZsilJitPatch *patches;
    ZsilDetourRecord **records;
    size_t count;
    size_t capacity;
} ZsilDetourBatch;

static int detour_batch_add_locked(ZsilDetourBatch *batch, void *target) {
    uintptr_t cave = 0;
    void **slot = NULL;
    void *trampoline = NULL;
    if (find_record(target) || zs_hook_il2cpp_slot(target) || a64_patched_site((uintptr_t)target, &cave, &slot)) return 0;
    if (batch->count == batch->capacity) {
        size_t capacity = batch->capacity ? batch->capacity * 2 : 512;
        ZsilJitPatch *patches = (ZsilJitPatch *)realloc(batch->patches, capacity * sizeof(*patches));
        if (!patches) return 0;
        batch->patches = patches;
        ZsilDetourRecord **records = (ZsilDetourRecord **)realloc(batch->records, capacity * sizeof(*records));
        if (!records) return 0;
        batch->records = records;
        batch->capacity = capacity;
    }
    if (!detour_prepare_pool(target, NULL, &trampoline)) return 0;
    ZsilDetourRecord *rec = find_record(target);
    if (!rec || !rec->stub) return 0;
    uint32_t jump[4];
    size_t length = detour_entry_jump(rec, jump);
    if (!length) return 0;
    ZsilJitPatch *patch = &batch->patches[batch->count];
    memset(patch, 0, sizeof(*patch));
    patch->target = (uint64_t)(uintptr_t)target;
    patch->length = (uint32_t)length;
    memcpy(patch->bytes, jump, length);
    batch->records[batch->count] = rec;
    batch->count++;
    return 1;
}

static int detour_batch_flush_locked(ZsilDetourBatch *batch) {
    int patched = 0;
    size_t next = 0;
    while (next < batch->count) {
        size_t done = zsil_jit_patch_batch(batch->patches + next, batch->count - next);
        for (size_t i = 0; i < done; i++) batch->records[next + i]->patched = 1;
        patched += (int)done;
        next += done;
        if (next < batch->count) {
            detour_log(2, "could not pre-patch %p", (void *)(uintptr_t)batch->patches[next].target);
            next++;
        }
    }
    free(batch->patches);
    free(batch->records);
    memset(batch, 0, sizeof(*batch));
    return patched;
}

int zsil_detour_prepatch(const char *manifestPath) {
    if (!manifestPath || strlen(manifestPath) >= sizeof(gManifestPath)) return 0;
    DETOUR_LOCK();
    strcpy(gManifestPath, manifestPath);
    if (!detour_locate_image()) {
        detour_log(2, "UnityFramework is not loaded, no hook sites patched");
        DETOUR_UNLOCK();
        return 0;
    }
    ZsilDetourBatch batch = { 0 };
    size_t sites = sizeof(kInteropHookSites) / sizeof(kInteropHookSites[0]);
    for (size_t i = 0; zsil_jit_can_patch() && i < sites; i++) {
        void *target = il2cpp_locate_locked(kInteropHookSites[i]);
        if (!target || !detour_batch_add_locked(&batch, target)) detour_log(2, "could not pre-patch %s", kInteropHookSites[i]);
    }
    char line[64] = { 0 };
    FILE *file = fopen(gManifestPath, "r");
    int current = file && fgets(line, sizeof(line), file) && strncmp(line, gImageUuid, 32) == 0;
    while (current && zsil_jit_can_patch() && fgets(line, sizeof(line), file)) {
        uintptr_t offset = (uintptr_t)strtoull(line, NULL, 16);
        if (!offset || offset >= gImageSize || (offset & 3)) continue;
        detour_batch_add_locked(&batch, (void *)(gImageBase + offset));
    }
    if (file) fclose(file);
    if (!current) {
        file = fopen(gManifestPath, "w");
        if (file) {
            fprintf(file, "%s\n", gImageUuid);
            fclose(file);
        }
    }
    int patched = detour_batch_flush_locked(&batch);
    detour_log(1, "pre-patched %d hook sites", patched);
    DETOUR_UNLOCK();
    return patched;
}

#else

int zsil_detour_prepatch(const char *manifestPath) {
    (void)manifestPath;
    return 0;
}

static int detour_prepare_locked(void *target, void *replacement, void **outTrampoline) {
    (void)target;
    (void)replacement;
    (void)outTrampoline;
    detour_log(2, "native detours are only supported on arm64 iOS");
    return 0;
}

static int detour_apply_locked(ZsilDetourRecord *rec) {
    (void)rec;
    return 0;
}

#endif

int zsil_detour_prepare(void *target, void *replacement, void **outTrampoline) {
    if (!target || !replacement || !outTrampoline) return 0;
    DETOUR_LOCK();
    ZsilDetourRecord *existing = find_record(target);
    if (existing) {
        existing->replacement = replacement;
        *outTrampoline = existing->trampoline;
        DETOUR_UNLOCK();
        return 1;
    }
    int ok = detour_prepare_locked(target, replacement, outTrampoline);
    DETOUR_UNLOCK();
    return ok;
}

int zsil_detour_apply(void *target) {
    if (!target) return 0;
    DETOUR_LOCK();
    ZsilDetourRecord *rec = find_record(target);
    int ok = rec ? detour_apply_locked(rec) : 0;
    DETOUR_UNLOCK();
    return ok;
}

int zsil_detour_remove(void *target) {
    if (!target) return 0;
    DETOUR_LOCK();
    ZsilDetourRecord *rec = find_record(target);
    int ok = 0;
    if (rec && rec->applied) {
#if defined(__APPLE__) && defined(__aarch64__)
        if (rec->slot) {
            __atomic_store_n(rec->slot, rec->restore, __ATOMIC_RELEASE);
            ok = 1;
        } else if (rec->stub) {
            __atomic_store_n((uint64_t *)(rec->stubWritable + 8), (uint64_t)(uintptr_t)rec->trampoline, __ATOMIC_RELEASE);
            ok = 1;
        } else {
            ok = detour_patch_code(rec->target, rec->original, (size_t)rec->overwriteCount * 4);
        }
        if (ok) {
            rec->applied = 0;
            detour_log(1, "removed detour %p", rec->target);
        }
#else
        rec->applied = 0;
        ok = 1;
#endif
    }
    DETOUR_UNLOCK();
    return ok;
}

int zsil_detour_create(void *target, void *replacement, void **outTrampoline) {
    if (!target || !replacement) return 0;
    DETOUR_LOCK();
    ZsilDetourRecord *rec = find_record(target);
    int ok = 0;
    if (rec) {
        rec->replacement = replacement;
        if (outTrampoline) *outTrampoline = rec->trampoline;
        ok = detour_apply_locked(rec);
    } else {
        void *trampoline = NULL;
        if (detour_prepare_locked(target, replacement, &trampoline)) {
            rec = find_record(target);
            ok = rec ? detour_apply_locked(rec) : 0;
            if (ok && outTrampoline) *outTrampoline = trampoline;
        }
    }
    DETOUR_UNLOCK();
    return ok;
}
