#pragma once
// A notification of the system's own, for what ends while blit is behind
// another window (a task, for now). On macOS, blit.app's own through the
// notification centre (UserNotifications, src/gpu/macapp.m); a blit that is no
// app bundle (a build folder's), through osascript's display notification.
// On Linux, the desktop's, freedesktop's Notify over D-Bus: through gdbus,
// else notify-send, found on PATH (no D-Bus library is linked). Handed over
// on a thread of its own: the caller never waits.
#include <functional>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

// focus: a tab's id, for a click on the notification to bring blit to
// the front with that tab (0: none; a click just comes to blit).
void system_notify(const std::string& title, const std::string& body, u64 focus = 0);
// What a click on one that named a tab does (called on another thread):
// blit's to set at its start, and to take back (nullptr) before what it
// uses is gone: once that returns, none is being told.
void system_notify_on_click(std::function<void(u64)> fn);
// The program that hands one over, with its words, as found on PATH now
// (empty: there is none; on macOS, what is used outside an app bundle).
std::vector<std::string> notify_command(const std::string& title, const std::string& body);
// The program one would be handed over with, where none is on PATH and one
// is needed (blit.app has its own way): its name ("notify-send",
// "osascript"), else "".
std::string notify_missing();
// (Tests.) Those still being handed over, waited for (5 s at most).
void system_notify_wait();

}  // namespace blit
