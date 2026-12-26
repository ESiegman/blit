#pragma once

// The application around blit on macOS (src/gpu/macapp.m), from C and C++.

#ifdef __cplusplus
extern "C" {
#endif

// blit comes to the front (the running blit's side, when files are handed
// to it).
void blit_mac_activate(void);

// Whether the system's accessibility settings ask for less motion
// ("Reduce motion").
int blit_mac_reduce_motion(void);

// The blit of this program that is running is brought to the front by the
// system, as a click in the Dock would (the side of the `blit` run in a
// terminal; it has a say the running blit has not). Only when the program
// is inside an app bundle; false otherwise.
int blit_mac_front_bundle(const char* program);

// That running blit, by its process (two can be up: the Notes window is one
// of its own), brought to the front; from the one in front, which lets it
// (macOS 14's yieldActivation), or from a terminal. False if it did not
// come forward: the bundle's way is left then. Not the main thread's.
int blit_mac_front_process(int pid);

// A notification from blit.app through the system's notification centre
// (asked leave to, the first time; waits for the answer, so not on the
// main thread). False when blit is no app bundle, or the system would not
// take it (then osascript's is the way, src/editor/notify.cpp); true when it was
// shown, or notifications were turned off for blit.
int blit_mac_notify(const char* title, const char* body);
// The same, kept with `focus` (a tab's id): a click on it calls
// blit_mac_notification_clicked(focus) (notify.cpp), on the main thread.
int blit_mac_notify_for(const char* title, const char* body, unsigned long long focus);

// The menu bar: blit's commands in File, Edit, View, Go, Run... and Help
// menus (made as the first item goes in each; "Code/C and C++" a
// submenu of Code, made as its first item goes in), the keys each has shown
// beside it but left to the window. A click calls the handler with the
// item's id (on the main thread, while events are being read). key: the
// character Cocoa shows (a letter, or NSF5FunctionKey and the like), 0
// none; mods: 1 Cmd, 2 Shift, 4 Option, 8 Control. A title of "-" is a
// separator.
void blit_mac_menu_handler(void (*handler)(int id));
void blit_mac_menu_add(const char* menu, const char* title, int id, unsigned key, unsigned mods);
// Every item of blit's command `id`: its key equivalent now (key 0: none).
void blit_mac_menu_key(int id, unsigned key, unsigned mods);
// The application menu's item whose title starts so ("Settings", "Quit")
// runs blit's command `id`: Quit asks about unsaved changes as Cmd+Q does.
void blit_mac_menu_app_item(const char* starts, int id);
// The menus made: the menu bar shown again with them (one drawn while the
// app came to the front, before they were added, showed blit and Window only).
void blit_mac_menu_done(void);
// (The tests.) The items of a menu, a line each ("-" a separator), the
// keys shown after a tab ("Save\t⌘S"; menu "": the application's menu); malloc'd. And an item clicked:
// false if there is no such item.
char* blit_mac_menu_text(const char* menu);
// blit's items shown or hidden, each as bits[its id] says ('1' shown: a
// command for a kind of target the project has not, or for a place the
// keyboard is not, hidden); the lines tidied (none first, last or twice)
// and a menu (or submenu) with nothing left in it hidden.
void blit_mac_menu_show_all(const char* bits);
int blit_mac_menu_press(const char* menu, const char* title);

// The window (its NSWindow) shown as having unsaved changes or not, the
// system's way (the dot in its close button), and the file it shows
// (Cmd-click on its title): "" or null, none.
void blit_mac_window_edited(void* window, int edited, const char* path);

// The display a window (its NSWindow) is on: the time of its fastest and of
// its slowest refresh, in nanoseconds (the same but on a ProMotion or
// Adaptive-Sync display). False: not known.
int blit_mac_display_rates(void* window, unsigned long long* fastest_ns, unsigned long long* slowest_ns);
// Frames are to follow one another in the window, `hz` a second (its
// display link runs: a display whose rate varies is kept at that one), or
// no more of them (0: the link rests, and such a display slows down).
void blit_mac_display_run(void* window, double hz);
int blit_mac_tick_log(int i, double out[4]);  // (an experiment, not to stay)
// The display's last refresh, on now_ns()'s clock, and the time from it to
// the next, as the running link last told while events were read. False:
// it has told nothing since it was started.
int blit_mac_display_refresh(unsigned long long* at_ns, unsigned long long* period_ns);

// Screen readers (VoiceOver), src/editor/atspi.cpp's A11y on macOS: whether
// VoiceOver is on; the thing that has the keyboard, as one accessibility
// element in the key window (kind: 0 a file's text, 1 a terminal, 2 a box
// typed in, 3 a list's row, 4 a label; text NULL: the same as last time;
// caret and selection in UTF-8 bytes of the text); a message read out
// (urgent: an error's, at once). On the main thread.
int blit_mac_voiceover_on(void);
void blit_mac_a11y_focus(unsigned long long id, int kind, const char* name, const char* description, const char* text, unsigned long long caret,
                         unsigned long long sel0, unsigned long long sel1, int editable);
void blit_mac_a11y_announce(const char* text, int urgent);

#ifdef __cplusplus
}
#endif
