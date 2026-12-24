#pragma once
// Values in the text: a number, a Base64 text or a JWT decoded for the hover
// and changed in any of its forms, a number's base cycled, and the
// calculator (appnumber.cpp): a feature of its own, through the parts of
// AppCore it takes.
#include "bufferaccess.hpp"
#include "lspaccess.hpp"
#include "status.hpp"

namespace blit {

class NumberFeature {
public:
    NumberFeature(BufferAccess& docs, Status& status) : docs_(docs), status_(status) {}
    ValueHover hover(u64 off) const;  // (what is there, each way)
    void edit(u64 off, int form);     // (typed anew in that form; -1: the form chosen from a list)
    void edit();                      // "Change the value here in any form…"
    void cycle();
    void calc_open(const std::string& expr);

private:
    void form_typed(u64 doc, u64 revision, u64 off, int form);
    BufferAccess& docs_;
    Status& status_;
};

}  // namespace blit
