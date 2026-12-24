/**
 * TLA+ for tree-sitter, written for blit: a module by its definitions and
 * their words, not by its expressions' rules (whose lists of /\ and \/ go by
 * their columns), so that a half-typed one keeps its colours. PlusCal, in the
 * comment it is written in, and what a TLC configuration file (.cfg) says
 * are read too.
 *
 * src/syntax/tlaplus/generate.sh makes parser.c from it.
 */
/// <reference types="tree-sitter-cli/dsl" />

const KEYWORDS = `INSTANCE WITH IF THEN ELSE CASE OTHER CHOOSE EXCEPT DOMAIN SUBSET UNION ENABLED UNCHANGED LAMBDA
  PROOF BY OBVIOUS OMITTED QED SUFFICES HAVE TAKE WITNESS PICK DEFINE DEF DEFS USE HIDE PROVE NEW STATE
  ACTION TEMPORAL ONLY`;
// What starts a unit of a module.
const UNITS = `EXTENDS CONSTANT CONSTANTS VARIABLE VARIABLES ASSUME ASSUMPTION AXIOM THEOREM PROPOSITION LEMMA COROLLARY LOCAL RECURSIVE`;
const PLUSCAL = `variables variable define macro procedure process fair begin end algorithm if then elsif else while
  do either or with await when skip goto call return assert print`;
const any = words => token(new RustRegex('(' + words.split(/\s+/).join('|') + ')'));

// A comment with others inside it, as many deep as `deep`.
const inside = deep => {
  const plain = [/[^*(]/, /\*+[^*()]/, /\*+\(+[^*(]/, /\(+[^*(]/];
  return seq('(*', repeat(choice(...plain, ...(deep ? [seq(/\**\(*/, inside(deep - 1))] : []))), /\*+\)/);
};

module.exports = grammar({
  name: 'tlaplus',
  extras: $ => [/\s/, $.comment, $.block_comment],
  word: $ => $.identifier,
  conflicts: $ => [[$.function_definition], [$.statement]],
  rules: {
    source_file: $ => repeat(choice($.module_definition, $.statement, $._item)),
    module_definition: $ => seq($.rule, 'MODULE', field('name', $.identifier), field('body', $.rule), repeat(choice($.module_definition, $.statement, $.function_definition, $.pluscal, $.rule)), $.end),
    statement: $ => seq(alias($.unit, $.keyword), repeat($._item)),
    unit: _ => any(UNITS),

    // Name(a, b) == what it is, up to the next one (f[x \in S] == too).
    // (The body fields are what the outline looks for. `==` read as two `=` would go on with what is before: this is what is meant.)
    function_definition: $ => prec.dynamic(10, seq(choice(seq(field('name', $.identifier), optional(choice($.parameters, $.brackets))), seq($.identifier, field('name', $.operator), $.identifier)), field('body', '=='), repeat($._item))),
    parameters: $ => seq('(', repeat($._item), ')'),
    let: $ => seq('LET', repeat1(choice($.keyword, alias($.function_definition, $.local_definition))), 'IN'),

    _item: $ => choice($.keyword, $.let, $.call, $.identifier, $.boolean, $.string, $.number, $.group, $.brackets, $.braces, $.tuple, $.quantifier, $.prime, $.temporal,
      $.operator, $.proof_step, $._sign, $.other),
    call: $ => prec(1, seq(field('function', $.identifier), alias($.parameters, $.arguments))),
    group: $ => seq('(', repeat($._item), ')'),
    brackets: $ => seq('[', repeat($._item), ']'),
    braces: $ => seq('{', repeat($._item), '}'),
    tuple: $ => seq('<<', repeat($._item), '>>'),
    _sign: _ => choice(',', ':', '.', '!'),

    pluscal: $ => seq($.pluscal_open, repeat(choice($._item, $.pluscal_keyword, $.assign, ';', alias($.pluscal_definition, $.local_definition))), '*)'),
    pluscal_open: _ => token(prec(3, /\(\*+\s*--(fair\s+)?algorithm/)),
    pluscal_keyword: _ => any(PLUSCAL),
    pluscal_definition: $ => prec.dynamic(1, seq(field('name', $.identifier), optional($.parameters), '==')),
    assign: _ => choice(':=', '||'),

    keyword: _ => any(KEYWORDS),
    boolean: _ => any('TRUE FALSE'),
    quantifier: _ => token(choice('\\A', '\\E', '\\AA', '\\EE', '\u2200', '\u2203')),
    temporal: _ => token(choice('[]', '<>', '~>', '-+->', '\u25a1', '\u25c7', '\u2933')),
    prime: _ => "'",
    operator: _ => token(choice('/\\', '\\/', '\\', /\\[A-Za-z]+/, '=', '#', '/=', '<', '>', '<=', '=<', '>=', '=>', '<=>', '|->', '->', '<-', ':>', '@@', '::=', '..', '...', '+', '-', '*', '/', '^', '%',
      '%%', '##', '$', '$$', '&', '&&', '?', '??', '!!', '|', '|-', '|=', '-|', '=|', '~', '@', '**', '++', '--', '//', '^^', '^+', '^*', '^#', '-.', /[\u2227\u2228\u00ac\u2208\u2209\u2264\u2265\u2260\u2261\u222a\u2229\u21a6\u21d2\u2192\u2190]/)),
    proof_step: _ => token(/<[0-9]+>[A-Za-z0-9_]*\.?/),
    string: _ => token(seq('"', /([^"\\\n]|\\.)*/, '"')),
    number: _ => token(choice(/[0-9]+(\.[0-9]+)?/, /\\[bB][01]+/, /\\[oO][0-7]+/, /\\[hH][0-9a-fA-F]+/)),
    identifier: _ => /[0-9_]*[A-Za-z][A-Za-z0-9_]*/,
    rule: _ => token(prec(1, seq('----', /-*/))),
    end: _ => token(prec(1, seq('====', /=*/))),
    other: _ => token(prec(-1, /[^\s]/)),

    comment: _ => token(prec(2, /\\\*[^\n]*/)),
    block_comment: _ => token(prec(2, inside(1))),
  },
});
