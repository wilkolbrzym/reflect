# SIMD

`reflect.simd` is a format-agnostic structural scanning toolkit. It contains
no format syntax and imports no engine or format module.

## Module layout

- `common.cppm` (`reflect.simd:common`): `isa`, `block_masks`
- `swar.cppm` (`reflect.simd:swar`): portable SWAR/scalar baseline
- `sse2.cppm` (`reflect.simd:sse2`): x86 SSE2 kernel
- `sse42.cppm` (`reflect.simd:sse42`): x86 SSE4.2 kernel
- `avx2.cppm` (`reflect.simd:avx2`): x86 AVX2 kernel
- `avx512.cppm` (`reflect.simd:avx512`): x86 AVX-512 kernel
- `neon.cppm` (`reflect.simd:neon`): aarch64 NEON kernel
- `simd.cppm` (`reflect.simd`): umbrella export and runtime dispatch

The umbrella conditionally exports x86 partitions on x86 targets and the NEON
partition on aarch64 targets. The SWAR partition is always available.

## Runtime dispatch

Each classifier fills a 64-byte `block_masks` value with bit masks for
whitespace, structural bytes, quotes, backslashes, control bytes, non-ASCII
bytes, and digits. `classify_block` and `classify_tail` select the active
implementation through `active_isa()`, which chooses the best supported ISA
from CPU detection and cached override state.

The exported helpers include:

- `is_x86` and `is_arm64` compile-time target indicators
- `best_isa()`, `active_isa()`, `is_isa_supported()`, `isa_name()`, and
  `parse_isa_name()`
- `set_isa_override()` and `clear_isa_override()` for tests and benchmarks
- `classify_block()`, `classify_blocks()`, `classify_tail()`,
  `scan_plain_run()`, `skip_whitespace()`, `parse_u64_digits()`, and
  `parse_i64_fast()`
- internal-only helpers (not public API), including `prefix_mask()` and
  per-ISA partition kernels

`REFLECT_ISA` sets a process-level override. Unsupported or malformed override
values fall back to the best available ISA. Format scanners import
`reflect.simd` and keep syntax-specific logic in their own module.

## Compiler strategy

- **GCC**: x86 ISA partitions are compiled with per-file CMake options
  (`-msse4.2`, `-mavx2`, `-mavx512f -mavx512bw`) so the rest of the library
  stays at the baseline ABI. The portable SWAR partition remains available as
  the fallback.
- **Clang**: ISA kernels use function-level target attributes where a target
  cannot be enabled per file, and the build keeps the baseline portable
  fallback. Module interfaces expose only plain value types, never intrinsic
  types.
- **NEON**: the NEON partition is added to the build only on aarch64/arm64
  targets and selected at runtime when available.
- **Overrides**: `REFLECT_ISA` and `set_isa_override()` allow tests and
  benchmarks to pin an ISA without rebuilding. `clear_isa_override()` restores
  automatic dispatch.

## Rules

- Keep `src/simd/` free of format names and format imports.
- Keep intrinsic headers in the global module fragment of the partition that
  uses them.
- Add a new ISA as a partition plus a case in runtime dispatch and the
  relevant CMake target list; do not duplicate scanning logic in formats.
- Test each partition with `simd.*` tests and benchmark with `--isa` where
  available.
