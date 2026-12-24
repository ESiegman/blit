/**
 * Network requests as text (.http, .rest) for tree-sitter, written for
 * blit: HTTP, WebSocket, TCP and UDP requests as src/editor/nettext.cpp
 * reads them, which the grammars there are do not know all of.
 *
 * src/syntax/http/generate.sh makes parser.c from it.
 */
/// <reference types="tree-sitter-cli/dsl" />

module.exports = grammar({
  name: 'http',
  extras: _ => [/[ \t\r]/],
  rules: {
    document: $ => seq(optional($._part), repeat(seq($.separator, optional($._part)))),
    _part: $ => choice(seq(repeat1($._before), optional($.request)), $.request),
    _before: $ => choice($.comment, $.definition, '\n', $._blank),
    _blank: _ => token(prec(1, /\n[ \t\r]*\n/)),

    // ### what the next request is called
    separator: _ => token(prec(4, /###[^\n]*/)),
    comment: _ => token(prec(3, /(#|\/\/)[^\n]*/)),
    // @name = value
    definition: $ => prec.right(seq('@', field('name', $.name), '=', optional(field('value', $.value)))),
    name: _ => /[A-Za-z_][A-Za-z0-9_.\-]*/,
    value: $ => prec.right(repeat1(choice($.variable, $._word))),

    // The first line, its headers, and after an empty line the body.
    request: $ => seq($.line, repeat(seq('\n', optional(choice($.header, $.comment)))), optional(seq($._blank, optional($.body)))),
    line: $ => seq(optional(field('method', $.method)), field('target', $.target)),
    method: _ => token(prec(2, /[A-Z]+/)),
    target: $ => prec.right(repeat1(choice($.variable, $._word))),
    header: $ => prec.right(seq(field('name', $.header_name), ':', optional(field('value', $.value)))),
    header_name: _ => token(prec(1, /[A-Za-z0-9!$%&'*+.^_`|~\-]+/)),

    body: $ => prec.right(repeat1(choice($.message_separator, $.variable, $._text, '\n', $._blank))),
    // === or === wait hex: a WebSocket's, TCP's or UDP's next message
    message_separator: _ => token(prec(4, /===([ \t][^\n]*)?/)),
    variable: _ => token(prec(5, /\{\{[A-Za-z_][A-Za-z0-9_.:\-]*\}\}/)),
    _word: _ => token(prec(-1, choice(/[^\s{]+/, '{'))),
    _text: _ => token(prec(-1, choice(/[^\n{]+/, '{'))),
  },
});
