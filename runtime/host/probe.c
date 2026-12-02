// probe.c: ask the running IL2CPP game about its own state (a debugging aid, like methodstub.c).
//
//   UA_PROBE_JOB=<s>  at <s> seconds after the first frame, and every 10 s after that, UnityMain reads
//                     Zyklus.Managers.JobManager::get_sSingleton(), then calls on it CheckIsBusy(),
//                     GetExecutingJobType(), GetExecutingJob() and, when a job is executing, the job's
//                     GetJobType(), GetJobID() and GetDebugText(), and logs them ("[probe] ..."): what
//                     the game's job queue thinks it is doing, without a debugger.
//   UA_PROBE_CLASS=<Assembly|Namespace.Class>  the manager class (default Zyklus.Managers.JobManager).
// Reads only: every call is a getter; nothing is changed.
#include "probe.h"
#include "../loader/so_loader.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int p_state;             // 0 off, 1 pending, 2 ready, -1 unusable
static double p_t0, p_last, p_every = 10.0;
static int p_enabled;

static struct {
    void *(*domain_get)(void);
    void *(*assembly_open)(void *domain, const char *name);
    void *(*assembly_image)(void *assembly);
    void *(*class_from_name)(void *image, const char *ns, const char *name);
    void *(*method)(void *klass, const char *name, int argc);
    void *(*invoke)(void *method, void *obj, void **params, void **exc);
    void *(*thread_attach)(void *domain);
    void *(*thread_current)(void);
    void *(*obj_class)(void *obj);
    const char *(*class_name)(void *klass);
    void *(*fields)(void *klass, void **iter);
    const char *(*field_name)(void *field);
    size_t (*field_offset)(void *field);
    void (*field_static_get)(void *field, void *value);
    void *(*field_type)(void *field);
    char *(*type_name)(void *type);
} P;

static void *p_klass;       // resolved once: the manager class
static void *p_asm;         // Assembly-CSharp image

static double pnow(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

void probe_init(void)
{
    p_state = 1;    // read UA_PROBE_JOB on the first frame (see probe_frame): the value is logged there
}

static int presolve(void)
{
    void *h;
    if (p_state == 2) return 1;
    h = so_dlopen("libil2cpp.so", 4 /* RTLD_NOLOAD */);
    if (!h) { fprintf(stderr, "[probe] libil2cpp.so not loaded yet\n"); return 0; }
#define S(f, n) (*(void **)&P.f = so_dlsym(h, n))
    if (!S(domain_get, "il2cpp_domain_get") || !S(assembly_open, "il2cpp_domain_assembly_open") ||
        !S(assembly_image, "il2cpp_assembly_get_image") || !S(class_from_name, "il2cpp_class_from_name") ||
        !S(method, "il2cpp_class_get_method_from_name") || !S(invoke, "il2cpp_runtime_invoke") ||
        !S(thread_attach, "il2cpp_thread_attach") || !S(thread_current, "il2cpp_thread_current") ||
        !S(obj_class, "il2cpp_object_get_class") || !S(class_name, "il2cpp_class_get_name") ||
        !S(fields, "il2cpp_class_get_fields") || !S(field_name, "il2cpp_field_get_name") ||
        !S(field_offset, "il2cpp_field_get_offset") || !S(field_static_get, "il2cpp_field_static_get_value") ||
        !S(field_type, "il2cpp_field_get_type") || !S(type_name, "il2cpp_type_get_name")) {
        fprintf(stderr, "[probe] libil2cpp lacks the API it needs, off\n");
        p_state = -1;
        return 0;
    }
#undef S
    p_state = 2;
    return 1;
}

// a boxed value: Object { Il2CppClass *klass; void *monitor; } then the value
static long pnum(void *o, int is_bool)
{
    if (!o) return LONG_MIN;
    if (is_bool) return *(int8_t *)((char *)o + 0x10) & 1;
    return *(int32_t *)((char *)o + 0x10);
}

static void pstr(void *o, char *out, size_t cap)
{
    const int32_t *len;
    const uint16_t *ch;
    size_t i, n;
    if (!o) { snprintf(out, cap, "(null)"); return; }
    len = (const int32_t *)((char *)o + 0x10);
    ch = (const uint16_t *)((char *)o + 0x14);
    n = (size_t)(*len > 0 ? *len : 0);
    if (n > cap - 1) n = cap - 1;
    for (i = 0; i < n; i++) out[i] = (char)(ch[i] < 128 ? ch[i] : '?');
    out[n] = 0;
}

// call a no-argument method; exc non-NULL catches a managed exception instead of unwinding into us
static void *call0(void *klass, void *obj, const char *name, const char *what, int *bad)
{
    void *m, *exc = NULL, *r;
    if (bad) *bad = 0;
    m = P.method(klass, name, 0);
    if (!m) { if (bad) *bad = 1; return NULL; }
    r = P.invoke(m, obj, NULL, &exc);
    if (exc) { fprintf(stderr, "[probe] %s threw\n", what); if (bad) *bad = 1; return NULL; }
    return r;
}

static int p_dumped;

static void dump_fields(void *klass, const char *who, int deref_singleton)
{
    void *it = NULL, *f;
    char tbuf[120];
    int n = 0;
    while (n < 80 && (f = P.fields(klass, &it)) != NULL) {
        size_t off = P.field_offset(f);
        void *t = P.field_type(f);
        char *tn = t ? P.type_name(t) : NULL;
        snprintf(tbuf, sizeof tbuf, "%s", tn ? tn : "?");
        fprintf(stderr, "[probe] %s field %-28s off=0x%zx type=%s\n", who, P.field_name(f), off, tbuf);
        if (deref_singleton) {
            /* the value of a static field or a string/int is safe to read; see probe_run */
            unsigned char v[8] = {0};
            if (off == (size_t)-1) P.field_static_get(f, v);
            fprintf(stderr, "[probe] %s   value=%02x%02x%02x%02x%02x%02x%02x%02x\n", who,
                    v[7], v[6], v[5], v[4], v[3], v[2], v[1], v[0]);
        }
        n++;
    }
}

static void probe_run(void)
{
    void *domain, *asmbl, *img, *klass;
    const char *cls = getenv("UA_PROBE_CLASS");
    char ns[128], cn[96], *dot;

    if (p_dumped) return;
    p_dumped = 1;
    if (!presolve()) return;
    domain = P.domain_get();
    if (!domain) return;
    if (!P.thread_current()) P.thread_attach(domain);
    if (!cls || !*cls) cls = "Zyklus.Managers.JobManager";
    snprintf(ns, sizeof ns, "%s", cls);
    dot = strrchr(ns, '.');
    if (!dot) return;
    *dot = 0;
    snprintf(cn, sizeof cn, "%s", dot + 1);
    asmbl = P.assembly_open(domain, "Assembly-CSharp.dll");
    img = asmbl ? P.assembly_image(asmbl) : NULL;
    klass = img ? P.class_from_name(img, ns, cn) : NULL;
    if (!klass) { fprintf(stderr, "[probe] class %s not found\n", cls); return; }
    fprintf(stderr, "[probe] class %s fields:\n", cls);
    dump_fields(klass, "mgr", 0);
}

void probe_frame(void *user)
{
    double t;
    (void)user;
    if (p_state == 0 || p_state < 0) return;
    if (p_state == 1) {
        const char *e = getenv("UA_PROBE_JOB");
        if (!e || !*e) { p_state = 0; return; }
        p_enabled = atoi(e);
        p_state = 2;
        fprintf(stderr, "[probe] job state probe started (first at %d s)\n", p_enabled);
        if (p_enabled <= 0) { p_state = 0; return; }
    }
    t = pnow();
    if (!p_t0) p_t0 = t;
    if (t - p_t0 < (double)p_enabled) return;
    if (p_last && t - p_last < p_every) return;
    p_last = t;
    probe_run();
}
