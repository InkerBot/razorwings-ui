package razorwings;

import android.app.Activity;
import android.content.Context;
import android.graphics.Matrix;
import android.graphics.Rect;
import android.os.Build;
import android.text.Editable;
import android.text.InputType;
import android.text.Selection;
import android.text.SpannableStringBuilder;
import android.view.KeyEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.CursorAnchorInfo;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.widget.FrameLayout;
import java.nio.charset.StandardCharsets;

/**
 * Connects input methods, which can only talk to a view. It shows nothing. The library carries this
 * class with it (text_dex.h, made by build_dex.sh) and loads it from memory, so that apps contain
 * no Java code. See text.c for the other side.
 *
 * The input method edits a copy of the text around the cursor. What it has changed is told to the
 * text field, and what the field has made of it comes back. Everything runs on the main thread.
 */
public final class TextView extends View {
  private static final int LINES = 8, SECRET = 16; /* RW_TEXT_* */
  private static final int MUCH = 900; /* bytes; a text field tells up to 1000 on each side */

  /**
   * Replaces the bytes between `from` and `to`, moves the cursor and shows the composition. All
   * positions are bytes, relative to the cursor where it is at that moment.
   */
  private static native void edit(long app, boolean replace, int from, int to, byte[] text,
      int anchor, int caret, byte[] composition, int cursor);
  private static native void key(long app, int code, int meta, int character);
  private static native void insets(long app, int left, int top, int right, int bottom);

  private final InputMethodManager manager;
  private final Activity activity;
  private long app;
  private int session, flags;
  private boolean loading, reportsCursor;
  private final Rect cursor = new Rect();

  private final Editable content = new SpannableStringBuilder(); /* with the composition */
  private String text = ""; /* what the field has, as far as we know */
  private int anchor, caret;
  private String composition = "";

  public TextView(Activity activity, long app) {
    super(activity);
    this.app = app;
    this.activity = activity;
    manager = (InputMethodManager) activity.getSystemService(Context.INPUT_METHOD_SERVICE);
    setFocusable(true);
    setFocusableInTouchMode(true);
    if (activity.getActionBar() != null)
      activity.getActionBar().hide(); /* takes space, but is not drawn */
    activity.addContentView(this, new FrameLayout.LayoutParams(1, 1));
    requestFocus();
  }

  /* ---- Called by the library ---- */

  public void close() {
    app = 0;
  }

  /** A session of 0 means that there is no text field. */
  public void update(int session, int flags, byte[] around, int anchor, int caret, int x, int y,
      int height, boolean show) {
    String before = string(around, 0, caret), after = string(around, caret, around.length);
    int other = anchor < caret ? -string(around, anchor, caret).length()
                               : string(around, caret, anchor).length();
    boolean restart = session != this.session;
    boolean opens = session != 0 && (show || this.session == 0);
    boolean closes = session == 0 && this.session != 0;

    this.session = session;
    this.flags = flags;
    cursor.set(x, y, x + 2, y + height);
    if (restart)
      composition = "";
    if (restart || !agrees(before, after, caret, around.length - caret, other))
      load(before, after, other);
    if (restart)
      manager.restartInput(this);
    if (opens) {
      requestFocus();
      manager.showSoftInput(this, 0);
    } else if (closes) {
      manager.hideSoftInputFromWindow(getWindowToken(), 0);
    }
    if (session != 0)
      report();
  }

  /* ---- The copy of the text ---- */

  /** Whether the copy still fits. It may know more of a long text than what the field tells. */
  private boolean agrees(String before, String after, int bytesBefore, int bytesAfter, int other) {
    int back = Math.min(before.length(), caret);
    int ahead = Math.min(after.length(), text.length() - caret);
    if (anchor - caret != other && Math.abs(other) < MUCH / 4)
      return false;
    if (before.length() != caret && (bytesBefore < MUCH || back < 100))
      return false;
    if (after.length() != text.length() - caret && (bytesAfter < MUCH || ahead < 100))
      return false;
    return before.regionMatches(before.length() - back, text, caret - back, back)
        && after.regionMatches(0, text, caret, ahead);
  }

  private void load(String before, String after, int other) {
    String composing = composition;
    text = before + after;
    caret = before.length();
    anchor = Math.max(0, Math.min(caret + other, text.length()));
    loading = true; /* this is not an edit */
    BaseInputConnection.removeComposingSpans(content);
    content.replace(0, content.length(), before + composing + after);
    Selection.setSelection(content, composing.isEmpty() ? anchor : caret + composing.length(),
        caret + composing.length());
    if (!composing.isEmpty())
      new Connection().setComposingRegion(caret, caret + composing.length());
    loading = false;
  }

  /** Tells the text field what the input method has changed. */
  private void sync() {
    if (loading || app == 0 || session == 0)
      return;
    int from = BaseInputConnection.getComposingSpanStart(content);
    int to = BaseInputConnection.getComposingSpanEnd(content);
    int newCaret = Selection.getSelectionEnd(content);
    int newAnchor = Selection.getSelectionStart(content);
    int inside = 0;
    String composing = "", old = text, now = content.toString();
    if (newCaret < 0 || newAnchor < 0)
      newCaret = newAnchor = now.length();
    if (from > to) {
      int swap = from;
      from = to;
      to = swap;
    }
    if (from >= 0 && from < to) {
      composing = now.substring(from, to);
      now = now.substring(0, from) + now.substring(to);
      inside = Math.max(0, Math.min(newCaret - from, to - from));
      newCaret = newAnchor = from;
    }

    boolean replace = !now.equals(old);
    int head = 0, tail = 0, end = caret;
    if (replace) {
      int most = Math.min(old.length(), now.length());
      int headMost = Math.min(most, Math.min(anchor, caret));
      while (head < headMost && old.charAt(head) == now.charAt(head))
        ++head;
      if (head > 0 && Character.isHighSurrogate(old.charAt(head - 1)))
        --head;
      while (tail < most - head
          && old.charAt(old.length() - 1 - tail) == now.charAt(now.length() - 1 - tail))
        ++tail;
      if (tail > 0 && Character.isLowSurrogate(old.charAt(old.length() - tail)))
        --tail;
      end = now.length() - tail;
    }
    if (!replace && newAnchor == anchor && newCaret == caret && composing.isEmpty()
        && composition.isEmpty())
      return;

    int first = distance(old, caret, head), last = distance(old, caret, old.length() - tail);
    boolean moved = replace ? newAnchor != end || newCaret != end
                            : newAnchor != anchor || newCaret != caret;
    text = now;
    anchor = newAnchor;
    caret = newCaret;
    composition = composing;
    edit(app, replace, first, last, bytes(replace ? now.substring(head, end) : ""),
        moved ? distance(now, end, newAnchor) : Integer.MIN_VALUE, distance(now, end, newCaret),
        bytes(composing), bytes(composing.substring(0, inside)).length);
  }

  private static byte[] bytes(String s) {
    return s.getBytes(StandardCharsets.UTF_8);
  }

  private static String string(byte[] utf8, int from, int to) {
    return new String(utf8, from, to - from, StandardCharsets.UTF_8);
  }

  private static int distance(String s, int from, int to) {
    return from <= to ? bytes(s.substring(from, to)).length : -bytes(s.substring(to, from)).length;
  }

  /* ---- Towards the input method ---- */

  private void report() {
    int from = BaseInputConnection.getComposingSpanStart(content);
    int to = BaseInputConnection.getComposingSpanEnd(content);
    int start = Selection.getSelectionStart(content), end = Selection.getSelectionEnd(content);
    manager.updateSelection(this, start, end, from, to);
    if (reportsCursor) {
      CursorAnchorInfo.Builder info = new CursorAnchorInfo.Builder();
      int[] corner = new int[2];
      Matrix matrix = new Matrix();
      activity.getWindow().getDecorView().getLocationOnScreen(corner);
      matrix.setTranslate(corner[0], corner[1]);
      info.setMatrix(matrix);
      info.setSelectionRange(start, end);
      if (from >= 0 && from < to)
        info.setComposingText(from, content.subSequence(from, to));
      info.setInsertionMarkerLocation(cursor.left, cursor.top, cursor.bottom, cursor.bottom,
          CursorAnchorInfo.FLAG_HAS_VISIBLE_REGION);
      manager.updateCursorAnchorInfo(this, info.build());
    }
  }

  @Override
  public boolean onCheckIsTextEditor() {
    return session != 0;
  }

  @Override
  public InputConnection onCreateInputConnection(EditorInfo info) {
    if (session == 0)
      return null;
    info.inputType = InputType.TYPE_CLASS_TEXT;
    if ((flags & SECRET) != 0)
      info.inputType |= InputType.TYPE_TEXT_VARIATION_PASSWORD;
    if ((flags & LINES) != 0)
      info.inputType |= InputType.TYPE_TEXT_FLAG_MULTI_LINE;
    info.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_FLAG_NO_EXTRACT_UI
        | ((flags & LINES) != 0 ? EditorInfo.IME_ACTION_NONE : EditorInfo.IME_ACTION_DONE);
    info.initialSelStart = Selection.getSelectionStart(content);
    info.initialSelEnd = Selection.getSelectionEnd(content);
    if (Build.VERSION.SDK_INT >= 30)
      info.setInitialSurroundingText(content);
    return new Connection();
  }

  @Override
  public WindowInsets onApplyWindowInsets(WindowInsets insets) {
    if (Build.VERSION.SDK_INT >= 30 && app != 0) {
      android.graphics.Insets i = insets.getInsets(WindowInsets.Type.systemBars()
          | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
      insets(app, i.left, i.top, i.right, i.bottom);
    }
    return insets;
  }

  /** The system may ask for several and use any of them, until there is another session. */
  private final class Connection extends BaseInputConnection {
    private final int session = TextView.this.session;
    private int batch;

    Connection() {
      super(TextView.this, true);
    }

    @Override
    public Editable getEditable() {
      return content;
    }

    private boolean valid() {
      return app != 0 && session == TextView.this.session;
    }

    @Override
    public boolean beginBatchEdit() {
      if (!valid())
        return false;
      ++batch;
      return true;
    }

    @Override
    public boolean endBatchEdit() {
      if (!valid() || batch == 0)
        return false;
      if (--batch == 0)
        sync();
      return batch > 0;
    }

    /** Not every field tells its text, such as one for passwords. Then this is left to it. */
    private boolean unknown(int before, int after) {
      if (content.length() > 0)
        return false;
      for (int i = 0; i < before; ++i)
        key(app, KeyEvent.KEYCODE_DEL, 0, 0);
      for (int i = 0; i < after; ++i)
        key(app, KeyEvent.KEYCODE_FORWARD_DEL, 0, 0);
      return true;
    }

    /** The base class works on the copy, one call after the other within a batch. */
    private boolean done(boolean result) {
      endBatchEdit();
      return result;
    }

    @Override
    public boolean commitText(CharSequence s, int position) {
      return beginBatchEdit() && done(super.commitText(s, position));
    }

    @Override
    public boolean setComposingText(CharSequence s, int position) {
      return beginBatchEdit() && done(super.setComposingText(s, position));
    }

    @Override
    public boolean setComposingRegion(int from, int to) {
      return beginBatchEdit() && done(super.setComposingRegion(from, to));
    }

    @Override
    public boolean finishComposingText() {
      return beginBatchEdit() && done(super.finishComposingText());
    }

    @Override
    public boolean deleteSurroundingText(int before, int after) {
      return beginBatchEdit() && done(
          unknown(before, after) || super.deleteSurroundingText(before, after));
    }

    @Override
    public boolean deleteSurroundingTextInCodePoints(int before, int after) {
      return beginBatchEdit()
          && done(unknown(before, after) || super.deleteSurroundingTextInCodePoints(before, after));
    }

    @Override
    public boolean setSelection(int from, int to) {
      return beginBatchEdit() && done(super.setSelection(from, to));
    }

    @Override
    public boolean sendKeyEvent(KeyEvent event) {
      if (valid() && event.getAction() == KeyEvent.ACTION_DOWN)
        key(app, event.getKeyCode(), event.getMetaState(), event.getUnicodeChar());
      return true;
    }

    @Override
    public boolean performEditorAction(int action) {
      if (valid())
        key(app, KeyEvent.KEYCODE_ENTER, 0, 0);
      return true;
    }

    @Override
    public boolean performContextMenuAction(int id) {
      int code = id == android.R.id.selectAll ? KeyEvent.KEYCODE_A
          : id == android.R.id.cut            ? KeyEvent.KEYCODE_X
          : id == android.R.id.copy           ? KeyEvent.KEYCODE_C
          : id == android.R.id.paste          ? KeyEvent.KEYCODE_V
                                              : 0;
      if (!valid() || code == 0)
        return false;
      key(app, code, KeyEvent.META_CTRL_ON, 0);
      return true;
    }

    @Override
    public boolean requestCursorUpdates(int mode) {
      reportsCursor = (mode & CURSOR_UPDATE_MONITOR) != 0;
      if ((mode & CURSOR_UPDATE_IMMEDIATE) != 0) {
        boolean later = reportsCursor;
        reportsCursor = true;
        report();
        reportsCursor = later;
      }
      return true;
    }
  }
}
