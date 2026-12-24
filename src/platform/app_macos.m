/* macOS shell: AppKit window created in code, no nib files. Compile with ARC. */
#import <Cocoa/Cocoa.h>

#include "apple.h"
#include "apple_gpu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void sync_soon(void);

static bool clipboard_write(void *ctx, const char *text) {
  NSPasteboard *board = [NSPasteboard generalPasteboard];
  NSString *string = [NSString stringWithUTF8String:text];
  (void)ctx;
  if (!string)
    return false;
  [board clearContents];
  return [board setString:string forType:NSPasteboardTypeString];
}

static char *clipboard_read(void *ctx) {
  NSString *string = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
  (void)ctx;
  return string ? strdup(string.UTF8String) : NULL;
}

static unsigned translate_mods(NSEvent *event) {
  NSEventModifierFlags f = event.modifierFlags;
  return ((f & NSEventModifierFlagShift) ? RW_MOD_SHIFT : 0) |
         ((f & NSEventModifierFlagCommand) ? RW_MOD_CTRL : 0) |
         ((f & NSEventModifierFlagOption) ? RW_MOD_ALT : 0);
}

/* ---- View ---- */

/* NSTextInputClient makes input methods work. */
@interface RazorWingsView : NSView <NSTextInputClient>
- (void)releaseKeys;
- (void)update;
- (void)filesChosen:(NSArray<NSURL *> *)files;
@property(nonatomic, readonly) rwi_shell *shell; /* NULL once the window is closed */
@end

@implementation RazorWingsView {
  rwi_shell *_shell;
  NSTrackingArea *_tracking;
  uint32_t _session; /* that the input method knows about */
  rw_rect _caret;
  rw_mouse_button _primary; /* what the left button is being used as */
  bool _command;
  rwi_gpu_layer _gpu;
  id _link; /* a CADisplayLink that calls nextFrame; nil before macOS 14 */
}

- (instancetype)initWithFrame:(NSRect)frame shell:(rwi_shell *)shell {
  self = [super initWithFrame:frame];
  if (self) {
    _shell = shell;
    [self registerForDraggedTypes:@[ NSPasteboardTypeFileURL, NSPasteboardTypeString ]];
  }
  return self;
}

- (rwi_shell *)shell {
  return _shell;
}

- (BOOL)isFlipped {
  return YES;
}

- (BOOL)isOpaque {
  return YES;
}

- (BOOL)acceptsFirstResponder {
  return YES;
}

- (CGFloat)pixelScale {
  CGFloat scale = self.window ? self.window.backingScaleFactor : 1.0;
  return scale >= 1.0 ? scale : 1.0;
}

- (void)update {
  CGFloat scale = [self pixelScale];
  NSSize size = self.bounds.size;
  int delay;
  if (!_shell || size.width < 1.0 || size.height < 1.0)
    return;
  rw_ui_set_viewport(_shell->ui, (int)(size.width * scale + 0.5), (int)(size.height * scale + 0.5),
                     (float)scale);
  if (rwi_shell_update(_shell, rwi_now_ms())) {
    if (!_shell->display && rwi_shell_use_gpu(_shell, &rwi_no_window))
      [self startGPU];
    if (!rwi_gpu_show(&_gpu, _shell, self.layer, size, scale))
      rwi_repaint(_shell, size, scale, ^(CGRect r) {
        [self setNeedsDisplayInRect:r];
      });
    [self.window invalidateCursorRectsForView:self];
  }
  [self updateInputMethod];
  if (!_shell)
    return;
  sync_soon();
  [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(update) object:nil];
  delay = rwi_shell_delay(_shell, rwi_now_ms());
  if (rwi_gpu_paced(_link, _shell, delay) || delay < 0)
    return;
  if (_shell->display)
    delay = MAX(delay, 16); /* nothing else would set the pace */
  [self performSelector:@selector(update) withObject:nil afterDelay:delay / 1000.0];
}

- (void)startGPU {
  self.wantsLayer = YES;
  if (_link)
    return;
  if (@available(macOS 14.0, *)) {
    _link = [self displayLinkWithTarget:self selector:@selector(nextFrame:)];
    [_link addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
  }
}

- (void)nextFrame:(id)link {
  (void)link;
  [self update];
}

/* Called before the shell goes away. */
- (void)detach {
  [NSObject cancelPreviousPerformRequestsWithTarget:self];
  [_link invalidate]; /* it holds the view */
  _shell = NULL;
}

/* Only copies: update has painted. */
- (void)drawRect:(NSRect)dirty {
  const NSRect *parts;
  NSInteger count;
  (void)dirty;
  if (!_shell)
    return;
  [self getRectsBeingDrawn:&parts count:&count];
  for (NSInteger i = 0; i < count; ++i)
    rwi_draw_pixels([NSGraphicsContext currentContext].CGContext, _shell, parts[i],
                    [self pixelScale]);
}

- (void)setFrameSize:(NSSize)size {
  [super setFrameSize:size];
  [self update];
}

- (void)viewDidChangeBackingProperties {
  [super viewDidChangeBackingProperties];
  [self update];
}

/* ---- Mouse ---- */

- (void)updateTrackingAreas {
  [super updateTrackingAreas];
  if (_tracking)
    [self removeTrackingArea:_tracking];
  _tracking = [[NSTrackingArea alloc]
      initWithRect:NSZeroRect
           options:NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited |
                   NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect
             owner:self
          userInfo:nil];
  [self addTrackingArea:_tracking];
}

- (void)resetCursorRects {
  rw_cursor cursor = _shell ? rw_ui_get_cursor(_shell->ui) : RW_CURSOR_ARROW;
  [self addCursorRect:self.bounds
               cursor:cursor == RW_CURSOR_HAND       ? [NSCursor pointingHandCursor]
                      : cursor == RW_CURSOR_TEXT     ? [NSCursor IBeamCursor]
                      : cursor == RW_CURSOR_RESIZE_H ? [NSCursor resizeLeftRightCursor]
                      : cursor == RW_CURSOR_RESIZE_V ? [NSCursor resizeUpDownCursor]
                      : cursor == RW_CURSOR_GRAB     ? [NSCursor openHandCursor]
                      : cursor == RW_CURSOR_GRABBING ? [NSCursor closedHandCursor]
                      : cursor == RW_CURSOR_FORBIDDEN
                          ? [NSCursor operationNotAllowedCursor]
                          : [NSCursor arrowCursor]];
}

- (void)mouseMoved:(NSEvent *)event {
  NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
  CGFloat scale = [self pixelScale];
  if (!_shell)
    return;
  rw_ui_mods(_shell->ui, translate_mods(event));
  rw_ui_pointer_move(_shell->ui, (int)(p.x * scale), (int)(p.y * scale));
  [self update];
}
- (void)mouseDragged:(NSEvent *)event {
  [self mouseMoved:event];
}
- (void)rightMouseDragged:(NSEvent *)event {
  [self mouseMoved:event];
}
- (void)otherMouseDragged:(NSEvent *)event {
  [self mouseMoved:event];
}

- (void)button:(rw_mouse_button)button down:(bool)down event:(NSEvent *)event {
  NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
  CGFloat scale = [self pixelScale];
  if (!_shell)
    return;
  rw_ui_mods(_shell->ui, translate_mods(event));
  (down ? rw_ui_button_down : rw_ui_button_up)(_shell->ui, button, (int)(p.x * scale),
                                               (int)(p.y * scale));
  [self update];
}

- (void)mouseDown:(NSEvent *)event {
  bool secondary = (event.modifierFlags & NSEventModifierFlagControl) != 0;
  _primary = secondary ? RW_BUTTON_RIGHT : RW_BUTTON_LEFT;
  [self button:_primary down:true event:event];
}
- (void)mouseUp:(NSEvent *)event {
  [self button:_primary down:false event:event];
}
- (void)rightMouseDown:(NSEvent *)event {
  [self button:RW_BUTTON_RIGHT down:true event:event];
}
- (void)rightMouseUp:(NSEvent *)event {
  [self button:RW_BUTTON_RIGHT down:false event:event];
}
- (void)otherMouseDown:(NSEvent *)event {
  if (event.buttonNumber == 2)
    [self button:RW_BUTTON_MIDDLE down:true event:event];
}
- (void)otherMouseUp:(NSEvent *)event {
  if (event.buttonNumber == 2)
    [self button:RW_BUTTON_MIDDLE down:false event:event];
}

- (void)mouseExited:(NSEvent *)event {
  (void)event;
  if (!_shell)
    return;
  rw_ui_pointer_leave(_shell->ui);
  [self update];
}

- (void)scrollWheel:(NSEvent *)event {
  if (!_shell)
    return;
  if (event.hasPreciseScrollingDeltas) {
    rw_ui_scroll(_shell->ui, (int)(-event.scrollingDeltaY * [self pixelScale]));
    rw_ui_scroll_x(_shell->ui, (int)(-event.scrollingDeltaX * [self pixelScale]));
  } else {
    rw_ui_wheel(_shell->ui, (float)event.scrollingDeltaY);
    rw_ui_wheel_x(_shell->ui, (float)event.scrollingDeltaX);
  }
  [self update];
}

/* ---- Drag and drop: what other programs drag over the window ---- */

static const char *drag_type(id<NSDraggingInfo> info) {
  NSString *type = [info.draggingPasteboard
      availableTypeFromArray:@[ NSPasteboardTypeFileURL, NSPasteboardTypeString ]];
  return !type                                            ? NULL
         : [type isEqualToString:NSPasteboardTypeFileURL] ? RW_DRAG_FILES
                                                          : RW_DRAG_TEXT;
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info {
  return [self draggingUpdated:info];
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)info {
  NSPoint p = [self convertPoint:info.draggingLocation fromView:nil];
  CGFloat scale = [self pixelScale];
  const char *type = drag_type(info);
  if (!_shell || !type)
    return NSDragOperationNone;
  rw_ui_drag_over(_shell->ui, type, (int)(p.x * scale), (int)(p.y * scale));
  [self update];
  return _shell && rw_ui_drag_accepted(_shell->ui) ? NSDragOperationCopy : NSDragOperationNone;
}

- (void)draggingExited:(id<NSDraggingInfo>)info {
  (void)info;
  if (!_shell)
    return;
  rw_ui_drag_leave(_shell->ui);
  [self update];
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)info {
  NSPoint p = [self convertPoint:info.draggingLocation fromView:nil];
  CGFloat scale = [self pixelScale];
  const char *type = drag_type(info);
  NSMutableData *data = [NSMutableData data];
  if (!_shell || !type)
    return NO;
  if (strcmp(type, RW_DRAG_FILES) == 0) {
    NSArray<NSURL *> *files = [info.draggingPasteboard
        readObjectsForClasses:@[ [NSURL class] ]
                      options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
    for (NSURL *file in files) { /* the names one after the other */
      const char *name = rwi_utf8(file.path);
      [data appendBytes:name length:strlen(name) + 1u];
    }
  } else {
    const char *text = rwi_utf8([info.draggingPasteboard stringForType:NSPasteboardTypeString]);
    [data appendBytes:text length:strlen(text)];
  }
  rw_ui_drag_drop(_shell->ui, type, (int)(p.x * scale), (int)(p.y * scale), data.bytes,
                  data.length);
  [self update];
  return YES;
}

/* ---- Keyboard ---- */

static int translate_key(NSEvent *event) {
  NSString *chars = event.charactersIgnoringModifiers;
  unichar c = chars.length > 0 ? [chars characterAtIndex:0] : 0;
  switch (c) {
  case NSUpArrowFunctionKey:
    return RW_KEY_UP;
  case NSDownArrowFunctionKey:
    return RW_KEY_DOWN;
  case NSLeftArrowFunctionKey:
    return RW_KEY_LEFT;
  case NSRightArrowFunctionKey:
    return RW_KEY_RIGHT;
  case NSPageUpFunctionKey:
    return RW_KEY_PAGE_UP;
  case NSPageDownFunctionKey:
    return RW_KEY_PAGE_DOWN;
  case NSHomeFunctionKey:
    return RW_KEY_HOME;
  case NSEndFunctionKey:
    return RW_KEY_END;
  case NSDeleteFunctionKey:
    return RW_KEY_DELETE;
  case NSDeleteCharacter:
    return RW_KEY_BACKSPACE;
  case NSCarriageReturnCharacter:
  case NSEnterCharacter:
    return RW_KEY_ENTER;
  case NSTabCharacter:
  case NSBackTabCharacter:
    return RW_KEY_TAB;
  case 27:
    return RW_KEY_ESCAPE;
  default:
    if (c >= NSF1FunctionKey && c <= NSF12FunctionKey)
      return RW_KEY_F1 + (int)(c - NSF1FunctionKey);
    return c >= 32 && c < 127 ? (int)c : RW_KEY_NONE;
  }
}

- (BOOL)hasMarkedText {
  return _shell && rw_get_composition(_shell->ui, NULL)[0] != '\0';
}

- (void)keyDown:(NSEvent *)event {
  int key = translate_key(event);
  if (!_shell)
    return;
  rwi_shell_key_down(_shell, event.keyCode, key);
  if (![self hasMarkedText] && key != RW_KEY_NONE)
    rw_ui_key(_shell->ui, key, translate_mods(event));
  if (rw_ui_wants_text(_shell->ui))
    [self interpretKeyEvents:@[ event ]]; /* calls insertText: and setMarkedText: */
  [self update];
}

- (void)keyUp:(NSEvent *)event {
  if (!_shell)
    return;
  rwi_shell_key_up(_shell, event.keyCode);
  [self update];
}

- (void)flagsChanged:(NSEvent *)event {
  bool command = (event.modifierFlags & NSEventModifierFlagCommand) != 0;
  if (!_shell)
    return;
  if (command != _command) /* nobody tells when another key goes up while it is down */
    rwi_shell_keys_up(_shell);
  _command = command;
  rw_ui_mods(_shell->ui, translate_mods(event));
  [self update];
}

/* The window has lost the keyboard. */
- (void)releaseKeys {
  if (!_shell)
    return;
  rwi_shell_keys_up(_shell);
  [self update];
}

/* Names one after the other; none if the dialog was cancelled. */
- (void)filesChosen:(NSArray<NSURL *> *)files {
  NSMutableData *data = [NSMutableData data];
  if (!_shell)
    return;
  for (NSURL *file in files) {
    const char *name = rwi_utf8(file.path);
    [data appendBytes:name length:strlen(name) + 1u];
  }
  rw_ui_files_chosen(_shell->ui, data.bytes, data.length);
  [self update];
}

/* Command shortcuts arrive here; leave the ones of the menu bar alone. */
- (BOOL)performKeyEquivalent:(NSEvent *)event {
  int key = translate_key(event);
  if (!_shell || !(event.modifierFlags & NSEventModifierFlagCommand) || key == RW_KEY_NONE ||
      key == 'q' || key == 'w' || key == 'm' || key == 'h')
    return [super performKeyEquivalent:event];
  rw_ui_key(_shell->ui, key, translate_mods(event));
  [self update];
  return YES;
}

/* ---- Input method ---- */

static NSString *plain(id string) {
  return [string isKindOfClass:[NSAttributedString class]] ? [string string] : string;
}

/* Tells the input method about the focused text field. */
- (void)updateInputMethod {
  uint32_t session = rw_ui_text_session(_shell->ui);
  rw_rect caret = rwi_shell_caret(_shell);
  if (session != _session) {
    BOOL secret = (rw_ui_text_flags(_shell->ui) & RW_TEXT_SECRET) != 0;
    _session = session; /* first: the calls below may come back */
    [self.inputContext discardMarkedText];
    self.inputContext.allowedInputSourceLocales =
        secret ? @[ NSAllRomanInputSourcesLocaleIdentifier ] : nil;
  }
  if (memcmp(&caret, &_caret, sizeof(caret)) != 0) {
    _caret = caret;
    [self.inputContext invalidateCharacterCoordinates];
  }
}

- (void)insertText:(id)string replacementRange:(NSRange)range {
  if (!_shell)
    return;
  rwi_insert(_shell->ui, plain(string), range);
  [self update];
}

- (void)setMarkedText:(id)string selectedRange:(NSRange)selected replacementRange:(NSRange)range {
  if (!_shell)
    return;
  rwi_mark(_shell->ui, plain(string), selected, range);
  [self update];
}

/* The composition stays as it is. */
- (void)unmarkText {
  if (![self hasMarkedText])
    return;
  rw_ui_text(_shell->ui, rw_get_composition(_shell->ui, NULL));
  [self update];
}

- (NSRange)markedRange {
  NSRange selection, marked = NSMakeRange(NSNotFound, 0);
  if (_shell)
    rwi_document(_shell->ui, &selection, &marked);
  return marked;
}

- (NSRange)selectedRange {
  NSRange selection = NSMakeRange(NSNotFound, 0), marked;
  if (_shell && rw_ui_wants_text(_shell->ui))
    rwi_document(_shell->ui, &selection, &marked);
  return selection;
}

- (NSArray<NSAttributedStringKey> *)validAttributesForMarkedText {
  return @[];
}

- (NSAttributedString *)attributedSubstringForProposedRange:(NSRange)range
                                                actualRange:(NSRangePointer)actual {
  NSRange selection, marked;
  NSString *text = _shell ? rwi_document(_shell->ui, &selection, &marked) : @"";
  if (range.location >= text.length)
    return nil;
  range.length = MIN(range.length, text.length - range.location);
  if (actual)
    *actual = range;
  return [[NSAttributedString alloc] initWithString:[text substringWithRange:range]];
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point {
  (void)point;
  return NSNotFound;
}

/* The candidates appear below this. */
- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actual {
  rw_rect r = _shell ? rwi_shell_caret(_shell) : (rw_rect){0, 0, 0, 0};
  CGFloat scale = [self pixelScale];
  NSRect rect = NSMakeRect(r.x / scale, r.y / scale, r.w / scale, r.h / scale);
  if (actual)
    *actual = range;
  return [self.window convertRectToScreen:[self convertRect:rect toView:nil]];
}

- (void)doCommandBySelector:(SEL)selector {
  (void)selector; /* already handled as a key */
}

@end

/* ---- Windows ---- */

typedef struct mac_window {
  rwi_shell shell;
  CFTypeRef window; /* retained */
} mac_window;

static rwi_shell *g_main; /* NULL while there is none */

static NSWindow *window_of(rwi_shell *s) {
  return (__bridge NSWindow *)((mac_window *)(void *)s)->window;
}

static RazorWingsView *view_of(rwi_shell *s) { return (RazorWingsView *)window_of(s).contentView; }

static void set_title(void *ctx, rwi_shell *s, const char *title) {
  (void)ctx;
  window_of(s).title = rwi_string(title, (int)strlen(title));
}

/* Windows have none here, but the application does. */
static void set_icon(void *ctx, rwi_shell *s, const rw_image *icon) {
  enum { SIZE = 256 };
  NSBitmapImageRep *pixels;
  NSImage *image;
  uint32_t *argb;
  (void)ctx;
  if (s->owner)
    return;
  argb = icon ? malloc(SIZE * SIZE * sizeof(*argb)) : NULL;
  if (!argb) {
    NSApp.applicationIconImage = nil;
    return;
  }
  rwi_shell_scale_icon(icon, argb, SIZE);
  pixels = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
                                                   pixelsWide:SIZE
                                                   pixelsHigh:SIZE
                                                bitsPerSample:8
                                              samplesPerPixel:4
                                                     hasAlpha:YES
                                                     isPlanar:NO
                                               colorSpaceName:NSDeviceRGBColorSpace
                                                 bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
                                                  bytesPerRow:SIZE * 4
                                                 bitsPerPixel:32];
  for (int i = 0; i < SIZE * SIZE; ++i) {
    unsigned char *to = pixels.bitmapData + 4 * i;
    to[0] = (unsigned char)(argb[i] >> 16);
    to[1] = (unsigned char)(argb[i] >> 8);
    to[2] = (unsigned char)argb[i];
    to[3] = (unsigned char)(argb[i] >> 24);
  }
  free(argb);
  image = [[NSImage alloc] initWithSize:NSMakeSize(SIZE / 2, SIZE / 2)];
  [image addRepresentation:pixels];
  NSApp.applicationIconImage = image;
}

static bool is_fullscreen(NSWindow *window) {
  return (window.styleMask & NSWindowStyleMaskFullScreen) != 0;
}

/* Takes a while. The delegate is told when it has happened. */
static void set_fullscreen(void *ctx, rwi_shell *s, bool on) {
  (void)ctx;
  if (is_fullscreen(window_of(s)) != on)
    [window_of(s) toggleFullScreen:nil];
}

static void refresh(void *ctx, rwi_shell *s) {
  (void)ctx;
  [view_of(s) update];
}

/* The extensions of all types together, or nil if one of them is everything. */
static NSArray<NSString *> *extensions_of(const char *types) {
  NSMutableArray<NSString *> *all = [NSMutableArray array];
  while (types) {
    char name[128], extensions[256];
    types = rwi_shell_next_type(types, name, extensions);
    for (NSString *one in
         [rwi_string(extensions, (int)strlen(extensions)) componentsSeparatedByString:@" "]) {
      if ([one isEqualToString:@"*"])
        return nil;
      if (one.length > 0)
        [all addObject:one];
    }
  }
  return all.count > 0 ? all : nil;
}

static void ask_files(void *ctx, rwi_shell *s, const rw_file_opts *o) {
  RazorWingsView *view = view_of(s);
  NSSavePanel *panel;
  NSOpenPanel *open = nil;
  (void)ctx;
  if (o->mode == RW_FILE_SAVE) {
    panel = [NSSavePanel savePanel];
    if (o->name)
      panel.nameFieldStringValue = rwi_string(o->name, (int)strlen(o->name));
  } else {
    panel = open = [NSOpenPanel openPanel];
    open.canChooseFiles = o->mode != RW_FILE_FOLDER;
    open.canChooseDirectories = o->mode == RW_FILE_FOLDER;
    open.allowsMultipleSelection = o->mode == RW_FILE_OPEN_SEVERAL;
  }
  if (o->title) /* a sheet has no title bar */
    panel.message = rwi_string(o->title, (int)strlen(o->title));
  if (o->folder)
    panel.directoryURL = [NSURL fileURLWithPath:rwi_string(o->folder, (int)strlen(o->folder))
                                    isDirectory:YES];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations" /* what replaces it needs macOS 11 */
  if (o->mode != RW_FILE_FOLDER)
    panel.allowedFileTypes = extensions_of(o->types);
#pragma clang diagnostic pop
  [panel beginSheetModalForWindow:window_of(s)
                completionHandler:^(NSModalResponse response) {
                  [view filesChosen:response != NSModalResponseOK ? @[]
                                    : open                        ? open.URLs
                                                                  : @[ panel.URL ]];
                }];
}

static rwi_shell *open_window(void *ctx, const rw_app *app, rwi_shell *owner, bool modal);

static void close_window(void *ctx, rwi_shell *s) {
  NSWindow *window = window_of(s);
  NSWindow *parent = window.parentWindow;
  const bool key = window.keyWindow;
  (void)ctx;
  [view_of(s) detach];
  window.delegate = nil;
  if (window.attachedSheet)
    [window endSheet:window.attachedSheet];
  [parent removeChildWindow:window];
  [window close];
  if (s->owner && key)
    [window_of(s->owner) makeKeyAndOrderFront:nil];
  if (s == g_main)
    g_main = NULL;
  rwi_shell_stop(s);
  CFRelease(((mac_window *)(void *)s)->window);
  free(s);
}

static const rwi_platform platform = {.open = open_window,
                                      .close = close_window,
                                      .set_title = set_title,
                                      .set_icon = set_icon,
                                      .set_fullscreen = set_fullscreen,
                                      .refresh = refresh,
                                      .ask_files = ask_files};

/* `ctx` is the delegate of the windows. */
static rwi_shell *open_window(void *ctx, const rw_app *app, rwi_shell *owner, bool modal) {
  const rw_clipboard clipboard = {NULL, clipboard_write, clipboard_read};
  mac_window *w = calloc(1u, sizeof(*w));
  NSWindow *window;
  RazorWingsView *view;
  NSRect frame;
  if (!w)
    return NULL;
  rwi_shell_start(&w->shell, app, owner, &platform, ctx, rwi_apple_wake, NULL);
  rw_ui_set_clipboard(w->shell.ui, clipboard);
  if ([NSWorkspace sharedWorkspace].accessibilityDisplayShouldReduceMotion)
    rw_set_motion(w->shell.ui, false);
  frame = NSMakeRect(0.0, 0.0, w->shell.app.width, w->shell.app.height);
  window = [[NSWindow alloc]
      initWithContentRect:frame
                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                          NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                  backing:NSBackingStoreBuffered
                    defer:NO];
  w->window = CFBridgingRetain(window);
  window.releasedWhenClosed = NO;
  window.title = rwi_string(w->shell.title, (int)strlen(w->shell.title));
  window.contentMinSize = NSMakeSize(w->shell.app.min_width, w->shell.app.min_height);
  if (!modal)
    window.collectionBehavior |= NSWindowCollectionBehaviorFullScreenPrimary;
  [window center];
  view = [[RazorWingsView alloc] initWithFrame:frame shell:&w->shell];
  window.contentView = view;
  window.delegate = (__bridge id<NSWindowDelegate>)ctx;
  [window makeFirstResponder:view];
  if (modal)
    [window_of(owner) addChildWindow:window ordered:NSWindowAbove];
  [window makeKeyAndOrderFront:nil];
  return &w->shell;
}

/* ---- Application ---- */

@interface RazorWingsDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
@end

@implementation RazorWingsDelegate {
  BOOL _syncing; /* sync will be called */
}

/* Not during an event, because windows may go away. */
- (void)syncSoon {
  if (!_syncing)
    [self performSelector:@selector(sync) withObject:nil afterDelay:0.0];
  _syncing = YES;
}

/* Ends [NSApp run] with the main window, so that rw_app_run can return to its caller. */
- (void)sync {
  NSEvent *wake;
  _syncing = NO;
  if (!g_main || rwi_shell_sync(g_main))
    return;
  wake = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                            location:NSZeroPoint
                       modifierFlags:0
                           timestamp:0.0
                        windowNumber:0
                             context:nil
                             subtype:0
                               data1:0
                               data2:0];
  [NSApp stop:nil];
  [NSApp postEvent:wake atStart:YES];
}

- (void)requestClose:(rwi_shell *)shell {
  if (!shell)
    return;
  rw_ui_request_close(shell->ui);
  [view_of(shell) update];
}

- (BOOL)windowShouldClose:(NSWindow *)window {
  [self requestClose:((RazorWingsView *)window.contentView).shell];
  return NO; /* sync does it if the view agrees */
}

/* From the menu. */
- (void)quit:(id)sender {
  (void)sender;
  [self requestClose:g_main];
}

/* The system wants to shut down, for example. */
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)application {
  (void)application;
  [self requestClose:g_main];
  return !g_main || rw_ui_should_quit(g_main->ui) ? NSTerminateNow : NSTerminateCancel;
}

- (void)applicationWillTerminate:(NSNotification *)note {
  (void)note;
  if (g_main)
    close_window(NULL, g_main);
}

/* A window that has to wait passes the keyboard on. */
- (void)windowDidBecomeKey:(NSNotification *)note {
  rwi_shell *shell = ((RazorWingsView *)((NSWindow *)note.object).contentView).shell;
  for (rwi_shell *s = g_main; shell && shell->blocked && s; s = s->next) {
    if (s->owner == shell && s->modal)
      [window_of(s) makeKeyAndOrderFront:nil];
  }
}

- (void)windowDidResignKey:(NSNotification *)note {
  [(RazorWingsView *)((NSWindow *)note.object).contentView releaseKeys];
}

- (void)fullscreenChanged:(NSWindow *)window {
  RazorWingsView *view = (RazorWingsView *)window.contentView;
  if (!view.shell)
    return;
  rwi_shell_fullscreen(view.shell, is_fullscreen(window));
  [view update];
}
- (void)windowDidEnterFullScreen:(NSNotification *)note {
  [self fullscreenChanged:note.object];
}
- (void)windowDidExitFullScreen:(NSNotification *)note {
  [self fullscreenChanged:note.object];
}

@end

static void sync_soon(void) { [(RazorWingsDelegate *)NSApp.delegate syncSoon]; }

static NSMenuItem *submenu(NSMenu *bar, NSString *title) {
  NSMenuItem *item = [[NSMenuItem alloc] init];
  item.submenu = [[NSMenu alloc] initWithTitle:title];
  [bar addItem:item];
  return item;
}

static NSMenu *menu_bar(NSString *title, RazorWingsDelegate *delegate) {
  NSMenu *bar = [[NSMenu alloc] init];
  NSMenu *menu = submenu(bar, title).submenu;
  [menu addItemWithTitle:[@"Hide " stringByAppendingString:title]
                  action:@selector(hide:)
           keyEquivalent:@"h"];
  [menu addItem:[NSMenuItem separatorItem]];
  /* Closing the window instead of terminating lets rw_app_run return. */
  [menu addItemWithTitle:[@"Quit " stringByAppendingString:title]
                  action:@selector(quit:)
           keyEquivalent:@"q"]
      .target = delegate;
  menu = submenu(bar, @"Window").submenu;
  [menu addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
  [menu addItemWithTitle:@"Close" action:@selector(performClose:) keyEquivalent:@"w"];
  NSApp.windowsMenu = menu;
  return bar;
}

int rw_app_run(const rw_app *app) {
  CFDictionaryRef session = CGSessionCopyCurrentDictionary();
  if (!session) {
    fputs("RazorWings-UI: no graphical session\n", stderr);
    return 1;
  }
  CFRelease(session);

  @autoreleasepool {
    NSApplication *application = [NSApplication sharedApplication];
    RazorWingsDelegate *delegate = [[RazorWingsDelegate alloc] init];
    rwi_shell *first;

    [application setActivationPolicy:NSApplicationActivationPolicyRegular];
    application.delegate = delegate;
    first = open_window((__bridge void *)delegate, app, NULL, false);
    if (!first)
      return 1;
    g_main = first;
    application.mainMenu = menu_bar(rwi_string(first->title, (int)strlen(first->title)), delegate);
    [application activateIgnoringOtherApps:YES];
    g_on_wake = ^{
      if (!g_main)
        return;
      rwi_shell_wake(g_main);
      for (rwi_shell *s = g_main; s; s = s->next)
        [view_of(s) update];
    };
    [view_of(first) update];
    [application run];

    g_on_wake = nil;
    [NSObject cancelPreviousPerformRequestsWithTarget:delegate];
    close_window(NULL, first);
    application.delegate = nil;
  }
  return 0;
}
