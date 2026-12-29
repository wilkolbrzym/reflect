# `reflect.simd` API reference

Module: `reflect.simd` (`import reflect.simd;`). Namespace:
`reflect::simd`. Experimental project API.

The SIMD layer is a format-agnostic structural scanning toolkit. It contains
no format syntax and imports no engine or format module. The umbrella module
exports the portable SWAR implementation and the target-appropriate ISA
partitions (`:sse2`, `:sse42`, `:avx2`, `:avx512` on x86; `:neon` on AArch64).

## Types

```cpp
enum class isa : std::uint8_t {
  swar = 0,
  sse2 = 1,
  sse42 = 2,
  avx2 = 3,
  avx512 = 4,
  neon = 5,
};

struct block_masks {
  std::uint64_t whitespace = 0;
  std::uint64_t structural = 0;
  std::uint64_t quote = 0;
  std::uint64_t backslash = 0;
  std::uint64_t control = 0;
  std::uint64_t non_ascii = 0;
  std::uint64_t digits = 0;
};
```

`block_masks` describes one 64-byte block. Bit `i` corresponds to byte `i`.
Bits at or beyond the end of a short tail are zero. Classifications:

- `whitespace`: `0x20`, `\t`, `\n`, `\r`.
- `structural`: `,`, `:`, `[`, `]`, `{`, `}`.
- `quote`: `"`.
- `backslash`: `\`.
- `control`: bytes `< 0x20`.
- `non_ascii`: bytes `>= 0x80`.
- `digits`: `'0'..'9'`.

## Compile-time indicators

```cpp
inline constexpr bool is_x86;
inline constexpr bool is_arm64;
```

True when the translation unit targets the corresponding architecture.

## ISA names, detection, and dispatch

```cpp
std::string_view isa_name(isa) noexcept;
bool parse_isa_name(std::string_view, isa& out) noexcept;
isa best_isa() noexcept;
bool is_isa_supported(isa) noexcept;
isa active_isa() noexcept;
bool set_isa_override(isa) noexcept;
void clear_isa_override() noexcept;
```

- `isa_name`: returns `"swar"`, `"sse2"`, `"sse42"`, `"avx2"`, `"avx512"`, or
  `"neon"`. An out-of-range value returns `"unknown"`.
- `parse_isa_name`: accepts `swar`, `sse2`, `sse42`/`sse4.2`, `avx2`,
  `avx512`/`avx512bw`, and `neon` (case-sensitive). On success writes `out` and
  returns true; on failure leaves `out` unchanged and returns false.
- `best_isa`: best supported ISA on the current CPU. On x86 it returns `avx2`
  when supported, else `sse42` when supported, else `sse2`. On AArch64 it
  returns `neon`; other targets return `swar`. `best_isa` never returns
  `avx512`.
- `is_isa_supported`:
  - `swar` is always supported.
  - On x86: `sse2` is the baseline and supported; `sse42` and `avx2` are
    checked against CPU features; `avx512` requires CPU support for AVX-512F
    and AVX-512BW **and** the developer gate `REFLECT_ENABLE_AVX512` set to
    exactly `"1"`; `neon` is false.
  - On AArch64: only `neon` returns true (plus `swar` handled above).
  - Other targets: only `swar`.
- `active_isa`: explicit process override if set, else the resolved default
  ISA, else lazily resolves the default. The default is `REFLECT_ISA` if it
  parses to a supported ISA, otherwise `best_isa()`. The environment value is
  read once and cached on first default resolution; changing the environment
  afterwards has no effect. `clear_isa_override()` restores automatic
  resolution using that cached default.
- `set_isa_override(isa)`: forces a supported ISA process-wide and returns
  true. For an unsupported ISA it returns false and leaves the dispatch state
  unchanged. AVX-512 requires the developer gate described above.
- `clear_isa_override()`: clears the explicit override and resolved state so
  subsequent dispatch resolves the cached default again.
- `REFLECT_ISA`: selects the initial default ISA when its value parses and is
  supported; malformed or unsupported values fall back to `best_isa()`. It is
  ignored when an explicit override is active. With the AVX-512 developer gate
  enabled and CPU support, `REFLECT_ISA=avx512` selects AVX-512.

Dispatch state is a single process-wide atomic value updated as one atomic
store. Changing the override while other threads parse is safe at the memory
level, but the selected kernel is process-global and not thread-local; each
individual call resolves and uses one kernel code.

## Structural scanning

```cpp
block_masks classify_block(const char* data) noexcept;
void classify_blocks(const char* data, std::size_t block_count,
                     block_masks* out) noexcept;
block_masks classify_tail(const char* data, std::size_t size) noexcept;
block_masks classify_block_reference(const char* data) noexcept;
```

- `classify_block(data)`: classifies exactly 64 readable bytes at `data` using
  the active kernel. The caller must provide 64 readable bytes.
- `classify_blocks(data, block_count, out)`: classifies `block_count`
  consecutive 64-byte blocks and writes one mask per block to `out`, resolving
  the active kernel once for the batch. It is a no-op when `block_count == 0`
  or `out == nullptr`.
- `classify_tail(data, size)`: safe for `0..64` bytes; masks tail padding out.
  `size == 0` returns zero masks without reading `data`; `size >= 64` delegates
  to `classify_block(data)` over the first 64 bytes.
- `classify_block_reference(data)`: scalar byte-at-a-time classifier exported
  for differential tests and fallback; requires 64 readable bytes and produces
  the same masks as the kernels.

```cpp
std::size_t scan_plain_run(std::string_view text, std::size_t pos) noexcept;
std::size_t skip_whitespace(std::string_view text, std::size_t pos) noexcept;
std::uint64_t escape_block_mask(const char* data,
                                bool escape_non_ascii) noexcept;
std::size_t scan_escape_run(std::string_view text, std::size_t pos,
                            bool escape_non_ascii) noexcept;
```

- `scan_plain_run`: returns the first index at or after `pos` that is not a
  plain unescaped ASCII string byte: quote `"`, backslash `\`, control byte
  `< 0x20`, or non-ASCII byte `>= 0x80`. Returns `text.size()` when `pos >=
  size` or no such byte exists.
- `skip_whitespace`: returns the first index at or after `pos` that is not one
  of `0x20`, `\t`, `\n`, `\r`; returns `text.size()` when `pos >= size`.
- `escape_block_mask(data, escape_non_ascii)`: returns a 64-bit mask marking
  string-escape bytes in exactly 64 readable bytes at `data`. Bit `i` is set
  when byte `i` is a control byte `< 0x20`, quote `"`, or backslash `\`, plus
  bytes `>= 0x80` when `escape_non_ascii` is true. All other bits are clear,
  including bits for bytes `>= 0x80` when `escape_non_ascii` is false. The
  caller must provide 64 readable bytes; the function reads one 64-byte block
  and performs no tail masking, so callers handling shorter inputs must mask
  the result themselves or use `scan_escape_run`.
- `scan_escape_run(text, pos, escape_non_ascii)`: returns the first index at
  or after `pos` whose byte is a control byte `< 0x20`, quote `"`, or
  backslash `\`, or is `>= 0x80` when `escape_non_ascii` is true. Bytes
  `>= 0x80` pass through unchanged when `escape_non_ascii` is false. The scan
  reads only bytes in `[pos, text.size())` and never reads past the end of
  `text`. It returns `text.size()` when `pos >= text.size()`, including empty
  text and out-of-range `pos`, or when no escape byte exists.

Both `scan_plain_run` and `skip_whitespace` use the active SIMD scan table. On
AArch64 the NEON partition provides classification; the plain-run and
whitespace tables use the SWAR implementation there.

`escape_block_mask` and `scan_escape_run` also use the active dispatch state
and kernel table. The escape tables map `swar`, `avx512`, `neon`, and other
non-x86 targets to the SWAR implementation, `sse2` and `sse42` to the SSE2
implementation, and `avx2` to the AVX2 implementation. There are no AVX-512 or
NEON escape kernels.

## UTF-8 validation

```cpp
struct utf8_validation_result {
  bool valid = true;
  std::size_t offset = 0;
};

class utf8_checker {
 public:
  utf8_checker() noexcept;
  void reset() noexcept;
  void check_blocks(const char* data, std::size_t block_count) noexcept;
  void check_ascii_blocks() noexcept;
  void check_tail(const char* data, std::size_t size) noexcept;
  bool has_error() const noexcept;
  bool check_eof() const noexcept;
};

utf8_validation_result validate_utf8(std::string_view text) noexcept;
bool is_valid_utf8(std::string_view text) noexcept;
```

- `validate_utf8` validates raw bytes as strict RFC 3629 UTF-8 (overlong
  sequences, surrogates, values above U+10FFFF, lone continuations, and
  truncated sequences are rejected). It uses the active runtime ISA dispatch:
  the AVX2 and SSE4.2 partitions implement the Keiser-Lemire lookup DFA over
  64-byte blocks with an ASCII fast path; SSE2 and non-x86 targets use the
  portable scalar/SWAR kernel. Tail bytes are validated without reading past
  the input.
- `utf8_validation_result::valid` reports success; on failure `offset` is the
  lead byte of the first ill-formed sequence, matching the scanner error
  contract. `is_valid_utf8` is the boolean convenience wrapper.
- `utf8_checker` is the streaming form used by the scanner. `check_blocks`
  consumes `block_count * 64` bytes, `check_ascii_blocks` skips an all-ASCII
  block range while closing pending continuation obligations, and `check_tail`
  consumes any remaining bytes. `has_error` reports an error seen so far;
  `check_eof` reports whether the complete stream is valid and ends on a code
  point boundary. A checker captures the active ISA at `reset()` time.
- All functions are deterministic and thread-local except for reading the
  active dispatch state.

## Integer helpers

```cpp
bool parse_u64_digits(const char* data, std::size_t size,
                      std::uint64_t& out) noexcept;
bool parse_i64_fast(const char* data, std::size_t size,
                    std::int64_t& out) noexcept;
```

- `parse_u64_digits`: parses `1..19` ASCII digits with no sign and no
  leading-zero rule. Returns false for `size == 0`, `size > 19`, or any
  non-digit; `out` is assigned only on success.
- `parse_i64_fast`: parses an optional `-` followed by `1..19` digits with
  `int64_t` range checking. `-0` parses as 0; `-9223372036854775808` is
  accepted; `+` is not accepted. `out` is assigned only on success.

## Implementation partitions

The `reflect.simd:swar`, `:sse2`, `:sse42`, `:avx2`, `:avx512`, and `:neon`
partition modules export target kernels in `reflect::simd::detail` for tests
and differential checks:

- `classify_block_swar` / `classify_block_sse2` / `classify_block_sse42` /
  `classify_block_avx2` / `classify_block_avx512` / `classify_block_neon`
- `utf8_check_blocks_swar` / `utf8_check_blocks_sse42` /
  `utf8_check_blocks_avx2` and the matching ascii/finish helpers
- `classify_blocks_avx2`
- `scan_plain_run_swar` / `scan_plain_run_sse2` / `scan_plain_run_avx2` /
  `scan_plain_run_avx512`
- `skip_whitespace_swar` / `skip_whitespace_sse2` / `skip_whitespace_avx2` /
  `skip_whitespace_avx512`
- `escape_block_mask_swar` / `escape_block_mask_sse2` /
  `escape_block_mask_avx2`
- `scan_escape_run_swar` / `scan_escape_run_sse2` / `scan_escape_run_avx2`

The `detail` namespace also exports AVX2 lookup constants and table types.
These names are implementation details of the dispatch table, are exported
because the partition modules are module interfaces, and are not a stable
public API. Direct calls assume the required CPU support; use the dispatched
API unless performing differential tests under a supported feature check. All
`reflect::simd::detail` names (including SWAR lookup tables and AVX2 splat
tables) are implementation details and are not a stable public API.

## Compiler and platform notes

- On GCC, x86 ISA partitions are compiled with per-source flags
  (`-msse4.2`, `-mavx2`, `-mavx512f -mavx512bw`) so the rest of the library
  stays at the baseline ABI.
- On Clang, kernels use function target attributes (`target("ssse3,sse4.2")`,
  `target("avx2")`, `target("avx512f,avx512bw")`).
- NEON is compiled when targeting AArch64; non-ARM builds provide a SWAR
  fallback symbol for `classify_block_neon`.
- AVX-512 is compiled and testable but dispatch-gated by
  `REFLECT_ENABLE_AVX512=1`; see above.

## Thread safety

`classify_block`, `classify_blocks`, `classify_tail`, `scan_plain_run`,
`skip_whitespace`, `escape_block_mask`, `scan_escape_run`,
`parse_u64_digits`, and `parse_i64_fast` are pure with respect to inputs,
except that dispatch reads process-wide atomic state.
`set_isa_override` and `clear_isa_override` mutate process-wide routing and
should be used for tests, benchmarks, or serialized setup. `best_isa` and
`is_isa_supported` query CPU features and are safe to call concurrently
(compiler runtime CPU init is thread-safe).
