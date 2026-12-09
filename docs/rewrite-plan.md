# Clean-Slate Rewrite Plan

Status: **setup complete, rewrite not started.** This branch (`rewrite/clean-slate`)
rewrites the compiler from scratch, phase by phase, while keeping observable
output identical to the frozen compiler. `master` is frozen and receives no
further work unless a critical fix is explicitly cherry-picked from here.

## Frozen baseline (the oracle)

| Item | Value |
|---|---|
| Frozen commit (master tip) | `e78ccb3a7d4b68dc1710d57fa81c32135b8cb1de` |
| Gate at freeze | `scripts/check.ps1`: build, 37/37 tests, snap, fixpoint — all green |
| `dist/bootstrap.c` SHA-256 | `B1703204000A7C5522C30916EEAADCE8E1490E2642F63633EECF985304BD0509` |

The baseline commit includes one deliberate fix over the previous tip:
`HeapPool.destroy()` had an inverted guard (`lib/std/memory/pool.kb`), which
leaked every pool and failed `test_std`/`test_lsp`. Fixing it was required so
the frozen seed is a *clean* compiler, not a broken one.

## Preserved seed compiler

Two artifacts carry the working compiler into this branch:

- `dist/bootstrap.c` (tracked) — compile it with any C compiler to get the seed.
- `build/seed/kobel_seed.exe` (local, gitignored) — the already-built seed.

Rebuild the seed and compiler on this branch:

```bat
:: Under a Visual Studio developer shell (cl on PATH with libs):
scripts\build_seed.bat
.\build\seed\kobel_seed.exe build

:: Equivalent with the configured backend (kobel.toml [build] cc = clang-cl),
:: used when cl is on PATH but its libraries are not configured:
clang-cl /O2 /Fe:build\seed\kobel_seed.exe /Fo:build\seed\bootstrap.obj dist\bootstrap.c
.\build\seed\kobel_seed.exe build
```

Verified on this branch at setup: seed built from the committed
`dist/bootstrap.c` rebuilds `build/kobel.exe`, which re-emits C byte-identical
to the committed bootstrap (SHA-256 above).

## Equivalence rules (every phase)

1. `powershell -File scripts/check.ps1` must be green before committing.
2. Golden C output (`tests/golden/`) stays byte-identical. Any diff must be a
   deliberate, reviewed semantics-preserving change, recorded in the commit.
3. Regenerate the seed after every compiler change:
   `build\kobel.exe src/main.kb -emit-c dist/bootstrap.c`, rebuild the seed
   from it, and confirm the hash is stable (fixpoint) before committing.
4. No language feature changes during the rewrite. Behavioural fixes are
   separate, explicitly-scoped commits.

## Phase order (pipeline order, AST first)

1. **AST** (`src/compiler/ast/`) — purely syntactic nodes and Arena builders;
   no type or codegen fields on nodes (decisions live in side tables, per
   `docs/refactor-plan.md` §1.3). First slice: node definitions + builders,
   with parser/loader interfaces unchanged so output stays identical.
2. Lexer (`src/compiler/lexer/`), then parser (`src/compiler/parser/`).
3. Semantic types and symbols (`semantic/types/`, `semantic/symbols/`).
4. Resolution and declaration (`semantic/resolution/`, `semantic/declaration/`).
5. Checker, then lowering (`semantic/checker/`, `semantic/lowering/`).
6. Codegen (`src/compiler/codegen/`), driver/config (`src/compiler/driver/`,
   `src/config/`).
7. Formatter and LSP (`src/fmt/`, `src/lsp/`) — last; they consume the
   pipeline and carry no bootstrap semantics.
8. Standard library (`lib/std/`) — only where a rewritten interface requires
   it; stdlib is part of the compiler executable's output surface, so golden
   and bootstrap diffs are expected and must be reviewed line by line.

Each phase ends with: gate green, bootstrap regenerated and hash-stable,
one scoped commit (`refactor(<subsystem>): ...`).
