/* iOS shell: UIKit, no storyboards. Compile with ARC. */
#define GLES_SILENCE_DEPRECATION
#import <OpenGLES/EAGL.h>
#import <OpenGLES/ES3/gl.h>
#import <UIKit/UIKit.h>

#include "apple.h"
#include "apple_gpu.h"

#include <crt_externs.h>
#include <string.h>

static rwi_shell g_shell;
static const rwi_platform platform; /* see below */

static bool clipboard_write(void *ctx, const char *text) {
  NSString *string = [NSString stringWithUTF8String:text];
  (void)ctx;
  if (string)
    [UIPasteboard generalPasteboard].string = string;
  return string != nil;
}

static char *clipboard_read(void *ctx) {
  NSString *string = [UIPasteboard generalPasteboard].string;
  (void)ctx;
  return string ? strdup(string.UTF8String) : NULL;
}

/* ---- Places in the text, counted in UTF-16 units ---- */

@interface RazorWingsPosition : UITextPosition
@property(nonatomic) NSUInteger index;
@end

@implementation RazorWingsPosition
@end

@interface RazorWingsRange : UITextRange
@property(nonatomic) NSRange range;
@end

@implementation RazorWingsRange

- (UITextPosition *)start {
  RazorWingsPosition *p = [[RazorWingsPosition alloc] init];
  p.index = self.range.location;
  return p;
}

- (UITextPosition *)end {
  RazorWingsPosition *p = [[RazorWingsPosition alloc] init];
  p.index = NSMaxRange(self.range);
  return p;
}

- (BOOL)isEmpty {
  return self.range.length == 0;
}

@end

static RazorWingsRange *make_range(NSRange range) {
  RazorWingsRange *r = [[RazorWingsRange alloc] init];
  r.range = range;
  return r;
}

static NSUInteger index_of(UITextPosition *position) {
  return ((RazorWingsPosition *)position).index;
}

/* ---- View; UITextInput connects the on-screen keyboard and input methods ---- */

@interface RazorWingsView : UIView <UITextInput>
- (void)wake;
@end

@implementation RazorWingsView {
  CGFloat _keyboard; /* height covered by the keyboard, in points */
  uint32_t _session; /* that the keyboard knows about */
  BOOL _typing;      /* a change comes from the keyboard */
  NSString *_known;  /* what it knows of the text */
  NSRange _knownSelection;
  rwi_gpu_layer _gpu;
  CADisplayLink *_link; /* calls nextFrame */
}

@synthesize autocorrectionType = _autocorrectionType;
@synthesize autocapitalizationType = _autocapitalizationType;
@synthesize secureTextEntry = _secureTextEntry;
@synthesize inputDelegate = _inputDelegate;
@synthesize tokenizer = _tokenizer;
@synthesize markedTextStyle = _markedTextStyle;

- (instancetype)initWithFrame:(CGRect)frame {
  self = [super initWithFrame:frame];
  if (self) {
    self.contentScaleFactor = [UIScreen mainScreen].scale;
    self.contentMode = UIViewContentModeRedraw;
    self.opaque = YES;
    _autocorrectionType = UITextAutocorrectionTypeNo;
    _autocapitalizationType = UITextAutocapitalizationTypeNone;
    _tokenizer = [[UITextInputStringTokenizer alloc] initWithTextInput:self];
    _known = @"";
    [[NSNotificationCenter defaultCenter]
        addObserver:self
           selector:@selector(keyboardChanged:)
               name:UIKeyboardWillChangeFrameNotification
             object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self
                                             selector:@selector(enteredBackground:)
                                                 name:UIApplicationDidEnterBackgroundNotification
                                               object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self
                                             selector:@selector(becameActive:)
                                                 name:UIApplicationDidBecomeActiveNotification
                                               object:nil];
  }
  return self;
}

/* The system ends apps that use the GPU in the background. So we finish what was begun, and update
 * does nothing until the app is back. */
- (void)enteredBackground:(NSNotification *)note {
  (void)note;
  if ([EAGLContext currentContext])
    glFinish();
}

- (void)becameActive:(NSNotification *)note {
  (void)note;
  [self update];
}

- (void)nextFrame:(CADisplayLink *)link {
  (void)link;
  [self update];
}

- (void)keyboardChanged:(NSNotification *)note {
  CGRect screen = [note.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue];
  CGRect covered = CGRectIntersection(self.bounds, [self convertRect:screen fromView:nil]);
  _keyboard = CGRectIsNull(covered) ? 0.0 : covered.size.height;
  [self update];
}

- (void)update {
  CGFloat scale = self.contentScaleFactor;
  CGSize size = self.bounds.size;
  UIEdgeInsets safe = self.safeAreaInsets;
  rw_ui *ui = g_shell.ui;
  int delay;

  if (size.width < 1.0 || size.height < 1.0 ||
      [UIApplication sharedApplication].applicationState == UIApplicationStateBackground)
    return;
  rw_ui_set_viewport(ui, (int)(size.width * scale + 0.5), (int)(size.height * scale + 0.5),
                     (float)scale);
  rw_ui_set_insets(ui, (int)(safe.left * scale + 0.5), (int)(safe.top * scale + 0.5),
                   (int)(safe.right * scale + 0.5),
                   (int)(MAX(safe.bottom, _keyboard) * scale + 0.5));
  if (rwi_shell_update(&g_shell, rwi_now_ms()) &&
      !rwi_gpu_show(&_gpu, &g_shell, self.layer, size, scale))
    rwi_repaint(&g_shell, size, scale, ^(CGRect r) {
      [self setNeedsDisplayInRect:r];
    });

  (void)rwi_shell_sync(&g_shell); /* apps do not quit by themselves here */

  [self updateKeyboard];

  [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(update) object:nil];
  delay = rwi_shell_delay(&g_shell, rwi_now_ms());
  if (g_shell.display && !_link) {
    _link = [CADisplayLink displayLinkWithTarget:self selector:@selector(nextFrame:)];
    [_link addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
  }
  if (!rwi_gpu_paced(_link, &g_shell, delay) && delay >= 0)
    [self performSelector:@selector(update) withObject:nil afterDelay:delay / 1000.0];
}

/* Another thread has called rw_wake. */
- (void)wake {
  rw_ui_invalidate(g_shell.ui);
  [self update];
}

- (void)layoutSubviews {
  [super layoutSubviews];
  [self update];
}

- (void)safeAreaInsetsDidChange {
  [super safeAreaInsetsDidChange];
  [self update];
}

/* Only copies: update has painted. */
- (void)drawRect:(CGRect)rect {
  rwi_draw_pixels(UIGraphicsGetCurrentContext(), &g_shell, rect, self.contentScaleFactor);
}

/* ---- Touch ---- */

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  CGPoint p = [[touches anyObject] locationInView:self];
  CGFloat scale = self.contentScaleFactor;
  (void)event;
  rwi_shell_touch_down(&g_shell, (int)(p.x * scale), (int)(p.y * scale), (float)scale,
                       rwi_now_ms());
  [self update];
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  CGPoint p = [[touches anyObject] locationInView:self];
  CGFloat scale = self.contentScaleFactor;
  (void)event;
  rwi_shell_touch_move(&g_shell, (int)(p.x * scale), (int)(p.y * scale));
  [self update];
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  CGPoint p = [[touches anyObject] locationInView:self];
  CGFloat scale = self.contentScaleFactor;
  (void)event;
  rwi_shell_touch_up(&g_shell, (int)(p.x * scale), (int)(p.y * scale));
  [self update];
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  (void)touches;
  (void)event;
  rwi_shell_touch_cancel(&g_shell);
  [self update];
}

/* ---- Keyboard ---- */

/* Tells the keyboard about the focused text field, and shows or hides it. */
- (void)updateKeyboard {
  const rw_ui *ui = g_shell.ui;
  uint32_t session = rw_ui_text_session(ui);
  NSRange selection, marked;
  NSString *text = rwi_document(ui, &selection, &marked);
  BOOL restart = session != _session;
  BOOL other_text = ![text isEqualToString:_known];
  BOOL other_selection = !NSEqualRanges(selection, _knownSelection);

  _session = session; /* first: the calls below may come back */
  _known = text;
  _knownSelection = selection;
  _secureTextEntry = (rw_ui_text_flags(ui) & RW_TEXT_SECRET) != 0;
  if (!_typing && (restart || other_text)) {
    [_inputDelegate textWillChange:self];
    [_inputDelegate textDidChange:self];
  }
  if (!_typing && (restart || other_selection)) {
    [_inputDelegate selectionWillChange:self];
    [_inputDelegate selectionDidChange:self];
  }
  if (session != 0u && !self.isFirstResponder)
    [self becomeFirstResponder];
  else if (session == 0u && self.isFirstResponder)
    [self resignFirstResponder];
  else if (session != 0u && restart)
    [self reloadInputViews];
}

/* After each change that the keyboard has asked for. */
- (void)typed {
  BOOL before = _typing;
  _typing = YES;
  [self update];
  _typing = before;
}

- (BOOL)canBecomeFirstResponder {
  return YES;
}

- (BOOL)hasText {
  return YES;
}

- (void)insertText:(NSString *)text {
  if ([text isEqualToString:@"\n"])
    rw_ui_key(g_shell.ui, RW_KEY_ENTER, 0u);
  else
    rwi_insert(g_shell.ui, text, NSMakeRange(NSNotFound, 0));
  [self typed];
}

- (void)deleteBackward {
  rw_ui_key(g_shell.ui, RW_KEY_BACKSPACE, 0u);
  [self typed];
}

- (void)setMarkedText:(NSString *)text selectedRange:(NSRange)selected {
  rwi_mark(g_shell.ui, text ? text : @"", selected, NSMakeRange(NSNotFound, 0));
  [self typed];
}

/* The composition stays as it is. */
- (void)unmarkText {
  const char *composition = rw_get_composition(g_shell.ui, NULL);
  if (composition[0] == '\0')
    return;
  rw_ui_text(g_shell.ui, composition);
  [self typed];
}

- (void)replaceRange:(UITextRange *)range withText:(NSString *)text {
  rwi_insert(g_shell.ui, text, ((RazorWingsRange *)range).range);
  [self typed];
}

- (NSString *)textInRange:(UITextRange *)range {
  NSRange selection, marked, r = ((RazorWingsRange *)range).range;
  NSString *text = rwi_document(g_shell.ui, &selection, &marked);
  r.location = MIN(r.location, text.length);
  r.length = MIN(r.length, text.length - r.location);
  return [text substringWithRange:r];
}

- (UITextRange *)selectedTextRange {
  NSRange selection, marked;
  rwi_document(g_shell.ui, &selection, &marked);
  return rw_ui_wants_text(g_shell.ui) ? make_range(selection) : nil;
}

- (void)setSelectedTextRange:(UITextRange *)range {
  if (!range)
    return;
  rwi_select(g_shell.ui, ((RazorWingsRange *)range).range);
  [self typed];
}

- (UITextRange *)markedTextRange {
  NSRange selection, marked;
  rwi_document(g_shell.ui, &selection, &marked);
  return marked.location != NSNotFound ? make_range(marked) : nil;
}

/* ---- Moving through the text ---- */

- (NSUInteger)length {
  NSRange selection, marked;
  return rwi_document(g_shell.ui, &selection, &marked).length;
}

- (UITextPosition *)beginningOfDocument {
  return make_range(NSMakeRange(0, 0)).start;
}

- (UITextPosition *)endOfDocument {
  return make_range(NSMakeRange([self length], 0)).start;
}

- (UITextRange *)textRangeFromPosition:(UITextPosition *)from toPosition:(UITextPosition *)to {
  NSUInteger a = index_of(from), b = index_of(to);
  return make_range(NSMakeRange(MIN(a, b), a < b ? b - a : a - b));
}

- (UITextPosition *)positionFromPosition:(UITextPosition *)position offset:(NSInteger)offset {
  NSInteger index = (NSInteger)index_of(position) + offset;
  if (index < 0 || index > (NSInteger)[self length])
    return nil;
  return make_range(NSMakeRange((NSUInteger)index, 0)).start;
}

- (UITextPosition *)positionFromPosition:(UITextPosition *)position
                             inDirection:(UITextLayoutDirection)direction
                                  offset:(NSInteger)offset {
  BOOL back = direction == UITextLayoutDirectionLeft || direction == UITextLayoutDirectionUp;
  return [self positionFromPosition:position offset:back ? -offset : offset];
}

- (NSComparisonResult)comparePosition:(UITextPosition *)a toPosition:(UITextPosition *)b {
  return index_of(a) < index_of(b)   ? NSOrderedAscending
         : index_of(a) > index_of(b) ? NSOrderedDescending
                                     : NSOrderedSame;
}

- (NSInteger)offsetFromPosition:(UITextPosition *)from toPosition:(UITextPosition *)to {
  return (NSInteger)index_of(to) - (NSInteger)index_of(from);
}

- (UITextPosition *)positionWithinRange:(UITextRange *)range
                    farthestInDirection:(UITextLayoutDirection)direction {
  BOOL back = direction == UITextLayoutDirectionLeft || direction == UITextLayoutDirectionUp;
  return back ? range.start : range.end;
}

- (UITextRange *)characterRangeByExtendingPosition:(UITextPosition *)position
                                       inDirection:(UITextLayoutDirection)direction {
  UITextPosition *next = [self positionFromPosition:position inDirection:direction offset:1];
  return next ? [self textRangeFromPosition:position toPosition:next] : nil;
}

- (NSWritingDirection)baseWritingDirectionForPosition:(UITextPosition *)position
                                          inDirection:(UITextStorageDirection)direction {
  (void)position;
  (void)direction;
  return NSWritingDirectionLeftToRight;
}

- (void)setBaseWritingDirection:(NSWritingDirection)direction forRange:(UITextRange *)range {
  (void)direction;
  (void)range;
}

/* ---- Where the text is: only the text cursor is known ---- */

- (CGRect)caretRectForPosition:(UITextPosition *)position {
  rw_rect r = rwi_shell_caret(&g_shell);
  CGFloat scale = self.contentScaleFactor;
  (void)position;
  return CGRectMake(r.x / scale, r.y / scale, r.w / scale, r.h / scale);
}

- (CGRect)firstRectForRange:(UITextRange *)range {
  return [self caretRectForPosition:range.start];
}

- (NSArray<UITextSelectionRect *> *)selectionRectsForRange:(UITextRange *)range {
  (void)range;
  return @[];
}

- (UITextPosition *)closestPositionToPoint:(CGPoint)point {
  (void)point;
  return self.selectedTextRange.end;
}

- (UITextPosition *)closestPositionToPoint:(CGPoint)point withinRange:(UITextRange *)range {
  (void)point;
  return range.end;
}

- (UITextRange *)characterRangeAtPoint:(CGPoint)point {
  (void)point;
  return nil;
}

@end

/* ---- Application ---- */

@interface RazorWingsController : UIViewController
@end

@implementation RazorWingsController

- (void)loadView {
  RazorWingsView *view = [[RazorWingsView alloc] initWithFrame:[UIScreen mainScreen].bounds];
  self.view = view;
  g_on_wake = ^{
    [view wake];
  };
}

- (BOOL)prefersStatusBarHidden {
  return g_shell.fullscreen;
}

- (UIStatusBarStyle)preferredStatusBarStyle {
  rw_color bg = rw_get_theme(g_shell.ui)->background;
  return ((bg >> 8) & 0xffu) < 128u ? UIStatusBarStyleLightContent
                                    : UIStatusBarStyleDarkContent;
}

@end

@interface RazorWingsAppDelegate : UIResponder <UIApplicationDelegate>
@property(nonatomic, strong) UIWindow *window;
@end

@implementation RazorWingsAppDelegate

- (BOOL)application:(UIApplication *)application
    didFinishLaunchingWithOptions:(NSDictionary *)options {
  (void)application;
  (void)options;
  self.window = [[UIWindow alloc] initWithFrame:[UIScreen mainScreen].bounds];
  self.window.rootViewController = [[RazorWingsController alloc] init];
  [self.window makeKeyAndVisible];
  return YES;
}

- (void)applicationWillTerminate:(UIApplication *)application {
  (void)application;
  if (g_shell.app.on_stop)
    g_shell.app.on_stop(g_shell.ui, g_shell.app.user);
}

@end

/* There is only one window, and without the status bar it fills the screen. */
static void set_fullscreen(void *ctx, rwi_shell *s, bool on) {
  (void)ctx;
  [[UIApplication sharedApplication]
          .delegate.window.rootViewController setNeedsStatusBarAppearanceUpdate];
  rwi_shell_fullscreen(s, on);
}

static const rwi_platform platform = {.set_fullscreen = set_fullscreen};

/* Never returns: iOS apps end with their process. */
int rw_app_run(const rw_app *app) {
  rw_clipboard clipboard = {NULL, clipboard_write, clipboard_read};
  rwi_shell_start(&g_shell, app, NULL, &platform, NULL, rwi_apple_wake, NULL);
  rw_ui_set_clipboard(g_shell.ui, clipboard);
  if (UIAccessibilityIsReduceMotionEnabled())
    rw_set_motion(g_shell.ui, false);
  @autoreleasepool {
    return UIApplicationMain(*_NSGetArgc(), *_NSGetArgv(), nil,
                             NSStringFromClass([RazorWingsAppDelegate class]));
  }
}
