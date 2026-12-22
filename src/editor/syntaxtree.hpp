#pragma once
// Compilers' syntax trees, as the tab beside a file shows them: the parts
// every adapter for one shares (an IrAdapter whose `tree` is given, ir.hpp;
// each in a file of its own: irclangast.cpp, irgcctree.cpp). An adapter reads
// its compiler's dump into SyntaxNodes, each with the piece of the source it
// is of, and what is here writes them out, one a line under its parent, and
// reads that text back for its colours, folds and names.
//
// A line is KIND, then #N where other nodes name this one, then what the
// compiler says of it, where #N is the node so numbered:
//
//     VarDecl #3 used s 'int' cinit
//       IntegerLiteral 'int' 0
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "ir.hpp"

namespace blit {

// The source a tree is of, in tokens: a compiler names a place by its line
// and column (where a token starts), and what is lit is the text from there.
class SourceCode {
public:
    static constexpr u32 kNone = ~0u;
    enum Kind : u8 { kWord, kNumber, kString, kMark };
    struct Token {
        u32 at = 0, to = 0;
        u32 match = kNone;  // a bracket's other one
        Kind kind = kMark;
    };
    explicit SourceCode(std::string_view text);

    std::string_view text() const { return text_; }
    const std::vector<Token>& tokens() const { return tokens_; }
    std::string_view word(u32 token) const { return token < tokens_.size() ? text_.substr(tokens_[token].at, tokens_[token].to - tokens_[token].at) : std::string_view(); }
    u32 offset(u32 line, u32 col) const;  // both from 1, the column in bytes (kNone: not in the text)
    IrPlace place(u32 offset) const;
    u32 token_at(u32 offset) const;       // the token there (kNone: none is)
    u32 token_from(u32 offset) const;     // the first that starts there or after (tokens().size(): none)
    u32 end_of(u32 offset) const;         // where the token there ends
    u32 statement_end(u32 offset) const;  // where the statement a place is in ends, its ; left out

private:
    std::string_view text_;
    std::vector<u32> lines_;
    std::vector<Token> tokens_;
};

struct SyntaxNode {
    u32 depth = 0;
    std::string text;
    u32 from = SourceCode::kNone, to = SourceCode::kNone;  // its piece of the source (bytes; from kNone: not known, or not in this file)
    bool placed() const { return from != SourceCode::kNone; }
};

// The nodes, parents before their children, as the tab has them. A node with
// no place of its own has its parent's. (`places`: each one's place written after it.)
IrShown syntax_tree_shown(const std::vector<SyntaxNode>& nodes, const SourceCode& source, bool places);
// That text read (an adapter's `read`). `symbol`: a kind as the outline has
// it (a language server's SymbolKind), 0 for one it leaves out.
void syntax_tree_read(std::string_view text, IrReader& out, u8 (*symbol)(std::string_view kind));

}  // namespace blit
