/*
 * Support library for the camera HAL module built against Android 4.0.
 *
 * The HAL constructs objects of libutils classes in its own code: it calls the
 * system constructor for the data fields and then stores a pointer to the
 * vtable it was compiled with. Since Android 6 VectorImpl has a different
 * set of virtual functions (do_construct, do_destroy, do_copy, ...), so with
 * the HAL's vtable the system code calls the wrong functions: CameraParameters
 * objects built by the HAL lose their entries, and the HAL rejects every
 * setParameters call.
 *
 * The library is attached to the HAL through LD_SHIM_LIBS. When the HAL is
 * loaded, its references to the CameraParameters methods are pointed at the
 * wrappers below: before a call is passed to the system implementation, the
 * object gets the vtable pointer the system constructor uses, which matches
 * the functions the HAL is bound to. The HAL's own containers are not touched.
 */
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <link.h>
#include <sys/mman.h>
#include <unistd.h>

#include <string.h>

#include <cutils/log.h>
#include <utils/String8.h>

#define LOG_TAG "CameraHalShim"

namespace {

typedef android::String8 String8;

typedef void *(*camera_parameters_ctor_t)(void *);
typedef void *(*camera_parameters_dtor_t)(void *);
typedef void (*unflatten_t)(void *, const String8 &);
typedef void (*flatten_t)(void *, const void *);
typedef const char *(*get_t)(const void *, const char *);
typedef void (*set_t)(void *, const char *, const char *);
typedef void (*set_int_t)(void *, const char *, int);
typedef void (*remove_t)(void *, const char *);
typedef void (*set_size_t)(void *, int, int);
typedef const char *(*get_format_t)(const void *);

void *g_client;
uintptr_t g_vtablePointer;

void *systemSymbol(const char *name)
{
    if (!g_client)
        g_client = dlopen("libcamera_client.so", RTLD_NOW);
    return g_client ? dlsym(g_client, name) : NULL;
}

/* Указатель таблицы виртуальных функций, который системный конструктор
 * записывает в объект CameraParameters (таблица конкретного класса карты,
 * а не абстрактного SortedVectorImpl): берётся из эталонного объекта. */
bool findSystemVtablePointer()
{
    camera_parameters_ctor_t ctor =
        reinterpret_cast<camera_parameters_ctor_t>(systemSymbol("_ZN7android16CameraParametersC1Ev"));
    camera_parameters_dtor_t dtor =
        reinterpret_cast<camera_parameters_dtor_t>(systemSymbol("_ZN7android16CameraParametersD1Ev"));
    unsigned char probe[64];

    if (!ctor || !dtor)
        return false;
    memset(probe, 0, sizeof(probe));
    ctor(probe);
    g_vtablePointer = *reinterpret_cast<uintptr_t *>(probe);
    dtor(probe);
    return g_vtablePointer != 0;
}

inline void repair(const void *self)
{
    if (*reinterpret_cast<const uintptr_t *>(self) != g_vtablePointer)
        *reinterpret_cast<uintptr_t *>(const_cast<void *>(self)) = g_vtablePointer;
}

/* Обёртки с той же договорённостью о вызове, что у методов класса в HAL:
 * конструктор и деструктор на ARM возвращают this. */
void *construct(void *self)
{
    camera_parameters_ctor_t fn =
        reinterpret_cast<camera_parameters_ctor_t>(systemSymbol("_ZN7android16CameraParametersC1Ev"));
    if (fn)
        fn(self);
    else
        repair(self);
    return self;
}

void *destroy(void *self)
{
    camera_parameters_dtor_t fn =
        reinterpret_cast<camera_parameters_dtor_t>(systemSymbol("_ZN7android16CameraParametersD1Ev"));
    repair(self);
    if (fn)
        fn(self);
    return self;
}

void unflatten(void *self, const String8 &params)
{
    unflatten_t fn = reinterpret_cast<unflatten_t>(systemSymbol("_ZN7android16CameraParameters9unflattenERKNS_7String8E"));
    repair(self);
    if (fn)
        fn(self, params);
}

void flatten(void *result, const void *self)
{
    flatten_t fn = reinterpret_cast<flatten_t>(systemSymbol("_ZNK7android16CameraParameters7flattenEv"));
    repair(self);
    if (fn)
        fn(result, self);
    else
        new (result) String8();
}

const char *get(const void *self, const char *key)
{
    get_t fn = reinterpret_cast<get_t>(systemSymbol("_ZNK7android16CameraParameters3getEPKc"));
    repair(self);
    return fn ? fn(self, key) : NULL;
}

void set(void *self, const char *key, const char *value)
{
    set_t fn = reinterpret_cast<set_t>(systemSymbol("_ZN7android16CameraParameters3setEPKcS2_"));
    repair(self);
    if (fn)
        fn(self, key, value);
}

void setInt(void *self, const char *key, int value)
{
    set_int_t fn = reinterpret_cast<set_int_t>(systemSymbol("_ZN7android16CameraParameters3setEPKci"));
    repair(self);
    if (fn)
        fn(self, key, value);
}

void remove(void *self, const char *key)
{
    remove_t fn = reinterpret_cast<remove_t>(systemSymbol("_ZN7android16CameraParameters6removeEPKc"));
    repair(self);
    if (fn)
        fn(self, key);
}

void setPictureSize(void *self, int width, int height)
{
    set_size_t fn = reinterpret_cast<set_size_t>(systemSymbol("_ZN7android16CameraParameters14setPictureSizeEii"));
    repair(self);
    if (fn)
        fn(self, width, height);
}

void setPreviewSize(void *self, int width, int height)
{
    set_size_t fn = reinterpret_cast<set_size_t>(systemSymbol("_ZN7android16CameraParameters14setPreviewSizeEii"));
    repair(self);
    if (fn)
        fn(self, width, height);
}

const char *getPictureFormat(const void *self)
{
    get_format_t fn = reinterpret_cast<get_format_t>(systemSymbol("_ZNK7android16CameraParameters16getPictureFormatEv"));
    repair(self);
    return fn ? fn(self) : NULL;
}

struct SymbolRedirect
{
    const char *name;
    const void *implementation;
};

/* Методы, которые HAL импортирует из libcamera_client. */
const SymbolRedirect kRedirects[] = {
    { "_ZN7android16CameraParametersC1Ev", reinterpret_cast<const void *>(&construct) },
    { "_ZN7android16CameraParametersD1Ev", reinterpret_cast<const void *>(&destroy) },
    { "_ZN7android16CameraParameters9unflattenERKNS_7String8E", reinterpret_cast<const void *>(&unflatten) },
    { "_ZNK7android16CameraParameters7flattenEv", reinterpret_cast<const void *>(&flatten) },
    { "_ZNK7android16CameraParameters3getEPKc", reinterpret_cast<const void *>(&get) },
    { "_ZN7android16CameraParameters3setEPKcS2_", reinterpret_cast<const void *>(&set) },
    { "_ZN7android16CameraParameters3setEPKci", reinterpret_cast<const void *>(&setInt) },
    { "_ZN7android16CameraParameters6removeEPKc", reinterpret_cast<const void *>(&remove) },
    { "_ZN7android16CameraParameters14setPictureSizeEii", reinterpret_cast<const void *>(&setPictureSize) },
    { "_ZN7android16CameraParameters14setPreviewSizeEii", reinterpret_cast<const void *>(&setPreviewSize) },
    { "_ZNK7android16CameraParameters16getPictureFormatEv", reinterpret_cast<const void *>(&getPictureFormat) },
};

const SymbolRedirect *findRedirect(const char *name)
{
    for (size_t i = 0; i < sizeof(kRedirects) / sizeof(kRedirects[0]); i++)
        if (strcmp(name, kRedirects[i].name) == 0)
            return &kRedirects[i];
    return NULL;
}

void writeSlot(uintptr_t slot, const void *value, long pageSize)
{
    uintptr_t page = slot & ~(uintptr_t)(pageSize - 1);

    /* Таблица может быть защищена от записи (RELRO). */
    if (mprotect(reinterpret_cast<void *>(page), pageSize, PROT_READ | PROT_WRITE) != 0) {
        ALOGE("mprotect of %p failed: %s", (void *)page, strerror(errno));
        return;
    }
    *reinterpret_cast<const void **>(slot) = value;
}

unsigned redirectRelocations(uintptr_t base, const Elf32_Rel *rels, size_t size,
                             const Elf32_Sym *symtab, const char *strtab, long pageSize)
{
    unsigned done = 0;

    for (size_t i = 0; i < size / sizeof(Elf32_Rel); i++) {
        const Elf32_Rel *r = &rels[i];
        unsigned type = ELF32_R_TYPE(r->r_info);
        const SymbolRedirect *redirect;

        if (type != R_ARM_JUMP_SLOT && type != R_ARM_GLOB_DAT)
            continue;
        redirect = findRedirect(strtab + symtab[ELF32_R_SYM(r->r_info)].st_name);
        if (!redirect)
            continue;
        writeSlot(base + r->r_offset, redirect->implementation, pageSize);
        done++;
    }
    return done;
}

struct ModuleFinder {
    const char *name;
    uintptr_t base;
    const Elf32_Phdr *phdr;
    size_t phnum;
    bool found;
};

int findModule(struct dl_phdr_info *info, size_t size, void *data)
{
    ModuleFinder *finder = static_cast<ModuleFinder *>(data);
    const char *name = info->dlpi_name;
    size_t nameLength = strlen(name);
    size_t wantedLength = strlen(finder->name);

    if (nameLength < wantedLength || strcmp(name + nameLength - wantedLength, finder->name) != 0)
        return 0;
    finder->base = info->dlpi_addr;
    finder->phdr = info->dlpi_phdr;
    finder->phnum = info->dlpi_phnum;
    finder->found = true;
    return 1;
}

unsigned redirectModule(const ModuleFinder &finder)
{
    const Elf32_Dyn *dyn = NULL;
    const Elf32_Sym *symtab = NULL;
    const char *strtab = NULL;
    const Elf32_Rel *pltRel = NULL;
    const Elf32_Rel *rel = NULL;
    size_t pltRelSize = 0;
    size_t relSize = 0;
    long pageSize = sysconf(_SC_PAGESIZE);

    for (size_t i = 0; i < finder.phnum; i++) {
        if (finder.phdr[i].p_type == PT_DYNAMIC) {
            dyn = reinterpret_cast<const Elf32_Dyn *>(finder.base + finder.phdr[i].p_vaddr);
            break;
        }
    }
    if (!dyn)
        return 0;

    /* Адреса в d_un.d_ptr к этому моменту либо уже включают базу загрузки, либо
     * остались относительными: относительные меньше базы. */
    for (; dyn->d_tag != DT_NULL; dyn++) {
        uintptr_t value = dyn->d_un.d_ptr;
        uintptr_t address = value >= finder.base ? value : finder.base + value;

        switch (dyn->d_tag) {
            case DT_SYMTAB: symtab = reinterpret_cast<const Elf32_Sym *>(address); break;
            case DT_STRTAB: strtab = reinterpret_cast<const char *>(address); break;
            case DT_JMPREL: pltRel = reinterpret_cast<const Elf32_Rel *>(address); break;
            case DT_PLTRELSZ: pltRelSize = dyn->d_un.d_val; break;
            case DT_REL: rel = reinterpret_cast<const Elf32_Rel *>(address); break;
            case DT_RELSZ: relSize = dyn->d_un.d_val; break;
            default: break;
        }
    }
    if (!symtab || !strtab)
        return 0;

    unsigned done = 0;
    if (pltRel)
        done += redirectRelocations(finder.base, pltRel, pltRelSize, symtab, strtab, pageSize);
    if (rel)
        done += redirectRelocations(finder.base, rel, relSize, symtab, strtab, pageSize);
    return done;
}

}  // namespace

__attribute__((constructor)) static void cameraHalShimInit()
{
    ModuleFinder finder = { "camera.vendor.tegra.so", 0, NULL, 0, false };
    unsigned done = 0;

    if (!findSystemVtablePointer()) {
        ALOGE("SortedVectorImpl vtable is not found in libutils");
        return;
    }
    dl_iterate_phdr(findModule, &finder);
    if (!finder.found) {
        ALOGE("camera HAL module is not loaded yet, nothing to redirect");
        return;
    }
    done = redirectModule(finder);
    ALOGD("redirected %u of %zu CameraParameters entries of the camera HAL",
          done, sizeof(kRedirects) / sizeof(kRedirects[0]));
}
