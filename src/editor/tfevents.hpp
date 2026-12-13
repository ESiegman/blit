#pragma once
// TensorBoard's logs read without TensorFlow: an events file
// (events.out.tfevents.*) is TFRecords, each an Event protobuf; its
// scalars are a summary value's simple_value (PyTorch's SummaryWriter,
// TF1) or a scalar tensor's (TF2's tf.summary.scalar). Taken into a table
// of the runs' scalars by step, for the table view to plot.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct TfScalar {
    std::string tag;
    i64 step = 0;
    double wall = 0;   // seconds since the epoch
    double value = 0;
};

// The scalars in an events file's bytes, in order. False (and why) where
// they are not TFRecords; a record cut short at the end (a run still
// writing) ends them, and is not an error.
bool tf_scalars(std::string_view bytes, std::vector<TfScalar>* out, std::string* why);

// A run's scalars: its name (its folder under the logs'), and them.
struct TfRun {
    std::string name;
    std::vector<TfScalar> scalars;
};

// The runs as a CSV: a row for each step any of them logged, the step
// first, then a column for each run's tag ("run/tag"; the tag alone for
// one run), empty where it logged none at that step (the last value
// logged at a step, where it logged more than one).
std::string tf_table_csv(const std::vector<TfRun>& runs);

}  // namespace blit
