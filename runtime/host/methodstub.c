// Runtime stubs for IL2CPP methods the player a game wants cannot work without (UA_STUB_METHODS).
// A route-D port runs the game's own Android player over a fake Java layer; SDKs that need a real
// service (Firebase Crashlytics/Analytics, Epic Online Services) load, fail their JNI calls and throw
// from inside a game manager's Awake - which aborts that manager's init and leaves the boot hanging.
// A PC build of the same game has no such SDK, so the closest equivalent is to make the handful of
// calls it makes no-ops. Each target's MethodInfo->methodPointer is pointed at one C no-op (the first
// field of MethodInfo); the code itself is never written, because IL2CPP folds identical method bodies
// into one address and a patched instruction would break every method sharing it.
//   UA_STUB_METHODS="Firebase.Crashlytics|Firebase.Crashlytics.Crashlytics::SetCustomKey/2;..."
// Each entry is "Assembly|Namespace.Class::Method/argc"; with no argc the method is looked up with
// every arity from 0 to 8. Only void methods belong here: the stub returns nothing.
// Checked on UnityMain after each frame, starting 2 s in, until every entry is resolved or 90 s pass.
//
// UA_METHOD_MAP reports the same records instead of changing them: each class named is dumped once on
// UnityMain, its methods with the MethodInfo address, the code pointer and the code's offset from the
// start of libil2cpp.so - a patcher's symbol map for a build whose
// method addresses a metadata dumper cannot give.
//   UA_METHOD_MAP="Assembly-CSharp|Zyklus.Managers.Job_LoadFromDisk;Assembly-CSharp|Zyklus.Managers.JobManager"
// Each entry is "Assembly|Namespace.Class" with optional "/Nested" segments (a nested type is dumped
// only when named: walking every nested type of a class faulted in this player's runtime).
#include "methodstub.h"
#include "../loader/so_loader.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define MS_MAX   16
#define MS_GIVEUP 90.0

// UA_METHOD_MAP: "<Assembly>|<Namespace>.<Class>[/<Nested>...]" entries, ';' separated. Each class
// named is dumped once, its methods with the MethodInfo, the code pointer and the code's offset from
// the start of libil2cpp.so, and its nested types recursively: a patcher's map without a dumper.
#define MM_MAX   8
#define MM_SEGS  6
static struct {
    char asmname[96];
    char ns[96];
    char seg[MM_SEGS][80];
    int  nseg;
    int  done;
} MM[MM_MAX];
static int mm_count, mm_done;
static double mm_t0;

enum { MS_PENDING, MS_DONE, MS_GONE };

static struct {
    void *(*domain_get)(void);
    void *(*assembly_open)(void *domain, const char *name);
    void *(*assembly_image)(void *assembly);
    void *(*class_from_name)(void *image, const char *ns, const char *name);
    void *(*method)(void *klass, const char *name, int argc);
    void **(*nested)(void *klass, void **iter);   // returns Il2CppClass** entries
    void *(*methods)(void *klass, void **iter);   // returns MethodInfo*
    const char *(*cname)(void *klass);
    const char *(*cns)(void *klass);
    const char *(*mname)(void *m);
    int (*mparams)(void *m);
    void **(*assemblies)(void *domain, size_t *count);   // Il2CppAssembly**
    void *(*image_of)(void *assembly);
    const char *(*iname)(void *image);
    size_t (*class_count)(const void *image);
    void *(*class_at)(const void *image, size_t index);
} A;

static struct {
    char asmname[96];
    char ns[96];
    char cls[96];
    char name[96];
    int argc;                   // -1: any arity
    int state;
} M[MS_MAX];
static int m_count;
static int m_finished;
static int m_api;               // 0 not looked up, 1 ready, -1 unusable
static double t_start, t_last;

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

// The replacement body, shape-compatible with any void method's arguments
static void ms_noop(void) { }

// "Firebase.Crashlytics|Firebase.Crashlytics.Crashlytics::SetCustomKey/2"
static void parse_entry(char *e)
{
    char *bang = strchr(e, '|');
    char *sep = strstr(e, "::");
    char *full, *meth, *cnt, *dot;
    if (!sep || m_count >= MS_MAX) return;
    full = bang ? bang + 1 : e;
    *sep = 0;
    meth = sep + 2;
    if ((cnt = strrchr(meth, '/')) != NULL) {
        *cnt++ = 0;
        M[m_count].argc = atoi(cnt);
    } else M[m_count].argc = -1;
    if (bang) {
        *bang = 0;
        snprintf(M[m_count].asmname, sizeof M[m_count].asmname, "%s.dll", e);
    }
    dot = strrchr(full, '.');
    if (!dot) return;
    *dot = 0;
    snprintf(M[m_count].ns, sizeof M[m_count].ns, "%s", full);
    snprintf(M[m_count].cls, sizeof M[m_count].cls, "%s", dot + 1);
    snprintf(M[m_count].name, sizeof M[m_count].name, "%s", meth);
    M[m_count].state = MS_PENDING;
    m_count++;
}

void methodstub_init(void)
{
    const char *e = getenv("UA_STUB_METHODS");
    char *copy, *p;
    if (!e || !*e) return;
    t_start = now();
    copy = strdup(e);
    if (!copy) return;
    for (p = copy; p && *p && m_count < MS_MAX;) {
        char *semi = strchr(p, ';');
        if (semi) *semi = 0;
        parse_entry(p);
        p = semi ? semi + 1 : NULL;
    }
    free(copy);
    fprintf(stderr, "[stub] UA_STUB_METHODS: %d method(s) to stub\n", m_count);
}

// "Assembly-CSharp|Zyklus.Managers.Job_LoadFromDisk/<DoIt>d__13" or "Zyklus.Managers.JobManager"
static void mm_parse_entry(char *e)
{
    char *bang = strchr(e, '|');
    char *full = bang ? bang + 1 : e;
    char *dot = strrchr(full, '.');
    char *seg;
    if (mm_count >= MM_MAX || !dot) return;
    *dot = 0;
    snprintf(MM[mm_count].ns, sizeof MM[mm_count].ns, "%s", full);
    if (bang) {
        *bang = 0;
        snprintf(MM[mm_count].asmname, sizeof MM[mm_count].asmname, "%s.dll", e);
    }
    // the rest of the path is "Outer/Inner/Method-holder" segments
    seg = dot + 1;
    while (seg && *seg && MM[mm_count].nseg < MM_SEGS) {
        char *next = strchr(seg, '/');
        if (next) *next = 0;
        snprintf(MM[mm_count].seg[MM[mm_count].nseg], sizeof MM[mm_count].seg[0], "%s", seg);
        MM[mm_count].nseg++;
        seg = next ? next + 1 : NULL;
    }
    mm_count++;
}

void methodmap_init(void)
{
    const char *e = getenv("UA_METHOD_MAP");
    char *copy, *p;
    if (!e || !*e) return;
    mm_t0 = now();
    copy = strdup(e);
    if (!copy) return;
    for (p = copy; p && *p && mm_count < MM_MAX;) {
        char *semi = strchr(p, ';');
        if (semi) *semi = 0;
        mm_parse_entry(p);
        p = semi ? semi + 1 : NULL;
    }
    free(copy);
    fprintf(stderr, "[map] UA_METHOD_MAP: %d class(es) to dump\n", mm_count);
}

// file offset of <addr> in its own .so: addr - (mapping start - mapping's file offset). Taking the
// mapping start alone is wrong: the executable segment does not start at file offset 0.
static uintptr_t file_off_of(uintptr_t addr)
{
    FILE *f = fopen("/proc/self/maps", "r");
    char line[512];
    uintptr_t off = 0;
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        unsigned long s, e, fo;
        if (sscanf(line, "%lx-%lx %*s %lx", &s, &e, &fo) != 3) continue;
        if (addr >= (uintptr_t)s && addr < (uintptr_t)e) {
            off = (uintptr_t)fo + (addr - (uintptr_t)s);
            break;
        }
    }
    fclose(f);
    return off;
}

static void mm_dump_class(void *klass, uintptr_t base, int depth);

static void *mm_find_class(void *img, int i)
{
    void *klass;
    int s;
    if (!A.class_from_name) return NULL;
    klass = A.class_from_name(img, MM[i].ns, MM[i].seg[0]);
    for (s = 1; klass && s < MM[i].nseg && A.nested; s++) {
        void *it = NULL, **pp, *found = NULL;
        while ((pp = A.nested(klass, &it))) {
            const char *cn = A.cname ? A.cname(*pp) : NULL;
            if (cn && strcmp(cn, MM[i].seg[s]) == 0) { found = *pp; break; }
        }
        klass = found;
    }
    return klass;
}

static void mm_dump_class(void *klass, uintptr_t base, int depth)
{
    void *it = NULL, *m, **pp;
    const char *cn = A.cname ? A.cname(klass) : "?";
    const char *ns = A.cns ? A.cns(klass) : "";
    int n = 0;
    (void)base;
    if (depth > 3) return;
    fprintf(stderr, "[map] %*s%s%s%s\n", depth * 2, "", ns && *ns ? ns : "", ns && *ns ? "." : "", cn);
    if (A.methods) {
        while ((m = A.methods(klass, &it))) {
            void *code = *(void **)m;
            const char *mn = A.mname ? A.mname(m) : "?";
            int argc = A.mparams ? A.mparams(m) : -1;
            fprintf(stderr, "[map] %*s  %s/%d info=0x%lx code=0x%lx off=0x%lx\n", depth * 2, "", mn, argc,
                    (unsigned long)(uintptr_t)m, (unsigned long)(uintptr_t)code,
                    code ? (unsigned long)file_off_of((uintptr_t)code) : 0UL);
            n++;
        }
    }
    fprintf(stderr, "[map] %*s  (%d method(s))\n", depth * 2, "", n);
    // nested types are dumped only when a run names one ("Outer/<Nested>"): walking them all
    // faulted in this player's runtime
    (void)pp;
}


static int resolve_api(void)
{
    void *h;
    if (m_api) return m_api > 0;
    h = so_dlopen("libil2cpp.so", 4 /* RTLD_NOLOAD */);
    if (!h) return 0;                            // not an IL2CPP player yet: try again next frame
#define S(f, n) (*(void **)&A.f = so_dlsym(h, n))
    if (!S(domain_get, "il2cpp_domain_get") || !S(assembly_open, "il2cpp_domain_assembly_open") ||
        !S(assembly_image, "il2cpp_assembly_get_image") || !S(class_from_name, "il2cpp_class_from_name") ||
        !S(method, "il2cpp_class_get_method_from_name"))
    { fprintf(stderr, "[stub] libil2cpp lacks the API it needs, off\n"); m_api = -1; return 0; }
    // only the dumper (UA_METHOD_MAP) needs these; a player without them still stubs
    S(nested, "il2cpp_class_get_nested_types");
    S(methods, "il2cpp_class_get_methods");
    S(cname, "il2cpp_class_get_name");
    S(cns, "il2cpp_class_get_namespace");
    S(mname, "il2cpp_method_get_name");
    S(mparams, "il2cpp_method_get_param_count");
    S(assemblies, "il2cpp_domain_get_assemblies");
    S(image_of, "il2cpp_assembly_get_image");
    S(iname, "il2cpp_image_get_name");
    S(class_count, "il2cpp_image_get_class_count");
    S(class_at, "il2cpp_image_get_class");
#undef S
    m_api = 1;
    return 1;
}

// MethodInfo's first field is the entry point; only this method's own record changes
static int point_at_noop(void *m)
{
    void **p = (void **)m;
    long ps = sysconf(_SC_PAGESIZE);
    uintptr_t page = (uintptr_t)p & ~(uintptr_t)(ps - 1);
    if (!p[0]) return -1;
    if (mprotect((void *)page, (size_t)ps, PROT_READ | PROT_WRITE)) return -2;
    p[0] = (void *)ms_noop;
    __builtin___clear_cache((char *)p, (char *)p + sizeof *p);
    return 0;
}


// UA_METHOD_SYMS=<path>: every method of every image, "0x<offset in its .so> <Class>::<Method>/<argc>"
// lines, so an address in a disassembly (or in a backtrace) can be named. Written once, on UnityMain.
static int syms_done;
static double syms_t0;

static void syms_write(void)
{
    const char *path = getenv("UA_METHOD_SYMS");
    FILE *out;
    void *domain;
    void **asms;
    size_t count = 0, ai;
    long total = 0;
    if (!path || !*path) { syms_done = 1; return; }
    domain = A.domain_get ? A.domain_get() : NULL;
    if (!domain) return;
    asms = A.assemblies ? A.assemblies(domain, &count) : NULL;
    if (!asms) return;
    out = fopen(path, "w");
    if (!out) {
        fprintf(stderr, "[syms] cannot write %s\n", path);
        syms_done = 1;
        return;
    }
    for (ai = 0; ai < count; ai++) {
        void *img = A.image_of(asms[ai]);
        size_t ci, n;
        const char *iname;
        if (!img) continue;
        iname = A.iname ? A.iname(img) : "?";
        n = A.class_count && A.class_at ? A.class_count(img) : 0;
        for (ci = 0; ci < n; ci++) {
            void *klass = A.class_at(img, ci), *it = NULL, *m;
            const char *ns, *cn;
            if (!klass) continue;
            ns = A.cns ? A.cns(klass) : "";
            cn = A.cname ? A.cname(klass) : "?";
            while ((m = A.methods(klass, &it))) {
                void *code = *(void **)m;
                const char *mn = A.mname ? A.mname(m) : "?";
                int argc = A.mparams ? A.mparams(m) : -1;
                fprintf(out, "0x%lx %s\t%s%s%s::%s/%d\n",
                        code ? (unsigned long)file_off_of((uintptr_t)code) : 0UL, iname,
                        ns && *ns ? ns : "", ns && *ns ? "." : "", cn, mn, argc);
                total++;
            }
        }
    }
    fclose(out);
    fprintf(stderr, "[syms] wrote %ld method(s) to %s\n", total, path);
    syms_done = 1;
}

static void *try_stub(void *klass, int i)
{
    int argc = M[i].argc, lo = argc < 0 ? 0 : argc, hi = argc < 0 ? 8 : argc, n, rc;
    for (n = lo; n <= hi; n++) {
        void *m = A.method(klass, M[i].name, n);
        void *was;
        if (!m) continue;
        was = *(void **)m;
        rc = point_at_noop(m);
        if (rc) {
            fprintf(stderr, "[stub] %s.%s::%s(%d): %s\n", M[i].ns, M[i].cls, M[i].name, n,
                    rc == -1 ? "no code pointer" : "mprotect failed");
            M[i].state = MS_GONE;
            return NULL;
        }
        fprintf(stderr, "[stub] %s.%s::%s(%d) -> no-op (was %p)\n", M[i].ns, M[i].cls, M[i].name, n, was);
        M[i].argc = n;
        M[i].state = MS_DONE;
        return m;
    }
    return NULL;
}

void methodstub_frame(void *user)
{
    void *domain;
    int i, pending = 0;
    double t;
    (void)user;
    if (m_finished && (mm_done || !mm_count) && syms_done) return;
    t = now();
    if (t - t_start < 2.0 || t - t_last < 0.2) return;
    t_last = t;
    if (!resolve_api()) return;
    domain = A.domain_get();
    if (!domain) return;

    if (!syms_done && getenv("UA_METHOD_SYMS")) {
        if (!syms_t0) syms_t0 = t;
        if (t - syms_t0 > 3.0) syms_write();
    }
    if (mm_count && !mm_done) {
        int left = 0, ms;
        for (ms = 0; ms < mm_count; ms++) {
            void *asmbl, *img, *klass;
            if (MM[ms].done) continue;
            asmbl = MM[ms].asmname[0] ? A.assembly_open(domain, MM[ms].asmname) : NULL;
            img = asmbl ? A.assembly_image(asmbl) : NULL;
            klass = img ? mm_find_class(img, ms) : NULL;
            if (klass) {
                fprintf(stderr, "[map] === %s%s%s\n", MM[ms].ns, MM[ms].ns[0] ? "." : "", MM[ms].seg[0]);
                mm_dump_class(klass, 0, 0);
                MM[ms].done = 1;
            } else if (t - mm_t0 > MS_GIVEUP) {
                fprintf(stderr, "[map] %s%s%s: not found, giving up\n", MM[ms].ns, MM[ms].ns[0] ? "." : "",
                        MM[ms].seg[0]);
                MM[ms].done = 1;
            } else left++;
        }
        if (!left) {
            mm_done = 1;
            fprintf(stderr, "[map] done\n");
        }
    }
    if (!m_count) return;
    for (i = 0; i < m_count; i++) {
        void *asmbl, *img, *klass = NULL;
        if (M[i].state != MS_PENDING) continue;
        asmbl = M[i].asmname[0] ? A.assembly_open(domain, M[i].asmname) : NULL;
        img = asmbl ? A.assembly_image(asmbl) : NULL;
        if (img) klass = A.class_from_name(img, M[i].ns, M[i].cls);
        if (klass) try_stub(klass, i);
        if (M[i].state == MS_PENDING) {
            pending++;
            if (t - t_start > MS_GIVEUP) {
                M[i].state = MS_GONE;
                fprintf(stderr, "[stub] %s.%s::%s: not found, giving up\n", M[i].ns, M[i].cls, M[i].name);
            }
        }
    }
    if (!pending) {
        m_finished = 1;
        fprintf(stderr, "[stub] done\n");
    }
}
