#pragma once
// Test data and lookup tables generated from a recipe (datagen.hpp):
// "Generate a table or test data…" and "Generate the file's data again"
// (appdatagen.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include <string>

#include "bufferaccess.hpp"
#include "status.hpp"

namespace blit {

struct Doc;
enum class GenAs : u8;

class DatagenFeature {
public:
    DatagenFeature(BufferAccess& docs, Status& status) : docs_(docs), status_(status) {}
    // A recipe asked for (that of the data at the cursor, to change it; else
    // one to start from) and its data put in; `recipe`: that one, not asked.
    void open(const std::string& recipe = {});
    void again();  // every recipe in the file made again

private:
    void ask(const std::string& recipe, const std::string& wrong = {});
    void make(const std::string& recipe);
    GenAs form(const Doc& d);  // the form that goes in a file
    Doc* writable();           // the document in front if data can go in it (else null)
    BufferAccess& docs_;
    Status& status_;
};

}  // namespace blit
