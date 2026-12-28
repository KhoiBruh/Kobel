# Kobel

A small, self-hosted systems language. The compiler is written in Kobel itself, emits LLVM IR through the LLVM-C API, and links the resulting object with the configured linker (`lld-link` in the preview bundle).

Kobel only runs the configured link command (no `vcvars`, no flag translation); the one thing it adjusts is the backend's scratch directory, pointed at `build/`. Run it from a shell where the linker already works — on Windows that still means MSVC CRT/Windows SDK libraries must be reachable (Developer Prompt environment). Building the compiler itself from source additionally needs the LLVM-C import library and headers (see `llvm/kobel.toml`).

```
.kb source → Kobel v1 → LLVM IR → object → native binary
```

## Features

- **Structs, enums, traits** — data with `struct`, behavior with `impl`, static-dispatched abstraction with `trait`. No classes, no virtual tables.
- **Generics with monomorphization** — generic structs, functions, and methods, specialized at compile time.
- **Pattern matching** — `when` expressions over enums, payloads, and ranges.
- **Null-safety** — safe navigation (`?.`) paired with Elvis (`?:`); short-circuiting conditions, no manual null-check clutter.
- **Expressive strings** — `${...}` interpolation with arbitrary expressions, adjacent-literal concatenation at compile time.
- **Modules** — file-path-based modules (`mod a.b.c`), glob and aliased imports, `pub`-only visibility.
- **C FFI** — `extern "libc"` blocks, variadic calls, C-compatible struct layout.
- **No GC** — single-owner values freed at scope end; move-checked by the compiler.
- **Batteries included** — stdlib (`io`, `str`, `collections`, `mem/arena`, `traits`), plus `fmt`, LSP, and test/snapshot tooling.

## Quickstart

```bat
:: extract kobel-preview-win-x64.zip (release bundle) and add its folder to PATH
dist\kobel-preview-win-x64\kobel.exe build    :: seed-build → build\kobel.exe
.\build\kobel.exe hello.kb -o hello          :: compile a program
powershell -File scripts/check.ps1           :: full gate: build → test → snap → fixpoint
```

```kobel
use std.io.*;

pub fn main() {
    val name = "Kobel";
    println("Hello, ${name}!");
}
```

## Roadmap

- [x] Self-hosted compiler (Kobel → LLVM IR → native)
- [x] Generics, traits, pattern matching, null-safety operators
- [x] Bootstrap fixpoint: v2 emits byte-identical LLVM IR vs v1
- [x] Bootstrap from the preview bundle seed (kobel.exe + LLVM-C.dll + lld-link.exe)
- [ ] Error union types / faults
- [ ] Lambda / closures
- [ ] Freestanding (no-libc) target
- [ ] Concurrency model
- [ ] Package manager / build system

## Docs

- `docs/spec.md` — language specification (source of truth)
- `docs/architecture.md` — compiler architecture and bootstrap plan
- `docs/sema.md` — semantic-analysis pass map
- `AGENTS.md` — contributor and agent guide (build, layout, code standards)
