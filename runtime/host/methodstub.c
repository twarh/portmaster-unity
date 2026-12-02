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
// start of libil2cpp.so, and its nested types recursively - a patcher's symbol map for a build whose
// method addresses a metadata dumper cannot give.
//   UA_METHOD_MAP="Assembly-CSharp|Zyklus.Managers.Job_LoadFromDisk;Assembly-CSharp|Zyklus.Managers.JobManager"
// Each entry is "Assembly|Namespace.Class" with optional "/Nested" segments; the assembly may be left
// out (the class is then looked up in every loaded assembly the API hands back).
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

// load base of libil2cpp.so: the code pointers below are offsets from it
static uintptr_t il2cpp_base(void)
{
    FILE *f = fopen("/proc/self/maps", "r");
    char line[512];
    uintptr_t best = 0;
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        unsigned long s, e;
        char perms[8], path[256];
        int n;
        path[0] = 0;
        n = sscanf(line, "%lx-%lx %7s %*s %*s %*s %255s", &s, &e, perms, path);
        if (n < 2 || !strstr(path, "libil2cpp.so")) continue;
        if (!best || (uintptr_t)s < best) best = (uintptr_t)s;
    }
    fclose(f);
    return best;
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
    if (depth > 3) return;
    fprintf(stderr, "[map] %*s%s%s%s\n", depth * 2, "", ns && *ns ? ns : "", ns && *ns ? "." : "", cn);
    if (A.methods) {
        while ((m = A.methods(klass, &it))) {
            void *code = *(void **)m;
            const char *mn = A.mname ? A.mname(m) : "?";
            int argc = A.mparams ? A.mparams(m) : -1;
            fprintf(stderr, "[map] %*s  %s/%d info=0x%lx code=0x%lx off=0x%lx\n", depth * 2, "", mn, argc,
                    (unsigned long)(uintptr_t)m, (unsigned long)(uintptr_t)code,
                    base && code ? (unsigned long)((uintptr_t)code - base) : 0UL);
            n++;
        }
    }
    fprintf(stderr, "[map] %*s  (%d method(s))\n", depth * 2, "", n);
    if (A.nested) {
        void *nit = NULL;
        while ((pp = A.nested(klass, &nit))) mm_dump_class(*pp, base, depth + 1);
    }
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
    if (m_finished && (mm_done || !mm_count)) return;
    t = now();
    if (t - t_start < 2.0 || t - t_last < 0.2) return;
    t_last = t;
    if (!resolve_api()) return;
    domain = A.domain_get();
    if (!domain) return;

    if (mm_count && !mm_done) {
        uintptr_t base = 0;
        int found = 0, ms;
        for (ms = 0; ms < mm_count; ms++) {
            void *asmbl = MM[ms].asmname[0] ? A.assembly_open(domain, MM[ms].asmname) : NULL;
            void *img = asmbl ? A.assembly_image(asmbl) : NULL;
            void *klass;
            if (!img) continue;
            klass = mm_find_class(img, ms);
            if (!klass) continue;
            if (!base) base = il2cpp_base();
            fprintf(stderr, "[map] === %s%s%s\n", MM[ms].ns, MM[ms].ns[0] ? "." : "", MM[ms].seg[0]);
            mm_dump_class(klass, base, 0);
            found++;
        }
        if (found == mm_count) {
            mm_done = 1;
            fprintf(stderr, "[map] libil2cpp base 0x%lx, done\n", (unsigned long)base);
        } else if (t - mm_t0 > MS_GIVEUP) {
            mm_done = 1;
            fprintf(stderr, "[map] %d of %d class(es) found, giving up\n", found, mm_count);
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
