# SIMD and Engine Architecture Design

Status: proposed design; this document changes no source. README constraints
apply: C++26 named modules only, standard library plus compiler intrinsic
headers in SIMD modules only, no third-party runtime dependency, errors are
`std::expected` values, no emoji. Current GCC 16 release baseline: 73.86 MiB/s
(3.39 ms) for the 262 KB payload in `benchmarks/bench_parse.cpp`. All targets
below are to verify, not claims.
## 1. Module layout

| Module | File | Responsibility |
| --- | --- | --- |
| `reflect.simd` | `src/engine/simd/simd.cppm` | ISA enum/features, SWAR primitives, UTF-8 checker, `padded_input`, nibble tables |
| `reflect.simd.dispatch` | `src/engine/simd/dispatch.cppm` | CPUID/XGETBV detection, `active_isa()`, forced-ISA override |
| `reflect.engine` | `src/engine/engine.cppm` | Existing DOM API; 16-byte nodes, key interning, scratch-stack builder |
| `reflect.engine.tape` | `src/engine/tape.cppm` | Format-neutral 8-byte tape, `padded_input`, navigation helpers |
| `reflect.engine.format` | `src/engine/format.cppm` | Small format concept and `parse<Fmt>` forwarding |
| `reflect.json.scanner` | `src/formats/json/scanner.cppm` | Stage 1 masks/tokens/UTF-8, stage 2 tape build, per-ISA tables |
| `reflect.json.ondemand` | `src/formats/json/ondemand.cppm` | Lazy `document`/`value`, key lookup, decode, lazy number parse |
| `reflect.json.parser` | `src/formats/json/parser.cppm` | DOM parse on scanner stage 1+2, eager materialization |
| `reflect.json.lexer` | `src/formats/json/lexer.cppm` | Kept as scalar reference for differential tests; API unchanged |

Dependencies are acyclic: `reflect.simd <- reflect.simd.dispatch`,
`reflect.engine <- reflect.engine.tape <- reflect.engine.format`,
`reflect.simd <- reflect.json.scanner <- reflect.json.ondemand`, and
`reflect.engine + reflect.json.scanner <- reflect.json.parser`.

Rules:
- Only `reflect.simd`, `reflect.simd.dispatch`, and `reflect.json.scanner`
  include compiler intrinsic headers (`<immintrin.h>`, `<arm_neon.h>`,
  `<cpuid.h>`, MSVC `<intrin.h>`) in the global module fragment. No other
  module sees an intrinsic type.
- Per-ISA kernels are non-template free functions (target-attributed templates
  are fragile across GCC/Clang). Each ISA file is its own translation unit so
  per-file `-mavx2` flags remain a fallback.
- Format modules import `reflect.simd` + `reflect.simd.dispatch` and can use
  the full ISA surface without engine changes.

## 2. Runtime dispatch and compile-time override

```cpp
// reflect.simd
export namespace reflect::simd {
enum class isa : std::uint8_t { scalar, sse2, sse4_2, avx2, avx512, neon };
struct features {
  bool sse2 = false, ssse3 = false, sse4_2 = false, avx2 = false;
  bool avx512f = false, avx512bw = false, avx512vl = false, avx512vbmi = false;
  bool neon = false;
};
}

// reflect.simd.dispatch
export namespace reflect::simd {
features detect_features() noexcept;           // CPUID + XGETBV, cached
isa active_isa() noexcept;                     // resolved once
bool isa_available(isa) noexcept;
isa isa_from_name(std::string_view) noexcept;  // scalar/sse2/sse4_2/avx2/avx512/neon
const char* isa_name(isa) noexcept;
bool force_isa(isa) noexcept;                  // tests only; checks availability
}
```

Selection order: compile-time forced ISA, then `REFLECT_FORCE_ISA` env
(validated against features; mismatch makes `force_isa` return false), then
`avx512` if `avx512f+bw+vl+vbmi`, `avx2`, `sse4_2`, `sse2` on x86-64, `neon`
on AArch64/`__ARM_NEON`, else `scalar`. Compile-time override macros
(mutually exclusive, CMake option `REFLECT_ISA`): `REFLECT_ISA_SCALAR`,
`REFLECT_ISA_SSE2`, `REFLECT_ISA_SSE4_2`, `REFLECT_ISA_AVX2`,
`REFLECT_ISA_AVX512`, `REFLECT_ISA_NEON`. An override compiles only that
kernel, returns it from `active_isa()` without probing, and makes
cross-compiled benchmarks exact.

Dispatch happens once per document (or top-level access), never per byte.
Per-ISA kernels are collected in a table:

```cpp
struct scanner_table {
  std::expected<tape, engine::error> (*scan_document)(padded_string_view) noexcept;
  void (*skip_whitespace)(const char*, std::size_t, std::size_t&) noexcept;
  std::size_t (*scan_string)(const char*, std::size_t, std::size_t, bool&) noexcept;
  std::size_t (*scan_number)(const char*, std::size_t, std::size_t) noexcept;
};
const scanner_table& scanner_for(isa) noexcept;
```

On GCC/Clang, per-ISA files use function target attributes:

```cpp
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && \
    !defined(REFLECT_ISA_SCALAR)
#define REFLECT_TARGET_AVX2 \
  __attribute__((target("avx2,bmi,bmi2,lzcnt,popcnt")))
#define REFLECT_TARGET_AVX512 \
  __attribute__((target("avx512f,avx512bw,avx512vl,avx512vbmi")))
#endif
```

Helpers called from a target function must be `inline` or also
target-attributed; never pass vector types across a non-inline boundary.
Clang requires all used features in the attribute string. MSVC has no general
function-level target attribute: support SSE2 baseline plus compile-time ISA
override (optionally separate `/arch:AVX2` module partition compiled per
file), and document the limitation. Do not use `target_clones`/IFUNC
(module/IFUNC issues, no MSVC, cannot force an ISA).

## 3. SIMD and SWAR kernels

A block is 64 bytes: one AVX-512 vector, two AVX2 vectors, four SSE vectors,
four NEON vectors, or eight SWAR words. Each block yields 64-bit masks; carry
state is two bits (`prev_in_string`, `prev_escaped`).

### 3.1 Byte classification

Classes: structural `{ } [ ] : ,`, whitespace `0x20 0x09 0x0A 0x0D`, quote
`"`, backslash `\`, control `< 0x20`, high-bit `>= 0x80`.

Nibble method (SSSE3/SSE4.2/AVX2): for ASCII high nibble `h` in 0..7 assign
bit `1 << h` in `hi[h]` (`hi[h] = 0` for `h >= 8`); for each allowed `(h, l)`
pair in the class set bit `1 << h` in `lo[l]`. Byte `v` matches iff
`pshufb(lo, v & 0x0F) & pshufb(hi, (v >> 4) & 0x0F)` is nonzero
(`(v >> 4) & 0x0F` via `srli_epi16(v, 4) & 0x0F`). One `hi` shuffle is shared;
each class adds one `lo` shuffle, AND, compare. Tables are `constexpr` and
tested exhaustively for all 256 bytes. Quote/backslash use `cmpeq_epi8`;
control uses `(v & 0xE0) == 0` (no signed false positives for high bytes).

```cpp
// AVX2 sketch, 32 bytes; run twice per 64-bit block
__m256i v = _mm256_loadu_si256(p);
__m256i hi = _mm256_shuffle_epi8(tbl_hi, _mm256_and_si256(_mm256_srli_epi16(v, 4), nib));
__m256i lo = _mm256_and_si256(v, nib);
__m256i s = _mm256_cmpeq_epi8(
    _mm256_and_si256(_mm256_shuffle_epi8(tbl_struct_lo, lo), hi), _mm256_setzero_si256());
uint32_t structural = ~static_cast<uint32_t>(_mm256_movemask_epi8(s));
__m256i ctrl = _mm256_cmpeq_epi8(
    _mm256_and_si256(v, _mm256_set1_epi8(char(0xE0))), _mm256_setzero_si256());
```

AVX-512 (64 bytes, BW+VL+VBMI): `_mm512_cmpeq_epi8_mask` for quote/backslash,
`(v & 0xE0) == 0` for control, `_mm512_cmp_epu8_mask` or nibble shuffle for
whitespace, and structural from a 128-byte `vpermi2b` table indexed by the low
7 bits, high-bit bytes cleared with `_mm512_movepi8_mask(v)`: about 5-7
instructions per 64 bytes. Without VBMI, use the AVX2 kernel.

NEON (AArch64 baseline): `vqtbl1q_u8` nibble tables, `vtstq_u8(lo, hi)` for
membership, `vceqq_u8` for quote/backslash/control, `vqtbl1q_u8` for
whitespace; narrow 16-byte masks with
`vshrn_n_u16(vreinterpretq_u16_u8(mask), 4)` and read the 64-bit lane.

Fallback/SWAR: 256-byte tables for tiny runs and recovery; byte search with
`haszero(x) = (x - 0x0101...ULL) & ~x & 0x8080...ULL` on `word ^ splat(byte)`;
a ctz loop over set high bits on rare branches; and an 8-byte scalar loop
building the same 64-bit masks for `REFLECT_ISA_SCALAR` and tails.

### 3.2 Structural pass, strings, escapes

```text
B = backslash; Q = quote; S = structural; W = whitespace; C = control
E  = escaped mask: bit i set iff byte i is escaped by a preceding backslash
EQ = Q & ~E;  P = prefix_xor(EQ) ^ (prev_in_string ? ~0 : 0)
SB = (P << 1) | prev_in_string       // in-string state before each byte
in_string_bytes   = SB & ~Q          // content bytes, excluding quotes
structural_tokens = S & ~SB;  ws = W & ~SB
scalar_bytes      = ~(W | S | Q | in_string_bytes)
scalar_starts     = scalar_bytes & ~((scalar_bytes << 1) | prev_scalar)
prev_in_string    = P >> 63;  prev_scalar = scalar_bytes >> 63
```

`prefix_xor` is six shift-xors (`x ^= x << k`, k=1,2,4,8,16,32) on the
extracted 64-bit mask or on two 32-bit masks with carry. `E` satisfies
`E[i] = B[i-1] & ~E[i-1]`, bit 0 seeded from the previous block:

```cpp
// Common case: no adjacent backslashes in the block.
if ((B & ((B << 1) | carry_in)) == 0) {
  E = (B << 1) | carry_in;            // each backslash escapes the next byte
} else {
  // Rare path: iterate runs with countr_zero/countr_one. Run [s, e] escapes
  // s+1, s+3, ..., plus e+1 when the run length is odd.
}
carry_out = ((B >> 63) & ~(E >> 63)) != 0;
```

The rare path runs once per backslash run and is differential-tested against
the scalar lexer, including backslashes at byte 63 and block-crossing runs.
Tokens come from `structural_tokens | quotes_outside | scalar_starts` in
ascending order:

```cpp
struct token {
  std::uint32_t offset : 29;   // byte offset, < 512 MiB
  std::uint32_t escaped : 1;   // opening quote: string contains a backslash
  std::uint32_t reserved : 2;
};
```

Both quotes are tokens, so a string is the pair `(open, close)` with no tokens
between; the open token's escaped flag is set from `(B & in_string_bytes)`
accumulated while the string is open. Structural bytes inside strings are
suppressed by `~SB`. Inputs larger than `2^29 - 1` bytes fail with
`input too large`. Stage 1 also rejects `(C & in_string_bytes) != 0` (control
in string) and `high_mask & ~SB != 0` (non-ASCII outside string), and calls
the UTF-8 checker on every block plus `check_eof()` at the end.

### 3.3 Strings and unescaping

Stage 1 guarantees balanced quotes, valid UTF-8, and no raw control bytes.
Stage 2 marks each string `string` (no backslash, zero-copy
`[content_begin, close_quote)` slice) or `string_escaped`. Decoding runs once,
lazily for on-demand, eagerly for DOM: unescaped strings return a view with no
copy or validation loop; escaped strings bulk-copy plain segments using the
quote/backslash/control masks, decode `\" \\ \/ \b \f \n \r \t` from a
256-entry table, and parse `\uXXXX` with a 4-byte load, nibble/range checks,
surrogate pairs, and UTF-8 emission. Errors carry the offending byte offset.
`scan_string` is shared by DOM and lazy access, with a scalar fallback for the
final partial block of an unpadded view. The serializer reuses the same masks
to find bytes needing escaping and bulk-appends plain runs.

### 3.4 Whitespace

For 16+ remaining bytes, load 16/32/64 bytes and compute `ws_mask = eq(' ') |
eq('\t') | eq('\n') | eq('\r')`; if all bits are set, advance and repeat,
otherwise advance by `countr_one(ws_mask)`. Short or non-whitespace cases use
a scalar table. Stage 2 excludes whitespace from tokens already; this helper
serves DOM access, lazy scalar scanning, and recovery.

### 3.5 UTF-8 validation

Implement a Keiser-Lemire validator once in `reflect.simd` with AVX2,
AVX-512, NEON, and scalar/table backends, using a fused block interface:

```cpp
struct utf8_checker {
  void check_block(const char* p) noexcept;  // reads exactly 64 bytes
  bool check_eof() const noexcept;
};
```

Classify continuation bytes (`0x80..0xBF`) and special leads (`0xE0`, `0xED`,
`0xF0`, `0xF4`), shift continuation masks by 1/2/3 bytes, check required
continuation bits, and accumulate errors; `check_eof` catches truncated
trailing sequences. AVX-512 uses `k`-register compares/shifts; NEON uses
`vceqq_u8`, `vshlq`, and 64-bit carry. Validating the whole text is safe
because valid ASCII syntax cannot complete a malformed sequence across blocks.

### 3.6 Numbers

Grammar scanning (stage 2 and lazy access): scan digit runs 8 bytes at a time
with `lo = w & 0x0F0F...; hi = w & 0xF0F0...; bad = (hi ^ 0x3030...) | ((lo +
0x0606...) & 0xF0F0...)`; all digits iff every byte of `bad` is zero. Vector
masks handle 16/32/64-byte runs where available. Validate optional `-`, no
leading zero, fraction digits, exponent sign/digits; token end is the next
token offset or the grammar violation offset.

Integer conversion fast path: accumulate at most 18 digits with the SWAR
8-digit combine, overflow-checked, then sign and `int64_t` range check:

```cpp
inline std::uint64_t parse8(const unsigned char* p) noexcept {
  std::uint64_t v;
  std::memcpy(&v, p, 8);
  v &= 0x0F0F0F0F0F0F0F0FULL;
  v = ((v & 0x00FF00FF00FF00FFULL) * 10)  + ((v >> 8)  & 0x00FF00FF00FF00FFULL);
  v = ((v & 0x0000FFFF0000FFFFULL) * 100) + ((v >> 16) & 0x0000FFFF0000FFFFULL);
  return (v & 0xFFFFFFFFULL) * 10000       + (v >> 32);
}
```

If the lexeme has `.`/`e`/`E`, exceeds 18 digits, or overflows `int64_t`, fall
back to `std::from_chars` (integer, then double per existing policy). Floating
point grammar stays SWAR-fast while
`std::from_chars(..., std::chars_format::general)` remains the
correctly-rounded authority; a custom Eisel-Lemire path is deferred until the
conformance suite and corpus justify it.

## 4. On-demand mode

### 4.1 Ownership and padding without UB

A full-width load may only read bytes belonging to a live object. Two input
forms are supported:

```cpp
// reflect.simd
struct padded_string_view { const char* data; std::size_t size; };
class padded_input {
 public:
  static constexpr std::size_t padding = 64;
  explicit padded_input(std::string_view text); // size+64 allocation, zero tail
  explicit padded_input(std::string&& text);    // adopt if capacity >= size+64
  padded_string_view view() const noexcept;      // exactly user bytes
  const char* data() const noexcept;
  std::size_t size() const noexcept;
 private:
  std::vector<char> bytes_; // constructed size is size_ + 64, tail zeroed
  std::size_t size_ = 0;
};
```

The vector holds `size_ + 64` constructed chars, so loads at `data() + base`
with `base < size_` are inside the object and defined; token masks clear tail
bits (safe under ASan/UBSan). `view()` is the non-owning kernel view accepted
by `parse_borrowed`. The unpadded `std::string_view` path does wide loads only
while `pos + width <= size`, then a scalar tail; it never assumes spare
`std::string` capacity. Ownership:

```cpp
export namespace reflect::json::ondemand {
class document {
 public:
  static result<document> parse_owning(std::string_view text); // padded copy
  static result<document> parse_borrowed(const padded_input* input); // zero-copy
  result<value> root() const noexcept;
  const padded_input& input() const noexcept;
  std::size_t tape_entries() const noexcept;
 private:
  padded_input owned_;          // empty in borrowed mode
  const padded_input* input_;
  std::vector<tape_entry> tape_;
  std::uint32_t root_ = 0;
};
}
```

`parse_borrowed` is true zero-copy: the caller supplies a `padded_input` (or
a view with an explicit >=64-byte readable tail) and keeps it alive.
`parse_owning` copies input once, still far cheaper than per-string
materialization and safe by default. Borrowed documents are non-owning views;
the lifetime rule is documented and tested.

### 4.2 Tape encoding and stage 2

`reflect.engine.tape` exports an 8-byte entry, generic across formats:

```cpp
enum class tape_tag : std::uint8_t {
  null_value = 0, false_value, true_value, number_raw,
  string, string_escaped, array, object
};
struct tape_entry {
  std::uint32_t begin;       // string: content start; number/scalar: raw start;
                             // container: opening byte offset
  std::uint32_t end_and_tag; // tag in low 3 bits; high 29 bits are the end:
                             // byte offset for scalars/strings, one-past-subtree
                             // tape index for containers
};
```

Entries are preorder, so a container's descendants occupy `[index + 1, end)`.
Array size is `end - (index + 1)`; object member count is
`(end - (index + 1)) / 2`; `size()` is O(1). Strings and numbers are zero-copy
offsets into input; numbers stay raw lexemes until accessed;
`raw_json_token()` returns original bytes for scalars and strings. Input and
tape sizes are capped at `2^29 - 1` (matching 32-bit engine offsets); larger
input fails with `input too large`.

Stage 2 builds the tape in one linear token walk and validates the complete
structure, so malformed input fails at `parse_*` even though values are lazy:

```text
depth <= 512; frame = container entry + kind + expect state
for each token i:
  '{'/'[': push frame; tape.push(container, end placeholder); ++i
  '}'/']': match frame; tape[open].end = tape.size(); pop; ++i
  '"':     next token must be closing quote; content = [open+1, close);
           tag = stage-1 escaped flag ? string_escaped : string; i += 2
  scalar:  validate literal or number grammar in [offset, next_token);
           tape.push(number_raw or bool/null); ++i
  ':'/',': advance frame state; wrong token/order -> error at token offset
```

Errors carry the offending token's byte offset. The token vector is freed
after the build; only input, tape, and root remain.

### 4.3 Lazy value API

```cpp
enum class value_type : std::uint8_t {
  null_value, false_value, true_value, number, string, array, object
};
class value {
 public:
  value_type type() const noexcept;       // + is_null/is_bool/is_number/
                                          //   is_string/is_array/is_object
  result<bool> as_bool() const noexcept;
  result<std::int64_t> as_int64() const noexcept;  // SWAR fast path
  result<double> as_double() const noexcept;       // int fast path, else from_chars
  result<std::string_view> as_string() const noexcept; // unescaped zero-copy
  result<void> decode_string(std::string& out) const;  // append unescaped text
  std::string_view raw_json_token() const noexcept;
  result<value> operator[](std::string_view key) const noexcept;
  result<value> at(std::size_t index) const noexcept;
  std::size_t size() const noexcept;                   // containers, O(1)
  array_iterator begin_array() const noexcept;         // tape index walk
  object_iterator begin_object() const noexcept;       // key() and value()
  result<void> find(std::string_view key, value& out) const noexcept;
};
```

- Escaped strings: `as_string()` returns an `escaped_string` error; callers
  use `decode_string` into their own buffer (no hidden allocation). DOM uses
  the same decoder into its arena.
- Numbers parse on access with the SWAR fast path and `from_chars` fallback;
  grammar was checked at build, so lazy errors are only `not_an_integer` /
  `number_out_of_range` with the lexeme offset.
- Object lookup walks key/value pairs linearly (length check, `memcmp`); a
  lazy hash index for objects with >16 members can be added after measurement.
- No DOM nodes, string arena, or per-value conversion: only accessed values
  pay conversion cost.

## 5. DOM optimization

Keep the `reflect::engine` public API. Internal changes:

1. 16-byte node (down from 32): 64-bit payload union (int64 bits, double bits,
   or `(offset << 32) | length/count`), 32-bit `aux`, 8-bit `kind`, 8-bit
   flags. Halves cache footprint and drops unused scalar storage.
2. 8-byte member `{std::uint32_t key_id; std::uint32_t value_index;}`. Keys
   are interned in a per-document table `(hash, offset, length)` in the string
   arena; repeated field names are stored once; `key_at()` resolves `key_id`.
3. Interning makes duplicate-key detection O(1) average via a per-object stamp
   array, replacing the O(n^2) memcmp scan; last value wins, first position
   kept.
4. Single-pass parse on the shared scanner: stage 1 (SIMD structure, UTF-8,
   strings, tokens) + stage 2 eager materialization replaces the recursive
   character parser and repeated whitespace skipping.
5. No per-container temporary vectors: one shared scratch stack with
   mark/rollback holds pending elements/members per depth; on close its slice
   is contiguous and copied to `elements_`/`members_` with one reserve + bulk
   append. Reserve final arrays from input-size/token-count heuristics.
6. Strings: copy input once into the document's owned buffer and store
   unescaped strings as views (zero per-string copy); escaped strings decode
   into a separate arena. `as_string()` returns views either way.
7. Serializer: reserve output from input size, use `std::to_chars`, and use
   SIMD quote/backslash/control masks to bulk-append plain runs.

Targets (262 KB payload, AVX2, GCC 16 release, median of >=20 runs):

| Path | Baseline | Target |
| --- | --- | --- |
| DOM parse | 73.9 MiB/s | >= 400 MiB/s |
| On-demand parse (stage 1 + tape) | n/a | >= 1.2 GiB/s |
| On-demand field access + int parse | n/a | >= 250 M values/s |
| Scalar/SWAR DOM | n/a | >= 250 MiB/s |
| NEON relative to AVX2 per byte | n/a | >= 0.5x |

Validation: benchmark JSON artifacts (median/min/max MiB/s, ns/op); ISA
differential tests asserting identical documents, values, errors and offsets
across available ISAs; tail tests for lengths 0..130 on padded/unpadded paths
under ASan/UBSan; fuzzing and round trips against the scalar lexer;
native-runner regression gate with 5-10 percent tolerance.

## 6. Format extension contract

```cpp
// reflect.engine.format
export namespace reflect::engine::format {
template <class F>
concept format = requires {
  typename F::document;
  typename F::ondemand;
  { F::name } -> std::convertible_to<std::string_view>;
  { F::parse(std::string_view{}) } -> std::same_as<result<typename F::document>>;
  { F::parse_ondemand(const simd::padded_input&) }
      -> std::same_as<result<typename F::ondemand>>;
};
template <class F> requires format<F> result<typename F::document>
parse(std::string_view input) { return F::parse(input); }
template <class F> requires format<F> result<typename F::ondemand>
parse_ondemand(const simd::padded_input& input) { return F::parse_ondemand(input); }
}
```

Engine provides `reflect.simd` primitives/dispatch/`padded_input`,
`reflect.engine.tape` default 8-byte tape and view helpers (a format whose
value model does not fit may define its own tape while reusing `padded_input`,
errors, and lifecycle), `reflect::engine::error`, and generic `parse<Fmt>`
forwarding. The engine never imports a format. A new format adds only:
1. `<fmt>.scanner` with its own per-ISA structural kernel and `scanner_for`
   table, importing `reflect.simd` + `reflect.simd.dispatch`.
2. `<fmt>.ondemand` (engine tape or its own) and `<fmt>.parser`.
3. One CMake module list entry, one benchmark registration, one labelled test.

No registry, plugin loader, or type-erased visitors; a second format proves
the boundary and anything more is overengineering.

## 7. Testing and benchmark strategy

- Kernel tests: exhaustive 256-byte tables; random block masks compared with
  scalar definitions; escape recurrence with byte-63 backslashes and even/odd
  runs; UTF-8 corpus with overlongs, surrogates, truncated tails, and
  block-spanning sequences.
- ISA differential tests: enumerate available ISAs via
  `detect_features`/`force_isa`, parse a corpus with each, compare DOM and
  on-demand results, values, and error offsets; include tail tests for all
  lengths 0..130 through padded and unpadded paths, plus fuzzing and round
  trips under ASan/UBSan.
- Benchmarks: `benchmarks/bench_simd.cpp` with `--mode
  dom|ondemand_index|ondemand_lookup|validate`, `--isa`, `--iterations`,
  `--json`, and deterministic in-repo payload generators (records, arrays,
  nested, string-heavy, escaped, Unicode).

## 8. CI benchmark matrix

New `.github/workflows/simd.yml` (existing smart-test plan stays), triggered
by changes under `src/engine/simd/**`, `src/formats/**`, `benchmarks/**`,
`scripts/ci/**`, the workflow itself, plus `workflow_dispatch` and nightly.

1. `native-x86` (`ubuntu-24.04`, GCC 16 and Clang 23 release): detect CPU
   features; run tests/benchmarks for each available ISA
   (`REFLECT_FORCE_ISA=scalar,sse2,sse4_2,avx2,avx512` if present); upload
   `benchmark-<compiler>-<isa>.json`; gate correctness and scalar/AVX2
   regressions against checked-in baselines.
2. `avx512-emulated`: `qemu-x86_64 -cpu max` (or Intel SDE `sde64 -spr --`
   when available) runs tests with `REFLECT_FORCE_ISA=avx512`; correctness
   only, small corpus, no throughput gate.
3. `neon-qemu`: cross-compile with Clang 23 targeting `aarch64-linux-gnu`
   using cross `g++-aarch64-linux-gnu` libstdc++/sysroot (or a standalone
   benchmark module if CMake cross module scanning fails); run a labelled
   test subset and benchmark under `qemu-aarch64-static -L
   /usr/aarch64-linux-gnu`; upload JSON. Optional `neon-native` job on
   `ubuntu-24.04-arm` for real numbers.
4. `bench-compare`: `scripts/ci/bench_compare.py --baseline
   benchmarks/baseline/<key>.json --tolerance 0.08`, fail on native regression
   and sanity `avx2 < scalar`; write a summary table. Emulated artifacts are
   reported but not gated.

```yaml
  neon-qemu:
    runs-on: ubuntu-24.04
    timeout-minutes: 30
    steps:
      - uses: actions/checkout@v7
      - run: |
          sudo apt-get update
          sudo apt-get install -y --no-install-recommends \
            g++-aarch64-linux-gnu libc6-dev-arm64-cross qemu-user-static
          # install clang-23 as in ci.yml
      - run: |
          cmake -S . -B build/arm64 -G Ninja \
            -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-clang.cmake \
            -DCMAKE_BUILD_TYPE=Release -DREFLECT_ISA=NEON
          cmake --build build/arm64 --parallel
          ctest --test-dir build/arm64 -L simd --output-on-failure
          qemu-aarch64-static -L /usr/aarch64-linux-gnu \
            build/arm64/benchmarks/reflect_bench_simd --mode dom --isa neon \
            --iterations 5 --json bench-neon.json
      - uses: actions/upload-artifact@v4
        with: { name: benchmark-neon-qemu, path: bench-neon.json }
```

Pitfalls:
- Cross-compiling modules needs `clang-scan-deps-23` and consistent
  `CMAKE_CXX_COMPILER_TARGET=aarch64-linux-gnu` plus sysroot/toolchain flags;
  verify BMIs target AArch64. If the full build fails, build only the
  benchmark module or fall back to GCC cross with named modules.
- qemu-user needs `-L /usr/aarch64-linux-gnu` for loader/libstdc++; `-static`
  is more robust when a cross static lib exists. Smoke-test hello-world first.
- Emulated throughput is 10-100x slower; never gate performance on QEMU. Use a
  labelled subset (`-L simd`) and reduced iterations to fit the timeout.
- GHA runners do not guarantee CPU flags (often AVX2 only; AVX-512 varies by
  pool). Probe at runtime and skip unavailable ISAs; never infer from runner
  labels. QEMU TCG AVX-512 coverage depends on QEMU version and may not be
  exposed by `-cpu max`: probe `--print-isa` and fail soft/skip, or use Intel
  SDE, whose download/license/network flakiness makes it an optional cached
  job. Until self-hosted AVX-512 hardware exists, treat AVX-512 as best-effort
  correctness coverage while shared mask logic is unit-tested everywhere.

## 9. Phased implementation plan and ownership

The integrator alone edits shared build/CI files (`CMakeLists.txt`,
`tests/CMakeLists.txt`, `benchmarks/CMakeLists.txt`, `.github/workflows/*`,
`scripts/ci/*`). Each agent owns only its listed files.

- Phase 0: Agent A owns `src/engine/simd/simd.cppm`,
  `src/engine/simd/dispatch.cppm`, `tests/test_simd.cpp`,
  `tests/test_padded_input.cpp`; integrator adds module lists and
  `REFLECT_ISA`.
- Phase 1a: Agent B owns `src/formats/json/scanner.cppm`,
  `tests/test_scanner.cpp`, `tests/test_scanner_grammar.cpp`.
- Phase 1b (parallel, depends on 1a): Agent C
  `src/formats/json/scanner_avx2.cppm` + `tests/test_scanner_avx2.cpp`;
  Agent D `scanner_sse42.cppm` + `tests/test_scanner_sse42.cpp`; Agent E
  `scanner_avx512.cppm` + `tests/test_scanner_avx512.cpp`; Agent F
  `scanner_neon.cppm` + `tests/test_scanner_neon.cpp`. `scanner.cppm`
  declares one exported factory per ISA up front; the integrator wires tables.
- Phase 2 (depends on 1a): Agent G owns `src/formats/json/ondemand.cppm`,
  `tests/test_ondemand.cpp`, `tests/test_ondemand_errors.cpp`.
- Phase 3: Agent H owns `src/engine/engine.cppm`,
  `src/formats/json/parser.cppm`, `tests/test_engine.cpp`,
  `tests/test_parser.cpp` (API stable); Agent I owns
  `src/formats/json/serializer.cppm`, `tests/test_serializer.cpp`.
- Phase 4 (depends on 2/3): Agent J + integrator own
  `benchmarks/bench_simd.cpp`, `benchmarks/baseline/*.json`,
  `scripts/ci/bench_compare.py`, `cmake/toolchains/aarch64-linux-clang.cmake`,
  `.github/workflows/simd.yml`.
- Phase 5 (optional): Agent K owns `src/engine/format.cppm`,
  `tests/test_format_contract.cpp`, a minimal toy format proving no engine
  edits are needed; update `docs/architecture.md` separately.

Risks and fallbacks:
- Target attributes in modules may fail or miscompile under `-Werror`; fall
  back to per-source `-mavx2`/`-mavx512*` options on ISA files or separate
  module targets. If a compiler still fails, ship baseline plus compile-time
  overrides; keep the dispatch test, never drop runtime dispatch silently.
- MSVC lacks function-level target attributes: SSE2 baseline plus compile-time
  ISA override only. Keep exported module interfaces free of intrinsic and
  stdlib-ABI types so mixed-flag module objects link cleanly.
- Padding mistakes cause UB: only `padded_input` and masked tail code may read
  full-width; enforce with ASan/UBSan and tail-length tests.
- QEMU/SDE gaps: emulated jobs are non-gating for performance and probe
  capabilities first; native AVX2 remains the required benchmark target.
- Shared-runner noise: median of N, tolerance, compare only same runner
  label/ISA, explicit baseline-refresh path.
