# SIMD controls (`reflect.simd`)

`reflect.simd` supports `swar`, `sse2`, `sse42`, `avx2`, `avx512` (F+BW), and
`neon` (AArch64). Dispatch selects the best supported runtime ISA; the
benchmark harness and tests can force a path:

```cpp
#include <print>
import reflect;

int main() {
  const reflect::simd::isa best = reflect::simd::best_isa();
  if (reflect::simd::set_isa_override(best)) {
    // The best supported kernels are now used by classify/scan functions.
    std::println("active={}",
                 reflect::simd::isa_name(reflect::simd::active_isa()));
  }
  reflect::simd::clear_isa_override();
  return 0;
}
```

Environment override for processes/tests/benchmarks:

```bash
REFLECT_ISA=avx2 ./build/benchmarks/reflect_bench_parse --iterations 20
REFLECT_ISA=swar ./build/benchmarks/reflect_bench_parse --iterations 20
```

If the requested ISA is unavailable on the CPU, `set_isa_override` returns
false and leaves state unchanged; the environment value is ignored in favor of
`best_isa()`.

## Exported controls

- `enum class isa : std::uint8_t { swar, sse2, sse42, avx2, avx512, neon }`
- `isa_name(isa)`, `parse_isa_name(std::string_view, isa&)`
- `best_isa()`, `active_isa()`, `is_isa_supported(isa)`
- `set_isa_override(isa)`, `clear_isa_override()`
- `is_x86`, `is_arm64` compile-time target indicators

## Low-level kernels

Low-level kernels are exported for format authors:

```cpp
#include <cstdint>
#include <string_view>
import reflect;

int main() {
  const std::string_view text = "  abc\"x";
  auto masks = reflect::simd::classify_tail(text.data(), text.size());
  std::size_t stop = reflect::simd::scan_plain_run(text, 2);
  std::size_t after_space = reflect::simd::skip_whitespace(text, 0);
  std::int64_t value = 0;
  const std::string_view token = "9223372036854775807";
  bool ok = reflect::simd::parse_i64_fast(token.data(), token.size(), value);
  return masks.structural != 0 || stop == 0 || after_space == 0 || !ok ? 1
                                                                      : 0;
}
```

`classify_block` requires 64 readable bytes; use `classify_tail(data, size)`
for tails of `0..64` bytes. `classify_blocks(data, block_count, out)`
classifies consecutive 64-byte blocks with one dispatch resolution.
`parse_u64_digits` accepts `1..19` ASCII digits; `parse_i64_fast` accepts an
optional `-` with range checking.

Compiler notes: on GCC x86 ISA partitions are compiled with per-source flags
(`-msse2`, `-msse4.2`, `-mavx2`, `-mavx512f -mavx512bw`); on Clang they use
function target attributes. NEON is compiled when targeting AArch64. The
AVX-512 path requires AVX-512F + AVX-512BW. SSE2 is part of the x86-64
baseline; on 32-bit x86 it is selected only after a runtime CPU feature check,
with SWAR as the fallback when SSE2 is unavailable.

See `examples/simd/simd.cpp` and
[../api-reference.md](../api-reference.md#reflectsimd---originalexperimental).
