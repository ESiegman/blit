#pragma once
// "Go to the port's declaration in the RTL", "Show the pins" and "Read the
// part's pins from Vivado" (apppins.cpp): a feature of its own, through
// AppCore.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "appcore.hpp"

namespace blit {

struct CompletionItem;
struct HdlIndex;
struct HdlModule;
struct HdlPlace;
struct PinCell;

class PinsFeature {
public:
    explicit PinsFeature(AppCore& core) : core_(core) {}
    void show();
    void saved(const std::string& path);  // (a constraint file opened or saved: the checks again)
    bool xdc_port_info(u64 off, std::vector<std::string>* lines, HdlPlace* at);
    bool xdc_goto_port(bool say);
    void xdc_items(std::vector<CompletionItem>* out);
    bool key(const SDL_KeyboardEvent& k);
    bool mouse_up();  // (a port's row dragged onto a ball or a board's element)
    void from_vivado();
    bool busy() const;
    std::string pintab_dump();

private:
    struct PinsUi;
    bool prepare(std::string* why);
    const HdlModule* xdc_top(std::shared_ptr<const HdlIndex>* keep);
    void read_all();
    void fill(i64 line);
    bool ball_here(u32* row, u32* col);
    void info();
    bool is_tab(const Doc& d) const;
    void assign_here(std::string pin, std::string port = {}, bool asked = false);  // (by value: the package it names is read again inside; port: the one chosen; asked: put there even if another is on it)
    const PinCell* cell_at(u64 off);
    void fetch(const std::string& part);  // a 7-series part's pins from prjxray-db
    AppCore& core_;
    std::shared_ptr<PinsUi> pinsui_;
};

}  // namespace blit
