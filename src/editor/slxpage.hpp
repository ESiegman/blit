#pragma once
// A Simulink model's page (a diagram tab's: diagrampage.hpp). Each system's
// blocks and their connections drawn, a subsystem's block going into its
// system's diagram, each block's parameters said when it is chosen and
// listed in its tables. Marked on it: every block's sample time (an outline
// a rate, its text), the algebraic loops in red, the code generated from a
// block, which it goes to, and, for a model whose fixed-point run was
// compared with a floating-point one, how each signal did: the blocks where
// they come apart in red, those it goes on to in amber, the rest in green,
// each with a plot of both runs and of the error.
#include <string>
#include <vector>

#include "diagrampage.hpp"
#include "fixcompare.hpp"
#include "gencode.hpp"
#include "slx.hpp"
#include "slxflow.hpp"

namespace blit {

// A fixed-point run and a floating-point one, compared.
struct SlxCompared {
    std::string what;  // "sim, as designed and in double", "fixed.csv and float.csv"
    std::vector<FixSignal> signals;
    std::vector<FixResult> results;  // each signal's
};
SlxCompared slx_compare(std::vector<FixSignal> signals, const FixTolerance& tol, std::string what);

// The block each signal leaves (SlxFlow's numbers; ~0: none of the model's):
// by its number, else a column's name as a block's path or, where only one
// has it, its name ("Kp", "Controller/Kp", "Kp:2" for its second output).
std::vector<size_t> slx_signal_blocks(const SlxModel& m, const SlxFlow& flow, const std::vector<FixSignal>& signals);
// The signals too far apart that no signal upstream of them was before
// them: where the runs come apart.
std::vector<size_t> slx_first_apart(const SlxFlow& flow, const SlxCompared& c, const std::vector<size_t>& blocks);

// A block's id on the page, from its number in the model.
std::string slx_node_id(const std::string& sid);
// `chosen`: a block (SlxFlow's), or ~0. `compared` may be null.
DiagramPage slx_page(const SlxModel& m, const SlxFlow& flow, const GenLinks& links, const SlxCompared* compared, const std::string& path, size_t chosen = ~size_t{0});
// Two tables of signals that are no model's: each signal a box of its own.
DiagramPage fix_page(const SlxCompared& c);
// "2 of 5 signals too far apart, first Kp, which drifts from 0.34 s: …", for a message.
std::string fix_summary(const SlxCompared& c, const std::vector<std::string>& names, const std::vector<size_t>& first);

}  // namespace blit
