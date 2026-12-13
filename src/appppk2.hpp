#pragma once
// "Record the board's current with a PPK2…", "Stop recording the PPK2" and
// "Show the energy per region (the PPK2's logic inputs)" (appppk2.cpp): a
// feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class Ppk2Feature {
public:
    explicit Ppk2Feature(AppCore& core) : core_(core) {}
    void record();
    void stop();
    void done();
    void energy();
    bool busy() const;  // (its helper starting, or a dump written to: its tab reads on, once it is on show)

private:
    struct Ppk2Ui;
    void start(bool source, int mv);
    AppCore& core_;
    std::shared_ptr<Ppk2Ui> ui_;
};

}  // namespace blit
