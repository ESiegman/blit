/**
 * SQL for tree-sitter, written for blit: SQLite's and PostgreSQL's alike,
 * by its words and not by its statements' rules, so that every dialect's
 * reads and a half-typed statement keeps its colours. (The grammars there
 * are of one dialect each, or tens of megabytes to compile.)
 *
 * src/syntax/sql/generate.sh makes parser.c from it.
 */
/// <reference types="tree-sitter-cli/dsl" />

const KEYWORDS = `abort action add after all alter always analyse analyze and any as asc asymmetric atomic attach autoincrement before begin between both by
  call cascade case cast check checkpoint close cluster collate column columns comment commit concurrently conflict constraint copy create cross cube current cursor
  database deallocate declare default deferrable deferred delete desc detach distinct do domain drop each else end escape except exclude exclusive execute exists
  explain extension extract fail fetch filter first following for foreign from full function generated glob grant group grouping having if ignore ilike
  immediate immutable in including increment index indexed inherits initially inner insert instead intersect into is isnull isolation join key language last lateral
  leading left level like limit local lock locked match materialized maxvalue merge minvalue natural next no not nothing notify notnull nulls of off offset on only
  or order ordinality others out outer over overriding owner parallel partition plan policy pragma preceding prepare primary privileges procedure query raise range
  read recursive references refresh regexp reindex release rename repeatable replace restrict return returning returns revoke right role rollback rollup row rows rule savepoint schema
  security select sequence serializable session set sets setof share show similar skip some stable start stored strict symmetric table tablesample tablespace temp
  temporary then ties to trailing transaction trigger truncate unbounded union unique unlogged update using vacuum values view virtual volatile when where window
  with within without work write`;
const TYPES = `bigint bigserial bit blob boolean bool bytea char character cidr clob date datetime decimal double float float4 float8 inet int int2 int4 int8 integer
  interval json jsonb macaddr mediumint money nchar numeric nvarchar precision real serial smallint smallserial text time timestamp timestamptz timetz
  tinyint tsquery tsvector uuid varchar varying xml`;
const any = words => token(new RustRegex('(?i)(' + words.split(/\s+/).join('|') + ')'));

module.exports = grammar({
  name: 'sql',
  extras: $ => [/\s/, $.comment, $.block_comment],
  word: $ => $.identifier,
  rules: {
    script: $ => repeat(choice($.statement, ';')),
    statement: $ => prec.right(seq(repeat1($._item), optional(';'))),

    _item: $ => choice($.keyword, $.type, $.null, $.boolean, $.call, $.member, $._name, $.string, $.dollar_string, $.number, $.parameter, $.list, $.subscript,
      $.operator, ',', '.'),

    _name: $ => choice($.identifier, $.quoted_name),
    // t.name, schema.t.name: what is after the last dot is the field.
    member: $ => prec.right(2, seq(field('of', choice($._name, $.member)), '.', field('name', choice($._name, $.star, alias($.keyword, $.identifier), alias($.type, $.identifier))))),
    call: $ => prec(3, seq(field('function', $.identifier), $.list)),
    list: $ => seq('(', repeat(choice($._item, ';')), ')'),
    subscript: $ => seq('[', repeat($._item), ']'),
    star: _ => '*',

    keyword: _ => any(KEYWORDS),
    type: _ => any(TYPES),
    null: _ => any('null'),
    boolean: _ => any('true false'),

    string: _ => token(choice(/'([^']|'')*'/, /[xXbBnN]'([^']|'')*'/, /[eE]'([^'\\]|''|\\(.|\n))*'/)),
    // $$ ... $$ and $tag$ ... $tag$: a PostgreSQL function's body.
    dollar_string: _ => token(choice(/\$\$([^$]|\$[^$])*\$\$/, /\$[A-Za-z_][A-Za-z0-9_]*\$([^$]|\$[^A-Za-z_$])*\$[A-Za-z_][A-Za-z0-9_]*\$/)),
    quoted_name: _ => token(choice(/"([^"]|"")*"/, /`([^`]|``)*`/)),
    number: _ => token(choice(/0[xX][0-9a-fA-F_]+/, /[0-9][0-9_]*(\.[0-9_]*)?([eE][+-]?[0-9]+)?/, /\.[0-9][0-9_]*([eE][+-]?[0-9]+)?/)),
    parameter: _ => token(choice(/\?[0-9]*/, /\$[0-9]+/, /[:@$][A-Za-z_][A-Za-z0-9_]*/)),
    operator: _ => token(choice('::', ':=', ':', /[-+*\/<>=~!@#%^&|]/, '<=', '>=', '<>', '!=', '==', '||', '->', '->>', '#>', '#>>', '@>', '<@', '=>', '!~', '~*', '!~*', '&&', '<<', '>>')),
    identifier: _ => /[A-Za-z_\u0080-\u{10FFFF}][A-Za-z0-9_$\u0080-\u{10FFFF}]*/u,

    comment: _ => token(prec(2, /--[^\n]*/)),
    block_comment: _ => token(prec(2, /\/\*([^*]|\*+[^*\/])*\*+\//)),
  },
});
