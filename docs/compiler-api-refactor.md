# Kobel Composable Compiler API Refactoring Plan

This document is the authoritative design specification and 5-phase migration roadmap for refactoring the self-hosted Kobel compiler into a composable, zero-raw-pointer, zero-`Arena` architecture shared by `driver`, `lsp`, `fmt`, and `inspect`.

For the current architecture and bootstrap lifecycle, see [`architecture.md`](architecture.md). For the current semantic analysis map, see [`sema.md`](sema.md). For the language grammar and semantics, see [`spec.md`](spec.md).

---

## 1. Codebase Audit & Current Pain Points

Auditing `src/compiler/`, `src/lsp/`, and `src/fmt/` revealed nine concrete root causes behind the compiler's readability and extensibility friction.

### 1.1 Boolean Flag Sprawl in `BodyChecker`

`src/compiler/semantic/checker/checker.kb` declares `BodyChecker` with nearly 40 fields, including 30+ mutable context flags and stacks (`is_stmt_level`, `in_safe_nav_context`, `in_elvis_lhs`, `defer_depth`, `is_assign_target`, `infer_blocked`, `inferring`, `inferring_fn_return`, `when_depth`, `when_subject`, `in_lambda`, `lambda_scope`, `lambda_return_type`, `lambda_has_yield`, `lambda_inferring_return`, `allowing_fn_param_ref`, `catch_yield_expected`, `catch_yield_seen`, `in_main_fn`, `in_unpack_fn`, `non_null_paths`, `non_null_marks`, `defer_untyped_int_finalize`, etc.). Every sub-module in `checker/` must manually save and restore these implicit flags across recursive calls.

### 1.2 `Arena` and Raw Pointer Proliferation

Raw pointers (`*AstNode`, `*Type`, `*Symbol`, `*Scope`, `*StructType`, `*EnumInfo`) and `arena: &Arena` parameters are threaded across `parser`, `loader`, `semantic/types`, `semantic/symbols`, `semantic/declaration`, `semantic/resolution`, `semantic/checker`, `semantic/lowering`, `fmt`, and `lsp`.

Representative `arena` reference counts in `src/compiler/`:
- `semantic/resolution/clone.kb`: 69
- `semantic/resolution/instantiate.kb`: 34
- `semantic/checker/for_desugar.kb`: 30
- `semantic/types/primitive.kb`: 20
- `semantic/checker/access.kb`: 19
- `semantic/declaration/collector.kb`: 19

By contrast, `compiler.ir` and `compiler.codegen` already contain **0** occurrences of `arena` and **0** occurrences of `*AstNode`, `*Type`, `*Symbol`, `*Scope`, `*StructType`, or `*EnumInfo`, proving that flat value pools with dense `u32` IDs work cleanly in self-hosted Kobel.

### 1.3 Fake `NodeId` and Raw-Address Side-Tables

`src/compiler/ast/node.kb` computes `NodeId` by truncating a 64-bit pointer: `(node.addr() / 8) as u32`. Meanwhile, `SemanticTable` in `src/compiler/semantic/symbols/annotations.kb` maintains **15** separate `HashMap<usz, ...>` tables keyed by raw memory address `node.addr()` (`node_types`, `resolved_methods`, `resolved_nodes`, `node_instances`, `is_patterns`, `predicate_patterns`, `lambdas`, `closure_calls`, `fn_types`, `fn_sigs`, `ident_names`, `obj_replaces`, `var_types`, `drop_flag_vars`, `fn_modules`).

### 1.4 Leaky Synthetic AST Nodes and Checker-Side Synthesis

`NodeData` in `src/compiler/ast/node.kb` mixes source syntax with semantic and lowering artifacts (`StructCtorExpr`, `EnumCtorExpr`, `SizeOfParam`). In addition, `semantic/checker/for_desugar.kb` constructs 30+ synthetic AST nodes via `self.arena.node(...)` during body checking, breaking strict AST immutability and forcing `BodyChecker` to own an `Arena`.

### 1.5 Dual Side-Tables, C99-Era AST Cloning, and LSP Leakage

Two parallel annotation models exist:
- `SemanticTable` for concrete functions and declarations.
- `AnnotationEntry` (12 fields) inside `InstanceRecord.ann_map` for monomorphized generic instances.

To bridge them for code emission, `semantic/resolution/clone.kb` (696 lines) still implements `materialize_body` — a leftover from the removed C99 backend. Furthermore, `SemanticTable` stores LSP-only lint state (`checked_var_decls`, `checked_mut_self_fns`, `mutated_decl_keys`, and `unnecessary_unwraps` keyed by `"U:<fid>:<line>:<col>"`).

### 1.6 High-Level Features Pushed Down into `compiler.ir` and `codegen`

`compiler.ir/expr.kb` and `compiler.codegen/expr.kb` (1,109 lines) directly emit LLVM CFG for high-level language constructs: `SafeNav`, `Elvis`, `Try`, `Catch`, `Unwrap`, `Match`, `TagTest`, `RangeTest`, `Defer`, and `ShortCircuit`. For example, `IrCodeGen.emit_binary` inspects `self.is_safe_nav_expr(ir, lhs_id)` to special-case comparisons on safe-navigation chains. Adding a high-level control-flow feature currently requires editing Parser → AST → Checker → Lowering → IR → LLVM Codegen.

### 1.7 Uninterned Types and 11-Subpass `DeclarationCollector`

`src/compiler/semantic/types/type.kb` allocates a fresh `Type` in `Arena` on every `pointer_type`, `nullable_pointer_type`, `array_type`, `fn_type`, `fn_ptr_type`, and `error_union_type` call rather than interning composite types. Meanwhile, `semantic/declaration/collector.kb` (1,187 lines) orchestrates 11 ordered sub-passes and manually copies state back and forth with `TypeResolver` via `to_resolver()` / `apply_resolver()`.

### 1.8 Hardcoded Diagnostics Scattered Across Passes

There are ~370 `report_error` / `report_warning` / `Diagnostic.*` call sites across `src/compiler/` (`checker`: ~218, `declaration`: ~84, `resolution`: ~58, `parser`/`lexer`/`loader`: ~10). Message strings, formatting, and hints are embedded inline, with no centralized catalog or stable compiler error codes.

### 1.9 Missing Shared `CompilerSession` / Query API

Because no high-level session or query facade exists, tooling consumers duplicate AST walking and pipeline wiring. As a result, consumer files are the largest files in the entire repository:
- `src/lsp/ast_index.kb`: 1,910 lines
- `src/lsp/analysis.kb`: 1,889 lines
- `src/lsp/lint.kb`: 1,791 lines
- `src/fmt/formatter.kb`: 1,233 lines
- `src/lsp/kblint.kb`: 1,081 lines
- `src/compiler/driver/inspect.kb`: 990 lines

---

## 2. Core Architectural Invariants

All five refactoring phases enforce the following nine invariants:

1. **Zero Raw Pointers and Zero `Arena` Above C ABI**: Raw pointers (`*T`, `&T`) are restricted strictly to C ABI boundaries (`llvm/`, `std` syscalls). Every compiler store owns flat value pools (`List<T>`) indexed by dense `u32` newtype IDs, `IdRange`, and `Option<Id>`.
2. **Pure, 100% Immutable Syntactic AST (`AstStore`)**: Syntax nodes are split into four strongly-typed pools and IDs (`ExprId`, `StmtId`, `TypeRefId`, `DeclId`), plus `AstRef` for generic tooling. Lowered/semantic nodes are removed from AST. `GroupExpr` and `Span` are preserved so `fmt` + `CommentTable` work cleanly without a heavy CST.
3. **Checker Never Builds AST**: `BodyChecker` is strictly read-only over `AstStore`. All desugaring (`for..in`, string interpolation, `?.`, `?:`, `?`, `!:`, `when`, `defer`, drop-glue) lives uniformly in IR lowering and `IrPipeline` passes built with `IrBuilder`.
4. **Interned `TypeStore` and `SymbolStore`**: Primitive and composite types are structurally interned inside `TypeStore`, turning type equality into a single `TypeId == TypeId` (`u32`) comparison.
5. **Unified `BodyDecisions` and Zero AST Cloning**: Regular functions, monomorphized generic instances, and trait default methods all follow the same flow: `(DeclId, TypeEnv) -> BodyChecker -> BodyDecisions -> IrLowerer -> ir.Function`. This removes `materialize_body`, `AnnotationEntry`, and nearly all of `clone.kb` and `rewrite.kb`.
6. **Single `compiler.ir.Module` with Progressive Lowering (`IrPipeline`)**: One IR container transitions from High Ops to Core Ops through named, composable `IrPass` steps using `IrBuilder` / `FnBuilder`. `Module.verify(IrLevel.CORE)` gates `IrCodeGen`. The driver exposes `--dump-ir-after=<pass>` and `--verify-each-pass`. `IrCodeGen` translates only ~15 Core Ops and stays untouched when adding high-level features.
7. **Hybrid Feature Composition**: Parser and Checker use static feature modules with exhaustive `when` dispatch and scoped `CheckCtx` (matching Kobel's static trait model without `dyn Trait` vtables), while IR lowering uses a named `IrPipeline`.
8. **Centralized Typed `DiagCatalog`**: Diagnostics live in `compiler.core.diag` with compile-time-checked `DiagKind` variants, stable codes (`E1xxx`–`E5xxx`, `W0xxx`), and centralized messages/hints compiled directly into `kobel.exe` and shared with LSP.
9. **Single `CompilerSession` Facade and Strict Acyclic DAG**: `driver`, `lsp`, and `inspect` share `compiler.session` (with zero `codegen`/`llvm` dependency); `fmt` stays lightweight on `lexer`/`ast`/`parser`. `scripts/check.ps1` (including byte-identical LLVM IR fixpoint) must be green at the end of every phase.

---

## 3. Acyclic Module Dependency Graph & Target Layout

### 3.1 Dependency DAG

```text
std.*
  └──▶ compiler.core (source, naming, diag)
         ├──▶ compiler.ir (ids, types, expr, stmt, function, module, builder, verify, printer)
         │      └──▶ compiler.ir.passes (pipeline + named lowering passes)
         └──▶ compiler.lexer
                └──▶ compiler.ast (AstStore, AstBuilder, AstRef)
                       └──▶ compiler.parser (Pratt tables + combinator helpers)
                              ├──▶ fmt (lightweight: no loader, sema, ir, or llvm)
                              └──▶ compiler.loader
                                     └──▶ compiler.semantic.types (TypeStore)
                                            └──▶ compiler.semantic.symbols (SymbolStore)
                                                   └──▶ compiler.semantic.resolution
                                                          └──▶ compiler.semantic.declaration
                                                                 └──▶ compiler.semantic.checker (CheckCtx, BodyDecisions)
                                                                        └──▶ compiler.semantic.lowering (also ──▶ compiler.ir)
                                                                               └──▶ compiler.session (no codegen/llvm)
                                                                                      ├──▶ lsp
                                                                                      └──▶ compiler.driver (joins session + codegen) ──▶ main

compiler.codegen ──▶ ONLY std.*, compiler.core, compiler.ir, llvm
```

Rules:
- Zero circular dependencies across subsystems.
- Every `.kb` file's `mod` declaration matches its directory path.
- `compiler.session` must never import `compiler.codegen` or `llvm`.
- `compiler.codegen` must never import `compiler.ast`, `compiler.semantic.*`, or `compiler.session`.

### 3.2 Target Directory Layout

```text
src/compiler/
├── compiler.kb                    # Compiler facade (options + CLI commands)
├── core/
│   ├── source.kb                  # Span, SourceFile, SourceMap
│   ├── naming.kb                  # Deterministic symbol mangling
│   ├── diagnostic.kb              # Severity, Diagnostic, DiagSink, rendering
│   └── diag/                      # Centralized DiagCatalog (mod compiler.core.diag)
│       ├── catalog.kb             # DiagKind, DiagTemplate, render_diag()
│       ├── syntax.kb              # E1xxx (lexer) & E2xxx (parser) templates
│       ├── sema.kb                # E3xxx (decl/resolve) & E4xxx (checker) templates
│       ├── ir.kb                  # E5xxx (lowering/IR/codegen) templates
│       └── warnings.kb            # W0xxx warning templates
├── lexer/                         # Token, TokenType, Lexer
├── ast/                           # Pure syntactic AstStore (4 IDs) & AstBuilder
│   ├── ids.kb                     # ExprId, StmtId, TypeRefId, DeclId, AstRef, IdRange
│   ├── expr.kb                    # ExprKind (syntax only)
│   ├── stmt.kb                    # StmtKind (syntax only)
│   ├── types.kb                   # TypeRefKind (syntax only)
│   ├── decl.kb                    # DeclKind, Param, GenericParam, Attribute
│   ├── store.kb                   # AstStore flat pools & read helpers
│   └── builder.kb                 # AstBuilder (used exclusively by parser)
├── parser/                        # Pratt + recursive-descent parser & helpers
├── loader/                        # ModuleLoader, SourceCache (populates AstStore)
├── ir/
│   ├── base.kb                    # Dense IDs, IdRange, FaultLoc
│   ├── types.kb                   # ValueType, StructDef, EnumDef
│   ├── builtin.kb                 # Intrinsic definitions
│   ├── expr.kb                    # High Ops + Core Ops
│   ├── stmt.kb                    # LocalDef, Stmt, StmtKind
│   ├── function.kb                # Function, ExternFunction, GlobalDef
│   ├── module.kb                  # Module container
│   ├── builder.kb                 # IrBuilder & FnBuilder
│   ├── verify.kb                  # Module.verify(IrLevel.HIGH | IrLevel.CORE)
│   ├── printer.kb                 # Human-readable IR formatter
│   └── passes/                    # Named Progressive Lowering passes (mod compiler.ir.passes)
│       ├── pipeline.kb            # IrPass, IrPipeline, --dump-ir-after, --verify-each-pass
│       ├── lower_for.kb           # High For -> While + counter / Iterable calls
│       ├── lower_interp.kb        # High Interp -> StringBuilder / Stringer calls
│       ├── lower_defer.kb         # Defer -> LIFO cleanup before exits
│       ├── lower_safe_nav.kb      # SafeNav / Elvis -> guarded If branches
│       ├── lower_error_union.kb   # Try / Catch / Unwrap -> tag check + EuWrap
│       ├── lower_match.kb         # Match / TagTest / RangeTest -> If chains
│       ├── lower_short_circuit.kb # ShortCircuit -> If expressions
│       └── lower_drop_glue.kb     # Scope-exit & reassign drop calls
├── semantic/
│   ├── types/                     # TypeStore (interned TypeId, StructId, EnumId, TraitId, MethodId)
│   ├── symbols/                   # SymbolStore (SymbolId, ScopeId, ModuleId, TemplateId, InstanceId)
│   ├── resolution/                # Generic substitution & monomorph instantiation (no clone.kb/rewrite.kb)
│   ├── declaration/               # Simplified declaration collector & trait/member registration
│   ├── checker/                   # CheckCtx, BodyDecisions, static feature modules
│   └── lowering/                  # IrLowerer reading (AstStore, BodyDecisions, TypeEnv) -> High IR
├── session/                       # CompilerSession shared query API (mod compiler.session)
├── codegen/                       # Thin Core IR -> LLVM-C backend (zero High Ops)
└── driver/                        # Pipeline orchestration, CLI commands, inspect
```

---

## 4. Subsystem API Specifications

### 4.1 `compiler.core.diag` (`DiagCatalog`)

Every compiler error and warning maps to a typed variant of `DiagKind`, eliminating inline string literals across compiler passes and exposing stable codes directly to LSP.

| Code Range | Subsystem | Severity |
|---|---|---|
| `E1xxx` | Lexer | `ERROR` |
| `E2xxx` | Parser | `ERROR` |
| `E3xxx` | Loader, Declaration Collector, Resolution | `ERROR` |
| `E4xxx` | Body & Type Checker | `ERROR` |
| `E5xxx` | Lowering, IR Verification, Codegen | `ERROR` |
| `W0xxx` | Warnings (all passes) | `WARNING` |

```kobel
mod compiler.core.diag;

use compiler.core.Severity;

pub struct DiagTemplate {
	pub code: str,
	pub severity: Severity,
	pub message: str,
	pub hint: str = ""
}

pub enum DiagKind {
	// E2xxx — Parser
	ExpectedToken(expected: str, found: str),
	LambdaParamDefault,
	// E4xxx — Checker
	UndefinedSymbol(name: str),
	TypeMismatch(expected: str, found: str),
	MissingReturn(fn_name: str),
	// W0xxx — Warnings
	UnusedVariable(name: str)
}

pub fn render_diag(kind: DiagKind): DiagTemplate => when (kind) {
	is DiagKind.ExpectedToken as e -> DiagTemplate(
		"E2001", Severity.ERROR, "Expected ${e.expected}, found ${e.found}"
	);
	is DiagKind.LambdaParamDefault -> DiagTemplate(
		"E2002", Severity.ERROR, "Lambda parameters cannot have default values"
	);
	is DiagKind.UndefinedSymbol as u -> DiagTemplate(
		"E4001", Severity.ERROR, "Undefined symbol '${u.name}'"
	);
	is DiagKind.TypeMismatch as t -> DiagTemplate(
		"E4002", Severity.ERROR, "Type mismatch: expected '${t.expected}', found '${t.found}'"
	);
	is DiagKind.MissingReturn as m -> DiagTemplate(
		"E4003", Severity.ERROR, "Function '${m.fn_name}' does not return a value on all paths"
	);
	is DiagKind.UnusedVariable as w -> DiagTemplate(
		"W0001", Severity.WARNING, "Unused variable '${w.name}'"
	);
};
```

`Diagnostic` in `src/compiler/core/diagnostic.kb` gains `pub code: str = ""`, which `LspDiagnostic` consumes directly. `DiagSink` provides `emit(span, file_path, kind)`, `has_errors()`, deduplication, and uniform formatting across all passes.

### 4.2 `compiler.ir.builder` & `compiler.ir.passes` (`IrBuilder` / `FnBuilder` / `IrPipeline`)

One `compiler.ir.Module` serves both high-level lowering and backend emission, separated by `IrLevel`:

```kobel
pub enum IrLevel {
	HIGH,
	CORE
}
```

| Category | Ops |
|---|---|
| **High Ops** (lowered by named `IrPass`es) | `For`, `Interp`, `SafeNav`, `Elvis`, `Try`, `Catch`, `Unwrap`, `Match`, `TagTest`, `RangeTest`, `Defer`, `ShortCircuit`, `DropGlue` |
| **Core Ops** (~15 primitives accepted by `IrCodeGen`) | Literals (`IntLit`, `FloatLit`, `BoolLit`, `CharLit`, `StrLit`, `NullLit`, `ZeroInit`), Places & Refs (`Load`, `Move`, `AddrOf`, `FunctionRef`, `ExternRef`), Ops (`Unary`, `Binary`, `Coerce`), Aggregates (`StructInit`, `EnumInit`, `TupleInit`, `ArrayInit`, `ClosureInit`), Calls (`CallDirect`, `CallExtern`, `CallFunctionPtr`, `CallClosure`, `CallIntrinsic`), `EuWrap`, Core Stmts (`Block`, `Expr`, `LocalInit`, `Assign`, `If`, `While`, `Return`, `Break`, `Continue`, `Yield`) |

`FnBuilder` wraps a `Module` and active `FunctionId` with lexical local scopes and ergonomic helpers so passes read like high-level construction instead of manual pool-ID bookkeeping:

```kobel
pub struct FnBuilder {
	pub fid: FunctionId,
	// Lexical scope stack for local lookup and block construction
	scopes: List<LocalScope> = List()
}

impl FnBuilder {
	pub fn param(&self, m: &Module, name: str, ty: TypeId, is_ptr_borrow: bool = false): LocalId { ... }
	pub fn local(&self, m: &Module, name: str, ty: TypeId, init: Option<ExprId> = Option<ExprId>.NONE): LocalId { ... }
	pub fn lit_i32(&self, m: &Module, value: i32, span: Span = Span()): ExprId { ... }
	pub fn lit_bool(&self, m: &Module, value: bool, span: Span = Span()): ExprId { ... }
	pub fn bin(&self, m: &Module, op: BinaryOp, lhs: ExprId, rhs: ExprId, ty: TypeId): ExprId { ... }
	pub fn load(&self, m: &Module, place: PlaceId, ty: TypeId): ExprId { ... }
	pub fn store(&self, m: &Module, place: PlaceId, value: ExprId): StmtId { ... }
	pub fn call(&self, m: &Module, fn_id: FunctionId, *args: List<ExprId>, ret_ty: TypeId): ExprId { ... }
	pub fn if_else(&self, m: &Module, cond: ExprId, then_s: StmtId, else_s: Option<StmtId>): StmtId { ... }
	pub fn while_loop(&self, m: &Module, cond: ExprId, body: StmtId): StmtId { ... }
	pub fn block(&self, m: &Module, *stmts: List<StmtId>): StmtId { ... }
}
```

`IrPass` and `IrPipeline` organize progressive lowering into small, independently inspectable passes:

```kobel
mod compiler.ir.passes;

pub struct IrPass {
	pub name: str,
	pub run: *fn(&Module): !IrPassError
}

pub struct IrPipeline {
	pub passes: List<IrPass> = List(),
	pub verify_each: bool = false,
	pub dump_after: str = ""
}
```

Default lowering order:
1. `lower_for`
2. `lower_interp`
3. `lower_defer`
4. `lower_safe_nav`
5. `lower_error_union`
6. `lower_match`
7. `lower_short_circuit`
8. `lower_drop_glue`
9. `Module.verify(IrLevel.CORE)` → `IrCodeGen`

CLI flags `--dump-ir-after=<pass>` and `--verify-each-pass` let contributors inspect any transformation in isolation.

### 4.3 `compiler.semantic.types` (`TypeStore`)

Dense value handles replace `*Type`, `*StructType`, `*EnumInfo`, `*TraitInfo`, and `*MethodInfo`:
- `TypeId(u32)`
- `StructId(u32)`
- `EnumId(u32)`
- `TraitId(u32)`
- `MethodId(u32)`

`TypeStore` pre-interns primitives at fixed indices (`0..16`, mirroring `compiler.ir.Module`) and structurally interns composite types (`Pointer`, `Array`, `Fn`, `FnPtr`, `Tuple`, `ErrorUnion`) in hash-backed lookup tables. Type equality becomes `a.value == b.value` with zero recursive pointer traversal and zero `Arena` allocation.

### 4.4 `compiler.semantic.symbols` (`SymbolStore`)

Dense value handles replace `*Symbol`, `*Scope`, `*ModuleScope`, `*GenericTemplate`, and `*InstanceRecord`:
- `SymbolId(u32)`
- `ScopeId(u32)`
- `ModuleId(u32)`
- `TemplateId(u32)`
- `InstanceId(u32)`

`Scope` stores `parent: Option<ScopeId>` and flat `List<SymbolId>` / `HashMap<str, SymbolId>` entries. Every module, import binding, template, and monomorphized instance is referenced by dense `u32` ID.

### 4.5 `compiler.ast` (`AstStore` & `AstBuilder`)

Four strongly-typed IDs split syntax nodes into compact, exhaustive enums:
- `ExprId(u32)` → `exprs: List<Expr>`
- `StmtId(u32)` → `stmts: List<Stmt>`
- `TypeRefId(u32)` → `type_refs: List<TypeRef>`
- `DeclId(u32)` → `decls: List<Decl>`
- `AstRef` → `Expr(ExprId) | Stmt(StmtId) | TypeRef(TypeRefId) | Decl(DeclId)` for generic visitors, spans, and LSP indices.

Variable-length children use `IdRange` into side-pools (`expr_items`, `stmt_items`, `type_ref_items`, `decl_items`, `params`, `when_arms`, `interp_parts`, `attrs`). Semantic-only nodes (`StructCtorExpr`, `EnumCtorExpr`, `SizeOfParam`) are removed completely.

`AstBuilder` wraps `AstStore` with concise constructors (`id`, `bin`, `call`, `block`, `if_stmt`, ...) and is used **strictly by `Parser`**. `Parser` retains its Pratt `Precedence` / `BindingPower` table and `begin_speculation` / `commit_speculation` / `abort_speculation` helpers, gaining small combinator helpers (`delimited`, `separated`, `optional`).

### 4.6 `compiler.semantic.checker` (`CheckCtx` & `BodyDecisions`)

`BodyChecker`'s 30+ mutable flags are replaced by explicit scoped context frames passed cleanly through checking functions:

```kobel
pub struct ExpectedCtx {
	pub ty: Option<TypeId> = Option<TypeId>.NONE,
	pub is_stmt_level: bool = false,
	pub is_assign_target: bool = false
}

pub struct FlowCtx {
	pub return_ty: TypeId,
	pub yield_ty: Option<TypeId> = Option<TypeId>.NONE,
	pub loop_depth: u32 = 0,
	pub defer_depth: u32 = 0,
	pub when_depth: u32 = 0,
	pub in_main_fn: bool = false
}

pub struct NullFlowCtx {
	pub non_null_paths: List<str> = List(),
	pub marks: List<usz> = List()
}

pub struct ClosureCtx {
	pub scope: ScopeId,
	pub return_ty: Option<TypeId> = Option<TypeId>.NONE,
	pub has_yield: bool = false,
	pub captures: List<LambdaCapture> = List()
}

pub struct TypeEnv {
	pub names: List<str> = List(),
	pub types: List<TypeId> = List()
}

pub struct CheckCtx {
	pub expected: ExpectedCtx,
	pub flow: FlowCtx,
	pub null_flow: NullFlowCtx,
	pub closure: Option<ClosureCtx> = Option<ClosureCtx>.NONE,
	pub type_env: TypeEnv = TypeEnv()
}
```

Every checked function body — concrete function, monomorphized generic instance, or trait default method — produces one `BodyDecisions` keyed by dense `ExprId` / `StmtId`:
- `expr_types: HashMap<ExprId, TypeId>`
- `resolved_methods: HashMap<ExprId, MethodId>`
- `resolved_symbols: HashMap<ExprId, SymbolId>`
- `resolved_instances: HashMap<ExprId, InstanceId>`
- `is_patterns: HashMap<ExprId, IsPatternInfo>`
- `lambdas: HashMap<ExprId, LambdaInfo>`
- `drop_flag_vars: HashSet<StmtId>`

`IrLowerer` reads `(AstStore, BodyDecisions, TypeEnv)` directly and emits `ir.Function` — eliminating `materialize_body`, `AnnotationEntry`, `clone.kb`, and `rewrite.kb`.

### 4.7 `compiler.session` (`CompilerSession`)

`CompilerSession` owns the compilation state for one project/workspace without touching `codegen` or `llvm`:

```kobel
mod compiler.session;

pub struct CompilerSession {
	pub sources: SourceMap,
	pub ast: AstStore,
	pub types: TypeStore,
	pub symbols: SymbolStore,
	pub bodies: List<BodyDecisions> = List(),
	pub diags: DiagSink = DiagSink()
}
```

Shared entry points:
- `load_project(entry, extra_roots)`
- `check_all()`
- `lower_ir(mod_name): !LowerError -> ir.Module`
- `type_of(expr: ExprId): Option<TypeId>`
- `symbol_at(file_id: u32, line: usz, col: usz): Option<SymbolId>`
- `def_of(sym: SymbolId): Option<Span>`
- `diagnostics(): *List<Diagnostic>`

LSP-only mutability/unwrap lint tracking moves out of compiler semantic tables into `src/lsp/`. `driver` combines `CompilerSession` with `IrPipeline` and `IrCodeGen`. `fmt` continues to depend solely on `compiler.core`, `compiler.lexer`, `compiler.ast`, and `compiler.parser`.

---

## 5. "LEGO Recipe" — Adding a New Language Feature End-to-End

With the target architecture in place, adding a new language construct (for example, a control-flow expression or loop form) touches four isolated, predictable places:

1. **Syntax (`compiler.ast` + `compiler.parser`)**: Add a variant to `ExprKind` or `StmtKind` (plus any small payload struct), and parse it with `AstBuilder` and Pratt/combinator helpers. Exhaustive `when` checks immediately flag every AST consumer that must handle it.
2. **Diagnostics (`compiler.core.diag`)**: Add any new `DiagKind` variants and their `DiagTemplate` entries (code, severity, message, hint) in one catalog file.
3. **Semantics (`compiler.semantic.checker`)**: Add a focused feature module taking `(ast, expr_id, ctx: &CheckCtx, decisions: &BodyDecisions, diags: &DiagSink)`. Zero AST construction, zero hidden global flags, zero raw pointers.
4. **Lowering (`compiler.semantic.lowering` + `compiler.ir.passes`)**: Emit a High Op (if control flow or desugaring is needed) and add one small standalone `IrPass` using `FnBuilder` that lowers it into Core Ops. Register it in `IrPipeline`, inspect with `--dump-ir-after=<pass>`, and verify with `Module.verify(IrLevel.CORE)`. **`IrCodeGen` requires zero changes.**

---

## 6. 5-Phase Incremental Migration Roadmap

Each phase keeps `scripts/check.ps1` green before moving to the next phase.

### Phase 1: Centralized `DiagCatalog` (`compiler.core.diag`)
- **Goal**: Eliminate hardcoded error/warning strings and establish stable `E1xxx`–`E5xxx` / `W0xxx` codes.
- **Deliverables**:
  - Add `pub code: str = ""` to `Diagnostic` and introduce `DiagSink`.
  - Create `src/compiler/core/diag/{catalog,syntax,sema,ir,warnings}.kb` (`mod compiler.core.diag;`).
  - Migrate ~370 `report_error` / `report_warning` / `Diagnostic.*` sites across `lexer`, `parser`, `loader`, `declaration`, `resolution`, and `checker`.
  - Wire `Diagnostic.code` into `LspDiagnostic.code` in `src/lsp/analysis.kb`.
- **Exit Criteria**: Inline diagnostic message literals removed from compiler passes; `scripts/check.ps1` green with **zero** IR diff (no `snap --update`).

### Phase 2: `IrBuilder`, Named `IrPipeline`, and Core IR Lowering
- **Goal**: Shrink `codegen/expr.kb` (1,109 lines) to a thin ~15-op Core IR backend and establish progressive lowering.
- **Deliverables**:
  - Add `src/compiler/ir/builder.kb` (`IrBuilder`, `FnBuilder`).
  - Add `src/compiler/ir/passes/` (`IrPass`, `IrPipeline`) and driver flags `--dump-ir-after=<pass>` and `--verify-each-pass`.
  - Extend `src/compiler/ir/verify.kb` with `IrLevel.HIGH` and `IrLevel.CORE`.
  - Extract High Ops from `codegen/expr.kb` incrementally into standalone passes: `lower_defer`, `lower_short_circuit`, `lower_safe_nav`, `lower_error_union`, `lower_match`, `lower_drop_glue`.
- **Exit Criteria**: `IrCodeGen` handles only Core Ops (no `is_safe_nav_expr` or high-level CFG emission); `Module.verify(IrLevel.CORE)` enforced before codegen. Review intentional LLVM IR digest diffs, run `scripts/check.ps1 -Update`, and confirm byte-identical fixpoint.

### Phase 3: `TypeStore` and `SymbolStore` (Interned Pool + Dense IDs)
- **Goal**: Remove `*Type`, `*StructType`, `*EnumInfo`, `*MethodInfo`, `*Symbol`, `*Scope`, and `Arena` type/symbol allocators.
- **Deliverables**:
  - Introduce `TypeStore` (`TypeId`, `StructId`, `EnumId`, `TraitId`, `MethodId`) with structural interning in `src/compiler/semantic/types/`.
  - Introduce `SymbolStore` (`SymbolId`, `ScopeId`, `ModuleId`, `TemplateId`, `InstanceId`) in `src/compiler/semantic/symbols/`.
  - Update `declaration`, `resolution`, `checker`, `lowering`, `lsp`, and `tests/unit/test_sema_*.kb` to consume dense IDs and `Option<Id>`.
- **Exit Criteria**: `Arena` type/symbol allocators deleted; structural type equality uses `TypeId == TypeId`; `scripts/check.ps1` green (fixpoint byte-identical).

### Phase 4: `AstStore` (4 Typed IDs), `AstBuilder`, and Unified `BodyDecisions`
- **Goal**: Eliminate `*AstNode`, remove `Arena` from the compiler, eliminate AST cloning/rewriting, and move all remaining desugaring into IR passes.
- **Deliverables**:
  - Replace `AstNode` / `NodeData` with `AstStore` (`ExprId`, `StmtId`, `TypeRefId`, `DeclId`, `AstRef`) and `AstBuilder` in `src/compiler/ast/`.
  - Remove `StructCtorExpr`, `EnumCtorExpr`, and `SizeOfParam` from the AST.
  - Add `lower_for` and `lower_interp` passes in `src/compiler/ir/passes/`; remove `for_desugar.kb` AST synthesis from `BodyChecker`.
  - Unify `SemanticTable` and `AnnotationEntry` into per-body `BodyDecisions`; update `IrLowerer` to read `(AstStore, BodyDecisions, TypeEnv)` directly.
  - Delete `materialize_body`, `src/compiler/semantic/resolution/clone.kb`, and `src/compiler/semantic/resolution/rewrite.kb`.
  - Update `parser`, `loader`, `fmt`, `lsp`, `driver/inspect`, and unit tests.
- **Exit Criteria**: `rg "Arena|\*AstNode|\*Type|\*Symbol|\*Scope" src/compiler` returns 0 matches; `scripts/check.ps1` green (review IR diffs only if `lower_for`/`lower_interp` intentionally alter IR; fixpoint byte-identical).

### Phase 5: Scoped `CheckCtx` and Shared `CompilerSession`
- **Goal**: Dissolve `BodyChecker`'s flag sprawl, collapse `DeclarationCollector` / `TypeResolver` bridging, and unify tooling on `CompilerSession`.
- **Deliverables**:
  - Refactor `BodyChecker` to pass explicit `CheckCtx` frames (`ExpectedCtx`, `FlowCtx`, `NullFlowCtx`, `ClosureCtx`, `TypeEnv`) into focused feature modules.
  - Merge `DeclarationCollector` and `TypeResolver` state cleanly so `to_resolver()` / `apply_resolver()` bridges disappear.
  - Add `src/compiler/session/` (`CompilerSession`, zero `codegen`/`llvm` imports).
  - Move LSP lint tracking (`checked_var_decls`, `checked_mut_self_fns`, `mutated_decl_keys`, `unnecessary_unwraps`) out of semantic tables into `src/lsp/`.
  - Simplify `src/lsp/ast_index.kb`, `src/lsp/analysis.kb`, and `src/compiler/driver/inspect.kb` to query `CompilerSession` and `AstRef`.
- **Exit Criteria**: `scripts/check.ps1` green with byte-identical fixpoint; cut a fresh bootstrap seed bundle with `powershell -File scripts/package_win.ps1`.

---

## 7. Verification Gate & Bootstrap Rules

Every phase must pass the standard repository gate before committing:

```bat
dist\kobel-win-x64\kobel.exe build            :: seed-build v1 from src/main.kb -> build/kobel.exe
powershell -File scripts/check.ps1            :: build -> test -> snap -> fixpoint
powershell -File scripts/check.ps1 -Update    :: accept intentional IR digest diffs only after review
powershell -File scripts/package_win.ps1      :: cut a fresh release seed bundle when needed
```

Post-refactor invariant checklist:
- [ ] `rg "Arena" src/compiler` returns 0 matches.
- [ ] `rg "\*AstNode|\*Type|\*Symbol|\*Scope|\*StructType|\*EnumInfo" src/compiler` returns 0 matches.
- [ ] Raw pointers exist only in C ABI bindings (`llvm/`, `std` syscalls).
- [ ] `compiler.core.diag` owns all compiler diagnostic codes, messages, and hints.
- [ ] `BodyChecker` performs zero AST mutation or synthesis.
- [ ] `Module.verify(IrLevel.CORE)` succeeds before every `IrCodeGen` run.
- [ ] `compiler.session` has zero imports of `compiler.codegen` or `llvm`.
- [ ] `compiler.codegen` has zero imports of `compiler.ast`, `compiler.semantic.*`, or `compiler.session`.
- [ ] `kobel fixpoint` achieves byte-identical LLVM IR output (v1 == v2).
