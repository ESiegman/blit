#import <objc/runtime.h>
#include <unistd.h>
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <UserNotifications/UserNotifications.h>

#include "macapp.h"

void blit_mac_activate(void) {
    if (NSApp == nil) return;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    [NSApp activateIgnoringOtherApps:YES];  // (only a request since macOS 14: the bundle's way below is the one that counts)
#pragma clang diagnostic pop
}

int blit_mac_reduce_motion(void) {
    return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion] ? 1 : 0;
}

int blit_mac_front_process(int pid) {
    @autoreleasepool {
        NSRunningApplication* app = pid > 0 ? [NSRunningApplication runningApplicationWithProcessIdentifier:pid] : nil;
        if (app == nil) return 0;
        if (NSApp != nil) {
            dispatch_async(dispatch_get_main_queue(), ^{
              [NSApp yieldActivationToApplication:app];
            });
        }
        for (int tries = 0; tries < 10; ++tries) {  // (half a second)
            [app activateWithOptions:NSApplicationActivateAllWindows];
            usleep(50000);
            if ([app isActive]) return 1;
        }
        return 0;
    }
}

int blit_mac_front_bundle(const char* program) {
    @autoreleasepool {
        NSString* path = [NSString stringWithUTF8String:program];
        // .../blit.app/Contents/MacOS/blit
        NSString* macos = [path stringByDeletingLastPathComponent];
        NSString* contents = [macos stringByDeletingLastPathComponent];
        NSString* bundle = [contents stringByDeletingLastPathComponent];
        if (![[macos lastPathComponent] isEqualToString:@"MacOS"] || ![[contents lastPathComponent] isEqualToString:@"Contents"] ||
            ![[bundle pathExtension] isEqualToString:@"app"])
            return 0;
        NSWorkspaceOpenConfiguration* config = [NSWorkspaceOpenConfiguration configuration];
        config.activates = YES;
        config.addsToRecentItems = NO;
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [[NSWorkspace sharedWorkspace] openApplicationAtURL:[NSURL fileURLWithPath:bundle]
                                              configuration:config
                                          completionHandler:^(NSRunningApplication* app, NSError* error) {
                                            (void)app;
                                            (void)error;
                                            dispatch_semaphore_signal(done);
                                          }];
        dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC));
        return 1;
    }
}

// A click on one of blit's notifications: the tab it is about, in front
// (blit itself is brought forward by the system).
void blit_mac_notification_clicked(unsigned long long focus);

@interface BlitNotifyDelegate : NSObject <UNUserNotificationCenterDelegate>
@end

@implementation BlitNotifyDelegate
- (void)userNotificationCenter:(UNUserNotificationCenter*)center
    didReceiveNotificationResponse:(UNNotificationResponse*)response
             withCompletionHandler:(void (^)(void))completionHandler {
    (void)center;
    NSNumber* focus = response.notification.request.content.userInfo[@"blit-focus"];
    if ([focus isKindOfClass:[NSNumber class]] && focus.unsignedLongLongValue) blit_mac_notification_clicked(focus.unsignedLongLongValue);
    completionHandler();
}
@end

int blit_mac_notify(const char* title, const char* body) { return blit_mac_notify_for(title, body, 0); }

int blit_mac_notify_for(const char* title, const char* body, unsigned long long focus) {
    @autoreleasepool {
        // (Outside an app bundle the notification centre has no app to show
        // it under, and raises an exception rather than say so.)
        NSBundle* main = [NSBundle mainBundle];
        if (main.bundleIdentifier == nil || ![[main.bundlePath pathExtension] isEqualToString:@"app"]) return 0;
        UNUserNotificationCenter* centre = [UNUserNotificationCenter currentNotificationCenter];
        static BlitNotifyDelegate* listener = nil;  // (the centre keeps its delegate weakly: kept here)
        static dispatch_once_t once;
        dispatch_once(&once, ^{
          listener = [[BlitNotifyDelegate alloc] init];
          centre.delegate = listener;
        });
        __block int taken = 0;
        dispatch_semaphore_t asked = dispatch_semaphore_create(0);
        // (Asked once: after that the answer given is what this says, at once.)
        [centre requestAuthorizationWithOptions:UNAuthorizationOptionAlert | UNAuthorizationOptionSound
                              completionHandler:^(BOOL granted, NSError* error) {
                                taken = granted ? 2 : error == nil ? 1 : 0;
                                dispatch_semaphore_signal(asked);
                              }];
        if (dispatch_semaphore_wait(asked, dispatch_time(DISPATCH_TIME_NOW, 120 * NSEC_PER_SEC)) != 0) return 1;  // (still being asked)
        if (taken != 2) return taken;
        UNMutableNotificationContent* content = [[UNMutableNotificationContent alloc] init];
        content.title = [NSString stringWithUTF8String:title] ?: @"blit";
        content.body = [NSString stringWithUTF8String:body] ?: @"";
        content.sound = [UNNotificationSound defaultSound];
        if (focus) content.userInfo = @{@"blit-focus" : @(focus)};
        UNNotificationRequest* request = [UNNotificationRequest requestWithIdentifier:[[NSUUID UUID] UUIDString] content:content trigger:nil];
        __block int shown = 1;
        dispatch_semaphore_t added = dispatch_semaphore_create(0);
        [centre addNotificationRequest:request
                 withCompletionHandler:^(NSError* error) {
                   shown = error == nil;
                   dispatch_semaphore_signal(added);
                 }];
        dispatch_semaphore_wait(added, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
        return shown;
    }
}

// ---------------------------------------------------------------- the menu bar

// What a click on one of blit's menu items runs: blit's command, by its id.
static void (*g_menu_handler)(int) = NULL;

@interface BlitMenuTarget : NSObject
- (void)run:(NSMenuItem*)item;
@end

@implementation BlitMenuTarget
- (void)run:(NSMenuItem*)item {
    // A key that is an item's key equivalent has reached blit already (SDL
    // reads every key before Cocoa looks in the menus): the item is not
    // run a second time for it.
    NSEvent* e = [NSApp currentEvent];
    if (e.type == NSEventTypeKeyDown && item.keyEquivalent.length > 0 &&
        [e.charactersIgnoringModifiers.lowercaseString isEqualToString:item.keyEquivalent.lowercaseString])
        return;
    if (g_menu_handler) g_menu_handler((int)item.tag);
}
@end

// blit's menus show each command's keys, but never take them: a key goes
// to the window, where blit runs it as the place it was pressed in has it
// (Cmd+C in a terminal, in a box, in the text), as it always has.
@interface BlitMenu : NSMenu
@end

@implementation BlitMenu
- (BOOL)performKeyEquivalent:(NSEvent*)event {
    (void)event;
    return NO;
}
@end

// The menu bar itself: blit's menus are passed over when a key is looked
// up in it, the system's (Quit, Hide, Minimize) still have theirs, but not
// a key one of blit's own items shows: Cmd+W is Close the tab, not the
// Window menu's Close (which would close the window, and with it blit).
@interface BlitMenuBar : NSMenu
@end

static const NSEventModifierFlags kBlitMods = NSEventModifierFlagCommand | NSEventModifierFlagShift | NSEventModifierFlagOption | NSEventModifierFlagControl;

static BOOL blit_menu_has_key(NSMenu* menu, NSEvent* event) {
    NSString* key = event.charactersIgnoringModifiers.lowercaseString;
    const NSEventModifierFlags mods = event.modifierFlags & kBlitMods;
    for (NSMenuItem* item in menu.itemArray) {
        if (item.submenu != nil && blit_menu_has_key(item.submenu, event)) return YES;  // (a submenu's)
        if (item.keyEquivalent.length > 0 && [item.keyEquivalent.lowercaseString isEqualToString:key] && (item.keyEquivalentModifierMask & kBlitMods) == mods) return YES;
    }
    return NO;
}

@implementation BlitMenuBar
- (BOOL)performKeyEquivalent:(NSEvent*)event {
    for (NSMenuItem* item in self.itemArray)
        if ([item.submenu isKindOfClass:[BlitMenu class]] && blit_menu_has_key(item.submenu, event)) return NO;  // (blit's, in the window)
    for (NSMenuItem* item in self.itemArray)
        if (item.submenu != nil && ![item.submenu isKindOfClass:[BlitMenu class]] && [item.submenu performKeyEquivalent:event]) return YES;
    return NO;
}
@end

static BlitMenuTarget* g_menu_target = nil;

// The menu bar: the application's, or in a run with no window, which has
// no NSApp (making one connects to the WindowServer), one that is only here.
static NSMenu* blit_menu_bar(void) {
    static NSMenu* unseen = nil;
    if (NSApp != nil) return [NSApp mainMenu];
    if (unseen == nil) unseen = [[BlitMenuBar alloc] initWithTitle:@""];
    return unseen;
}

void blit_mac_menu_handler(void (*handler)(int)) {
    g_menu_handler = handler;
}

// A line between items; in the bar that is only here, an item that stands
// for one (a real one connects to the WindowServer as it is made).
static NSString* const kBlitLine = @"\x01line";

static NSMenuItem* blit_menu_line(void) {
    return NSApp != nil ? [NSMenuItem separatorItem] : [[NSMenuItem alloc] initWithTitle:kBlitLine action:nil keyEquivalent:@""];
}

static BOOL blit_menu_is_line(NSMenuItem* item) {
    return item.isSeparatorItem || [item.title isEqualToString:kBlitLine];
}

// The top-level menu of that name, made (before the Window menu, Help
// after it) if it is not there yet.
static NSMenu* blit_menu_named(NSString* name) {
    NSMenu* bar = blit_menu_bar();
    if (bar == nil) return nil;
    if ([bar class] == [NSMenu class]) object_setClass(bar, [BlitMenuBar class]);
    for (NSMenuItem* item in bar.itemArray)
        if ([item.title isEqualToString:name] && item.submenu != nil) return item.submenu;
    BlitMenu* menu = [[BlitMenu alloc] initWithTitle:name];
    NSMenuItem* top = [[NSMenuItem alloc] initWithTitle:name action:nil keyEquivalent:@""];
    top.submenu = menu;
    NSInteger at = bar.numberOfItems;
    if (![name isEqualToString:@"Help"]) {
        NSMenu* windows = [NSApp windowsMenu];
        for (NSInteger i = 0; i < bar.numberOfItems; ++i)
            if ((windows != nil && [bar itemAtIndex:i].submenu == windows) || [[bar itemAtIndex:i].title isEqualToString:@"Help"]) {
                at = i;
                break;
            }
    }
    [bar insertItem:top atIndex:at];
    if ([name isEqualToString:@"Help"]) [NSApp setHelpMenu:menu];
    return menu;
}

// A menu by its path ("Code/C and C++": the Code menu's submenu C and
// C++), made as it is first asked for (a submenu at the end of its menu).
// nil if there is no menu bar; with make NO, nil if there is no such menu.
static NSMenu* blit_menu_path(NSString* path, BOOL make) {
    NSArray<NSString*>* parts = [path componentsSeparatedByString:@"/"];
    NSMenu* m = nil;
    if (make) m = blit_menu_named(parts[0]);
    else
        for (NSMenuItem* top in blit_menu_bar().itemArray)
            if ([top.title isEqualToString:parts[0]] && top.submenu != nil) m = top.submenu;
    for (NSUInteger i = 1; m != nil && i < parts.count; ++i) {
        NSMenu* next = nil;
        for (NSMenuItem* item in m.itemArray)
            if (item.submenu != nil && [item.title isEqualToString:parts[i]]) next = item.submenu;
        if (next == nil && make) {
            next = [[BlitMenu alloc] initWithTitle:parts[i]];
            NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:parts[i] action:nil keyEquivalent:@""];
            item.submenu = next;
            [m addItem:item];
        }
        m = next;
    }
    return m;
}

void blit_mac_menu_add(const char* menu, const char* title, int id, unsigned key, unsigned mods) {
    @autoreleasepool {
        if (g_menu_target == nil) g_menu_target = [[BlitMenuTarget alloc] init];
        NSMenu* m = blit_menu_path([NSString stringWithUTF8String:menu], YES);
        if (m == nil) return;
        if (strcmp(title, "-") == 0) {
            [m addItem:blit_menu_line()];
            return;
        }
        NSString* equivalent = @"";
        if (key) {
            unichar c = (unichar)key;
            equivalent = [NSString stringWithCharacters:&c length:1];
        }
        NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:[NSString stringWithUTF8String:title] action:@selector(run:) keyEquivalent:equivalent];
        item.target = g_menu_target;
        item.tag = id;
        NSEventModifierFlags flags = 0;
        if (mods & 1) flags |= NSEventModifierFlagCommand;
        if (mods & 2) flags |= NSEventModifierFlagShift;
        if (mods & 4) flags |= NSEventModifierFlagOption;
        if (mods & 8) flags |= NSEventModifierFlagControl;
        item.keyEquivalentModifierMask = flags;
        [m addItem:item];
    }
}

static void blit_menu_key_in(NSMenu* m, NSInteger tag, NSString* equivalent, NSEventModifierFlags flags) {
    for (NSMenuItem* item in m.itemArray) {
        if (item.submenu != nil) blit_menu_key_in(item.submenu, tag, equivalent, flags);
        else if (item.target == g_menu_target && item.tag == tag) {
            item.keyEquivalent = equivalent;
            item.keyEquivalentModifierMask = flags;
        }
    }
}

void blit_mac_menu_key(int id, unsigned key, unsigned mods) {
    @autoreleasepool {
        if (blit_menu_bar() == nil) return;
        NSString* equivalent = @"";
        if (key) {
            unichar c = (unichar)key;
            equivalent = [NSString stringWithCharacters:&c length:1];
        }
        NSEventModifierFlags flags = 0;
        if (mods & 1) flags |= NSEventModifierFlagCommand;
        if (mods & 2) flags |= NSEventModifierFlagShift;
        if (mods & 4) flags |= NSEventModifierFlagOption;
        if (mods & 8) flags |= NSEventModifierFlagControl;
        blit_menu_key_in(blit_menu_bar(), id, equivalent, flags);
    }
}

void blit_mac_menu_done(void) {
    @autoreleasepool {
        if (NSApp == nil) return;
        // (Now, and again once the launch has been through the run loop:
        // the bar as macOS draws it is taken again from the menus.)
        void (^again)(void) = ^{
            NSMenu* bar = [NSApp mainMenu];
            if (bar == nil) return;
            [NSApp setMainMenu:nil];
            [NSApp setMainMenu:bar];
        };
        again();
        dispatch_async(dispatch_get_main_queue(), again);
    }
}

void blit_mac_menu_app_item(const char* starts, int id) {
    @autoreleasepool {
        if (NSApp == nil || [NSApp mainMenu].numberOfItems == 0) return;
        if (g_menu_target == nil) g_menu_target = [[BlitMenuTarget alloc] init];
        NSString* prefix = [NSString stringWithUTF8String:starts];
        NSMenu* app = [[NSApp mainMenu] itemAtIndex:0].submenu;
        for (NSMenuItem* item in app.itemArray)
            if ([item.title hasPrefix:prefix] && !item.isAlternate) {  // (not Option's "Quit and Keep Windows")
                item.target = g_menu_target;
                item.action = @selector(run:);
                item.tag = id;
            }
    }
}

void blit_mac_window_edited(void* window, int edited, const char* path) {
    @autoreleasepool {
        NSWindow* w = (__bridge NSWindow*)window;
        if (w == nil) return;
        w.documentEdited = edited ? YES : NO;
        NSURL* url = path && *path ? [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]] : nil;
        if ((url == nil) != (w.representedURL == nil) || (url != nil && ![url isEqual:w.representedURL])) w.representedURL = url;
    }
}

int blit_mac_display_rates(void* window, unsigned long long* fastest_ns, unsigned long long* slowest_ns) {
    @autoreleasepool {
        NSScreen* screen = ((__bridge NSWindow*)window).screen;
        const NSTimeInterval fastest = screen.minimumRefreshInterval, slowest = screen.maximumRefreshInterval;
        if (screen == nil || !(fastest > 0)) return 0;
        *fastest_ns = (unsigned long long)(fastest * 1e9);
        *slowest_ns = (unsigned long long)((slowest > fastest ? slowest : fastest) * 1e9);
        return 1;
    }
}

// What the display link says at each refresh. It runs in the main run loop,
// so the main thread alone reads and writes it.
@interface BlitRefresh : NSObject {
@public
    CFTimeInterval at, next;  // (seconds of the clock CLOCK_UPTIME_RAW has in nanoseconds)
}
- (void)tick:(CADisplayLink*)link;
@end

@implementation BlitRefresh
- (void)tick:(CADisplayLink*)link {
    at = link.timestamp;
    next = link.targetTimestamp;
}
@end

static BlitRefresh* g_refresh = nil;
static CADisplayLink* g_link = nil;
static __weak NSWindow* g_link_window = nil;

void blit_mac_display_run(void* window, double hz) {
    @autoreleasepool {
        NSWindow* w = (__bridge NSWindow*)window;
        if (g_refresh != nil) g_refresh->at = 0;
        if (w == nil) {
            g_link.paused = YES;
            return;
        }
        if (g_link == nil || g_link_window != w) {
            [g_link invalidate];
            if (g_refresh == nil) g_refresh = [BlitRefresh new];
            g_link = [w displayLinkWithTarget:g_refresh selector:@selector(tick:)];
            [g_link addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
            g_link_window = w;
        }
        if (!(hz > 0)) {
            g_link.paused = YES;
            return;
        }
        const float rate = (float)hz;
        g_link.preferredFrameRateRange = CAFrameRateRangeMake(rate * 2 / 3, rate, rate);
        g_link.paused = NO;
    }
}

int blit_mac_display_refresh(unsigned long long* at_ns, unsigned long long* period_ns) {
    if (g_refresh == nil || !(g_refresh->at > 0) || !(g_refresh->next > g_refresh->at)) return 0;
    *at_ns = (unsigned long long)(g_refresh->at * 1e9);
    *period_ns = (unsigned long long)((g_refresh->next - g_refresh->at) * 1e9);
    return 1;
}

// Each of a menu's items (its submenus' too) shown or not as `bits` says
// for its command (by id), then its lines tidied: none first, last or
// twice. YES if anything in it is left.
static BOOL blit_menu_show(NSMenu* menu, const char* bits, size_t n) {
    NSMenuItem* line = nil;  // (a line waiting for an item after it)
    BOOL any = NO;
    for (NSMenuItem* item in menu.itemArray) {
        if (blit_menu_is_line(item)) {
            item.hidden = YES;
            if (any) line = item;
            continue;
        }
        if (item.submenu != nil) item.hidden = blit_menu_show(item.submenu, bits, n) ? NO : YES;
        else if (item.action == @selector(run:) && item.tag >= 0) item.hidden = ((size_t)item.tag < n && bits[item.tag] == '1') ? NO : YES;
        if (item.hidden) continue;
        if (line != nil) line.hidden = NO, line = nil;
        any = YES;
    }
    return any;
}

void blit_mac_menu_show_all(const char* bits) {
    @autoreleasepool {
        const size_t n = strlen(bits);
        for (NSMenuItem* top in blit_menu_bar().itemArray) {
            if (![top.submenu isKindOfClass:[BlitMenu class]]) continue;
            top.hidden = blit_menu_show(top.submenu, bits, n) ? NO : YES;
        }
    }
}

// (The tests: blit's menu `menu` as its lines, the keys after a tab.)
char* blit_mac_menu_text(const char* menu) {
    @autoreleasepool {
        NSMutableString* out = [NSMutableString string];
        NSMenu* bar = blit_menu_bar();
        NSMenu* m = *menu == 0 ? (bar.numberOfItems > 0 ? [bar itemAtIndex:0].submenu : nil)  // "": the application's menu
                               : blit_menu_path([NSString stringWithUTF8String:menu], NO);
        if (m != nil) {
            for (NSMenuItem* item in m.itemArray) {
                if (item.hidden) continue;  // (a kind of target's the project has not)
                if (blit_menu_is_line(item)) {
                    [out appendString:@"-\n"];
                    continue;
                }
                [out appendString:item.title];
                if (item.submenu != nil) [out appendString:@" >"];
                if (item.keyEquivalent.length > 0) {
                    NSEventModifierFlags f = item.keyEquivalentModifierMask;
                    [out appendFormat:@"\t%@%@%@%@%@", (f & NSEventModifierFlagControl) ? @"^" : @"", (f & NSEventModifierFlagOption) ? @"⌥" : @"",
                                      (f & NSEventModifierFlagShift) ? @"⇧" : @"", (f & NSEventModifierFlagCommand) ? @"⌘" : @"", item.keyEquivalent.uppercaseString];
                }
                [out appendString:@"\n"];
            }
        }
        return strdup(out.UTF8String);
    }
}

int blit_mac_menu_press(const char* menu, const char* title) {
    @autoreleasepool {
        NSMenu* m = blit_menu_path([NSString stringWithUTF8String:menu], NO);
        if (m == nil) return 0;
        NSInteger i = [m indexOfItemWithTitle:[NSString stringWithUTF8String:title]];
        if (i < 0) return 0;
        NSMenuItem* item = [m itemAtIndex:i];
        if (g_menu_handler && item.action == @selector(run:)) g_menu_handler((int)item.tag);
        return 1;
    }
}

// Screen readers: the one element VoiceOver reads (what has the keyboard),
// a child of the key window's content view, which answers as the focused
// element while it is there.
@interface BlitA11yElement : NSAccessibilityElement
@property(nonatomic, copy) NSString* blitText;
@property(nonatomic) NSRange blitSelection;
@property(nonatomic) unsigned long long blitId;
@property(nonatomic, weak) NSView* blitView;
@end

@implementation BlitA11yElement
- (NSString*)accessibilityValue {
    return self.blitText ? self.blitText : @"";
}
- (NSInteger)accessibilityNumberOfCharacters {
    return (NSInteger)self.blitText.length;
}
- (NSRange)accessibilitySelectedTextRange {
    return self.blitSelection;
}
- (NSString*)accessibilitySelectedText {
    return [self accessibilityStringForRange:self.blitSelection];
}
- (NSRange)accessibilityVisibleCharacterRange {
    return NSMakeRange(0, self.blitText.length);
}
- (NSString*)accessibilityStringForRange:(NSRange)range {
    const NSUInteger n = self.blitText.length;
    if (range.location > n) return @"";
    if (range.length > n - range.location) range.length = n - range.location;
    return [self.blitText substringWithRange:range];
}
- (NSInteger)accessibilityLineForIndex:(NSInteger)index {
    NSString* t = self.blitText ? self.blitText : @"";
    const NSUInteger end = MIN((NSUInteger)MAX(index, 0), t.length);
    NSInteger line = 0;
    for (NSUInteger i = 0; i < end; ++i)
        if ([t characterAtIndex:i] == '\n') ++line;
    return line;
}
- (NSRange)accessibilityRangeForLine:(NSInteger)line {
    NSString* t = self.blitText ? self.blitText : @"";
    NSUInteger start = 0;
    for (NSInteger l = 0; l < line && start <= t.length; ++l) {
        const NSRange nl = [t rangeOfString:@"\n" options:0 range:NSMakeRange(start, t.length - start)];
        if (nl.location == NSNotFound) return NSMakeRange(t.length, 0);
        start = nl.location + 1;
    }
    const NSRange nl = [t rangeOfString:@"\n" options:0 range:NSMakeRange(start, t.length - start)];
    return NSMakeRange(start, (nl.location == NSNotFound ? t.length : nl.location + 1) - start);
}
- (NSInteger)accessibilityInsertionPointLineNumber {
    return [self accessibilityLineForIndex:(NSInteger)self.blitSelection.location];
}
- (BOOL)isAccessibilityFocused {
    return YES;
}
- (NSRect)accessibilityFrame {
    NSView* v = self.blitView;
    if (v == nil || v.window == nil) return NSZeroRect;
    return [v.window convertRectToScreen:[v convertRect:v.bounds toView:nil]];
}
- (id)accessibilityParent {
    return self.blitView;
}
@end

static BlitA11yElement* g_a11y;

// The content view's class answers with the element as its focused one
// (added to that class once; any other view of it answers as before).
static id blit_a11y_focused(id self, SEL sel) {
    if (g_a11y != nil && g_a11y.blitView == self) return g_a11y;
    IMP up = class_getMethodImplementation([NSView class], sel);
    return ((id(*)(id, SEL))up)(self, sel);
}

int blit_mac_voiceover_on(void) {
    return [[NSWorkspace sharedWorkspace] isVoiceOverEnabled] ? 1 : 0;
}

// UTF-16 units (an NSString's) of the first `bytes` bytes of UTF-8 text.
static NSUInteger blit_utf16_of(const char* text, unsigned long long bytes) {
    NSUInteger units = 0;
    for (unsigned long long i = 0; i < bytes && text[i]; ++i) {
        const unsigned char c = (unsigned char)text[i];
        if ((c & 0xC0) == 0x80) continue;  // (a continuation byte)
        units += c >= 0xF0 ? 2 : 1;        // (past the first plane: a surrogate pair)
    }
    return units;
}

void blit_mac_a11y_focus(unsigned long long id, int kind, const char* name, const char* description, const char* text, unsigned long long caret,
                         unsigned long long sel0, unsigned long long sel1, int editable) {
    @autoreleasepool {
        NSWindow* w = NSApp.keyWindow ? NSApp.keyWindow : NSApp.mainWindow;
        NSView* v = w.contentView;
        if (v == nil) return;
        static NSString* last_text;
        static char* last_utf8;
        if (text) {
            free(last_utf8);
            last_utf8 = strdup(text);
            last_text = [NSString stringWithUTF8String:text];
            if (last_text == nil) last_text = @"";
        }
        const BOOL fresh = g_a11y == nil || g_a11y.blitId != id || g_a11y.blitView != v;
        if (g_a11y == nil) g_a11y = [[BlitA11yElement alloc] init];
        if (g_a11y.blitView != v) {
            static Class added;
            if (added != [v class]) {
                added = [v class];
                class_replaceMethod(added, @selector(accessibilityFocusedUIElement), (IMP)blit_a11y_focused, "@@:");
            }
            g_a11y.blitView = v;
            [v setAccessibilityChildren:@[ g_a11y ]];
        }
        g_a11y.accessibilityRole = kind == 2 ? NSAccessibilityTextFieldRole : kind >= 3 ? NSAccessibilityStaticTextRole : NSAccessibilityTextAreaRole;
        g_a11y.accessibilityLabel = [NSString stringWithUTF8String:name ? name : ""];
        g_a11y.accessibilityHelp = description && *description ? [NSString stringWithUTF8String:description] : nil;
        g_a11y.accessibilityEnabled = YES;
        NSString* role = NSAccessibilityRoleDescription(g_a11y.accessibilityRole, nil);
        g_a11y.accessibilityRoleDescription = kind <= 1 && !editable ? [role stringByAppendingString:@", read only"] : role;
        const BOOL changed = text != NULL && ![g_a11y.blitText isEqualToString:last_text];
        g_a11y.blitText = last_text ? last_text : @"";
        const char* t = last_utf8 ? last_utf8 : "";
        const NSUInteger lo = blit_utf16_of(t, sel1 > sel0 ? sel0 : caret), hi = blit_utf16_of(t, sel1 > sel0 ? sel1 : caret);
        const NSRange sel = NSMakeRange(lo, hi - lo);
        const BOOL moved = !NSEqualRanges(sel, g_a11y.blitSelection);
        g_a11y.blitSelection = sel;
        g_a11y.blitId = id;
        if (fresh) NSAccessibilityPostNotification(g_a11y, NSAccessibilityFocusedUIElementChangedNotification);
        else if (changed) NSAccessibilityPostNotification(g_a11y, NSAccessibilityValueChangedNotification);
        if (!fresh && moved) NSAccessibilityPostNotification(g_a11y, NSAccessibilitySelectedTextChangedNotification);
    }
}

void blit_mac_a11y_announce(const char* text, int urgent) {
    @autoreleasepool {
        NSString* said = [NSString stringWithUTF8String:text ? text : ""];
        if (said.length == 0 || NSApp == nil) return;
        NSAccessibilityPostNotificationWithUserInfo(NSApp, NSAccessibilityAnnouncementRequestedNotification, @{
            NSAccessibilityAnnouncementKey : said,
            NSAccessibilityPriorityKey : @(urgent ? NSAccessibilityPriorityHigh : NSAccessibilityPriorityMedium)
        });
    }
}
