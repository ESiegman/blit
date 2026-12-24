#include "owngrammars.hpp"

extern "C" const TSLanguage* tree_sitter_gccmd(void);
extern "C" const TSLanguage* tree_sitter_http(void);
extern "C" const TSLanguage* tree_sitter_sql(void);

namespace blit {

namespace {

// GCC's machine descriptions. (A later pattern wins over an earlier one.)
constexpr std::string_view kGccMdHighlights = R"scm(
(symbol) @variable
(number) @number
(string) @string
(escape) @string.escape
(template_block) @string.special
(list code: (symbol) @function)
(list code: (symbol) @function.builtin
  (#any-of? @function.builtin "match_operand" "match_scratch" "match_dup" "match_operator" "match_op_dup" "match_parallel" "match_par_dup"
   "match_test" "match_code"))
(list code: (symbol) @keyword.conditional
  (#any-of? @keyword.conditional "if_then_else" "cond" "and" "ior" "not" "eq_attr" "eq" "ne"))
(list code: (symbol) @keyword
  (#any-of? @keyword "set" "clobber" "use" "parallel" "sequence" "unspec" "unspec_volatile" "set_attr" "set_attr_alternative" "const_string"))
(mode) @type
(iterator_definition name: (_) @type)
(iterator_definition (vector (symbol) @type))
(iterator_definition (vector (list code: (symbol) @type)))
(attribute_definition name: (_) @property)
(attribute_definition (vector (list code: (symbol) @type)))
(constant_definition name: (_) @constant)
(constant_definition (vector (symbol) @constant))
(constant_definition (vector (list code: (symbol) @constant)))
((symbol) @constant
  (#lua-match? @constant "^[A-Z][A-Z0-9_]+$"))
(pattern_definition name: (_) @function)
(operand_definition name: (_) @function)
(pipeline_definition name: (_) @label)
(string (substitution) @type)
((symbol) @type
  (#lua-match? @type "^<.*>$"))
(definer) @keyword.function
"include" @keyword.import
["(" ")" "[" "]"] @punctuation.bracket
(comment) @comment
(block_comment) @comment
)scm";

constexpr std::string_view kGccMdInjections = R"scm(
((code_block) @injection.content
  (#set! injection.language "cpp"))
)scm";

// SQL, SQLite's and PostgreSQL's alike.
constexpr std::string_view kSqlHighlights = R"scm(
(identifier) @variable
(quoted_name) @variable
(member name: (identifier) @property)
(member name: (quoted_name) @property)
(call function: (identifier) @function.call)
(keyword) @keyword
(type) @type
(null) @constant.builtin
(boolean) @boolean
(string) @string
(dollar_string) @string
(number) @number
(parameter) @variable.parameter
(operator) @operator
["(" ")" "[" "]"] @punctuation.bracket
["," "." ";"] @punctuation.delimiter
(comment) @comment
(block_comment) @comment
)scm";

// Network requests as text.
constexpr std::string_view kHttpHighlights = R"scm(
(separator) @label
(message_separator) @label
(comment) @comment
(definition name: (name) @variable)
(definition value: (value) @string)
(method) @keyword
(target) @string.special
(header name: (header_name) @property)
(header value: (value) @string)
(variable) @variable.parameter
["@" "=" ":"] @punctuation.delimiter
)scm";

constexpr std::string_view kHttpInjections = R"scm(
((body) @injection.content
  (#lua-match? @injection.content "^%s*[{%[]")
  (#set! injection.language "json"))
)scm";

constexpr OwnGrammar kOwn[] = {
    {"gccmd", tree_sitter_gccmd, kGccMdHighlights, kGccMdInjections},
    {"http", tree_sitter_http, kHttpHighlights, kHttpInjections},
    {"sql", tree_sitter_sql, kSqlHighlights, {}},
};

}  // namespace

const OwnGrammar* own_grammar(std::string_view name) {
    for (const OwnGrammar& g : kOwn)
        if (g.name == name) return &g;
    return nullptr;
}

}  // namespace blit
