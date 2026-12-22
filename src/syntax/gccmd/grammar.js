/**
 * GCC's machine descriptions (.md in a GCC tree) for tree-sitter: written
 * for blit, as no grammar of them was found. What GCC's own reader takes
 * (gcc/read-md.cc, read-rtl.cc): lists, vectors, strings with <attribute>
 * parts, and C code in braces.
 *
 * src/syntax/gccmd/generate.sh makes parser.c from it.
 */
/// <reference types="tree-sitter-cli/dsl" />

const PATTERNS = ['define_insn', 'define_expand', 'define_insn_and_split', 'define_insn_and_rewrite', 'define_split', 'define_peephole',
  'define_peephole2', 'define_subst', 'define_cond_exec'];
const ATTRIBUTES = ['define_attr', 'define_mode_attr', 'define_code_attr', 'define_int_attr', 'define_subst_attr', 'define_enum_attr', 'define_asm_attributes'];
const ITERATORS = ['define_mode_iterator', 'define_code_iterator', 'define_int_iterator'];
const OPERANDS = ['define_predicate', 'define_special_predicate', 'define_constraint', 'define_register_constraint', 'define_memory_constraint',
  'define_special_memory_constraint', 'define_relaxed_memory_constraint', 'define_address_constraint'];
const CONSTANTS = ['define_constants', 'define_c_enum', 'define_enum'];
const PIPELINES = ['define_automaton', 'define_cpu_unit', 'define_query_cpu_unit', 'define_insn_reservation', 'define_reservation', 'define_bypass',
  'define_delay', 'exclusion_set', 'presence_set', 'final_presence_set', 'absence_set', 'final_absence_set', 'automata_option'];

module.exports = grammar({
  name: 'gccmd',
  extras: $ => [/\s/, $.comment, $.block_comment],
  word: $ => $.symbol,
  rules: {
    description: $ => repeat(choice(
      $._expression,
      $.include,
      ...['pattern', 'attribute', 'iterator', 'operand', 'constant', 'pipeline'].map(k => $[k + '_definition']),
    )),

    include: $ => seq('(', 'include', field('path', $.string), ')'),

    pattern_definition: $ => definition($, PATTERNS),
    attribute_definition: $ => definition($, ATTRIBUTES),
    iterator_definition: $ => definition($, ITERATORS),
    operand_definition: $ => definition($, OPERANDS),
    constant_definition: $ => definition($, CONSTANTS),
    pipeline_definition: $ => definition($, PIPELINES),

    _expression: $ => choice($.string, $.symbol, $.number, $._nested),
    _nested: $ => choice($.list, $.vector, $.template_block, $.code_block),

    // (plus:SI (reg:SI 1) (const_int 2)): what it is, its mode, its operands.
    list: $ => seq('(', optional(seq(
      choice(field('code', $.symbol), $.string, $.number, $._nested),
      optional(seq(token.immediate(':'), field('mode', alias(choice($.symbol, $.number), $.mode)))),
      repeat($._expression))), ')'),
    vector: $ => seq('[', repeat($._expression), ']'),

    string: $ => seq('"', repeat(choice($.string_content, $.escape, $.substitution, alias(token.immediate('<'), $.string_content))), token.immediate('"')),
    string_content: _ => token.immediate(prec(1, /[^"\\<]+/)),
    escape: _ => token.immediate(/\\(.|\r?\n)/),
    // <mode>, <GPR:mode>: an iterator's attribute, put in as the pattern is copied.
    substitution: _ => token.immediate(prec(2, /<[A-Za-z_][A-Za-z0-9_]*(:[A-Za-z0-9_]+)?>/)),

    // {@ [cons: =r, r] ...}: assembly with a line an alternative; { ... }: C.
    template_block: $ => seq('{@', repeat($._braced), '}'),
    code_block: $ => seq('{', repeat($._braced), '}'),
    _braced: $ => choice($._braced_text, $._braced_escape, $._braces),
    _braces: $ => seq(token.immediate('{'), repeat($._braced), '}'),
    _braced_text: _ => token.immediate(prec(3, /[^{}\\]+/)),
    _braced_escape: _ => token.immediate(prec(3, /\\(.|\r?\n)/)),

    number: _ => token(prec(1, /-?(0[xX][0-9a-fA-F]+|[0-9]+)/)),
    symbol: _ => /([^\s()\[\]{}";:<>]|<[A-Za-z0-9_:]+>)+/,

    comment: _ => token(/;[^\n]*/),
    block_comment: _ => token(prec(2, /\/\*([^*]|\*+[^*\/])*\*+\//)),
  },
});

// (define_insn "addsi3" ...): the kind, the name where it has one (a split
// starts with its pattern, a bypass with a number), and the rest.
function definition($, kinds) {
  return seq('(', field('kind', alias(choice(...kinds), $.definer)), optional(choice(
    seq(field('name', choice($.string, $.symbol)), repeat($._expression)),
    seq(choice($.number, $._nested), repeat($._expression)))), ')');
}
