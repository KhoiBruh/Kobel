# Kobel Language Specification

> The reference implementation is the self-hosted compiler in `src/`. Where this specification and the compiler disagree, this document is updated to match compiler reality or an issue is opened.

---

## 1. Overview

- **Paradigm:** Procedural with object-oriented and functional features. No `class` keyword: `struct` holds data, `impl` holds behavior, `object` holds non-instantiable static functions and constants, and `trait` provides static abstraction.
- **Dispatch:** 100% static compile-time dispatch. No virtual method tables (vtables), no runtime type overhead.
- **Compilation model:** Kobel source (`.kb`) → LLVM IR (via the LLVM-C API) → object file → native binary via the configured linker (`lld-link` on Windows).
- **Memory model:** Explicit ownership without garbage collection. Values have single ownership and are freed at scope end. Raw pointers (`*T` read-only, `&T` mutable) are available for low-level systems programming.
- **Error model:** Explicit error union types (`T ! E` and `!E`) backed by `fault` declarations, propagation (`?`), catch/recovery (`!:`), force-unwrap (`!`), and null-safety operators (`?.` and `?:`).

---

## 2. Lexical Structure

- **Blocks:** Delimited by curly braces `{ ... }`.
- **Comments:** Line comments `// ...` and block comments `/* ... */`.
- **Keywords (hard):**
  `as`, `break`, `continue`, `defer`, `else`, `enum`, `extern`, `false`, `fault`, `fn`, `for`, `if`, `in`, `is`, `null`, `return`, `true`, `use`, `val`, `var`, `when`, `while`, `yield`.
- **Contextual keywords (lexed as `IDENTIFIER`):**
  `struct`, `impl`, `trait`, `const`, `pub`, `mod`, `op`, `object`, `type`, `new`, `drop`, `self`, `Self`. These act as declaration/modifier keywords in declaration positions and remain valid variable, parameter, field, member, and loop binding names inside functions and types.
- **Identifiers:** `[A-Za-z_][A-Za-z0-9_]*`. Module segments must be valid identifiers (hard keywords cannot be module path segments).

### Literals

- **Integers:** Decimal (`42`), hex (`0xFF`), binary (`0b1010`), octal (`0o77`), and digit separators (`1_000_000`).
- **Suffixes (uppercase):**
  - Signed: `B` (`i8`), `S` (`i16`), `L` (`i64`), `Z` (`isz`).
  - Unsigned: `UB` (`u8`), `US` (`u16`), `U` (`u32`), `UL` (`u64`), `UZ` (`usz`).
  - Default: `i32` when unsuffixed.
- **Contextual numeric inference:** An unsuffixed numeric literal adapts to the expected type from its surrounding context (e.g. variable annotation, function argument, binary operation):
  ```kobel
  val a: usz = 0;   // 0 infers to usz
  val b = a + 1;    // 1 infers to usz
  ```
- **Floats:** `f64` by default (`3.14`, `1.0D`), or `F` suffix for `f32` (`3.14F`).
- **Booleans:** `true`, `false`.
- **Characters:** ASCII character literal `'a'`. Escape sequences: `\n`, `\r`, `\t`, `\\`, `\'`, `\"`, `\0`, and `\xHH` (two-digit hex byte, also in string literals).
- **Strings:** Double-quoted `"hello"`. Strings are owned and heap-allocated.

---

## 3. Primitive Types

| Group | Types | Notes |
|---|---|---|
| Signed integers | `i8`, `i16`, `i32`, `i64`, `isz` | `isz` matches pointer width |
| Unsigned integers | `u8`, `u16`, `u32`, `u64`, `usz` | `usz` matches pointer width |
| Floating point | `f32`, `f64` | IEEE-754 |
| Boolean | `bool` | `true` or `false` |
| Character | `char` | 1-byte ASCII character |
| String | `str` | Length-tagged string |
| None | `none` | Unit / no return value |

### Numeric Conversions

- **Lossless widening only:** Implicit numeric conversions (in assignments, parameters, returns, and binary operations) are allowed **only** when no value or precision can be lost:
  - Signed → signed: `i8 -> i16 -> i32 -> i64`, and `i8/i16/i32 -> isz`.
  - Unsigned → unsigned: `u8 -> u16 -> u32 -> u64`, and `u8/u16/u32 -> usz`.
  - Unsigned → strictly wider signed: `u8 -> i16/i32/i64/isz`, `u16 -> i32/i64/isz`, `u32 -> i64`.
  - Float → wider float: `f32 -> f64`.
  - Integer → float: `i8/u8/i16/u16 -> f32/f64` and `i32/u32 -> f64`.
- **Portable `isz` / `usz`:** `isz` and `usz` are distinct pointer-width types; converting between `usz <-> u64` or `isz <-> i64` requires an explicit `as` cast.
- **Explicit `as` required:** Any narrowing conversion (`i64 -> i32`, `f64 -> f32`), signed/unsigned mismatch (`i32 -> u32`, `i32 + usz`, `i32 < u32`), or lossy int-to-float conversion (`i64 -> f64`, `i32 -> f32`) is a compile error and requires `as`. Untyped numeric literals still adapt contextually.

### String Features

- **String interpolation:** Inside `"..."`, `${expression}` interpolates any value whose type implements the `Stringer` trait (primitives, numbers, and custom types):
  ```kobel
  val name = "Kobel";
  val count = 42;
  println("Hello ${name}, count = ${count}");
  ```
  Use `\$` for a literal dollar sign.
- **Adjacent string concatenation:** String literals separated only by whitespace or newlines merge at compile time:
  ```kobel
  val query = "SELECT id, name "
              "FROM users "
              "WHERE active = 1;";
  ```
- **C pointer interop (explicit only):** `str` never implicitly converts to or from `*char` / `*u8` (and `as` between `str` and pointers is forbidden). Use `s.c_str()` (null-terminated `*char`) or `s.data` (raw `*char`) to obtain a pointer, and `str(ptr)` (null-terminated) or `str(ptr, len)` (explicit `usz` byte length) to construct a `str` from a non-null `*char` / `*u8` / `*i8`.

### Nullable Types and Pointers

- **Raw pointers:**
  - `*T`: Non-null read-only pointer (dereferenced automatically where the pointee type is expected, via `p.field`, or explicitly via `p.read()`).
  - `&T`: Non-null mutable pointer.
  - Pointers to `none` (`*none`, `&none`, `?*none`, `?&none`) are forbidden; use `*u8` / `&u8` (or `?*u8` / `?&u8`) for raw byte buffers and opaque FFI handles.
  - Typed pointers never implicitly decay to `*u8` / `&u8`; cast explicitly with `as *u8` / `as &u8` when needed.
  - Pointer indexing `p[i]` is **not** allowed on raw pointers; use `p.read()` / `p.read(i)`, `p.write(v)` / `p.write(i, v)` (`&T` only), or `p.offset(i)` (preserves mutability, accepts any integer including negative offsets).
  - Non-null pointers to indexable types (`*List<T>`, `&List<T>`, `*HashMap<K, V>`, `*Array<T>`, `*str`, or any struct implementing `op get`/`op set`) auto-dereference on `p[i]` / `p[i] = v`, enforcing pointer mutability on writes.
  - Prefix `&`/`*` operators do not exist. Where an `&T`/`*T` is expected (call argument, assignment, return, annotated declaration), a value of type `T` has its address taken automatically; where `T` is expected, a `*T`/`&T` value dereferences automatically (nullable pointers must be null-checked or unwrapped with `!` first). Use `.read()` to copy a pointee explicitly in operand positions (arithmetic, comparisons).
- **Nullable pointers:**
  - `?*T`: Nullable read-only pointer (e.g., `?*Node`, `?*?*Node`, `*?*Node`).
  - `?&T`: Nullable mutable pointer (e.g., `?&Node`, `&?*Node`).
  - Only pointer types may be nullable; non-pointer value types cannot hold `null`.
- **Safe navigation (`?.`):** Accesses a field or calls a method only if the pointer is not null; evaluates to `null` or a default if null.
- **Elvis operator (`?:`):** Provides a fallback value or early return on `null` (nullable pointers, `str`, safe-navigation chains) or `.NONE` (`Option<T>` value enums):
  ```kobel
  val name = node?.name ?: "anonymous";
  val next = node?.next ?: return false;
  val id = maybe_id ?: return .NONE;
  ```
- **Target-typed leading-dot enum constructors:** When the expected type is known (return, `val`/`var`, assignment, call argument, default value, or `ErrorUnion` ok/err), enum and fault variants may omit the type name (e.g., `.NONE`, `.SOME(42)`, `.RED`, `.Circle(2.0)`, `.Missing`).
- **Casts (`as`):**
  - `x as T` is strictly whitelisted to two categories:
    1. **Numeric ↔ Numeric:** any integer or floating-point type to any integer or floating-point type (e.g., `i64 as i32`, `f64 as u64`, `usz as i64`).
    2. **Pointer → Pointer:** preserving nullability and mutability (cannot drop `?` and cannot cast read-only `*T` to mutable `&U`).
  - All other `as` casts (`bool <-> int`, `struct`, `enum`, `char <-> int`, `str <-> ptr`, `ptr <-> int`, `null`, `fault` / error union) are compile errors; use `.value` / `Enum(v)`, `.code()` / `char(c)`, `.c_str()` / `.data` / `str(ptr)` / `str(ptr, len)`, `.addr()`, `is` / `!is`, or `if (b) 1 else 0` instead.

---

## 4. Structs, Methods, and Traits

### Structs and Implementation

```kobel
pub struct Point {
    pub x: i32,
    pub y: i32 = 0    // default field value
}

impl Point {
    // Constructor (implicitly returns Self; return type cannot be declared)
    pub new(x: i32, y: i32 = 0) => Self(x, y);

    // Static helper
    pub fn origin(): Self => Self(0, 0);

    // Instance method (read-only pointer receiver)
    pub fn length_squared(*self): i32 => self.x * self.x + self.y * self.y;

    // Mutating instance method (mutable pointer receiver)
    pub fn translate(&self, dx: i32, dy: i32) {
        self.x += dx;
        self.y += dy;
    }
}
```

- **Fields:** Declared inside `struct`. Fields support `pub` visibility and default initializers.
- **Constructors (`new`):** Declared with `new(...) [=> expr; | { ... }]` inside `impl`. Constructors never declare a return type (specifying a return type is a syntax error); they implicitly return an instance of `Self`. Instances are created via `TypeName(...)`.
- **Destructors (`drop`):** Declared inside `impl StructName` as `drop { ... }` with an implicit `&self` receiver (no parameters, no `pub`, compiler-invoked only). Any `struct` declaring `drop` — or transitively containing a field with `drop` — is **move-only** and automatically destroyed at scope exit (after running `drop`, its `drop`-bearing fields are dropped in reverse declaration order), before overwrite assignment, and on early `return`/`break`/`continue`. Conditional moves use automatic drop flags, and `std.memory.drop(x)` releases a value early.
- **Parameter passing modes:** Function and method parameters follow one uniform rule matching `self`:
  - `*x: T`: read-only borrow (auto-borrowed at the call site: `read(val)`).
  - `&x: T`: mutable borrow (auto-borrowed at the call site: `mutate(var_val)`; caller variable must be mutable).
  - `x: T`: owned / move for `drop` types (copies for primitives and plain POD structs).
  - Call-site aliasing exclusivity forbids passing the same root variable to two borrow parameters when at least one is `&`, and returning a pointer to a local variable or borrow parameter is rejected.
- **Methods:** Defined in `impl StructName` blocks.
  - Instance methods require an explicit receiver:
    - `*self`: Read-only pointer receiver (`const T*`).
    - `&self`: Mutable pointer receiver (`T*`).
    - bare `self`: Consuming/move receiver (moves/consumes the caller variable).
  - **Receiver mutability overloading:** A struct, `impl`, or `trait` may declare both a `*self` overload and a `&self` overload with the same method (or `op get`) name and arity. Mutable receivers (`var`, `&T`, `&self`) select the `&self` overload; immutable receivers (`val`, `*T`, `*self`, rvalues) select the `*self` overload. Declaring two overloads with the same receiver mutability and arity remains a compile error.
  - Static methods omit `self` and are called via `TypeName.method(...)` or `Self.method(...)` within `impl`.
- **Construction:**
  - Unified constructor syntax: `Point(1, 2)` calls a `new(x, y)` constructor defined in `impl Point` if present, otherwise constructs struct fields positionally.
  - Raw struct construction: `Self(1, 2)` inside `impl` constructs fields directly without calling `new`.

- **Struct rules:** Every `struct` must declare a `{ ... }` body containing at least one field; empty structs (`struct A {}`) and semicolon declarations (`struct A;`) are not allowed. Mutually referential structs resolve order-independently across the module without forward declarations:
```kobel
struct B {
    pub a: *A
}

struct A {
    pub b: ?*B = null
}
```

### Objects (`object`)

Use `object` (instead of an empty `struct` + `impl`) to group static functions and constants that have no runtime instance:

```kobel
pub object Math {
    pub const PI_APPROX: f64 = 3.14159;

    pub fn square(x: i32): i32 => x * x;
    pub fn identity<T>(v: T): T => v;
}
```

- **Allowed members:** Only `fn` (including generic functions) and `const` declarations are allowed inside `object`; fields, `new` constructors, `op` overloads, `self`/`*self`/`&self` receivers, generic parameters on the object itself (`object Foo<T>`), and external `impl ObjectName` / `impl Trait for ObjectName` blocks are forbidden.
- **No instances:** An `object` cannot be instantiated (`Math()`), used as a type (`var x: Math`, `*Math`), or used directly as a value. Access members via `ObjectName.member` (or `Self.member` inside the object).

### Traits

Traits define shared interfaces with static dispatch:

```kobel
trait Greeter {
    fn name(*self): str;
    // Default implementation:
    fn greet(*self): str => "Hello, " + self.name();
}

impl Greeter for Point {
    fn name(*self): str => "Point(${self.x}, ${self.y})";
}
```

- Traits support inheritance: `trait B : A { ... }`.
- Traits can provide default method implementations that implementors may override.
- Trait bounds on generics: `fn show<T: Greeter>(item: T) { ... }`.

### Associated Types

Traits can declare associated types, resolved per implementation:

```kobel
trait Container {
    type Item;
    fn first(*self): Self.Item;
}

impl Container for IntBox {
    type Item = i32;
    fn first(*self): Self.Item => self.value;
}
```

### Type Aliases & Newtypes

The contextual `type` keyword defines two top-level forms (supporting optional `pub` and generic parameters `<T, ...>`):

```kobel
// Transparent type alias (A and B are interchangeable; no separate `impl`)
pub type OptNodePtr = ?*Node;
pub type PairSame<T> = Pair<T, T>;

// Nominal newtype (distinct type, zero-cost unwrapped in IR)
pub type UserId(u32);
pub type Id<T>(u32);

impl UserId {
    pub fn next(*self): UserId => UserId(self.value + 1);
    pub op equals(*self, other: UserId): bool => self.value == other.value;
}
```

- `type A = B;` is interchangeable with `B`, cannot have its own `impl`, and must not form cycles.
- `type A(B);` is a distinct nominal type: no implicit conversion to or from `B`, does not inherit `B`'s methods or operators, constructs via `A(b)`, accesses the inner value via `.value` (mutable when the receiver is `var` or `&A`), and forwards `drop` automatically (running any custom `drop` on `A` before `B`).
- Both forms are top-level declarations only (cannot appear inside functions, regular blocks, structs, or objects); inside `trait`/`impl`, `type` remains reserved for associated type declarations and bindings (`type Item;` / `type Item = i32;`).

---

## 5. Enums

### Plain Enums

```kobel
enum Status {
    OK,
    NOT_FOUND = 404,
    ERROR
}

val s = Status.OK;
val code = s.value;    // explicit underlying value extraction
val s2 = Status(404);  // explicit construction from underlying value
```

Plain enums are distinct types from their underlying primitive type: implicit conversion to/from the underlying type, direct arithmetic/bitwise/ordering operations, and comparing an enum with a raw primitive are compile errors. Use `.value` and `EnumName(raw)` explicitly (while `==`, `!=`, `in`, and `when` work directly on enum values).

### Payload Enums (Tagged Unions)

```kobel
enum Shape {
    Circle(radius: f64),
    Rect(width: f64, height: f64),
    Empty
}

val c = Shape.Circle(2.5);

val area = when (c) {
    is Shape.Circle as circle -> 3.14159 * circle.radius * circle.radius;
    is Shape.Rect as r -> r.width * r.height;
    is Shape.Empty -> 0.0;
    else -> 0.0;
};
```

- Variants can store named payload fields.
- Payload enums may declare generic type parameters (`enum Option<T> { NONE, SOME(value: T) }`, `enum Result<T, E> { OK(value: T), ERR(error: E) }`). Plain enums (without any payload variant) and payload enums with an explicit underlying type cannot declare generic type parameters.
- Construct generic enum variants explicitly with `Enum<Args>.Variant` (unit) or `Enum<Args>.Variant(args...)` (payload), and match them with `is Enum<Args>.Variant [as alias]` or shorthand `is .Variant [as alias]` / `is [.A, .B]`. Methods and static functions may be attached with `impl Option<T> { ... }` (using `*self` / `self`, not `&self`).
- `is Enum.Variant as alias` binds a pointer to the variant payload.
- `!is Enum.Variant` tests the negation of a type or variant pattern (desugared to `!(x is Variant)`); `else` branches of `if (x !is Variant)` smart-cast `x`, and `as` alias binding is rejected with `!is`.
- `is [A, B, ...]` and `!is [A, B, ...]` test whether a subject matches (or does not match) any type or variant in the list (with optional `.Variant` shorthand for payload enums and single-element smart casting); `as` alias binding and empty `[]` lists are rejected.

### Faults and Error Unions

Kobel uses `fault` declarations and explicit error union types (`T ! E` and `!E`) instead of exceptions:

```kobel
fault ParseError {
    Empty("Input string is empty"),
    BadByte(pos: usz, byte: u8)("Unexpected null byte")
}

fn parse_byte(s: str): u8 ! ParseError {
    if (s.empty()) return ParseError.Empty;
    if (s[0] == '\0') return ParseError.BadByte(0, s[0]);
    return s[0];
}

fn first_or_default(s: str): u8 {
    val b = parse_byte(s) !: err -> when (err) {
        is .Empty -> 0;
        is .BadByte -> 255;
    };
    return b;
}
```

- **`fault` declarations:** Define a closed tagged union of error variants (`>= 1` variant; unit or payload variants). Each variant may carry an optional description string (`NotFound("...")` or `Bad(x: i32)("...")`). Underlying integer types (`: i32`) and explicit discriminant values (`= 0`) are not allowed. Every variant receives a unique global implicit error code (`E0001`, `E0002`, ...) mapped at runtime to its name and description, and tracks the origin source location (`file:line:col` and enclosing function) where it was constructed. Every `fault` automatically implements `Stringer` (for `${err}` formatting) unless a custom `impl Stringer` is supplied.
- **Error union types (`T ! E` / `!E`):** `E` must resolve to a `fault` type. `T ! E` pairs an ok value `T` with `E`; `!E` carries no ok payload (`none`). Function types, nested error unions, and `E ! E` are disallowed as the ok type. Error unions may be used in function returns, parameters, locals, struct fields, function types `(A) -> T ! E`, and generic type arguments.
- **Handling rules:** Produced error union values must be explicitly handled (`?`, `!:`, `!`, `is`, exhaustive `when`, or propagated via `return`) and cannot be ignored or cast with `as` or compared directly with `==`/`!=`.
- **Propagation (`expr?`):** Unwraps the ok value or immediately returns the fault from the enclosing function returning a compatible error union (or from `main()` across any fault type). Forbidden inside lambdas.
- **Recovery (`expr !: fallback`):** Right-associative catch operator evaluated only on error; supports fallback expressions, `err -> expr`, multi-statement `err -> { ...; tail_expr }` (or explicit `yield v;` for early yield), and control-flow transfers (`return`, `break`, `continue`, `yield`).
- **Force-unwrap (`expr!`):** Extracts the ok value or aborts execution with the implicit error code, mapped description, origin site, and panic site if the value holds a fault.
- **Matching (`is`, `!is`, `when`):** Matches the ok type (`is T as v` binding `*T`, or `is none` for `!E`), fault type (`is Fault`), variant (`is Fault.Var`, `is .Var`), or variant list (`is [.V1, .V2]`).
- **Program entry point:** `main` never returns `i32` or `i32 ! E`; see §12.

---

## 6. Generics

Kobel supports generic structs, functions, and methods monomorphized at compile time:

```kobel
struct Box<T> {
    pub value: T
}

impl Box<T> {
    pub fn get(*self): T => self.value;
}

fn identity<T>(x: T): T => x;

// Generic method on struct:
impl Arena {
    pub fn alloc<T>(&self): *T { ... }
}
```

- Type arguments can be explicitly passed (`box.get<i32>()`) or inferred from context (`arena.alloc_val(42)`).

---

## 7. Operators and Overloading

Operators are overloaded using the `op` keyword inside `impl` blocks:

```kobel
pub struct Vec2 {
    pub x: i32,
    pub y: i32
}

impl Vec2 {
    pub op plus(*self, other: Vec2): Vec2 => Vec2(self.x + other.x, self.y + other.y);
    pub op minus(*self, other: Vec2): Vec2 => Vec2(self.x - other.x, self.y - other.y);
    pub op negate(*self): Vec2 => Vec2(-self.x, -self.y);
    pub op equals(*self, other: Vec2): bool => self.x == other.x && self.y == other.y;
    pub op plus_assign(&self, other: Vec2) {
        self.x += other.x;
        self.y += other.y;
    }
}
```

### Supported Operator Names

| Operator Syntax | Method Name | Description |
|---|---|---|
| `a + b` | `plus` | Binary addition |
| `a - b` | `minus` | Binary subtraction |
| `a * b` | `mul` | Binary multiplication |
| `a / b` | `div` | Binary division |
| `a % b` | `rem` | Binary remainder |
| `a & b` | `bit_and` | Bitwise AND |
| `a \| b` | `bit_or` | Bitwise OR |
| `a ^ b` | `bit_xor` | Bitwise XOR |
| `a << b` | `shl` | Bitwise left shift |
| `a >> b` | `shr` | Bitwise right shift |
| `-a` | `negate` | Unary negation |
| `!a` | `not` | Logical not |
| `~a` | `bit_not` | Bitwise not |
| `a == b` | `equals` | Equality check |
| `a < b`, `a > b` | `compare` | Ordering comparison |
| `a[i]` | `get` | Indexed read |
| `a[i] = v` | `set` | Indexed write |
| `x in seq` | `contains` | Containment test |
| `a += b` | `plus_assign` | In-place addition |
| `a -= b` | `minus_assign` | In-place subtraction |
| `a *= b` | `mul_assign` | In-place multiplication |
| `a /= b` | `div_assign` | In-place division |
| `a %= b` | `rem_assign` | In-place remainder |
| `a &= b` | `bit_and_assign` | In-place bitwise AND |
| `a \|= b` | `bit_or_assign` | In-place bitwise OR |
| `a ^= b` | `bit_xor_assign` | In-place bitwise XOR |
| `a <<= b` | `shl_assign` | In-place left shift |
| `a >>= b` | `shr_assign` | In-place right shift |
| `val/var (a, b) = x` | `unpack` | Destructuring declaration |

> **Bitwise precedence:** Unlike C, bitwise operators (`<<`, `>>`, `&`, `^`, `|`) bind tighter than comparison and equality operators (`<`, `<=`, `>`, `>=`, `==`, `!=`), so `flags & MASK == 0` parses as `(flags & MASK) == 0`. Right shift (`>>`) performs logical shift on unsigned integers and arithmetic shift on signed integers.

---

## 8. Control Flow

### Destructuring Declarations

Kobel supports destructuring via the `op unpack` operator:

```kobel
val (k, v) = entry;
var (x, y) = point;

// In for-loops:
for ((k, v) in hashmap) { ... }
for (val (k, v) in &hashmap) { ... }
```

A struct implements destructuring by defining `pub op unpack`:
- **Value / tuple return form** (supports heterogeneous element types and arity overloading; out-pointer `op unpack` is forbidden):
  ```kobel
  pub op unpack(*self): (K, V) => (self.key, self.value);
  // Or single-element unpack:
  pub op unpack(*self): i32 => self.value;
  // Or multi-statement block:
  pub op unpack(*self): (i32, i32) {
      val sum = self.x + self.y;
      return (self.x, sum);
  }
  ```
  Tuple syntax `(A, B)` / `(e1, e2)` is scoped to `op unpack` return types and return expressions.
- **Indexed form** (homogeneous element type):
  ```kobel
  pub op unpack(*self, idx: usz): i32 {
      if (idx == 0) return self.x;
      return self.y;
  }
  ```

### If Expressions and Statements

```kobel
val max = if (a > b) a else b;
```

### Loops

```kobel
// While loop
while (condition) {
    if (should_stop) break;
    if (should_skip) continue;
}

// Ranges
for (i in 0..10) { ... }       // Closed: 0 through 10
for (i in 0..<10) { ... }      // Half-open: 0 through 9
for (i in 0>..<10) { ... }     // Open: 1 through 9
for (i in 10..0) { ... }       // Reverse counting: 10 down to 0
for (c in 'a'..'z') { ... }    // Character ranges

// Iteration over collections and range variables (types implementing Iterable)
val r = 0..10;
for (item in r) { ... }
for (item in list) { ... }
```

### Ranges and Containment

Ranges are first-class values represented by `Range<T>` (defined in `std.range`):
- `..` (closed range, inclusive end bound)
- `..<` (half-open range, exclusive end bound)

Ranges support integers (`i32`, `i64`, `usz`, etc.) and `char`:
```kobel
val r1 = 0..10;          // Range<i32>
val r2 = 0..<len;        // Range<usz>
val rc = 'a'..'z';       // Range<char>

// Containment test with in / !in
if (x in 0..10) { ... }
if (c in 'a'..'z') { ... }
if (x in r1) { ... }
if (x !in r1) { ... }

// Candidate-list containment (zero-allocation inline value, range, and enum tests)
if (c in ['t', 'g', 'k']) { ... }
if (c in ['a'..'z', 'A'..'Z', '_']) { ... }
if (status !in [.OK, .NOT_FOUND]) { ... }
if (shape in [Shape.Circle, Shape.Empty]) { ... }
```

Candidate lists `[a, b, ...]` are valid strictly on the right-hand side of `in` / `!in` (never as standalone array values) and lower directly to short-circuit comparisons without allocating memory. They support primitives, strings, ranges (`..`, `..<`), structs, and enum variants (`Enum.VARIANT`, `.VARIANT`, or bare `VARIANT`, including payload enum tag checks).

When written directly in `for` loop headers (`for (i in 0..10)`, `for (i in 0..<len)`), the compiler lowers them directly to zero-cost C counter loops with automatic bidirectional direction. When assigned to a variable, `Range<T>` implements the `Iterable` trait (`count()`, `at(i)`).

### Pattern Matching (`when`)

`when` works as both an expression and a statement:

```kobel
// Value matching and range patterns
val kind = when (c) {
    'a'..'z', 'A'..'Z' -> "letter";
    '0'..'9'           -> "digit";
    else               -> "other";
};

// Numeric range patterns (including half-open and reverse)
val category = when (score) {
    90..100  -> "A";
    80..<90  -> "B";
    else     -> "C";
};

// Smart cast pattern matching on tagged structs (and grouped type checks)
when (node) {
    is Literal -> return node.value;       // smart cast: node typed as *Literal
    is Binary -> return eval(node.left);
    else -> return 0;
}

val is_valid_node = when (node) {
    is Literal, Binary -> true;            // grouped type pattern: `is A, B`
    else -> false;
};

// Multi-statement block arm (trailing expression without `;` yields implicitly; `yield` for early exit)
val result = when (action) {
    Action.CALC -> {
        val temp = compute();
        temp * 2
    }
    else -> 0;
};

// Implicit receiver (leading-dot) predicate patterns mixed with value patterns
val tag = when (text) {
    .ends_with("a")                -> 1;
    .starts_with("b")              -> 2;
    (.index_of("C") !: 999 as usz) == 3 -> 3;
    "D"                            -> 4;
    else                           -> 0;
};
```

- **Pure subject requirement:** The subject expression inside `when (subject)` cannot contain function or method calls (bind call results to a `val` variable first so the subject is not re-evaluated across arms).
- **Leading-dot patterns (`.member` / `.method()`):** Inside `when (subject)`, a leading `.` or `?.` accesses a field or method on `subject`. Any arm pattern using a leading-dot receiver must evaluate to `bool` and acts as a predicate test.

### Lambdas and Function Types

Function types use arrow syntax `(ParamTypes...) -> ReturnType`. Lambdas support type inference, lexical variable capture, implicit tail expressions, early `yield`, discard `_` parameters, headerless `{ ... }` blocks, and Kotlin-style trailing lambda call syntax:

```kobel
// Explicit function type parameter
fn apply(x: i32, f: (i32) -> i32): i32 => f(x);

// Single-expression lambda (no `yield` required; works with `when` and nested lambdas)
val doubled = apply(5) { x -> x * 2 };
val positive = list.filter { item -> item > 0 };

// Multi-statement block lambda: trailing expression without `;` yields implicitly; `yield` for early exit
val total = list.fold(0) { acc, item ->
    if (item == 0) { yield acc; }
    val next = acc + item;
    next
};

// Wildcard `_` discards unused parameters; headerless `{ ... }` omits `->` when no parameters are used
fn run_once(f: () -> i32): i32 => f();
val factor = 10;
val scaled = apply(5) { n: i32 -> n * factor };
val constant = run_once { 42 };
val ignored = apply(5) { 99 };
val partial = list.fold(0) { _, item -> item };
```

- **Headerless lambdas (`{ ... }`):** Omit the parameter list and `->` whenever none of the parameters are used (works for 0, 1, or N parameters). Empty `{ -> ... }` is a syntax error.
- **Wildcard `_` parameters:** Use `_` in explicit parameter lists (`{ _, item -> ... }`, `{ _, _ -> ... }`) to discard individual parameters without shadowing or duplicate-name conflicts.
- **Implicit tail expressions:** In lambdas, `when`-expression block arms, and `!:` catch blocks, a final expression without a trailing `;` implicitly yields its value. Ending with `;` makes it a normal statement (`none`); `yield expr;` remains available for early yields.
- **Trailing lambdas:** When a call's last argument is a lambda, it must be placed outside `(...)` (and omit empty `()` when it is the only argument). Statements ending in a trailing lambda call still require a terminating `;`.
- **Non-escaping stack closures:** Lambda environments are stack-allocated with zero heap overhead. Lambdas must be passed directly to function calls (or forwarded as a final call argument) and cannot be stored in variables, struct fields, or returned from functions.

### Statements and Increment

```kobel
var count = 0;
count++;       // Statement increment
count--;       // Statement decrement
count += 5;    // Compound assignment
```

### Defer

The `defer` statement schedules cleanup code to execute at scope exit:

```kobel
var arena = Arena(1024);
defer arena.free();
```

---

## 9. Modules and Visibility

```kobel
mod my_project.utils.helpers;

use std.io.*;
use std.collections.List;
use std.collections.HashMap as Map;
```

- **Module path:** Matches the file path. Segments must be valid identifiers.
- **Imports:** Wildcard `use a.b.*` or explicit `use a.b.Symbol`. Import aliasing `use a.b as c` is supported.
- **Visibility:** `pub` exports structs, functions, methods, fields, and constants. Symbols without `pub` are private to their defining module.

---

## 10. Standard Library Highlights

Standard library modules live in `lib/std/`:

- `std.io`: Console I/O (`print`, `println`).
- `std.string`: String utilities (`SearchError`: `index_of`, `index_where`, `last_index_where` returning `usz ! SearchError`).
- `std.filesystem`: Typed filesystem error union `FsError`, stream `File` (`File.open`, `read_all`, `write_all`, `seek`, `tell`, `size`, `flush`), and `Path` (`read_text`, `write_text`, `append_text`, `remove`, `rename_to`, `create_dir`, `create_dir_all`, `list_dir`, `entries`, `open_read`, `open_write`, `open_append`).
- `std.collections`: Generic dynamic containers & `CollectionError`:
  - `Array<T>`: Owned fixed-size heap array with automatic `drop` (`Array<T>(1, 2, 3)`, `array_filled<T>(n, val)`, `a[i]`, `a[i] = v`, `fill`, `clone`, `as_slice`, `slice`).
  - `Slice<T>`: Non-owning read-only contiguous view (16 bytes, trivially copyable; `s[i]`, `first`, `last`, `slice`, `contains`, `Iterable`).
  - `List<T>`: Dynamic resizable array (`first`, `last`, `pop`, `remove_at`, `index_of`, `last_index_of`, `index_where`, `last_index_where` returning `!CollectionError`, `as_slice`, `slice`).
  - `HashMap<K: Hash, V>`: Hash table.
  - `HashSet<T: Hash>`: Set collection.
  - `StringBuilder`: Efficient string assembly.
- `std.memory`: Memory allocation utilities (`Allocator` trait implemented by `Arena`, `MemError`, `Heap` object, `Arena`).
  - Fallible `Heap.try_alloc`, `Heap.try_create<T>`, `Heap.try_resize<T>` returning `!MemError`; unwrapping `Heap.create<T>`, `Heap.create_val<T>`, `Heap.resize<T>`, `Heap.free<T>`.
  - Bump allocator (`Arena`) for single-point bulk deallocation.
- `std.traits`: Core traits (`Iterable`, `Hash`, `Stringer`).
- `std.system` / `std.process`: System and process helpers (`System.get_env` returning `str ! SysError`, `System.has_env`, `System.is_windows`; `Process.exec` returning `i32 ! ProcessError`, `Process.exit`).

---

## 11. Foreign Function Interface (FFI)

```kobel
extern "C" {
    fn malloc(size: usz): ?&u8;
    fn free(ptr: ?*u8);
}

extern "win32" {
    fn GetLastError(): u32;
}
```

- Canonical `extern` ABIs are `"C"` (also the default when omitted: `extern { ... }`) and `"win32"` (emits `__declspec(dllimport) ... __stdcall ...` prototypes for Win32 DLL imports). Unknown ABI strings are rejected during semantic analysis.
- Prototypes are emitted for `"win32"` only; `"C"` bindings are assumed to be declared by C headers or the runtime prelude.
- Struct memory layout in Kobel is C99-compatible by default.

---

## 12. Program Entry Point

```kobel
pub fn main() {
    println("Hello, World!");
}

// Entry point accepting CLI arguments (`args[0]` is the program path/name)
// or propagating any fault with `?`:
pub fn main(args: Slice<str>) {
    run_app(args)?;
}

// Or explicitly constrained to a single fault set:
pub fn main(): !ParseError {
    val byte = parse_byte("")?;
}
```

`Slice` and `Array` are available in the prelude (no manual `use std.collections.*;` required). Legacy C-style `fn main(argc: i32, argv: &*char)`, `fn main(): i32`, and `fn main(): i32 ! E` are disallowed. Returning a value other than `none` or a `fault` from `main` is a compile error; any unhandled `fault` exiting `main` reports its implicit error code, mapped description, origin site, and failure site to `stderr` before exiting non-zero.

---

## 13. Future Plans

The following features are designed for future language versions:

- **Freestanding Target:** Direct syscall / no-libc compilation mode.
- **Concurrency:** Structured concurrency and lightweight threading abstractions.
