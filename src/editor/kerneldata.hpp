#pragma once
// Data shared by kernels and blit: what is run in a kernel (its text here,
// a language each) so that its data frames are listed, shown a block of
// rows at a time, queried where they are by DuckDB (a SQL cell), and shared
// with other languages' kernels in buffers that all of them and blit map
// into memory: Arrow's own files, in memory where the machine has a folder
// for that (/dev/shm). A frame is so queried and shown with no copy made of
// it; one that another kernel's query names is written to a buffer once,
// however many then read it.
//
// The helper (kernel.cpp) runs Python's text itself, or gives a Jupyter
// kernel its language's. Each defines one function, called with what is
// asked and a line of JSON, that answers with another:
//
//   frames    which of these names are frames there, how large, and whether
//             SQL can be run there ("missing": what it lacks)
//   share     a frame written to a buffer (nothing, where it is of one)
//   bind      a name given a buffer's rows, mapped
//   sql       statements run over the frames they name, and over buffers;
//             the last one's rows written to a buffer
//   value     a frame, or a buffer, kept for the table view
//   table_*   which then asks for its rows (kerneltable.hpp)
//
// So a language more is one more text here, and a row in the helper's
// DATA_LANGUAGES.
#include <string_view>

namespace blit {

std::string_view kernel_data_python();
std::string_view kernel_data_r();

}  // namespace blit
