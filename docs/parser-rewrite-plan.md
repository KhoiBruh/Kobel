# Parser Rewrite Plan

Status: **implemented (Phases 0–3), gate green, pending commit.** Restructure the hand-written
recursive-descent + Pratt parser under `src/compiler/parser/` so each function
reads as one grammar production from `docs/spec.md`. No language change, no
parser generator, no new parsing algorithm.

## Frozen baseline (verified before any change)

| Item | Value |
|---|---|
| Commit | `e0b1007c` (`refactor(parser): split interp/lookahead, Span params, when-style type parser`) |
| Working tree | clean |
| Gate | `scripts/check.ps1`: build OK, **37/37 tests**, **snap 38/38**, **fixpoint reached** (stage1.c == stage2.c, 4,178,050 bytes) |
| Notes | On this machine the script needs `powershell -ExecutionPolicy Bypass -File scripts/check.ps1`. The 3 clang warnings (`fopen`/`getenv` deprecation) are pre-existing and non-failing. |

## Frozen public API (must not change)

External callers are `compiler.loader`, `src/lsp/{analysis,kblint,refactor}.kb`,
`src/fmt/formatter.kb`, and `tests/unit/test_parser.kb`:

| API | External callers |
|---|---|
| `Parser(tokens, &arena)` | loader.kb:137, lsp/analysis.kb:426,1755, lsp/kblint.kb:412, lsp/refactor.kb:372, fmt/formatter.kb:1110,1132,1154. Phase 1 deletes the arena-less `init(tokens)` (see Phase 1) — production callers already pass an arena, only tests use it |
| `parse_program()` | same sites |
| `parse_expression(Precedence)` / `parse_statement()` | lsp/kblint.kb:413; interp sub-parser (internal) |
| `parse_type()` | tests/unit/test_parser.kb |
| `errors: List<Diagnostic>` | loader, fmt, lsp (read-only) |
| `Precedence` enum + member order | kblint uses `ASSIGN`; tests use `NONE`; order *is* binding power (`.value` is compared) |

Everything else is parser-internal and free to rename or move:
`struct_consts`, `get_infix_precedence` (only caller outside expression.kb is the
for-loop fallback at statement.kb:223), the `is_*` lookaheads, `parse_single_type`.

## Diagnosis (why it is hard to read now)

1. One `Parser` struct is spread over 7 files, all declaring
   `mod compiler.parser;` — no file shows its ownership at a glance.
2. `expression.kb`: `parse_prefix` (~160 lines) mixes literals, tuple/group,
   unary, `if`-expr, `when`-expr, lambda; `parse_infix` (~170 lines) numbers its
   cases 1, 2, 2b, 3, 3, 4, 5, 6, 6b, 7. The precedence table
   (`get_infix_precedence`, lines 62–101) secretly calls contextual lookaheads
   (`LESS` → generic-args scan, `OPEN_BRACE` → lambda scan, `BANG` → `!in`/`!is` adjacency).
3. Duplication: when-arms loop copied at statement.kb:263 and expression.kb:335;
   `parse_param_list` special-cases the first parameter then repeats the
   receiver/type/default logic in its loop; destructuring-names parsing copied
   3× inside `parse_for_stmt`; type-argument `<...>` loops repeated in
   declaration.kb and expression.kb.
4. `parse_for_stmt` (statement.kb:99–253) encodes destructuring as a **string**
   (`"(${n1}, ${n2})"`, `"var (...)"`) in `ForStmt.var_name: str`
   (ast/node.kb:109); `semantic/lowering/loop.kb:104` parses it back with
   `starts_with("(")`. The leak has spread into semantic.
5. `lookahead.kb` helpers are `Parser` methods only to reach `tokens`/`current`;
   `is_lambda_body_block` (77 lines, `opaque_brace_depth`/`pending_when` state) is
   the hardest function in the parser and cannot be tested in isolation.
6. Inconsistent conventions: span provenance (`kw.span` vs `Span(0, line, col, 1)`
   vs `val (line, col) = peek()`), error recovery (some loops advance on error,
   some guard with `current == start_pos`), and the "`!is` cannot bind an `as`
   alias" check repeated at expression.kb:142, 290, 552.
7. Dual arena fields (`owned_arena` + `arena_ref`, parser.kb:19-20) although
   every production caller passes an external arena — owned mode exists only as
   a test convenience (~76 arena-less `Parser(tokens)` sites in tests/unit/).
   `Arena` is a handle with a `deinit` that frees its shared state
   (lib/std/memory/arena.kb:103-122), so the borrowed mode must stay a pointer;
   the owned mode, however, can simply be deleted (Phase 1).

## Target shape

One concept per file (all still `mod compiler.parser;`, so this is free):

| File | Contents |
|---|---|
| `parser.kb` | `Parser` state + cursor primitives only (already the cleanest file; keep) |
| `program.kb` | `parse_program`, `parse_declaration` dispatch (split out of declaration.kb) |
| `declaration.kb` | fn/op/init/deinit/struct/trait/object/impl/enum/fault/const/extern |
| `statement.kb` | `parse_statement` dispatch + one function per statement |
| `expression.kb` | Pratt loop, pure precedence table, infix dispatch by peeked token type |
| `pattern.kb` | `is` patterns + when patterns/arms shared by expr and stmt |
| `scan.kb` | pure token scans as free functions `(tokens, idx)` — from lookahead.kb |
| `interp.kb` | string/interp parsing; one scan loop for single- and multiline |
| `types.kb` | keep; rename `parse_single_type` → `parse_primary_type` |

**Principles**

1. Function = one production. Header comment shows the BNF from spec.md in one
   line; the body follows it top-to-bottom.
2. Precedence table is a pure token→level map. Contextual disambiguation
   (`<` generic vs comparison, `!in`/`!is`, `{` lambda, trailing lambda) happens
   in named checks inside the Pratt/postfix loop, never inside the table.
3. Dispatch on `peek().type` first (as `parse_statement` already does), not on
   chained `.match_token(...)` guards in `when (self)`.
4. Dedupe with named sub-functions (`parse_destruct_names`, `parse_type_args`,
   `parse_when_arms`), **not** callback combinators, unless a minimal prototype
   proves closures capturing `&Parser` are comfortable in Kobel.
5. Uniform span: capture `val start = self.peek().span` at function entry.
   Uniform progress: every `while` loop body guarantees progress via one
   `ensure_progress` guard at the loop head, replacing scattered
   `current == start_pos` checks.
6. Parser keeps its existing syntax-shape validations, but each check lives in
   exactly one helper (e.g. the `!is` + `as` alias rejection inside
   `parse_is_pattern`). Moving validations to semantic is out of scope.

## Phases (one commit each, gate green before the next)

### Phase 0 — Pin behaviour with tests (S)

`tests/unit/test_parser.kb` (586 lines, 13 test functions) covers precedence,
calls/members, types, nullable pointers, statements, programs, strings,
`?.`/`?:`, `!is`, nested lambda, error unions, object/empty-struct. Snapshots
only cover *valid* programs, so pin the fragile areas first:

- `is_lambda_body_block` shapes: nested lambda inside `when`, `yield`/`return`
  inside a nested brace at depth > 0, trailing-lambda bodies.
- For-header forms: `a>..<b` open range, `a..<b`, `(0..<n)` parenthesized,
  destructuring `val (a, b)`, `var (a, b)`, bare `(a, b)`.
- Nested generics closing on `>>` in both type args and call type args;
  interp holes containing nested braces, quotes, char literals.

Acceptance: new tests pass against the **current** parser, `check.ps1` green.

### Phase 1 — Pure moves (S, no logic change)

- lookahead.kb → scan.kb: free functions `is_lambda_brace(tokens, idx)`,
  `is_generic_args_ahead(tokens, idx)`, `is_lambda_body_block(tokens, idx)`;
  update call sites. Move code verbatim.
- interp.kb: merge `parse_interp_string` / `parse_interp_multiline` into one
  loop parameterized by multiline mode (escape handling is the only difference).
- Rename `parse_single_type` → `parse_primary_type`.
- Split `parse_program`/`parse_declaration` into program.kb.
- Collapse `Parser` to a single borrowed arena: delete `owned_arena` and the
  arena-less `init(tokens)`; the field becomes a required `arena: &Arena`.
  Keep `arena_ptr()` as `=> self.arena` to minimize churn at its call sites
  (declaration.kb, interp.kb). Production callers need no change — all 10
  already pass an arena, and interp sub-parsers keep sharing the parent arena.
  Migrate the ~76 test sites in
  `tests/unit/{test_parser,test_sema_body,test_sema_decl,test_codegen}.kb`:
  add `use std.memory.Arena;` and declare `var arena = Arena();` **before**
  the first `Parser` of each function (destruction order is reverse, so the
  arena must outlive every parser using it; one arena per function suffices
  even where several parsers coexist, e.g. `p1`..`p14` in test_sema_body).
  Before migrating any helper, check whether its resulting AST escapes the
  helper — if it does, the arena must live in the caller (pass `&Arena` in),
  otherwise nodes dangle after return. The same dual-arena pattern in
  `ModuleLoader` and `SymbolTable` is untouched here (separate future cleanup).

Acceptance: gate green. Snap diff, if any, must be **function reordering only**
(verified by reviewing the golden diff); regenerate `dist/bootstrap.c`.

### Phase 2 — Restructure expression/statement/declaration (M–L)

- expression.kb: pure `infix_precedence(token)` table; contextual checks
  (`starts_generic_call`, `is_adjacent_negated_op`, trailing-lambda peek) move
  into the Pratt loop / postfix handling with explanatory names. `parse_infix`
  dispatches on peeked token type, one case per operator group. Extract
  `parse_if_expr` and `parse_when_expr` out of `parse_prefix`; delete the
  `current--` backtrack hack for `{` (expression.kb:377) by dispatching on
  `is_lambda_brace` before consuming.
- pattern.kb: `parse_is_pattern`, `parse_is_target`, `parse_when_patterns`,
  and one `parse_when_arms` used by both `parse_when_stmt` and `parse_when_expr`
  (body parser differs: statement vs expression — two thin wrappers).
- statement.kb: `parse_destruct_names` shared by var-decl and for;
  `ensure_progress` at every loop head; uniform `start` spans (fixes the
  `Span(0, line, col, 1)` sites at statement.kb:318,323,331,336).
- declaration.kb: `parse_param_list` becomes a single loop (first-parameter
  `self` handling via index check); shared `parse_type_args` for `<...>` lists.
- Add the one-line BNF header to every `parse_*` function as it is touched.

Acceptance: gate green, phase-0 tests green; snap diff reorder-only as above.

### Phase 3 — `ForStmt` AST shape (M, only phase that touches AST)

- ast/node.kb:109: replace `var_name: str` with `names: List<str>` +
  `mutable: bool` (empty list = range-only for, replacing the `""` sentinel).
- Update consumers: `semantic/resolution/clone.kb:580`,
  `semantic/lowering/loop.kb` (lines 100–114 parse the string back — delete;
  267, 311, 374 use `var_name`). Grep every `.var_name` read before editing.
- statement.kb `parse_for_stmt`: destructuring copies collapse into
  `parse_destruct_names`; replace the hand-rolled infix fallback loop
  (statement.kb:219–226) with `parse_expression(Precedence.RANGE)` plus a named
  `as_range` helper for the parenthesized-range case.

Acceptance: gate green; generated C semantics unchanged (snap diff, if any,
limited to the src digest after review); regenerate `dist/bootstrap.c`;
update `docs/sema.md` ownership notes if they mention `var_name`.

## Verification protocol (every phase)

```bat
powershell -ExecutionPolicy Bypass -File scripts/check.ps1
:: build -> test -> snap -> fixpoint, all must pass WITHOUT -Update first
build\kobel.exe src\main.kb -emit-c dist\bootstrap.c   :: after any src/ change
```

Rules: a snap failure stops the phase — inspect the golden diff before even
considering `-Update`; expected diffs are function-reordering only. One commit
per phase (`refactor(parser): ...`) so any phase can be reverted alone.

## Risks and open decisions

- **`is_lambda_body_block`** is the highest-risk code. Phase 0 tests pin it;
  phase 1 moves it verbatim; decompose only in phase 2 if the tests hold.
- **`>>` splitting** mutates the token list (`tokens[current] = second`,
  parser.kb:130). Options: keep + document, or a cursor-side pending-`>` count.
  Default: keep; touching it is optional and separable.
- **Closure helpers**: unknown whether Kobel lambdas capturing `&self` read
  well as combinators. Prototype the smallest case before adopting; named
  functions are the fallback and are sufficient for every dedupe above.
- **C emission order**: moving functions between files can reorder emitted C,
  churning the `src/main.kb` snap digest even for a pure move. Preserve
  within-module order where easy; otherwise accept a reviewed reorder-only diff.
- **`consume()` error semantics**: on mismatch it reports but does not advance.
  Keeping this (recovery already works) and relying on `ensure_progress` in
  loops is the low-risk path; redesigning recovery is out of scope.

## Non-goals

No grammar or language change; no parser generator / LR / combinator library;
no lexer redesign; no relocation of semantic validation out of the parser
(only de-duplication); no AST changes beyond phase 3's `ForStmt`.
