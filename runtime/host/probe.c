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
} P;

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
        !S(method, "il2cpp_class_get_method_from_name") || !S(invoke, "il2cpp_runtime_invoke")) {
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

static void *call0(void *klass, void *obj, const char *name, int *threw)
{
    void *m, *exc = NULL, *r;
    *threw = 0;
    m = P.method(klass, name, 0);
    if (!m) return NULL;
    r = P.invoke(m, obj, NULL, &exc);
    if (exc) { *threw = 1; return NULL; }
    return r;
}

static void probe_run(void)
{
    void *domain, *asmbl, *img, *klass;
    const char *cls = getenv("UA_PROBE_CLASS");
    char ns[128], cn[96], *dot;
    void *mgr;
    int threw = 0;
    long busy, jtype;
    void *job;

    if (!presolve()) return;
    domain = P.domain_get();
    if (!domain) return;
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

    mgr = call0(klass, NULL, "get_sSingleton", &threw);
    if (!mgr || threw) { fprintf(stderr, "[probe] no singleton\n"); return; }
    busy = pnum(call0(klass, mgr, "CheckIsBusy", &threw), 1);
    jtype = pnum(call0(klass, mgr, "GetExecutingJobType", &threw), 0);
    job = call0(klass, mgr, "GetExecutingJob", &threw);
    fprintf(stderr, "[probe] busy=%s executing_type=%ld executing_job=%p\n",
            busy == LONG_MIN ? "?" : (busy ? "yes" : "no"), jtype, job);
    if (job && !threw) {
        void *jklass = *(void **)job;                // Object klass pointer
        char text[300];
        long jt = pnum(call0(jklass, job, "GetJobType", &threw), 0);
        long id = pnum(call0(jklass, job, "GetJobID", &threw), 0);
        void *dbg = call0(jklass, job, "GetDebugText", &threw);
        pstr(dbg, text, sizeof text);
        fprintf(stderr, "[probe] job type=%ld id=%ld text=\"%s\"\n", jt, id, text);
    }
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
