# `reflect.json.float_format` API reference

Module: `reflect.json.float_format` (`import reflect.json.float_format;`).
Namespace: `reflect::json::detail`. Experimental project API.

Low-level deterministic shortest round-trip decimal formatting for finite IEEE
754 binary32 and binary64 values. The serializer imports this module to emit
JSON numbers directly into its reserved output buffer; the exposed functions
are implementation primitives rather than general JSON entry points.

## Functions

```cpp
char* write_float_decimal(char* out, float value) noexcept;
char* write_double_decimal(char* out, double value) noexcept;
```

- `write_float_decimal` and `write_double_decimal` write the shortest decimal
  spelling that parses back to the exact input value. `out` must have at least
  32 writable bytes. Each returns the pointer past the last written byte.
- Output is locale-independent and allocation-free. Rendering follows the
  plain shortest formatting rules of `std::to_chars` (default format): fixed
  notation inside its exponent window, scientific notation with an explicit
  exponent sign otherwise, no trailing `.0`, and lowercase `e`.
- Negative zero is written as `-0`; positive zero as `0`. Signed infinity and
  NaN are outside the precondition (the serializer emits `null` before calling
  these functions and the formatters return `out` unchanged for them).
- The functions are deterministic, use fixed-size local scratch buffers, and
  preserve exact bytes for every finite `double` previously emitted by
  `std::to_chars`. `float` values use binary32 shortest formatting instead of
  being promoted to `double`.
