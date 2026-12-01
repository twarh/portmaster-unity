/*
 * Google Play Games Services v2 (com.google.android.gms.games.*) for a handheld where the Play
 * Games app is absent and no account is signed in. This is the Java side a game talks to with
 * AndroidJavaClass/AndroidJavaObject:
 *
 *   PlayGamesSdk.initialize(activity)              no-op
 *   PlayGames.getGamesSignInClient(activity)       a client object (never null)
 *   GamesSignInClient.isAuthenticated()/signIn()   an already-completed Task<AuthenticationResult>
 *                                                  whose result answers isAuthenticated() == false
 *   Task.addOnCompleteListener/...                 the listener runs immediately, like Google's
 *                                                  Task for a task that is already complete
 *
 * Nothing here reports a player, a licence, a purchase or an entitlement: every answer is
 * "not signed in". Games that need Play Games sign-in keep running without it, as they do on a
 * phone with no Play Games account.
 */
#include "up_internal.h"
#include "fakejni.h"

#define GMS   "com/google/android/gms/games/"
#define TASKS "com/google/android/gms/tasks/"
#define ACT   "Lcom/unity3d/player/UnityPlayerActivity;"

#define M(c, n, s, f)  fj_method_define(c, n, s, 0, f, NULL)
#define SM(c, n, s, f) fj_method_define(c, n, s, 1, f, NULL)

/* ---- objects ---------------------------------------------------------------------------- */

static jobject make_task(jobject result)
{
    jobject task = fj_new_by_name(TASKS "Task", NULL, NULL);
    fj_set_obj(task, "result", "Ljava/lang/Object;", result);
    return task;
}

/* a Task<AuthenticationResult> that already completed with "not signed in" */
static jvalue auth_task(void)
{
    jobject result = fj_new_by_name(GMS "AuthenticationResult", NULL, NULL);
    return fj_l(make_task(result));
}

/* ---- handlers --------------------------------------------------------------------------- */

H(gms_sign_in_client) { return fj_l(fj_new_by_name(GMS "GamesSignInClient", NULL, NULL)); }
H(gms_void)           { return fj_v(); }
H(gms_auth_task)      { return auth_task(); }

H(gms_task_result) { return fj_get_field(self, "result", "Ljava/lang/Object;"); }
H(gms_task_true)   { return fj_z(1); }
H(gms_task_null)   { return fj_l(NULL); }
H(gms_false)       { return fj_z(JNI_FALSE); }

H(gms_on_complete)
{
    if (a[0].l) fj_call(a[0].l, "onComplete", "(L" TASKS "Task;)V", (jobject)self);
    return fj_l(self);
}
H(gms_on_complete_v)
{
    if (a[0].l) fj_call(a[0].l, "onComplete", "(L" TASKS "Task;)V", (jobject)self);
    return fj_v();
}
H(gms_on_success)
{
    jvalue r = fj_get_field(self, "result", "Ljava/lang/Object;");
    if (a[0].l) fj_call(a[0].l, "onSuccess", "(Ljava/lang/Object;)V", r.l);
    return fj_l(self);
}
H(gms_on_success_v)
{
    jvalue r = fj_get_field(self, "result", "Ljava/lang/Object;");
    if (a[0].l) fj_call(a[0].l, "onSuccess", "(Ljava/lang/Object;)V", r.l);
    return fj_v();
}
/* the task did not fail: the failure listener is stored by Google and never called */
H(gms_on_failure)
{
    (void)env; (void)a; return fj_l(self);
}
H(gms_on_failure_v)
{
    (void)env; (void)a; return fj_v();
}

/* ---- registration ----------------------------------------------------------------------- */

void up_gms_register(void)
{
    fj_class_define(GMS "PlayGames", NULL);
    fj_class_define(GMS "PlayGamesSdk", NULL);
    fj_class_define(GMS "GamesSignInClient", NULL);
    fj_class_define(GMS "AuthenticationResult", NULL);
    fj_class_define(TASKS "Task", NULL);
    /* listener interfaces: declared so FindClass/Proxy.newProxyInstance resolve them; the
       method bodies are the game's AndroidJavaProxy (dispatched by fakejni) */
    fj_class_define(TASKS "OnCompleteListener", NULL);
    fj_class_define(TASKS "OnSuccessListener", NULL);
    fj_class_define(TASKS "OnFailureListener", NULL);
    M(TASKS "OnCompleteListener", "onComplete", "(L" TASKS "Task;)V", NULL);
    M(TASKS "OnSuccessListener", "onSuccess", "(Ljava/lang/Object;)V", NULL);
    M(TASKS "OnFailureListener", "onFailure", "(Ljava/lang/Exception;)V", NULL);

    /* PlayGamesSdk.initialize(Context|Activity) */
    SM(GMS "PlayGamesSdk", "initialize", "(Landroid/content/Context;)V", gms_void);
    SM(GMS "PlayGamesSdk", "initialize", "(Landroid/app/Activity;)V", gms_void);
    SM(GMS "PlayGamesSdk", "initialize", "(" ACT ")V", gms_void);

    /* PlayGames.getGamesSignInClient(Context|Activity). The handed-in Activity is our
       UnityPlayerActivity, so that is the parameter type Unity's ReflectionHelper asks for
       (and it asks for the return type as Object when the managed variable is AndroidJavaObject). */
    SM(GMS "PlayGames", "getGamesSignInClient", "(Landroid/content/Context;)L" GMS "GamesSignInClient;", gms_sign_in_client);
    SM(GMS "PlayGames", "getGamesSignInClient", "(Landroid/app/Activity;)L" GMS "GamesSignInClient;", gms_sign_in_client);
    SM(GMS "PlayGames", "getGamesSignInClient", "(" ACT ")L" GMS "GamesSignInClient;", gms_sign_in_client);
    SM(GMS "PlayGames", "getGamesSignInClient", "(" ACT ")Ljava/lang/Object;", gms_sign_in_client);

    /* GamesSignInClient: both queries answer an already-completed, unsuccessful sign-in */
    M(GMS "GamesSignInClient", "isAuthenticated", "()L" TASKS "Task;", gms_auth_task);
    M(GMS "GamesSignInClient", "isAuthenticated", "()Ljava/lang/Object;", gms_auth_task);
    M(GMS "GamesSignInClient", "signIn", "()L" TASKS "Task;", gms_auth_task);
    M(GMS "GamesSignInClient", "signIn", "()Ljava/lang/Object;", gms_auth_task);

    /* AuthenticationResult.isAuthenticated() == false */
    M(GMS "AuthenticationResult", "isAuthenticated", "()Z", gms_false);

    /* Task: complete and successful, its result is the AuthenticationResult above */
    fj_field_define(TASKS "Task", "result", "Ljava/lang/Object;", 0, fj_l(NULL));
    M(TASKS "Task", "getResult", "()Ljava/lang/Object;", gms_task_result);
    M(TASKS "Task", "isComplete", "()Z", gms_task_true);
    M(TASKS "Task", "isSuccessful", "()Z", gms_task_true);
    M(TASKS "Task", "getException", "()Ljava/lang/Exception;", gms_task_null);
    M(TASKS "Task", "addOnCompleteListener", "(L" TASKS "OnCompleteListener;)L" TASKS "Task;", gms_on_complete);
    M(TASKS "Task", "addOnCompleteListener", "(L" TASKS "OnCompleteListener;)Ljava/lang/Object;", gms_on_complete);
    M(TASKS "Task", "addOnCompleteListener", "(L" TASKS "OnCompleteListener;)V", gms_on_complete_v);
    M(TASKS "Task", "addOnSuccessListener", "(L" TASKS "OnSuccessListener;)L" TASKS "Task;", gms_on_success);
    M(TASKS "Task", "addOnSuccessListener", "(L" TASKS "OnSuccessListener;)Ljava/lang/Object;", gms_on_success);
    M(TASKS "Task", "addOnSuccessListener", "(L" TASKS "OnSuccessListener;)V", gms_on_success_v);
    M(TASKS "Task", "addOnFailureListener", "(L" TASKS "OnFailureListener;)L" TASKS "Task;", gms_on_failure);
    M(TASKS "Task", "addOnFailureListener", "(L" TASKS "OnFailureListener;)Ljava/lang/Object;", gms_on_failure);
    M(TASKS "Task", "addOnFailureListener", "(L" TASKS "OnFailureListener;)V", gms_on_failure_v);
}
