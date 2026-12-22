#pragma once
// Postfix completion: `expr.if`, `expr.for`, `expr.ret` and the like, typed
// after an expression and rewritten around it. What is offered is data
// (postfix.cpp's kTemplates: a row a template, for the languages it names,
// and one's own from blit.postfix); how far back the expression goes is read
// from the text's tokens (codetext.hpp), so that it needs neither a grammar
// nor a line that parses. The list is applsp.cpp's, with the server's.
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct PostfixTemplate {
    // What of the text before the dot it takes, and where it is offered.
    enum Takes : u8 {
        kValue,      // what the dot is on: b.c() of `a + b.c().not`
        kStatement,  // the whole expression, `a + b.c()`, where that is all of a statement so far
        kWhole,      // the whole expression, wherever it is (Rust's `let x = a == b.if`)
    };
    std::string name;   // what is typed after the dot
    std::string langs;  // between spaces ("": every language)
    // A snippet (snippet.hpp) in which $EXPR is the expression, without
    // brackets that are round all of it, and $OPERAND the same as an operand,
    // in brackets where it has an operator of its own ("!$OPERAND").
    std::string body;
    std::string desc;
    Takes takes = kValue;
    std::string also{};  // other names a language server has for the same, between spaces
};

// One to offer: its snippet with the expression in it, in place of the text
// from `from` to the end of what is typed after the dot.
struct PostfixOffer {
    std::string name, body, desc, also;
    u64 from = 0;
    bool statement = false;
    bool member = false;  // (the text has a .name of its own elsewhere: a member's, perhaps)
};

// What goes with the expression at the end of `text`, which ends in the dot
// after it: one's own first, in place of blit's of the same name. None after
// a number, in a comment or a string, or where nothing comes before the dot.
std::vector<PostfixOffer> postfix_offers(std::string_view text, std::string_view lang, std::span<const PostfixTemplate> own = {});

// Whether a server's completion is the same template: a snippet (`kind`, the
// protocol's CompletionItemKind) of its name, or of another it goes by.
bool postfix_same(std::string_view name, std::string_view also, std::string_view label, u8 kind);

}  // namespace blit
