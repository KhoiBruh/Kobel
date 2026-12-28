# Plan: Remove the C Backend and the C Bootstrap Seed

Status: implemented (Phases 1–4; gate green, 50/50 tests, IR fixpoint). Premise: the Windows x64 preview bundle
(`dist/kobel-preview-win-x64/`: `kobel.exe` + `LLVM-C.dll` + `lld-link.exe` +
`lib/std/`, built by `scripts/package_win.ps1`) is now the bootstrap seed, so
`dist/bootstrap.c` and the C99 code generator are no longer load-bearing.

Verified before writing this plan: the preview `kobel.exe` compiles, links
(bundled `lld-link`), and runs a hello-world program with no C compiler
involved. The LLVM-C backend is already the default, passes 50/50 tests, and
the self-hosting fixpoint is verified on LLVM IR (`driver/snap.kb`).

Rollback safety net: everything deleted here stays in git history. The one
artifact git does **not** hold is the preview bundle itself (it is gitignored
under `dist/*`) — archive `dist/kobel-preview-win-x64.zip` as a release asset
before Phase 3.

## Current C-backend touchpoints (inventory)

| Location | C coupling |
|---|---|
| `src/compiler/codegen/` (11 files, `CCodeGen`) | The C99 generator itself |
| `src/compiler/driver/pipeline.kb` | `use compiler.codegen.*`; fallback branch emits C99 + `link_executable`; fields `emit_c_path`, `only_emit_c`, `c_compiler`, `build_cmd`, `backend` |
| `src/compiler/driver/backend.kb` | `link_executable` + `link_source_file` (C compile+link path) |
| `src/compiler/driver/snap.kb` | `cmd_snap` sets `backend="c"`, pins emitted C in `tests/golden/*.c` (32 files, ~1.3 MB) + digests |
| `src/compiler/compiler.kb` | `emit_c()` facade |
| `src/main.kb` | `emit-c` command, `-emit-c`, `--backend c`, `--cc` flags; usage text |
| `tests/unit/test_codegen.kb`, `tests/unit/test_attributes.kb` | Instantiate `CCodeGen`, assert on emitted C text (DCE, parens, fault tables, attributes) |
| `runtime/kobel_rt.c/.h` | Still referenced by `[llvm.*]` `cmd`/`obj_cmd` templates in root `kobel.toml` (POSIX lines + Windows `cmd`); LLVM path emits these helpers in IR (`codegen_llvm_c/rt_emit.kb`) |
| `dist/bootstrap.c` (tracked, ~5.4 MB) | Seed compiled by `scripts/build_seed.bat` with `cl` |
| `scripts/build_seed.bat`, seed notes in `scripts/check.ps1` | Bootstrap instructions |
| `.gitignore` (`!/dist/bootstrap.c`), `.gitattributes` | Seed exceptions |
| `docs/architecture.md`, `README.md`, `AGENTS.md` | Describe C99 pipeline + C-seed bootstrap as current |

Not C-coupled (keep as-is): `expand_cmd_template`/`quote_arg` in
`driver/backend.kb` (shared with the LLVM link), `ProjectConfig`
`[build]` parsing for `entry`/`output`/`exe_ext`/`cflags`/`ldflags` (merged
into the LLVM link), `test_config.kb` template tests.

## Phase 0 — Decisions and prerequisites

1. **Archive the preview zip** as a GitHub release asset (untracked today).
2. **Clean-machine self-build check**: building `src/main.kb` needs
   `LLVM-C.lib` at link time (`llvm/kobel.toml` hardcodes `D:\LLVM\...`).
   The preview ships the DLL (runtime) but no import library. Verify on a
   machine without `D:\LLVM`; if it fails, bundle `LLVM-C.lib` into the
   preview zip and point `[native.windows]` ldflags at it, or vendor the
   import lib under `llvm/lib/`. Decide before Phase 3, else contributors
   still need a local LLVM install (acceptable, but must be documented).
3. **Snap golden format** (recommended: digest of normalized IR for all
   corpus entries — see Phase 1).

## Phase 1 — Point `snap` at LLVM IR (C backend still present)

- `driver/snap.kb`: replace `backend="c"` + `only_emit_c` with
  `backend="llvm"`, `only_emit_ll=true`, `opt_level=0`; emit
  `build/snap/<flat>.ll`; hash the IR text.
- Normalize before hashing: strip/ignore the `target triple` and
  `source_filename` header lines so goldens are not OS-specific (IR text
  embeds the host triple + data layout; C output did not).
- Golden policy: one `.txt` digest per corpus entry for everything
  (features included). Rationale: `.ll` text diffs are unreadable at scale
  (compiler IR is ~26 MB; feature IR up to ~1.5 MB), and behavior is already
  pinned by running the programs (`kobel test`) plus the IR fixpoint.
  Delete the 32 `tests/golden/*.c` files; regenerate via `snap --update`
  with the *old* binary first (frontend unchanged) and review the digest
  count (48 entries).
- Gate: `check.ps1` green (build → test → snap → fixpoint).

## Phase 2 — Delete the C code generator and its CLI surface

- `driver/pipeline.kb`: drop `use compiler.codegen.*`, the C fallback
  branch, and fields `emit_c_path`/`only_emit_c`/`c_compiler`/`build_cmd`.
  Keep `backend` only if `--backend` survives (see below); simplest is to
  delete the field and the flag — LLVM is the only backend. Also delete
  `backend="llvm"` assignments in `snap.kb`/`fixpoint` (`cmd_fixpoint`
  already works) once the field is gone.
- `driver/backend.kb`: delete `link_executable` + `link_source_file`; keep
  `link_llvm_object`, `expand_cmd_template`, `quote_arg`, `join_args`,
  `ensure_dir`, `exe_cmd_str`.
- `driver/project.kb` `apply_project_build_config`: stop wiring
  `c_compiler`/`build_cmd` (keep the rest). `driver/test.kb`: same two
  lines removed.
- `compiler/compiler.kb`: delete `emit_c()`.
- `src/main.kb`: delete `emit-c` command, `run_emit_c`, `-emit-c`,
  `--backend`, `--cc` parsing (note: `--cc` only ever fed the C path —
  `llvm_cc` comes from `[llvm.<os>] cc`); update usage/version text.
- Delete `src/compiler/codegen/` (11 files).
- Rewrite the two C-text unit tests against `LlvmCodeGen`:
  - Drive the real pipeline (DeclarationCollector → BodyChecker →
    LoweringPass → `LlvmCodeGen.gen_program` → `verify()` → `print_ir()`),
    mirroring `pipeline.kb`. Note the LLVM backend expects lowering-attached
    `sem_ty` (see commit `51714558`), which the current C tests skip.
  - Keep assertions that translate: live symbols present in IR, dead
    symbols pruned (worklist reachability), fault strings present.
  - Drop C-text-only assertions (paren flattening, `#define` formatting,
    `__kobel_eu_` C shapes). Behavior coverage for those constructs stays
    in `tests/features/` (compiled and run).
- Config decision (recommended): keep `ProjectConfig` `[build]` fields and
  parsing untouched this phase (they are shared project config; `cc` is
  still the fallback for `llvm_cc` in `apply_project_build_config`).
  Optionally prune `cc`/`build_cmd` + root `kobel.toml` `[build.*]` `cmd`
  templates in Phase 3 with matching `test_config.kb` updates.
- Gate: `check.ps1` green, rebuilding `build/kobel.exe` with the previous
  binary (frontend/API used by tests is unchanged).

## Phase 3 — Delete bootstrap seed, C runtime, and seed tooling

- `git rm dist/bootstrap.c`; remove `!/dist/bootstrap.c` from `.gitignore`
  and the `dist/bootstrap.c -text` line from `.gitattributes`.
- Delete `scripts/build_seed.bat`.
- Delete `runtime/kobel_rt.c/.h`; remove `runtime/kobel_rt.c` from every
  `[llvm.*]` `cmd`/`obj_cmd` in root `kobel.toml` (Windows `obj_cmd`
  already omits it — `rt_emit.kb` emits the helpers in IR). Update the
  stale comment in `codegen_llvm_c/runtime.kb` that references the C file.
- `scripts/check.ps1`: replace seed instructions with the preview flow
  ("build first: `dist\kobel-preview-win-x64\kobel.exe build`, or pass
  `-Kobel <preview exe>`"); drop the regenerate-seed footer line.
- Gate: clean `build/`, seed-build with the preview exe, `check.ps1` green.

## Phase 4 — Docs sweep

- `docs/architecture.md`: rewrite §1–2 (pipeline ends in LLVM IR → object →
  `lld-link`/CC link; bootstrap = preview bundle), stage-4 row, CLI list,
  layout tree. Fix the "byte-identical C fixpoint" invariant to IR.
- `README.md`: quickstart via preview zip on PATH; roadmap bootstrap item.
- `AGENTS.md`: bootstrap lifecycle diagram + build commands; remove
  `-emit-c` from command list; update the codegen-read-only convention to
  name `LlvmCodeGen`; pipeline step 4.
- `docs/sema.md`: fix any `CCodeGen` mentions. Historical plans
  (`rewrite-plan.md`, `refactor-plan.md`, `parser-rewrite-plan.md`) stay as
  history; optionally add a one-line "superseded" banner to each.
- Sweep: `rg -n "CCodeGen|emit-c|bootstrap\.c|build_seed|kobel_rt\.c" src
  scripts tests docs/architecture.md README.md AGENTS.md kobel.toml` → zero
  hits (excluding historical plans and this file).

## New bootstrap flow (after Phase 3)

```
1. Download/extract kobel-preview-win-x64.zip (release asset); add to PATH.
   (Contains kobel.exe + LLVM-C.dll + lld-link.exe + lib/std.)
2. kobel build            :: build/kobel.exe from src/ (self-hosting)
3. kobel test / snap / fixpoint
4. scripts/package_win.ps1 :: cut the next preview from build/kobel.exe
```

Still required on the build machine, unrelated to the C backend: an LLVM
install providing `LLVM-C.lib` + headers to link the compiler itself
(Phase 0 item 2), and MSVC CRT/Windows SDK libs for `lld-link` default
libraries. "No C compiler" does not mean "no MSVC environment" on Windows.

## Verification checklist (final)

- [ ] From a clean `build/`: preview exe builds `build/kobel.exe`.
- [ ] `check.ps1` green: build → 50/50 test → snap (IR digests) → fixpoint.
- [ ] Compile+run a hello-world with a PATH containing only the preview
      dir and Windows system dirs (no `cl`/`clang`/`gcc`) — succeeds.
- [ ] Grep sweep above returns zero hits outside historical plan docs.
- [ ] Fresh clone + preview zip (no repo `build/`) reaches green gate.

## Risks

- IR digest goldens are host-shaped; normalization (Phase 1) must cover
  triple/data-layout lines or CI on other OSes will churn goldens.
- `test_codegen`/`test_attributes` rewrites may surface real LLVM-backend
  gaps (e.g. DCE reachability differences) — treat failures as bugs to fix
  in `codegen_llvm_c`, not assertions to weaken silently.
- Deleting `bootstrap.c` removes the "compile one C file with any C
  compiler" escape hatch; the preview zip becomes a hard dependency for
  bootstrapping. Mitigation: archive it as a release asset (Phase 0) and
  keep `package_win.ps1` reproducible from any built `kobel.exe`.
