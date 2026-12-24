/**
 * Alloy 6 for tree-sitter, written for blit: a model by its paragraphs
 * (signatures, facts, predicates, commands) and the words of a formula
 * without its rules, so that a half-typed one keeps its colours.
 *
 * src/syntax/alloy/generate.sh makes parser.c from it.
 */
/// <reference types="tree-sitter-cli/dsl" />

const any = words => token(new RustRegex('(' + words.split(' ').join('|') + ')'));
const list = (open, what, close) => seq(open, repeat(what), close);

module.exports = grammar({
  name: 'alloy',
  extras: $ => [/\s/, $.comment, $.block_comment],
  word: $ => $.identifier,
  conflicts: $ => [[$.modifier, $.quantifier], [$.modifier, $.keyword], [$.field, $._name], [$.field, $.keyword]],
  rules: {
    source_file: $ => repeat(choice($.module, $.open, $.class_definition, $.enum_definition, $.function_definition, $.fact, $.command, $._item)),

    module: $ => prec.right(seq('module', $._name, optional($.brackets))),
    open: $ => prec.right(seq(optional('private'), 'open', $._name, optional($.brackets), optional(seq('as', $.identifier)))),
    // (Named so for the outline: a signature is what a class is there.)
    class_definition: $ => prec.right(seq(repeat($.modifier), 'sig', field('name', $.identifier), repeat(seq(',', field('name', $.identifier))),
      optional(seq(choice('extends', 'in', '='), $._name, repeat(seq(choice('+', ','), $._name)))), field('body', alias($.fields, $.braces)), optional($.braces))),
    modifier: _ => choice('abstract', 'one', 'lone', 'some', 'var', 'private'),
    fields: $ => list('{', choice($.field, $._item), '}'),
    field: $ => prec.dynamic(1, seq(optional('var'), optional('disj'), field('name', $.identifier), repeat(seq(',', field('name', $.identifier))), ':')),
    enum_definition: $ => seq('enum', field('name', $.identifier), field('body', '{'), $.identifier, repeat(seq(',', $.identifier)), '}'),
    function_definition: $ => prec.right(seq(optional('private'), choice('pred', 'fun', 'assert'), optional(seq($._name, '.')), field('name', choice($._name, $.string)), optional(choice($.brackets, $.group)),
      optional(seq(':', repeat($._plain))), field('body', $.braces))),
    fact: $ => seq('fact', optional(field('name', choice($._name, $.string))), $.braces),
    command: $ => prec.right(seq(choice('run', 'check'), choice($._name, $.braces), optional($.scope), optional(seq('expect', $.number)))),
    scope: $ => prec.right(seq('for', repeat1(choice($.number, $._name, 'but', 'exactly', 'steps', ',', '..')))),

    _name: $ => choice($.identifier, $.scoped),
    scoped: $ => seq($.identifier, repeat1(seq('/', $.identifier))),

    _item: $ => choice($._plain, $.braces),
    _plain: $ => choice($.call, $._name, $.keyword, $.quantifier, $.temporal, $.constant, $.string, $.number, $.group, $.brackets, $.prime, $.operator, ',', '.', ':', '|', '@'),
    call: $ => prec(1, seq(field('function', $._name), $.brackets)),
    group: $ => list('(', $._item, ')'),
    brackets: $ => list('[', $._item, ']'),
    braces: $ => list('{', $._item, '}'),

    keyword: _ => choice('and', 'or', 'not', 'implies', 'iff', 'else', 'in', 'let', 'disj', 'this', 'set', 'exactly', 'sum', 'seq', 'var'),
    quantifier: _ => choice('all', 'some', 'no', 'one', 'lone'),
    temporal: _ => any('always eventually after until releases before historically once since triggered'),
    constant: _ => any('none univ iden Int String int'),
    prime: _ => "'",
    operator: _ => token(choice('=', '!=', '<', '>', '=<', '<=', '>=', '+', '-', '&', '->', '<:', ':>', '++', '~', '*', '^', '#', '!', '&&', '||', '=>', '<=>', '/', ';', '<<', '>>', '>>>')),
    string: _ => token(/"([^"\\\n]|\\.)*"/),
    number: _ => /[0-9]+/,
    identifier: _ => /[A-Za-z][A-Za-z0-9_"]*/,

    comment: _ => token(prec(2, choice(/\/\/[^\n]*/, /--[^\n]*/))),
    block_comment: _ => token(prec(2, /\/\*([^*]|\*+[^*\/])*\*+\//)),
  },
});
