/* Calls into Java. */
#include "shell.h"

bool rwi_java_ok(JNIEnv *env) {
  if (!(*env)->ExceptionCheck(env))
    return true;
  (*env)->ExceptionClear(env);
  return false;
}

jobject rwi_java_call(JNIEnv *env, jobject obj, const char *name, const char *sig,
                      const jvalue *args) {
  jmethodID m;
  jobject result;
  if (!obj)
    return NULL;
  m = (*env)->GetMethodID(env, (*env)->GetObjectClass(env, obj), name, sig);
  if (!rwi_java_ok(env) || !m)
    return NULL;
  result = (*env)->CallObjectMethodA(env, obj, m, args);
  return rwi_java_ok(env) ? result : NULL;
}

jbyteArray rwi_java_bytes(JNIEnv *env, const char *data, size_t size) {
  jbyteArray bytes = (*env)->NewByteArray(env, (jsize)size);
  if (bytes)
    (*env)->SetByteArrayRegion(env, bytes, 0, (jsize)size, (const jbyte *)data);
  return rwi_java_ok(env) ? bytes : NULL;
}

jstring rwi_java_string(JNIEnv *env, const char *utf8) {
  jclass string = (*env)->FindClass(env, "java/lang/String");
  jmethodID init = (*env)->GetMethodID(env, string, "<init>", "([BLjava/lang/String;)V");
  jbyteArray bytes = rwi_java_bytes(env, utf8, strlen(utf8));
  jobject s = bytes
                  ? (*env)->NewObject(env, string, init, bytes, (*env)->NewStringUTF(env, "UTF-8"))
                  : NULL;
  return rwi_java_ok(env) ? s : NULL;
}

char *rwi_java_utf8(JNIEnv *env, jstring s) {
  jvalue charset;
  jbyteArray bytes;
  jsize size;
  char *text;
  charset.l = (*env)->NewStringUTF(env, "UTF-8");
  bytes = rwi_java_call(env, s, "getBytes", "(Ljava/lang/String;)[B", &charset);
  if (!bytes)
    return NULL;
  size = (*env)->GetArrayLength(env, bytes);
  text = malloc((size_t)size + 1u);
  if (text) {
    (*env)->GetByteArrayRegion(env, bytes, 0, size, (jbyte *)text);
    text[size] = '\0';
  }
  return text;
}

/* ---- Clipboard ---- */

static jobject clipboard_manager(JNIEnv *env, jobject activity) {
  jvalue name;
  name.l = rwi_java_string(env, "clipboard");
  return rwi_java_call(env, activity, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;",
                       &name);
}

static bool clipboard_write(void *ctx, const char *text) {
  android_shell *s = ctx;
  JNIEnv *env = s->activity->env;
  bool ok = false;
  jobject manager;
  jclass clip_data;

  if ((*env)->PushLocalFrame(env, 16) < 0)
    return false;
  manager = clipboard_manager(env, s->activity->clazz);
  clip_data = (*env)->FindClass(env, "android/content/ClipData");
  if (rwi_java_ok(env) && manager && clip_data) {
    jmethodID create = (*env)->GetStaticMethodID(
        env, clip_data, "newPlainText",
        "(Ljava/lang/CharSequence;Ljava/lang/CharSequence;)Landroid/content/ClipData;");
    jmethodID set = (*env)->GetMethodID(env, (*env)->GetObjectClass(env, manager), "setPrimaryClip",
                                        "(Landroid/content/ClipData;)V");
    if (rwi_java_ok(env) && create && set) {
      jstring jtext = rwi_java_string(env, text);
      jobject clip = (*env)->CallStaticObjectMethod(env, clip_data, create, jtext, jtext);
      if (rwi_java_ok(env) && clip) {
        (*env)->CallVoidMethod(env, manager, set, clip);
        ok = rwi_java_ok(env);
      }
    }
  }
  (*env)->PopLocalFrame(env, NULL);
  return ok;
}

static char *clipboard_read(void *ctx) {
  android_shell *s = ctx;
  JNIEnv *env = s->activity->env;
  char *text = NULL;
  jvalue arg;
  jobject clip, item, chars;

  if ((*env)->PushLocalFrame(env, 16) < 0)
    return NULL;
  clip = rwi_java_call(env, clipboard_manager(env, s->activity->clazz), "getPrimaryClip",
                       "()Landroid/content/ClipData;", NULL);
  arg.i = 0;
  item = rwi_java_call(env, clip, "getItemAt", "(I)Landroid/content/ClipData$Item;", &arg);
  arg.l = s->activity->clazz;
  chars = rwi_java_call(env, item, "coerceToText",
                        "(Landroid/content/Context;)Ljava/lang/CharSequence;", &arg);
  chars = rwi_java_call(env, chars, "toString", "()Ljava/lang/String;", NULL);
  text = rwi_java_utf8(env, chars);
  (*env)->PopLocalFrame(env, NULL);
  return text;
}

rw_clipboard rwi_android_clipboard(android_shell *s) {
  return (rw_clipboard){s, clipboard_write, clipboard_read};
}

/* ---- Keyboard ---- */

int rwi_android_character(android_shell *s, const AInputEvent *e) {
  JNIEnv *env = s->activity->env;
  jclass key_event;
  int result = 0;
  if ((*env)->PushLocalFrame(env, 8) < 0)
    return 0;
  key_event = (*env)->FindClass(env, "android/view/KeyEvent");
  if (rwi_java_ok(env) && key_event) {
    jmethodID init = (*env)->GetMethodID(env, key_event, "<init>", "(II)V");
    jmethodID get = (*env)->GetMethodID(env, key_event, "getUnicodeChar", "(I)I");
    if (rwi_java_ok(env) && init && get) {
      jobject obj =
          (*env)->NewObject(env, key_event, init, AKeyEvent_getAction(e), AKeyEvent_getKeyCode(e));
      if (rwi_java_ok(env) && obj) {
        result = (*env)->CallIntMethod(env, obj, get, AKeyEvent_getMetaState(e));
        if (!rwi_java_ok(env))
          result = 0;
      }
    }
  }
  (*env)->PopLocalFrame(env, NULL);
  return result;
}
