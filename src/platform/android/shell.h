/* The Android shell, shared by its parts: app.c has the activity, java.c calls into Java, and
 * text.c connects input methods. */
#ifndef RWI_ANDROID_SHELL_H
#define RWI_ANDROID_SHELL_H

#include "../shell.h"

#include <android/input.h>
#include <android/looper.h>
#include <android/native_activity.h>
#include <android/native_window.h>
#include <jni.h>

#include <stdlib.h>
#include <string.h>

typedef struct android_shell {
  rwi_shell shell;
  ANativeActivity *activity;
  ANativeWindow *window;
  AInputQueue *input;
  int timer, wake;
  bool frame_posted;      /* on_frame will be called */
  rw_mouse_button button; /* of a mouse that is down; the left one is like a finger */
  float scale;
  ARect content; /* area not covered by system bars or the keyboard... */
  ARect insets;  /* ...and how far they reach in, where the system tells */
  bool knows_insets;
  bool tapped;   /* a finger was lifted: brings back the keyboard */
  bool keyboard; /* shown, without the view below */

  /* The view for input methods, see TextView.java. NULL before Android 8. */
  jobject text_view;
  jmethodID update_view;
  bool edited; /* by the view, which has to be told what became of it */
  /* What it knows. */
  char *around;
  int anchor, caret;
  rw_rect cursor;
  uint32_t session;
  unsigned text_flags;
} android_shell;

/* ---- app.c ---- */

void rwi_android_update(android_shell *s);
/* A key was pressed; `character` is what it types, or 0. False if it means nothing to the UI. */
bool rwi_android_key(android_shell *s, int code, int meta, int character);

/* ---- java.c ---- */

/* Clears a pending exception; true if there was none. */
bool rwi_java_ok(JNIEnv *env);
/* Strings are converted by Java: the UTF-8 of JNI is different for everything beyond 16 bits. */
jstring rwi_java_string(JNIEnv *env, const char *utf8);
char *rwi_java_utf8(JNIEnv *env, jstring s); /* malloc'ed, or NULL */
jbyteArray rwi_java_bytes(JNIEnv *env, const char *data, size_t size);
/* Calls a method that returns an object; NULL if anything fails. */
jobject rwi_java_call(JNIEnv *env, jobject obj, const char *name, const char *sig,
                      const jvalue *args);
rw_clipboard rwi_android_clipboard(android_shell *s);
/* Character for a key press; the NDK has no function for this. */
int rwi_android_character(android_shell *s, const AInputEvent *e);

/* ---- text.c ---- */

void rwi_android_text_open(android_shell *s);
void rwi_android_text_close(android_shell *s);
/* Tells the input method about the focused text field, and shows or hides the keyboard. */
void rwi_android_text_update(android_shell *s);

#endif /* RWI_ANDROID_SHELL_H */
