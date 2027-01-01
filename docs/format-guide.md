# Format extension guide

This guide explains how to add a new format on top of the format-agnostic
engine. The contract lives in `src/engine/format.cppm` (`reflect.engine.format`)
and is exported by the `reflect` umbrella module.

## Contract

A format frontend is a default-constructible tag type in the format's own
namespace. Three functions are found by argument-dependent lookup (ADL) in that
namespace:

```cpp
std::string_view format_name(const Tag&);

reflect::engine::result<reflect::engine::document> format_parse(
    const Tag& tag,
    std::string_view input,
    reflect::engine::format::parse_options options);

std::string format_stringify(
    const Tag& tag,
    const reflect::engine::document& doc);
```

`format_frontend<Format>` checks these hooks at compile time. The tag is passed
explicitly, so no engine template needs a format-specific specialization and
the hooks can live in another module. The same ADL pattern is used by
`reflect_fields` in `reflect.engine.reflection`.

`parse_options` and `duplicate_keys` are small value types shared by all
formats:

```cpp
enum class duplicate_keys : std::uint8_t {
  last_wins,
  first_wins,
  reject,
};

struct parse_options {
  std::size_t max_depth = 512;
  bool allow_trailing = false;
  bool validate_utf8 = true;
  duplicate_keys duplicates = duplicate_keys::last_wins;
};

inline constexpr std::size_t hard_max_depth = 4096;
std::size_t effective_max_depth(const parse_options& options) noexcept;
```

The adapter always passes the options value unchanged. A format must apply
every option that has meaning for its syntax, reject unsupported combinations
explicitly, or document why an option does not apply; silently ignoring an
option is a contract violation. In particular, when a format has object keys
with duplicates, `duplicates == reject` must fail with
`error_code::duplicate_key` at the duplicate key, and lookups must otherwise
resolve duplicates using the selected `last_wins` or `first_wins` policy.
`validate_utf8` controls raw byte validation only; escape validation remains
strict. Honor `max_depth` (clamped through `effective_max_depth`/`hard_max_depth`
for stack safety) and `allow_trailing` where the format has analogous
structure. `tests/engine/test_format.cpp` exercises option forwarding. The JSON
frontend shows how additional deterministic format-level modules can sit above
the parser/serializer: `builder` (fluent construction), `io` (file helpers),
`stream` (framing), `validate` (check-only APIs), and `patch` (RFC 6902/6901
when a format has a standard patch representation). Those modules are optional
and format-specific; they are not part of the format frontend contract.

The generic adapters in `reflect::engine::format` are:

```cpp
template <class Format>
engine::result<engine::document> parse(
    std::string_view input, parse_options options = {});

template <class Format, class T>
engine::result<T> parse_typed(
    std::string_view input, parse_options options = {});

template <class Format>
std::string stringify_document(const engine::document& doc);

template <class Format, class T>
std::string stringify(const T& value);

template <class Format>
constexpr std::string_view format_name();
```

`parse_typed` converts the parsed document with `engine::from_document<T>`.
Parse errors keep their byte offset, code, and (when located) line/column;
conversion errors come from the engine reflection layer with codes and paths.
`stringify` converts a C++ value with `engine::to_document` before calling the
format serializer. All parse failures are returned as `reflect::engine::error`
values, never exceptions.

Populate `error::code` for every failure and set `error::path` for key/index
navigation and conversion errors ("/" separated, `~0` for `~`, `~1` for `/`).
When the source input is available, call `reflect::engine::locate_error(input,
error)` before returning so `line`/`column` are filled; applications can then
render diagnostics with `reflect::engine::format_error(input, error)`.
`error{offset, message}` remains valid, but new code should pass an
`error_code` and path where known.

`tests/engine/test_format.cpp` contains a complete in-test key=value format
that implements these hooks and exercises parse, stringify, typed roundtrips,
option forwarding, offsets, and concept rejection.

`reflect.beve` is a production example of an experimental binary format
frontend: `src/formats/beve/parser.cppm` materializes engine documents and
`src/formats/beve/serializer.cppm` emits canonical bytes; its options, error
model, and 0.x stability notes are documented in [api/beve.md](api/beve.md).

## Unified public facade and opt-in hooks

The unified cross-format public API lives in `reflect.format`
(`src/format/format.cppm`, exported by `reflect`). Its generic entry points
are `parse`, `parse_typed`, `parse_ondemand`, `parse_ondemand_typed`,
`stringify`, `stringify_typed`, `validate`, `is_valid`, `parse_many`, and
`format_name`, all keyed by an explicit format tag type.
`format_traits<Format>` and the concepts `format_frontend`,
`native_validate_format`, `stream_format`, `ondemand_format`,
`ondemand_typed_format`, and `ondemand_document` expose the supported
capabilities at compile time. `stream_framing` and `stream_options` define the
format-neutral framing contract for `parse_many`. There is no runtime format
detection.

The three hooks in this guide are the mandatory opt-in. A format can add
these optional hooks in its namespace to unlock more generic entry points:

```cpp
reflect::engine::result<void> format_validate(
    const Tag&, std::string_view, reflect::engine::format::parse_options);

reflect::engine::result<std::size_t> format_parse_many(
    const Tag&, std::string_view,
    const reflect::format::stream_options&,
    reflect::format::document_sink&);

reflect::engine::result<Document> format_ondemand_parse(
    const Tag&, std::string_view,
    reflect::engine::format::parse_options);

template <class T>
reflect::engine::result<T> format_ondemand_parse_typed(
    const Tag&, std::string_view,
    reflect::engine::format::parse_options);

constexpr bool format_supports_ondemand(const Tag&) noexcept;
```

The mandatory hooks already provide `parse`, `parse_typed`, `stringify`,
`stringify_typed`, parse-backed `validate`/`is_valid`, and `format_name`.
`format_validate` replaces the parse fallback for `validate<Format>`;
`format_parse_many` enables `parse_many<Format>` and sets the `stream`
capability, receiving the selected `stream_framing` and `value_options` and
failing deterministically for unsupported or unknown framing values;
`format_ondemand_parse` (with `format_supports_ondemand` returning true) sets
the `ondemand` capability and returns a lazy document satisfying
`ondemand_document`; the optional `format_ondemand_parse_typed<T>` hook enables
`parse_ondemand_typed<T, Format>`. `reflect.json.format` is the reference
adapter; see `docs/api/format-api.md` for the exact contract and JSON parity
notes. Format modules need not import `reflect.format` unless they implement
`format_parse_many` or on-demand hooks (which name
`reflect::format::document_sink`, `reflect::format::stream_options`,
`reflect::format::stream_framing`, or `reflect::format::ondemand_document`).

## Module layout for a new format

Use one directory per format, for example `ini`:

```text
src/formats/ini/
  lexer.cppm         reflect.ini.lexer      scalar cursor, escapes, number grammar
  scanner.cppm       reflect.ini.scanner    optional SIMD structural scan/tape
  ondemand.cppm      reflect.ini.ondemand   lazy view and key lookup
  parser.cppm        reflect.ini.parser     DOM materialization
  serializer.cppm    reflect.ini.serializer document output
  reflect.cppm       reflect.ini.reflect    typed adapters if needed
  ini.cppm           reflect.ini            umbrella and format tag/hooks
  README.md          format notes and policies
```

Optional format-level modules follow the JSON layout when useful:
`builder.cppm` (`reflect.ini.builder`, fluent construction),
`io.cppm` (`reflect.ini.io`, file helpers), `stream.cppm`
(`reflect.ini.stream`, multi-document framing), `validate.cppm`
(`reflect.ini.validate`, check-only APIs), and `patch.cppm`
(`reflect.ini.patch`, deterministic patch/diff if the format has a standard
representation). Keep these above the parser/serializer/scanner layers and do
not require them in the format frontend contract. Export them through the
format umbrella only if they are part of the public format API.

Each module is a C++26 named module with standard headers only in the global
module fragment. No project headers are allowed.

Recommended module dependencies (matching the JSON reference layout):

```text
reflect.simd -> reflect.ini.scanner -> reflect.ini.ondemand
reflect.engine + reflect.engine.format + reflect.simd
    + reflect.ini.lexer -> reflect.ini.parser
reflect.engine -> reflect.ini.serializer
reflect.engine + reflect.ini.serializer -> reflect.ini.reflect
all of the above -> reflect.ini umbrella
```

The JSON parser imports `reflect.json.lexer` and `reflect.simd` directly; it
does not import `reflect.json.scanner`. The scanner is an optional SIMD tape
layer used by on-demand access and validation/cleanup helpers. Do not make a
recursive-descent parser depend on the scanner unless the parser is actually
built on the scanner tape.

The engine must never import a format module. A format module may import
`reflect.engine`, `reflect.engine.reflection`, `reflect.engine.format`,
`reflect.simd`, and sibling modules of the same format. One format must not
import another format's modules.

### Tag and ADL hooks

Put the tag and hooks in the format's exported namespace, normally in the
umbrella module so users only need one import:

```cpp
// src/formats/ini/ini.cppm
module;

#include <string>
#include <string_view>

export module reflect.ini;

import reflect.engine;
import reflect.engine.format;
import reflect.engine.reflection;
import reflect.ini.ondemand;
import reflect.ini.parser;
import reflect.ini.scanner;
import reflect.ini.serializer;

export import reflect.ini.scanner;
export import reflect.ini.ondemand;
export import reflect.ini.parser;
export import reflect.ini.serializer;
export import reflect.ini.reflect;

export namespace reflect::ini {

struct tag {};

inline constexpr tag frontend{};

inline std::string_view format_name(const tag&) { return "ini"; }

inline engine::result<engine::document> format_parse(
    const tag&, std::string_view input,
    engine::format::parse_options options) {
  return parser::parse(input, options);
}

inline std::string format_stringify(const tag&, const engine::document& doc) {
  return serializer::stringify(doc);
}

}  // namespace reflect::ini
```

The parser and serializer names above are illustrative; match the actual
exported API of those modules. The important part is that `format_name`,
`format_parse`, and `format_stringify` are visible in the tag's associated
namespace `reflect::ini` and have the exact contract signatures.

### Umbrella and CMake registration

Export the format from the project umbrella:

```cpp
// src/reflect.cppm
export import reflect.simd;
export import reflect.engine;
export import reflect.engine.reflection;
export import reflect.engine.format;
export import reflect.format;
export import reflect.ini;
export import reflect.json;
```

Add every module unit to the module source list in the root `CMakeLists.txt`
and keep architecture-specific scanner partitions next to the portable ones.
Do not add a target per format unless a partition needs special compiler
flags; the single `reflect` library keeps module scanning predictable. If a
partition needs ISA flags, follow the `src/simd` pattern of per-file compile
options for GCC.

## Reusing SIMD and the engine

A new format does not need a branch in the engine:

- **Structural scanning**: import `reflect.simd` in `reflect.<name>.scanner`
  (or in a recursive-descent parser directly, as the JSON parser does).
  `classify_block` returns 64-byte `block_masks` for whitespace, structural,
  quote, escape, control, non-ASCII, and digit bytes. `scan_plain_run`,
  `skip_whitespace`, `parse_u64_digits`, and `parse_i64_fast` cover common
  scalar work. Automatic dispatch chooses SSE2, SSE4.2, AVX2, NEON, or SWAR
  at runtime; AVX-512BW kernels are developer-mode only and require
  `REFLECT_ENABLE_AVX512=1` plus an explicit override on supported CPUs.
- **Document construction**: use `reflect::engine::builder` in the parser.
  Append nodes bottom-up with `make_*`, then call `finish(root)`.
- **Typed conversion**: rely on `reflect.engine.reflection` and ADL
  `reflect_fields`; `parse_typed` and `stringify` already generic over the
  format tag.
- **On-demand access**: build an optional lazy view in
  `reflect.<name>.ondemand` on top of `reflect.<name>.scanner` when random
  access matters; a recursive-descent parser can use `reflect.<name>.lexer`
  and `reflect.simd` directly instead of sharing a scanner tape.
- **Binding**: the format-specific parser must still validate its grammar,
  reject malformed input with byte offsets, and keep the engine document
  format-neutral.

If a SIMD helper belongs to a reusable primitive, add it to `reflect.simd`
instead of duplicating it in a format scanner. Keep format syntax out of
`src/simd` and `src/engine`.

## Tests and benchmarks

Add `tests/<domain>/test_<name>.cpp` under the appropriate domain directory
(for a new format, a new `tests/<name>/` directory) with unique test markers:

```cpp
// @test ini.parse.basic
// @test ini.parse.typed_roundtrip
// @test ini.errors.offsets
// @test ini.stringify.canonical
```

CMake discovers `tests/**/test_*.cpp` recursively and registers every
`// @test` marker as a CTest test with the suite label from the first name
component. Add the test file to `tests/CMakeLists.txt` and map its path to the
new label in `scripts/ci/select_tests.py` as described in the checklist. Add a
`format: <name>` catalog label and matching `FORMAT_LABEL_TESTS` and
`.github/ci_manifest.json` `format_suites` entries so format-only changes run
that format's suites plus the shared engine format-contract tests without
forcing unrelated format suites. The style check requires total test code to
stay at least 2x library code.

Also add benchmark coverage under `benchmarks/` using the shared benchmark
support, and record any new ISA or allocation path in the benchmark matrix.
Do not claim performance numbers without a reproducible benchmark run.

## Checklist

1. Create `src/formats/<name>/` with lexer, optional scanner, on-demand,
   parser, serializer, reflect, umbrella, and README module units as needed.
2. Define a default-constructible tag in namespace `reflect::<name>` and
   provide the three ADL hooks with the exact signatures.
3. Keep the engine untouched; add only generic primitives to
   `reflect.engine` / `reflect.simd` if every format benefits.
4. Export the umbrella from `src/reflect.cppm` and add modules to
   `CMakeLists.txt`.
5. Add focused tests with `<name>.*` markers, including malformed input,
   offsets, codes, line/column diagnostics, typed roundtrips, option forwarding
   (depth, trailing data, UTF-8 policy, duplicate-key policy), and boundary
   behavior.
6. Add benchmarks and update the format README. A deterministic cleanup module
   such as `reflect.json.clean` is optional and format-specific; it is not
   required by the format contract. If the format has a standard patch/pointer
   specification or common stream framing conventions, document which behavior
   is derived from the external standard/convention and which parts (error
   messages, deterministic diff ordering) are format-specific project choices.
7. Update `scripts/ci/select_tests.py` path mappings and labels if a new test
   suite or build file is introduced. Register `format: <name>` in
   `.github/labels.json`, `FORMAT_LABEL_TESTS`, and `.github/ci_manifest.json`
   `format_suites`; the conformance check verifies format-label parity and that
   engine contract paths select every format suite.
8. Run the style/architecture checks and the new tests:

```sh
python3 scripts/ci/style_check.py
cmake --build build/gcc-debug --parallel 4
ctest --test-dir build/gcc-debug -L '<name>|style|architecture' --output-on-failure
```

Substitute another configured preset directory (for example `clang-debug`) if
you build with a different preset.

## Boundary rules

- `src/engine/` and `src/simd/` must not mention a concrete format name and
  must not import a format module.
- A format may import `reflect.engine`, `reflect.engine.reflection`,
  `reflect.engine.format`, `reflect.simd`, and sibling modules of the same
  format.
- Scanner and on-demand modules must not create import cycles through the
  parser or serializer.
- Umbrella modules export format modules; they do not own format syntax.
- Errors are values with byte offsets, codes, optional line/column, and paths;
  parsing and reflection do not throw for malformed input.
- All library sources under `src/` are C++26 named modules with ASCII source
  and no project headers (examples and test translation units are ordinary
  `.cpp` files).
