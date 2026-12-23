/* Input methods. They only talk to a view, so there is one, see TextView.java. */
#include "shell.h"
#include "text_dex.h"

/* ---- From the view ---- */

static android_shell *shell_of(jlong app) { return (android_shell *)(intptr_t)app; }

static char *copy(JNIEnv *env, jbyteArray bytes) {
  jsize size = (*env)->GetArrayLength(env, bytes);
  char *text = calloc((size_t)size + 1u, 1u);
  if (text)
    (*env)->GetByteArrayRegion(env, bytes, 0, size, (jbyte *)text);
  return text;
}

/* Line breaks are the Enter key. */
static void type(rw_ui *ui, char *text) {
  for (char *end; text; text = end) {
    end = strchr(text, '\n');
    if (end)
      *end++ = '\0';
    if (*text)
      rw_ui_text(ui, text);
    if (end)
      rw_ui_key(ui, RW_KEY_ENTER, 0u);
  }
}

static void JNICALL on_edit(JNIEnv *env, jclass self, jlong app, jboolean replace, jint from,
                            jint to, jbyteArray text, jint anchor, jint caret,
                            jbyteArray composition, jint cursor) {
  android_shell *s = shell_of(app);
  rw_ui *ui = s->shell.ui;
  char *typed = copy(env, text), *composed = copy(env, composition);
  (void)self;
  if (typed && composed) {
    if (replace && *typed) {
      rw_ui_select(ui, from, to);
      type(ui, typed);
    } else if (replace) {
      rw_ui_select(ui, from, from);
      rw_ui_erase(ui, 0, to - from);
    }
    if (anchor != INT32_MIN)
      rw_ui_select(ui, anchor, caret);
    rw_ui_compose(ui, composed, cursor);
  }
  free(typed);
  free(composed);
  s->edited = true;
  rwi_android_update(s);
}

static void JNICALL on_key(JNIEnv *env, jclass self, jlong app, jint code, jint meta,
                           jint character) {
  (void)env;
  (void)self;
  rwi_android_key(shell_of(app), code, meta, character);
  rwi_android_update(shell_of(app));
}

static void JNICALL on_insets(JNIEnv *env, jclass self, jlong app, jint left, jint top, jint right,
                              jint bottom) {
  android_shell *s = shell_of(app);
  (void)env;
  (void)self;
  s->knows_insets = true;
  s->insets = (ARect){left, top, right, bottom};
  rwi_android_update(s);
}

/* ---- To the view ---- */

/* Loads the class from memory, which Android can do since version 8. */
static jclass load_class(JNIEnv *env, jobject activity) {
  jclass loaders = (*env)->FindClass(env, "dalvik/system/InMemoryDexClassLoader");
  jmethodID init;
  jobject code, loader;
  jvalue name;
  if (!rwi_java_ok(env) || !loaders)
    return NULL;
  init = (*env)->GetMethodID(env, loaders, "<init>",
                             "(Ljava/nio/ByteBuffer;Ljava/lang/ClassLoader;)V");
  code = (*env)->NewDirectByteBuffer(env, (void *)(uintptr_t)text_dex, sizeof(text_dex));
  if (!rwi_java_ok(env) || !init || !code)
    return NULL;
  loader = (*env)->NewObject(
      env, loaders, init, code,
      rwi_java_call(env, activity, "getClassLoader", "()Ljava/lang/ClassLoader;", NULL));
  if (!rwi_java_ok(env))
    return NULL;
  name.l = rwi_java_string(env, "razorwings.TextView");
  return rwi_java_call(env, loader, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;", &name);
}

void rwi_android_text_open(android_shell *s) {
  static const JNINativeMethod natives[] = {
      {"edit", "(JZII[BII[BI)V", (void *)on_edit},
      {"key", "(JIII)V", (void *)on_key},
      {"insets", "(JIIII)V", (void *)on_insets},
  };
  JNIEnv *env = s->activity->env;
  jclass view;
  if (s->activity->sdkVersion < 26 || (*env)->PushLocalFrame(env, 16) < 0)
    return;
  view = load_class(env, s->activity->clazz);
  if (view && (*env)->RegisterNatives(env, view, natives, 3) == 0) {
    jmethodID init = (*env)->GetMethodID(env, view, "<init>", "(Landroid/app/Activity;J)V");
    s->update_view = (*env)->GetMethodID(env, view, "update", "(II[BIIIIIZ)V");
    if (rwi_java_ok(env) && init && s->update_view) {
      jobject object = (*env)->NewObject(env, view, init, s->activity->clazz, (jlong)(intptr_t)s);
      if (rwi_java_ok(env) && object)
        s->text_view = (*env)->NewGlobalRef(env, object);
    }
  }
  rwi_java_ok(env);
  (*env)->PopLocalFrame(env, NULL);
}

void rwi_android_text_close(android_shell *s) {
  JNIEnv *env = s->activity->env;
  if (s->text_view) {
    jclass view = (*env)->GetObjectClass(env, s->text_view);
    (*env)->CallVoidMethod(env, s->text_view, (*env)->GetMethodID(env, view, "close", "()V"));
    rwi_java_ok(env);
    (*env)->DeleteLocalRef(env, view);
    (*env)->DeleteGlobalRef(env, s->text_view);
  }
  free(s->around);
}

/* The system's own way: keys only, which is enough for Latin letters. */
static void update_keyboard(android_shell *s, bool wanted) {
  if (wanted == s->keyboard && !(wanted && s->tapped))
    return;
  s->keyboard = wanted;
  if (wanted)
    ANativeActivity_showSoftInput(s->activity, ANATIVEACTIVITY_SHOW_SOFT_INPUT_IMPLICIT);
  else
    ANativeActivity_hideSoftInput(s->activity, 0);
}

void rwi_android_text_update(android_shell *s) {
  const rw_ui *ui = s->shell.ui;
  JNIEnv *env = s->activity->env;
  uint32_t session = rw_ui_text_session(ui);
  unsigned flags = rw_ui_text_flags(ui);
  rw_rect cursor = rwi_shell_caret(&s->shell);
  int caret, anchor;
  const char *around = rw_ui_get_surrounding(ui, &caret, &anchor);
  bool tapped = s->tapped && session != 0u;
  jbyteArray bytes;

  if (!s->text_view) {
    update_keyboard(s, session != 0u);
    s->tapped = false;
    return;
  }
  s->tapped = false;
  if (!tapped && !s->edited && session == s->session && flags == s->text_flags &&
      caret == s->caret && anchor == s->anchor &&
      memcmp(&cursor, &s->cursor, sizeof(cursor)) == 0 &&
      strcmp(around, s->around ? s->around : "") == 0)
    return;
  /* First, because the view may come back with changes. */
  s->edited = false;
  s->session = session;
  s->text_flags = flags;
  s->caret = caret;
  s->anchor = anchor;
  s->cursor = cursor;
  free(s->around);
  s->around = strdup(around);
  bytes = rwi_java_bytes(env, around, strlen(around));
  if (bytes)
    (*env)->CallVoidMethod(env, s->text_view, s->update_view, (jint)session, (jint)flags, bytes,
                           (jint)anchor, (jint)caret, (jint)cursor.x, (jint)cursor.y,
                           (jint)cursor.h, (jboolean)tapped);
  rwi_java_ok(env);
  (*env)->DeleteLocalRef(env, bytes);
}
