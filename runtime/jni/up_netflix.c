/*
 * Netflix Games Unity SDK (com.netflix.unity.api.*) for a handheld with no Netflix app and no
 * account. The game talks to the Java side with AndroidJavaClass/AndroidJavaObject; this is that
 * Java side:
 *
 *   NfUnitySdk.init(context)                       no-op
 *   NfUnitySdk.registerNetflixCallback(cb)         the proxy is kept for the event below
 *   NfUnitySdk.checkUserAuth(activity)             sends one "onUserStateChange" event whose
 *                                                  currentProfile is a local profile, so the game
 *                                                  is signed in to nobody's cloud but its own save
 *   NfUnitySdk.getCrashReporterConfig()            a config whose getters answer empty/0
 *   NfUnitySdk.getCurrentPlayer()/currentPlayer()  a player identity
 *   everything else                                no-op
 *
 * The JSON is the shape gson writes for NetflixEvent/NetflixSdkState (Moonlighter's classes.dex:
 * checkUserAuth builds NetflixEvent{"onUserStateChange", gson.toJson(virtualState)}).
 * Cloud saves and leaderboards are not emulated yet: those calls get the placeholders' defaults.
 */
#include "up_internal.h"
#include "fakejni.h"

#define NF    "com/netflix/unity/api/"
#define PLAYER "com/netflix/android/api/player/"
#define ACT   "Lcom/unity3d/player/UnityPlayerActivity;"
#define CTX   "Landroid/content/Context;"
#define OBJ   "Ljava/lang/Object;"

#define M(c, n, s, f)   fj_method_define(c, n, s, 0, f, NULL)
#define SM(c, n, s, f)  fj_method_define(c, n, s, 1, f, NULL)
#define MUS(c, n, s, f, u)  fj_method_define(c, n, s, 0, f, (void *)(u))
#define SMS(c, n, s, f, u)  fj_method_define(c, n, s, 1, f, (void *)(u))

/* a fixed local profile: the ids only have to be stable across a session */
#define PROFILE_ID "9f1c0d7a-6b2e-4b41-9d1e-1c5f9a3b7d20"
#define ACCESS_TOKEN "local-netflix-session"
/* the crash reporter ids NfUnitySdk.init builds its virtualCrashConfig from (classes2.dex) */
#define CRASH_GUID    "0391f152-d47c-4f3b-b12e-894201bf4209"
#define CRASH_PROJECT "02567df2-9131-4580-85c4-339931afc5b1"

static jobject g_nf_callback;   /* global ref: the game's NetflixPluginCallback proxy */
static jobject g_nf_player;     /* global ref: the identity getCurrentPlayer hands out */

/* ---- objects ---------------------------------------------------------------------------- */

static jobject netflix_player(void)
{
    if (!g_nf_player) {
        jobject p = fj_new_by_name(PLAYER "PlayerIdentity", NULL, NULL);
        fj_set_obj(p, "playerId", "Ljava/lang/String;", fj_string(PROFILE_ID));
        fj_set_obj(p, "handle", "Ljava/lang/String;", fj_string(PROFILE_ID));
        g_nf_player = fj_global(p);
    }
    return g_nf_player;
}

static jobject netflix_crash_config(void)
{
    jobject c = fj_new_by_name(NF "NetflixCrashConfig", NULL, NULL);
    fj_set_obj(c, "guid", "Ljava/lang/String;", fj_string(""));
    fj_set_obj(c, "projectId", "Ljava/lang/String;", fj_string(""));
    return c;
}

/* one escaped JSON string literal */
static void json_escape(const char *in, char *out, size_t cap)
{
    size_t k = 0;
    for (; *in && k + 2 < cap; in++) {
        if (*in == '"' || *in == '\\') out[k++] = '\\';
        out[k++] = *in;
    }
    out[k] = 0;
}

/* send {"eventId":...,"eventMsg":"<state>"} to the callback, as NfUnitySdk.checkUserAuth does */
static void netflix_event(const char *event_id, const char *msg)
{
    if (!g_nf_callback) return;
    char esc[1400], ev[1500];
    json_escape(msg, esc, sizeof esc);
    snprintf(ev, sizeof ev, "{\"eventId\":\"%s\",\"eventMsg\":\"%s\"}", event_id, esc);
    fj_call(g_nf_callback, "onNfEvent", "(Ljava/lang/String;)V", (jobject)fj_string(ev));
}

/* ---- handlers --------------------------------------------------------------------------- */

H(nf_void)   { (void)self; (void)a; return fj_v(); }
H(nf_string) { return fj_l(fj_string((const char *)ud)); }
H(nf_player) { return fj_l(netflix_player()); }
H(nf_crash)  { return fj_l(netflix_crash_config()); }
H(nf_zero)   { return fj_i(0); }
H(nf_empty)  { (void)self; (void)a; return fj_l(fj_string("")); }

H(nf_register)
{
    jobject cb = a[0].l;
    if (cb) {
        if (g_nf_callback) fj_release(g_nf_callback);
        g_nf_callback = fj_global(cb);
    }
    return fj_v();
}

H(nf_check_auth)
{
    /* currentProfile as gson writes NetflixProfile (locale nested), previousProfile null */
    char state[900];
    snprintf(state, sizeof state,
             "{\"currentProfile\":{\"gamerProfileId\":\"%s\",\"locale\":{\"country\":\"US\","
             "\"language\":\"en\",\"variant\":\"\"},\"loggingId\":\"%s\","
             "\"netflixAccessToken\":\"%s\",\"playerId\":\"%s\"},\"previousProfile\":null}",
             PROFILE_ID, PROFILE_ID, ACCESS_TOKEN, PROFILE_ID);
    netflix_event("onUserStateChange", state);
    return fj_v();
}

/* ---- registration ----------------------------------------------------------------------- */

void up_netflix_register(void)
{
    fj_class_define(NF "NfUnitySdk", NULL);
    fj_class_define(NF "NetflixCrashConfig", NULL);
    fj_class_define(PLAYER "PlayerIdentity", NULL);
    /* the interface the game's proxy implements; its method is dispatched by fakejni */
    fj_class_define(NF "NetflixPluginCallback", NULL);
    M(NF "NetflixPluginCallback", "onNfEvent", "(Ljava/lang/String;)V", NULL);

    /* lifecycle */
    M(NF "NfUnitySdk", "init", "(" CTX ")V", nf_void);
    M(NF "NfUnitySdk", "init", "(" ACT ")V", nf_void);
    M(NF "NfUnitySdk", "ensureApplicationContext", "()V", nf_void);
    M(NF "NfUnitySdk", "registerNetflixCallback", "(L" NF "NetflixPluginCallback;)V", nf_register);

    /* sign-in: the game asks, the answer is one onUserStateChange event */
    M(NF "NfUnitySdk", "checkUserAuth", "(" ACT ")V", nf_check_auth);
    M(NF "NfUnitySdk", "checkUserAuth", "(" CTX ")V", nf_check_auth);
    M(NF "NfUnitySdk", "checkUserAuth", "(" OBJ ")V", nf_check_auth);

    /* values the managed side reads */
    M(NF "NfUnitySdk", "getCrashReporterConfig", "()L" NF "NetflixCrashConfig;", nf_crash);
    M(NF "NfUnitySdk", "getCrashReporterConfig", "()" OBJ, nf_crash);
    M(NF "NfUnitySdk", "getCurrentPlayer", "()L" PLAYER "PlayerIdentity;", nf_player);
    M(NF "NfUnitySdk", "getCurrentPlayer", "()" OBJ, nf_player);
    M(NF "NfUnitySdk", "currentPlayer", "()L" PLAYER "PlayerIdentity;", nf_player);
    M(NF "NfUnitySdk", "currentPlayer", "()" OBJ, nf_player);
    MUS(NF "NfUnitySdk", "getUnitySdkVersion", "()Ljava/lang/String;", nf_string, "1.0");
    MUS(NF "NfUnitySdk", "getNfgSdkVersion", "()Ljava/lang/String;", nf_string, "1.0");
    M(NF "NfUnitySdk", "getTestParams", "()Ljava/lang/String;", nf_empty);

    /* the crash config's getters */
    MUS(NF "NetflixCrashConfig", "getGuid", "()Ljava/lang/String;", nf_string, CRASH_GUID);
    MUS(NF "NetflixCrashConfig", "getGuid", "()" OBJ, nf_string, CRASH_GUID);
    MUS(NF "NetflixCrashConfig", "getProjectId", "()Ljava/lang/String;", nf_string, CRASH_PROJECT);
    MUS(NF "NetflixCrashConfig", "getProjectId", "()" OBJ, nf_string, CRASH_PROJECT);
    M(NF "NetflixCrashConfig", "getAbTestCount", "()I", nf_zero);
    M(NF "NetflixCrashConfig", "getAbCellNumber", "(I)Ljava/lang/String;", nf_empty);
    M(NF "NetflixCrashConfig", "getAbCellNumber", "(I)" OBJ, nf_empty);
    M(NF "NetflixCrashConfig", "getAbTestNumber", "(I)Ljava/lang/String;", nf_empty);
    M(NF "NetflixCrashConfig", "getAbTestNumber", "(I)" OBJ, nf_empty);

    /* the identity */
    MUS(PLAYER "PlayerIdentity", "getHandle", "()Ljava/lang/String;", nf_string, PROFILE_ID);
    MUS(PLAYER "PlayerIdentity", "getHandle", "()" OBJ, nf_string, PROFILE_ID);
    MUS(PLAYER "PlayerIdentity", "handle", "()Ljava/lang/String;", nf_string, PROFILE_ID);
    MUS(PLAYER "PlayerIdentity", "getPlayerId", "()Ljava/lang/String;", nf_string, PROFILE_ID);
    MUS(PLAYER "PlayerIdentity", "getPlayerId", "()" OBJ, nf_string, PROFILE_ID);
    MUS(PLAYER "PlayerIdentity", "playerId", "()Ljava/lang/String;", nf_string, PROFILE_ID);

    /* the panels, menus, events and telemetry: nothing to show, nowhere to send */
    M(NF "NfUnitySdk", "showNetflixAccessButton", "(" ACT ")V", nf_void);
    M(NF "NfUnitySdk", "hideNetflixAccessButton", "(" ACT ")V", nf_void);
    M(NF "NfUnitySdk", "showNetflixMenu", "(" ACT "I)V", nf_void);
    M(NF "NfUnitySdk", "hideNetflixMenu", "(" ACT ")V", nf_void);
    M(NF "NfUnitySdk", "showAchievementsPanel", "()V", nf_void);
    M(NF "NfUnitySdk", "unlockAchievement", "(Ljava/lang/String;" OBJ ")V", nf_void);
    M(NF "NfUnitySdk", "getAchievements", "(" OBJ ")V", nf_void);
    M(NF "NfUnitySdk", "submitStat", "(Ljava/lang/String;J)V", nf_void);
    M(NF "NfUnitySdk", "submitStatNow", "(Ljava/lang/String;J" OBJ ")V", nf_void);
    M(NF "NfUnitySdk", "getAggregatedStat", "(Ljava/lang/String;" OBJ ")V", nf_void);
    M(NF "NfUnitySdk", "getLeaderboardInfo", "(Ljava/lang/String;" OBJ ")V", nf_void);
    M(NF "NfUnitySdk", "getTopEntries", "(Ljava/lang/String;I" OBJ ")V", nf_void);
    M(NF "NfUnitySdk", "getMoreEntries", "(Ljava/lang/String;Ljava/lang/String;II" OBJ ")V", nf_void);
    M(NF "NfUnitySdk", "getCurrentPlayerEntry", "(Ljava/lang/String;" OBJ ")V", nf_void);
    M(NF "NfUnitySdk", "getEntriesAroundCurrentPlayer", "(Ljava/lang/String;I" OBJ ")V", nf_void);
    M(NF "NfUnitySdk", "getPlayerIdentities", "([Ljava/lang/String;" OBJ ")V", nf_void);
    M(NF "NfUnitySdk", "sendCLEvent", "(Ljava/lang/String;Ljava/lang/String;)V", nf_void);
    M(NF "NfUnitySdk", "logToEventSink", "(Ljava/lang/String;Ljava/lang/String;)V", nf_void);
    M(NF "NfUnitySdk", "setLocale", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V", nf_void);
    M(NF "NfUnitySdk", "onDeeplinkReceived", "(Ljava/lang/String;Z)V", nf_void);
    M(NF "NfUnitySdk", "onMessagingEvent", "(ILjava/lang/String;)V", nf_void);
    M(NF "NfUnitySdk", "onPushToken", "(Ljava/lang/String;)V", nf_void);
    M(NF "NfUnitySdk", "logInGameEvent", "(" OBJ ")V", nf_void);
    fj_log("netflix shim: init=%d checkUserAuth=%d register=%d crashConfig=%d",
           fj_method_defined(NF "NfUnitySdk", "init", "(" ACT ")V"),
           fj_method_defined(NF "NfUnitySdk", "checkUserAuth", "(" ACT ")V"),
           fj_method_defined(NF "NfUnitySdk", "registerNetflixCallback", "(L" NF "NetflixPluginCallback;)V"),
           fj_method_defined(NF "NfUnitySdk", "getCrashReporterConfig", "()" OBJ));
}
