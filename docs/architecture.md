# Kobel Compiler Architecture

This document describes the current architecture of the self-hosted Kobel compiler, its 4-stage pipeline, bootstrap lifecycle, and core engineering invariants.

For the language grammar and semantics, see [`spec.md`](spec.md). For semantic analysis details, see [`sema.md`](sema.md). For generic monomorphization mechanics, see [`parameterised-ir.md`](parameterised-ir.md).

---

## 1. Overview

Kobel is a self-hosted systems programming language. The reference compiler is written in Kobel itself (`src/`), compiles source code to LLVM IR through the LLVM-C API (the `llvm/` binding package), optimizes with the LLVM PassBuilder (`-O0`–`-O3`), emits an object file, and links it with the configured linker (`lld-link` on Windows).

The backend is invoked exactly as configured (`[llvm.<os>]` in `kobel.toml`: `cc`, `obj_cmd`, `cflags`, `ldflags`). Kobel does not discover or prepare a toolchain: no `vcvars`, no per-compiler flag tables. The only environment value it sets is the child's scratch directory (`TMP`/`TEMP`/`TMPDIR` → `build/`), because sandboxed shells and IDEs commonly deny the user's `%TEMP%` to a spawned process. The linker (and, on Windows, the MSVC CRT/Windows SDK libraries it links against) must already work before Kobel is started. Building the compiler itself additionally needs the LLVM-C import library and headers (see `llvm/kobel.toml`).

```
.kb source files
       │
       ▼
Kobel Compiler (v1)
       │
       ▼
LLVM IR (LLVM-C API) ──▶ object ──▶ ([llvm.<os>] linker, e.g. lld-link)
       │
       ▼
Native Executable (.exe)
```

---

## 2. Bootstrap Lifecycle & Fixpoint

The bootstrap seed is the Windows x64 preview bundle (`kobel.exe` + `LLVM-C.dll` + `lld-link.exe` + `lib/std/`), cut by `scripts/package_win.ps1` from a built compiler and distributed as a release artifact. There is no C seed anymore; git history retains the removed C backend for reference.

```
preview kobel.exe <src> ──(compile)──▶ build/kobel.exe (v1)
build/kobel.exe <src> ──(self-compile)──▶ build/kobel.exe (v2)
  └─ byte-identical LLVM IR output vs v1 ──▶ FIXPOINT ACHIEVED
```

### Bootstrap Commands

```bat
:: 1. Extract kobel-preview-win-x64.zip and add the folder to PATH
::    (so the bundled lld-link.exe is found; LLVM-C.dll sits next to kobel.exe)

:: 2. Use the preview seed compiler to build v1 from source
dist\kobel-preview-win-x64\kobel.exe build

:: 3. Run full verification gate (build -> test -> snap -> fixpoint)
powershell -ExecutionPolicy Bypass -File scripts/check.ps1

:: 4. Cut a new preview seed after making compiler changes
powershell -ExecutionPolicy Bypass -File scripts/package_win.ps1
```

---

## 3. The 4-Stage Compiler Pipeline

The compilation pipeline is executed sequentially in `src/compiler/driver/pipeline.kb`:

| Stage | Main Function | Key Modules | Responsibility |
|---|---|---|---|
| **[1/4] Load** | `load_program` | `loader`, `lexer`, `parser`, `ast` | Recursively resolves modules from `use` statements. Lexes and parses each file into an AST. |
| **[2/4] Collect** | `collect_program` | `semantic.declaration`, `semantic.resolution` | Collects top-level declarations, registers generic templates, resolves type annotations, and monomorphizes generic structs and functions. |
| **[3/4] Check & Lower** | `check_program`, `lower_program`, `verify` | `semantic.checker`, `semantic.lowering`, `ir` | Typechecks function and method bodies using side-table annotations, resolves generic methods, lowers AST + `SymbolTable` directly into a verified, self-contained `compiler.ir.Module` (zero AST mutation, zero raw pointers). |
| **[4/4] Codegen** | `emit_module` | `codegen` | Consumes ONLY `compiler.ir.Module` (zero AST/Sema imports), emits LLVM IR via the LLVM-C API, verifies it, runs `default<O0..O3>` passes when `-O` is given, then emits an object and links it — unless `-emit-ll` or `-emit-ir` is passed. |

### Module Search Roots

Module paths map directly to filesystem paths (`compiler.semantic.checker` → `src/compiler/semantic/checker/*.kb`). The loader searches:
1. Directory of the input file.
2. Extra roots specified via `-I <dir>`.
3. Standard library root: `lib/`.
4. Project root: `src/`.

---

## 4. Compiler CLI

The unified `kobel` executable (`build/kobel.exe`) supports project commands and direct file compilation:

```
kobel <command> [args]

Commands:
  build             Build project defined in kobel.toml
  run [args...]     Build and run project (rebuilds only when source changes)
  test [filter]     Run test suite in tests/ (with optional name filter)
  snap [--update]   Compare emitted LLVM IR digests against tests/golden/
  fixpoint          Verify self-hosting byte identity (LLVM IR)
  fmt [-w] <files>  Format Kobel source code
  lsp               Launch the Language Server Protocol daemon
  version           Display compiler version

Direct compilation:
  kobel <source.kb> [-o <out.exe>] [-emit-ll <out.ll>] [-emit-ir <out.ir>] [-O0|-O1|-O2|-O3] [-I <dir>]
```

---

## 5. Source Tree Layout

```
Kobel/
├── src/
│   ├── main.kb                       # Compiler entry point and CLI router
│   ├── compiler/
│   │   ├── compiler.kb               # Compiler facade: options + project commands
│   │   ├── core/                     # Span, SourceMap, diagnostics, identifier naming
│   │   ├── ast/                      # AST node definitions and Arena builders
│   │   ├── lexer/                    # Token types and scanner
│   │   ├── parser/                   # Recursive descent parser
│   │   ├── loader/                   # Module loader (file-path modules, SourceMap)
│   │   ├── ir/                       # Typed Structured IR (Module, Function, pools, verify, printer)
│   │   ├── semantic/                 # Semantic analysis passes & type system
│   │   │   ├── types/                # Core types, primitives, and composite layouts
│   │   │   ├── symbols/              # Symbol, SymbolTable, Generics, Annotations
│   │   │   ├── resolution/           # Resolver, monomorph registry, instantiate, clone, rewrite
│   │   │   ├── declaration/          # Declaration collector & member registration
│   │   │   ├── checker/              # Type checker, expression/statement analysis, for desugaring, pattern matching
│   │   │   └── lowering/             # AST + SymbolTable -> compiler.ir.Module lowering (IrLowerer)
│   │   ├── codegen/                  # Pure IR -> LLVM-C API backend (IrCodeGen, zero AST/Sema imports)
│   │   └── driver/                   # Pipeline driver, options, and commands
│   ├── config/                       # TOML configuration parser
│   ├── fmt/                          # Code formatter
│   └── lsp/                          # Language Server Protocol implementation
├── lib/
│   └── std/                          # Standard library (io, sys, collections, mem, etc.)
├── tests/
│   ├── features/                     # Language feature test suite
│   ├── golden/                       # LLVM IR digest snapshots
│   ├── stdlib/                       # Standard library tests
│   └── unit/                         # Compiler unit tests
├── dist/                             # Release artifacts (gitignored)
│   └── kobel-preview-win-x64/        # Preview bundle: kobel.exe + LLVM-C.dll + lld-link.exe + lib/std
├── llvm/                             # LLVM-C 23.1.1 binding package (workspace member)
├── scripts/
│   ├── package_win.ps1               # Builds the Windows x64 preview bundle (bootstrap seed)
│   └── check.ps1                     # CI quality gate runner
├── kobel.toml                        # Project build configuration
└── AGENTS.md                         # Coding conventions and development rules
```

---

## 6. Core Engineering Invariants

1. **AST Immutability (I1):** AST nodes parsed during Stage 1 remain structurally immutable. Per-instance type information, method resolutions, and identifier mangling are recorded in semantic side tables (`InstanceRecord.ann_map`). Lowering (`IrLowerer`) reads the checked AST and emits fresh value-owned `compiler.ir` nodes without mutating AST nodes in place.
2. **Typed IR Boundary & Backend Isolation (I2):** `compiler.ir` is a self-contained, value-owned, pool-indexed structured IR (`Module`, `Function`, `Stmt`, `Expr`, `Place`, `ValueType`, `Intrinsic`) verified by `Module.verify()` before codegen runs. `compiler.codegen` (`IrCodeGen`) imports ONLY `compiler.ir`, `compiler.core`, `llvm`, and `std.*` — it has zero AST/Sema imports and performs zero type inference or source-level desugaring.
3. **One-Way Module Dependencies:** The dependency graph is strictly acyclic:
   `std.*` → `compiler.core` → `compiler.ir`
   `std.*` → `compiler.core` → `compiler.lexer` → `compiler.ast` → `compiler.parser` → `compiler.loader` → `compiler.semantic.types` → `compiler.semantic.symbols` → `compiler.semantic.resolution` → `compiler.semantic.declaration` → `compiler.semantic.checker` → `compiler.semantic.lowering` (also → `compiler.ir`)
   `compiler.codegen` depends ONLY on `std.*`, `compiler.core`, `compiler.ir`, and `llvm` → `compiler.driver` → `main`.
   Zero dependency cycles across subsystems (`checker` never imports `lowering`, `codegen` never imports `ast`/`semantic`).
4. **Byte-Identical Fixpoint:** Any valid refactoring of compiler passes must preserve byte-identical LLVM IR output when the compiler compiles itself.
