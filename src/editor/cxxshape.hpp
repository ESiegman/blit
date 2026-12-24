#pragma once
// C++ by its words and brackets alone, with no compiler: where the
// statements of its functions start and end, where its lambdas are, and
// which declaration of a namespace a place is in. For what changes the text
// around a place a compiler named (cxxexpand.cpp). Tokens are SourceCode's,
// those of preprocessor lines passed over.
#include <vector>

#include "common.hpp"
#include "syntaxtree.hpp"

namespace blit {

class CxxShape {
public:
    static constexpr u32 kNone = SourceCode::kNone;
    struct Statement {
        u32 from = 0, to = 0;  // tokens: its first, and past its last
        bool direct = false;   // of a block itself, not of an if, a loop or a label in it
    };
    struct Lambda {
        u32 open = kNone, close = kNone;          // [ and ]
        u32 types = kNone, types_end = kNone;     // < and > of its template parameters
        u32 params = kNone, params_end = kNone;   // ( and )
        u32 body = kNone, body_end = kNone;       // { and }
    };
    explicit CxxShape(const SourceCode& code);

    // The smallest statement a token is in (`direct`: that a declaration can be put before); null: none.
    const Statement* statement_at(u32 token, bool direct) const;
    // The first token of the declaration of a namespace, or of the file, that a token is in (kNone: none).
    u32 declaration_at(u32 token) const;
    const Lambda* lambda_at(u32 open) const;       // the one whose [ is a token
    const Lambda* lambda_of_body(u32 close) const;  // the one whose body's } is
    // The token after one, preprocessor lines passed over.
    u32 next(u32 token) const;

private:
    bool is(u32 t, std::string_view w) const { return code_.word(t) == w; }
    u32 match(u32 t, u32 end) const;
    u32 angles(u32 t, u32 end) const;
    u32 first(u32 t) const { return directive_.empty() || t >= directive_.size() || !directive_[t] ? t : next(t); }
    void scope(u32 t, u32 end, bool in_class);
    u32 declaration(u32 t, u32 end);
    void block(u32 open, u32 close);
    u32 statement(u32 t, u32 end, bool direct);
    u32 simple(u32 t, u32 end);
    void scan(u32 t, u32 end);
    u32 lambda(u32 t, u32 end);

    const SourceCode& code_;
    std::vector<bool> directive_;
    std::vector<Statement> statements_;
    std::vector<Lambda> lambdas_;
    std::vector<Statement> declarations_;
    int deep_ = 0;
};

}  // namespace blit
