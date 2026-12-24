/**
 * Quint for tree-sitter, written for blit: modules and what they define, and
 * the words of an expression without its rules, so that a half-typed one
 * keeps its colours.
 *
 * src/syntax/quint/generate.sh makes parser.c from it.
 */
/// <reference types="tree-sitter-cli/dsl" />

const any = words => token(new RustRegex('(' + words.split(' ').join('|') + ')'));
const list = (open, what, close) => seq(open, repeat(what), close);

module.exports = grammar({
  name: 'quint',
  extras: $ => [/\s/, $.comment, $.block_comment],
  word: $ => $.identifier,
  rules: {
    source_file: $ => repeat(choice($.module_definition, $._unit)),
    module_definition: $ => seq('module', field('name', $._path), field('body', '{'), repeat($._unit), '}'),
    _unit: $ => choice($.function_definition, $.type_definition, $.variable, $.assume, $.import, ';', $._item),

    // What is defined, up to the next one. (The body fields are what the outline looks for.)
    function_definition: $ => prec.right(seq(optional($.qualifier), $.definer, field('name', $.identifier), optional($.parameters), optional($.annotation), field('body', '='), repeat($._item))),
    qualifier: _ => 'pure',
    definer: _ => choice('nondet', 'def', 'val', 'action', 'run', 'temporal', 'invariant', 'observation'),
    parameters: $ => list('(', choice(seq(field('name', $.identifier), optional(seq(':', $._type))), ','), ')'),
    type_definition: $ => prec.right(seq('type', field('name', $._type), optional(seq('=', repeat(choice($._type, '|', '->', alias($._type_group, $.group), alias($._type_record, $.braces))))))),
    variable: $ => prec.right(seq(field('kind', choice('var', 'const')), field('name', $.identifier), ':', repeat1(choice($._type, '->', alias($._type_group, $.group), alias($._type_record, $.braces))))),
    assume: $ => prec.right(seq('assume', field('name', $.identifier), repeat($._item))),
    import: $ => prec.right(seq(choice('import', 'export'), repeat(choice($._path, '.', '*', '=', ',', $.group)), optional(seq('as', $._path)), optional(seq('from', $.string)))),

    _path: $ => choice($.identifier, $.scoped),
    scoped: $ => seq($.identifier, repeat1(seq('::', $.identifier))),
    _type: $ => choice(alias($.identifier, $.type), alias($.scoped, $.type), $.type_arguments),
    type_arguments: $ => list('[', choice($._type, ',', '->', alias($._type_group, $.group)), ']'),
    _type_group: $ => list('(', choice($._type, ',', '->', $.type_field, alias($._type_group, $.group), alias($._type_record, $.braces)), ')'),
    _type_record: $ => list('{', choice($.type_field, ',', $._type, '->', '|', alias($._type_group, $.group), alias($._type_record, $.braces)), '}'),
    type_field: $ => prec(1, seq(field('name', $.identifier), ':')),

    _item: $ => choice($.call, $.method, $._path, $.boolean, $.string, $.number, $.group, $.brackets, $.braces, $.keyword, $.prime, $.operator, $.annotation, '=', ',', '.'),
    call: $ => prec(2, seq(field('function', $._path), alias($.group, $.arguments))),
    method: $ => prec.right(3, seq('.', field('name', $.identifier), optional(alias($.group, $.arguments)))),
    group: $ => list('(', $._item, ')'),
    brackets: $ => list('[', $._item, ']'),
    braces: $ => list('{', choice($._item, alias($.function_definition, $.local_definition), $.field, ';'), '}'),
    field: $ => prec(4, seq(field('name', $.identifier), ':')),
    annotation: $ => prec.right(seq(':', repeat1(choice($._type, '->')))),

    keyword: _ => any('all any and or if else match iff implies'),
    boolean: _ => any('true false'),
    prime: _ => "'",
    operator: _ => token(choice('==', '!=', '<=', '>=', '<', '>', '+', '-', '*', '/', '%', '^', '=>', '->', '|', '...', '&')),
    string: _ => token(/"[^"\n]*"/),
    number: _ => token(choice(/0x[0-9a-fA-F_]+/, /[0-9][0-9_]*/)),
    identifier: _ => /[A-Za-z_][A-Za-z0-9_]*/,

    comment: _ => token(prec(2, choice(/\/\/[^\n]*/, /#![^\n]*/))),
    block_comment: _ => token(prec(2, /\/\*([^*]|\*+[^*\/])*\*+\//)),
  },
});
