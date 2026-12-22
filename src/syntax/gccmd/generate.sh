#!/bin/sh
# parser.c and tree_sitter/parser.h made from grammar.js, with tree-sitter's
# own program (0.25.10, https://github.com/tree-sitter/tree-sitter/releases):
# run after a change to grammar.js, and commit what it writes.
set -e
cd "$(dirname "$0")"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp grammar.js "$work"
cat > "$work/tree-sitter.json" <<'J'
{"grammars": [{"name": "gccmd", "scope": "source.gccmd", "path": ".", "file-types": ["md"]}],
 "metadata": {"version": "1.0.0", "license": "MIT", "description": "GCC machine descriptions", "links": {"repository": "https://github.com/ESiegman/blit"}}}
J
(cd "$work" && "${TREE_SITTER:-tree-sitter}" generate)
cp "$work/src/parser.c" parser.c
cp "$work/src/tree_sitter/parser.h" tree_sitter/parser.h
