/* Shared by the macOS and iOS shells. */
#ifndef RWI_APPLE_H
#define RWI_APPLE_H

#include "shell.h"

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>

#include <math.h>
#include <stdatomic.h>
#include <string.h>

static inline uint64_t rwi_now_ms(void) {
  return (uint64_t)([NSProcessInfo processInfo].systemUptime * 1000.0);
}

/* What rw_wake does, in the main thread. NULL before there is a view: it has yet to run for the
 * first time then. */
static void (^g_on_wake)(void);

/* Runs in any thread. */
static void rwi_apple_wake(void *ctx) {
  static atomic_bool on_its_way;
  (void)ctx;
  if (!atomic_exchange(&on_its_way, true))
    dispatch_async(dispatch_get_main_queue(), ^{
      atomic_store(&on_its_way, false);
      if (g_on_wake)
        g_on_wake();
    });
}

/* Repaints the buffer and passes on what has to be drawn again, in points. */
static inline void rwi_repaint(rwi_shell *shell, CGSize size, CGFloat scale,
                               void (^invalidate)(CGRect)) {
  const rw_rect *dirty;
  int n = rwi_shell_repaint(shell, (int)(size.width * scale + 0.5),
                            (int)(size.height * scale + 0.5), RW_PIXEL_BGRX, &dirty);
  for (int i = 0; i < n; ++i)
    invalidate(
        CGRectMake(dirty[i].x / scale, dirty[i].y / scale, dirty[i].w / scale, dirty[i].h / scale));
}

/* Draws a part of the buffer into a context whose origin is the top left corner. */
static inline void rwi_draw_pixels(CGContextRef ctx, const rwi_shell *shell, CGRect part,
                                   CGFloat scale) {
  int x0 = (int)floor(part.origin.x * scale), y0 = (int)floor(part.origin.y * scale);
  int x1 = (int)ceil((part.origin.x + part.size.width) * scale);
  int y1 = (int)ceil((part.origin.y + part.size.height) * scale);
  rw_rect all = {0, 0, shell->width, shell->height};
  rw_rect r = rw_intersect((rw_rect){x0, y0, x1 - x0, y1 - y0}, all);
  size_t stride = (size_t)shell->width * 4u;
  CGColorSpaceRef space;
  CGDataProviderRef data;
  CGImageRef image;

  if (!ctx || !shell->pixels || r.w <= 0 || r.h <= 0)
    return;
  space = CGColorSpaceCreateDeviceRGB();
  data = CGDataProviderCreateWithData(
      NULL, shell->pixels + (size_t)r.y * (size_t)shell->width + (size_t)r.x,
      stride * (size_t)(r.h - 1) + (size_t)r.w * 4u, NULL);
  image = CGImageCreate((size_t)r.w, (size_t)r.h, 8u, 32u, stride, space,
                        (CGBitmapInfo)kCGBitmapByteOrder32Little |
                            (CGBitmapInfo)kCGImageAlphaNoneSkipFirst,
                        data, NULL, false, kCGRenderingIntentDefault);
  if (image) {
    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx, r.x / scale, (r.y + r.h) / scale);
    CGContextScaleCTM(ctx, 1.0, -1.0);
    CGContextSetInterpolationQuality(ctx, kCGInterpolationNone);
    CGContextDrawImage(ctx, CGRectMake(0.0, 0.0, r.w / scale, r.h / scale), image);
    CGContextRestoreGState(ctx);
  }
  CGImageRelease(image);
  CGDataProviderRelease(data);
  CGColorSpaceRelease(space);
}

/* ---- Input methods ---- */

static inline NSString *rwi_string(const char *utf8, int len) {
  NSString *s = [[NSString alloc] initWithBytes:utf8
                                         length:(NSUInteger)(len > 0 ? len : 0)
                                       encoding:NSUTF8StringEncoding];
  return s ? s : @"";
}

static inline const char *rwi_utf8(NSString *s) {
  const char *utf8 = s.UTF8String;
  return utf8 ? utf8 : "";
}

static inline int rwi_utf8_length(NSString *s) {
  return (int)[s lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
}

/* The text around the cursor with what is being composed. Ranges count UTF-16 units from its
 * beginning; `marked` is the composition. */
static inline NSString *rwi_document(const rw_ui *ui, NSRange *selection, NSRange *marked) {
  int caret, anchor, cursor;
  const char *around = rw_ui_get_surrounding(ui, &caret, &anchor);
  const char *composition = rw_get_composition(ui, &cursor);
  NSString *before = rwi_string(around, caret);
  NSString *after = rwi_string(around + caret, (int)strlen(around + caret));
  NSString *composing = rwi_string(composition, (int)strlen(composition));
  if (composing.length > 0) {
    *marked = NSMakeRange(before.length, composing.length);
    *selection = NSMakeRange(before.length + rwi_string(composition, cursor).length, 0);
  } else {
    NSUInteger selected = anchor < caret ? rwi_string(around + anchor, caret - anchor).length
                                         : rwi_string(around + caret, anchor - caret).length;
    *marked = NSMakeRange(NSNotFound, 0);
    *selection = NSMakeRange(anchor < caret ? before.length - selected : before.length, selected);
  }
  return [[before stringByAppendingString:composing] stringByAppendingString:after];
}

/* Selects a part of the document. While composing there is nothing else to select. */
static inline void rwi_select(rw_ui *ui, NSRange range) {
  NSRange selection, marked;
  NSString *text = rwi_document(ui, &selection, &marked);
  NSUInteger start = MIN(range.location, text.length);
  NSUInteger end = MIN(range.length, text.length - start) + start;
  int caret, anchor, from;
  rw_ui_get_surrounding(ui, &caret, &anchor);
  if (marked.location != NSNotFound)
    return;
  from = rwi_utf8_length([text substringToIndex:start]) - caret;
  rw_ui_select(ui, from,
               from + rwi_utf8_length([text substringWithRange:NSMakeRange(start, end - start)]));
}

/* Types text, in place of a part of the document unless `range` is { NSNotFound, 0 }. */
static inline void rwi_insert(rw_ui *ui, NSString *text, NSRange range) {
  if (range.location != NSNotFound)
    rwi_select(ui, range);
  if (text.length > 0)
    rw_ui_text(ui, rwi_utf8(text));
  else if (range.location != NSNotFound && range.length > 0)
    rw_ui_key(ui, RW_KEY_DELETE, 0u);
}

/* Shows what is being composed; `selected` is a part of it. */
static inline void rwi_mark(rw_ui *ui, NSString *text, NSRange selected, NSRange range) {
  NSUInteger cursor = selected.location == NSNotFound ? text.length : NSMaxRange(selected);
  if (range.location != NSNotFound)
    rwi_select(ui, range);
  rw_ui_compose(ui, rwi_utf8(text),
                rwi_utf8_length([text substringToIndex:MIN(cursor, text.length)]));
}

#endif /* RWI_APPLE_H */
