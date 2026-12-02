// Runtime stubs for IL2CPP methods the player a game wants cannot work without (UA_STUB_METHODS).
// A route-D port runs the game's own Android player over a fake Java layer; SDKs that need a real
// service (Firebase Crashlytics/Analytics, Epic Online Services) load, fail their JNI calls and throw
// from inside a game manager's Awake - which aborts that manager's init and leaves the boot hanging.
// A PC build of the same game has no such SDK, so the closest equivalent is to make the handful of
// calls it makes no-ops: this module resolves them through the API libil2cpp exports and writes a
// return instruction at the method's code address (MethodInfo.methodPointer, its first field).
//   UA_STUB_METHODS="Firebase.Crashlytics|Firebase.Crashlytics.Crashlytics::SetCustomKey/2;..."
// Each entry is "Assembly|Namespace.Class::Method/argc"; the assembly part may be left out (then
// the loaded assemblies are searched). With no argc the method is looked up with every arity from
// 0 to 8. Checked on UnityMain after each frame until every entry is resolved or 90 s pass.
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

enum { MS_PENDING, MS_DONE, MS_GONE };

static struct {
    char asmname[96];
    char ns[96];
    char cls[96];
    char name[96];
    int argc;                   // -1: any arity
    int state;
} M[MS_MAX];
static int m_count;
static int m_logged;
static struct {
    int ready, tried;
} S;
static double t_start, t_last;

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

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

static int patch_return(void *code)
{
#if defined(__aarch64__)
    const uint32_t insn = 0xD65F03C0u;          /* ret */
#else
    const uint32_t insn = 0xE1A0F00Eu;          /* mov pc, lr */
#endif
    long ps = sysconf(_SC_PAGESIZE);
    uintptr_t page = (uintptr_t)code & ~(uintptr_t)(ps - 1);
    if (mprotect((void *)page, (size_t)ps, PROT_READ | PROT_WRITE | PROT_EXEC)) return -1;
    memcpy(code, &insn, sizeof insn);
    __builtin___clear_cache((char *)code, (char *)code + sizeof insn);
    return 0;
}

static struct {
    void *(*domain_get)(void);
    const void **(*assemblies)(void *domain, size_t *count);
    void *(*assembly_image)(void *assembly);
    void *(*assembly_open)(void *domain, const char *name);
    void *(*class_from_name)(void *image, const char *ns, const char *name);
    void *(*method)(void *klass, const char *name, int argc);
} A;

static int resolve_api(void)
{
    void *h = so_dlopen("libil2cpp.so", 4 /* RTLD_NOLOAD */);
    if (!h) return 0;                            // not an IL2CPP player (yet)
#define S(f, n) (*(void **)&A.f = so_dlsym(h, n))
    if (!S(domain_get, "il2cpp_domain_get") || !S(assemblies, "il2cpp_domain_get_assemblies") ||
        !S(assembly_image, "il2cpp_assembly_get_image") || !S(assembly_open, "il2cpp_domain_assembly_open") ||
        !S(class_from_name, "il2cpp_class_from_name") || !S(method, "il2cpp_class_get_method_from_name"))
    { fprintf(stderr, "[stub] libil2cpp lacks the API it needs, off\n"); S.tried = 1; return 0; }
#undef S
    S.ready = 1;
    return 1;
}

static void *try_patch(void *klass, int i)
{
    int argc = M[i].argc, lo = argc < 0 ? 0 : argc, hi = argc < 0 ? 8 : argc, n;
    for (n = lo; n <= hi; n++) {
        void *m = A.method(klass, M[i].name, n);
        void *code;
        if (!m) continue;
        code = *(void **)m;                      // MethodInfo.methodPointer is its first field
        if (!code) { fprintf(stderr, "[stub] %s.%s::%s: no code pointer\n", M[i].ns, M[i].cls, M[i].name); return NULL; }
        if (patch_return(code)) { fprintf(stderr, "[stub] %s.%s::%s: mprotect failed\n", M[i].ns, M[i].cls, M[i].name); return NULL; }
        fprintf(stderr, "[stub] %s.%s::%s(%d) -> return, code %p\n", M[i].ns, M[i].cls, M[i].name, n, code);
        M[i].argc = n;
        M[i].state = MS_DONE;
        return m;
    }
    return NULL;
}

void methodstub_frame(void *user)
{
    void *domain;
    size_t count = 0, a;
    const void **asms;
    int i, pending = 0;
    double t;
    (void)user;
    if (!m_count || S.tried) return;
    t = now();
    if (t - t_last < 0.1) return;
    t_last = t;
    if (!S.ready && !resolve_api()) return;
    domain = A.domain_get();
    if (!domain) return;
    asms = A.assemblies(domain, &count);
    for (i = 0; i < m_count; i++) {
        void *klass = NULL, *img = NULL;
        if (M[i].state != MS_PENDING) continue;
        if (M[i].asmname[0] && (img = A.assembly_open(domain, M[i].asmname))) klass = A.class_from_name(img, M[i].ns, M[i].cls);
        for (a = 0; !klass && a < count; a++) {
            img = A.assembly_image((void *)asms[a]);
            if (img) klass = A.class_from_name(img, M[i].ns, M[i].cls);
        }
        if (klass) try_patch(klass, i);
        if (M[i].state == MS_PENDING) {
            pending++;
            if (t - t_start > MS_GIVEUP) {
                M[i].state = MS_GONE;
                fprintf(stderr, "[stub] %s.%s::%s: not found, giving up\n", M[i].ns, M[i].cls, M[i].name);
            }
        }
    }
    if (!pending) {
        S.tried = 1;
        if (!m_logged) fprintf(stderr, "[stub] done\n");
        m_logged = 1;
    }
}
