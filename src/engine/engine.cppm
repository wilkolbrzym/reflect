module;

#include <algorithm>
#include <atomic>
#include <bit>
#include <charconv>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <functional>
#include <limits>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

export module reflect.engine;

#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
import reflect.sanitize.core;
import reflect.sanitize.runtime;
#endif

export namespace reflect::engine {

enum class kind : std::uint8_t {
  null_value,
  boolean,
  integer,
  floating,
  string,
  array,
  object,
};

// Numeric range classification for a value. The document model stores
// integers in int64 and every lexeme outside that range as floating (double),
// so unsigned_integer is reserved for API parity and is never reported by
// value::number_type().
enum class number_type : std::uint8_t {
  signed_integer,
  unsigned_integer,
  floating_point,
};

enum class error_code : std::uint16_t {
  syntax = 0,
  unexpected_eof,
  invalid_literal,
  invalid_string,
  invalid_escape,
  invalid_utf8,
  invalid_number,
  number_out_of_range,
  max_depth,
  trailing_data,
  type_mismatch,
  missing_key,
  missing_field,
  unknown_field,
  duplicate_key,
  out_of_range,
  invalid_pointer,
  conflict,
  custom,
};

inline constexpr std::string_view error_code_name(error_code code) noexcept {
  switch (code) {
    case error_code::syntax:
      return "syntax";
    case error_code::unexpected_eof:
      return "unexpected_eof";
    case error_code::invalid_literal:
      return "invalid_literal";
    case error_code::invalid_string:
      return "invalid_string";
    case error_code::invalid_escape:
      return "invalid_escape";
    case error_code::invalid_utf8:
      return "invalid_utf8";
    case error_code::invalid_number:
      return "invalid_number";
    case error_code::number_out_of_range:
      return "number_out_of_range";
    case error_code::max_depth:
      return "max_depth";
    case error_code::trailing_data:
      return "trailing_data";
    case error_code::type_mismatch:
      return "type_mismatch";
    case error_code::missing_key:
      return "missing_key";
    case error_code::missing_field:
      return "missing_field";
    case error_code::unknown_field:
      return "unknown_field";
    case error_code::duplicate_key:
      return "duplicate_key";
    case error_code::out_of_range:
      return "out_of_range";
    case error_code::invalid_pointer:
      return "invalid_pointer";
    case error_code::conflict:
      return "conflict";
    case error_code::custom:
      return "custom";
  }
  return "custom";
}

struct error {
  std::size_t offset = 0;
  std::string message;
  error_code code = error_code::syntax;
  std::uint32_t line = 0;
  std::uint32_t column = 0;
  std::string path;

  error() = default;
  error(std::size_t offset_value, std::string message_value)
      : offset(offset_value), message(std::move(message_value)) {}
  error(std::size_t offset_value, std::string message_value,
        error_code code_value, std::uint32_t line_value = 0,
        std::uint32_t column_value = 0, std::string path_value = {})
      : offset(offset_value),
        message(std::move(message_value)),
        code(code_value),
        line(line_value),
        column(column_value),
        path(std::move(path_value)) {}
};

// Fill line/column (1-based) from the byte offset when not already set.
inline void locate_error(std::string_view input, error& value) noexcept {
  if (value.line != 0) {
    return;
  }
  const std::size_t limit =
      value.offset > input.size() ? input.size() : value.offset;
  std::uint32_t current_line = 1;
  std::size_t line_start = 0;
  for (std::size_t i = 0; i < limit; ++i) {
    if (input[i] == '\n') {
      ++current_line;
      line_start = i + 1;
    }
  }
  const std::size_t column = limit - line_start + 1;
  constexpr std::size_t column_limit =
      static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max());
  value.line = current_line;
  value.column = static_cast<std::uint32_t>(
      column > column_limit ? column_limit : column);
}

// Render a compact diagnostic with line/column, byte offset, optional path,
// and a caret line. Format-neutral: the engine only locates the reported byte.
inline std::string format_error(std::string_view input, const error& value) {
  std::string out;
  if (value.line != 0) {
    out += "line ";
    out += std::to_string(value.line);
    out += ", column ";
    out += std::to_string(value.column);
    out += " (byte ";
    out += std::to_string(value.offset);
    out += "): ";
  } else {
    out += "byte ";
    out += std::to_string(value.offset);
    out += ": ";
  }
  out += value.message;
  if (!value.path.empty()) {
    out += " at ";
    out += value.path;
  }
  const std::size_t offset =
      value.offset > input.size() ? input.size() : value.offset;
  std::size_t line_start = 0;
  for (std::size_t i = 0; i < offset; ++i) {
    if (input[i] == '\n') {
      line_start = i + 1;
    }
  }
  std::size_t line_end = input.find('\n', line_start);
  if (line_end == std::string_view::npos) {
    line_end = input.size();
  }
  if (line_end > line_start) {
    out += "\n  ";
    out.append(input.substr(line_start, line_end - line_start));
    out += "\n  ";
    const std::size_t caret = offset - line_start;
    out.append(caret, ' ');
    out += '^';
  }
  return out;
}

template <class T>
using result = std::expected<T, error>;

namespace detail {

// Free lists for document storage. Repeated parses of similar documents reuse
// the same blocks instead of returning pages to the system on every document
// destruction, which avoids repeated page faults.
//
// Small requests use power-of-two size classes. Requests above the largest
// class are kept in an exact-size cache of the most recent large allocations:
// each large document owns at most one node, element, member, and text buffer,
// so a repeated parse of the same document reuses its buffers without
// reallocating or page-faulting them again. A large request with no exact
// cached block releases stale cached blocks before allocating fresh storage, so
// cached memory stays bounded by one large document and the cache budget.
inline constexpr std::size_t pool_min_bytes = 16;
inline constexpr std::size_t pool_class_count = 19;
inline constexpr std::size_t pool_blocks_per_class = 2;
inline constexpr std::size_t pool_max_class_bytes =
    pool_min_bytes << (pool_class_count - 1);
inline constexpr std::size_t pool_large_slots = 8;
inline constexpr std::size_t pool_large_budget_bytes = std::size_t{2} << 30;

struct large_pool_block {
  void* pointer = nullptr;
  std::size_t bytes = 0;
};

// Large blocks carry their allocated capacity so a cached block can satisfy a
// smaller request and still be recorded under its true capacity on return.
struct alignas(std::max_align_t) large_pool_header {
  std::size_t capacity = 0;
};

inline constexpr std::size_t large_pool_header_bytes =
    sizeof(large_pool_header);
static_assert(large_pool_header_bytes % alignof(std::max_align_t) == 0,
              "large pool header must preserve maximum alignment");

struct pool_state {
  std::atomic_flag lock = ATOMIC_FLAG_INIT;
  void* heads[pool_class_count] = {};
  std::uint8_t counts[pool_class_count] = {};
  large_pool_block large[pool_large_slots];
  std::size_t large_count = 0;
  std::size_t large_bytes = 0;
};

inline pool_state* document_pool() noexcept {
  // Process-wide bounded free list. The state is allocated once and never
  // destroyed, so deallocation from thread_local destructors at thread exit
  // remains safe; failure to allocate simply disables pooling.
  static pool_state* const state = new (std::nothrow) pool_state();
  return state;
}

inline void lock_pool(pool_state* state) noexcept {
  while (state->lock.test_and_set(std::memory_order_acquire)) {
  }
}

inline void unlock_pool(pool_state* state) noexcept {
  state->lock.clear(std::memory_order_release);
}

// Returns the power-of-two size class index, or pool_class_count when the
// request is larger than the largest pooled class.
inline std::size_t pool_size_class(std::size_t bytes) noexcept {
  std::size_t size = pool_min_bytes;
  std::size_t index = 0;
  while (size < bytes && index + 1 < pool_class_count) {
    size <<= 1;
    ++index;
  }
  return size >= bytes ? index : pool_class_count;
}

inline std::size_t pool_class_bytes(std::size_t index) noexcept {
  return pool_min_bytes << index;
}

// Looks up the smallest cached large block that can hold the request. When no
// block fits, cached entries are detached and released before the caller
// allocates fresh storage.
inline void* pool_take_large(pool_state* state, std::size_t bytes) noexcept {
  void* found = nullptr;
  large_pool_block stale[pool_large_slots];
  std::size_t stale_count = 0;
  lock_pool(state);
  std::size_t best = state->large_count;
  for (std::size_t index = 0; index < state->large_count; ++index) {
    const std::size_t candidate = state->large[index].bytes;
    if (candidate >= bytes &&
        (best == state->large_count ||
         candidate < state->large[best].bytes)) {
      best = index;
    }
  }
  if (best < state->large_count) {
    found = state->large[best].pointer;
    state->large_bytes -= state->large[best].bytes;
    state->large[best] = state->large[state->large_count - 1];
    --state->large_count;
  } else {
    stale_count = state->large_count;
    for (std::size_t index = 0; index < stale_count; ++index) {
      stale[index] = state->large[index];
      state->large[index] = {};
    }
    state->large_count = 0;
    state->large_bytes = 0;
  }
  unlock_pool(state);
  for (std::size_t index = 0; index < stale_count; ++index) {
    std::free(static_cast<char*>(stale[index].pointer) -
              large_pool_header_bytes);
  }
  return found;
}

// Retains a large block only when a slot and the cache budget permit it.
// Returns false after unlocking when the caller must free the block.
inline bool pool_put_large(pool_state* state, void* pointer,
                           std::size_t bytes) noexcept {
  lock_pool(state);
  const bool admit =
      state->large_count < pool_large_slots &&
      bytes <= pool_large_budget_bytes &&
      state->large_bytes <= pool_large_budget_bytes - bytes;
  if (admit) {
    state->large[state->large_count++] = large_pool_block{pointer, bytes};
    state->large_bytes += bytes;
  }
  unlock_pool(state);
  return admit;
}

// True when a non-empty view points into the builder text arena. Appending
// such a view directly could read a moved buffer once the arena grows, so
// aliased bytes are staged before the arena is mutated.
inline bool aliases_text(std::string_view value, const char* begin,
                         const char* end) noexcept {
  if (value.empty() || begin == end) {
    return false;
  }
  const std::less<const char*> before;
  return !before(value.data(), begin) && before(value.data(), end);
}

template <class Allocator>
inline void append_arena_text(std::vector<char, Allocator>& arena,
                              std::string_view value) {
  if (value.empty()) {
    return;
  }
  const char* const begin = arena.empty() ? nullptr : arena.data();
  const char* const end =
      begin == nullptr ? nullptr : begin + arena.size();
  if (aliases_text(value, begin, end)) {
    const std::string staged{value};
    arena.insert(arena.end(), staged.data(), staged.data() + staged.size());
    return;
  }
  arena.insert(arena.end(), value.data(), value.data() + value.size());
}

// Grows a vector geometrically so repeated small appends stay amortized O(1),
// while a single large batch still reserves exactly what it needs.
template <class T, class Allocator>
inline void reserve_for_append(std::vector<T, Allocator>& values,
                               std::size_t extra) {
  if (extra == 0) {
    return;
  }
  const std::size_t needed = values.size() + extra;
  if (needed <= values.capacity()) {
    return;
  }
  const std::size_t max = std::numeric_limits<std::size_t>::max();
  const std::size_t capacity = values.capacity();
  const std::size_t doubled = capacity > max / 2 ? max : capacity * 2;
  values.reserve(doubled > needed ? doubled : needed);
}

template <class T>
class pooled_allocator {
 public:
  using value_type = T;
  using propagate_on_container_move_assignment = std::true_type;
  using is_always_equal = std::true_type;

  pooled_allocator() noexcept = default;
  template <class U>
  pooled_allocator(const pooled_allocator<U>&) noexcept {}

  T* allocate(std::size_t count) {
    if (count > (static_cast<std::size_t>(-1) / sizeof(T))) {
      throw std::bad_alloc{};
    }
    const std::size_t bytes = count * sizeof(T);
    if (bytes == 0) {
      return nullptr;
    }
    pool_state* const state = document_pool();
    if (state != nullptr && bytes <= pool_max_class_bytes) {
      const std::size_t size_class = pool_size_class(bytes);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      reflect::sanitize::runtime::check_builder_pool_class_witness(
          bytes, size_class, pool_min_bytes, pool_class_count,
          reflect::sanitize::runtime::site_engine_builder_pool_class);
#endif
      lock_pool(state);
      void* block = state->heads[size_class];
      if (block != nullptr) {
        state->heads[size_class] = *static_cast<void**>(block);
        --state->counts[size_class];
        unlock_pool(state);
        return static_cast<T*>(block);
      }
      unlock_pool(state);
      void* fresh = std::malloc(pool_class_bytes(size_class));
      if (fresh == nullptr) {
        throw std::bad_alloc{};
      }
      return static_cast<T*>(fresh);
    }
    if (state != nullptr) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      reflect::sanitize::runtime::check_builder_pool_class_witness(
          bytes, pool_class_count, pool_min_bytes, pool_class_count,
          reflect::sanitize::runtime::site_engine_builder_pool_class);
#endif
      if (void* block = pool_take_large(state, bytes)) {
        return static_cast<T*>(block);
      }
    }
    if (bytes > std::numeric_limits<std::size_t>::max() -
                    large_pool_header_bytes) {
      throw std::bad_alloc{};
    }
    void* raw = std::malloc(bytes + large_pool_header_bytes);
    if (raw == nullptr) {
      throw std::bad_alloc{};
    }
    static_cast<large_pool_header*>(raw)->capacity = bytes;
    return static_cast<T*>(static_cast<void*>(
        static_cast<char*>(raw) + large_pool_header_bytes));
  }

  void deallocate(T* pointer, std::size_t count) noexcept {
    if (pointer == nullptr) {
      return;
    }
    const std::size_t bytes = count * sizeof(T);
    pool_state* const state = document_pool();
    if (bytes <= pool_max_class_bytes) {
      if (state != nullptr) {
        const std::size_t size_class = pool_size_class(bytes);
        lock_pool(state);
        if (state->counts[size_class] < pool_blocks_per_class) {
          *reinterpret_cast<void**>(pointer) = state->heads[size_class];
          state->heads[size_class] = pointer;
          ++state->counts[size_class];
          unlock_pool(state);
          return;
        }
        unlock_pool(state);
      }
    } else {
      auto* const header = reinterpret_cast<large_pool_header*>(
          static_cast<char*>(static_cast<void*>(pointer)) -
          large_pool_header_bytes);
      if (state != nullptr &&
          pool_put_large(state, static_cast<void*>(pointer),
                         header->capacity)) {
        return;
      }
      std::free(header);
      return;
    }
    std::free(pointer);
  }

  template <class U>
  bool operator==(const pooled_allocator<U>&) const noexcept {
    return true;
  }
};

inline constexpr double decimal_scale_table[23] = {
    1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
    1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};

inline constexpr long double decimal_scale_extended[28] = {
    1e0L,  1e1L,  1e2L,  1e3L,  1e4L,  1e5L,  1e6L,  1e7L,  1e8L,  1e9L,
    1e10L, 1e11L, 1e12L, 1e13L, 1e14L, 1e15L, 1e16L, 1e17L, 1e18L, 1e19L,
    1e20L, 1e21L, 1e22L, 1e23L, 1e24L, 1e25L, 1e26L, 1e27L};

inline bool decimal_digit(char value) noexcept {
  return value >= '0' && value <= '9';
}

enum class decimal_tail_result : std::uint8_t { ok, syntax, value };

[[gnu::noinline]] inline bool decode_wide_decimal(
    bool negative, std::uint64_t mantissa, std::int64_t total_exp,
    double& out) noexcept {
  long double extended = static_cast<long double>(mantissa);
  if (total_exp > 0) {
    extended *= decimal_scale_extended[total_exp];
  } else if (total_exp < 0) {
    extended /= decimal_scale_extended[-total_exp];
  }
  if (negative) {
    extended = -extended;
  }
  const double narrowed = static_cast<double>(extended);
  if (!std::isfinite(narrowed)) {
    return false;
  }
  const long double restored = static_cast<long double>(narrowed);
  if (extended != restored) {
    using bits_type = std::uint64_t;
    const bits_type bits = std::bit_cast<bits_type>(narrowed);
    const bool negative_value = (bits >> 63U) != 0U;
    const bool toward_positive = extended > restored;
    bits_type neighbor_bits = bits;
    if (toward_positive != negative_value) {
      ++neighbor_bits;
    } else {
      --neighbor_bits;
    }
    const double neighbor = std::bit_cast<double>(neighbor_bits);
    const long double midpoint =
        (restored + static_cast<long double>(neighbor)) * 0.5L;
    if (extended == midpoint) {
      return false;
    }
  }
  out = narrowed;
  return true;
}

[[gnu::noinline]] inline double decode_double_slow(
    std::string_view token) noexcept {
  const char* const first = token.data();
  const char* const last = first + token.size();
  double parsed = 0.0;
  const auto [ptr, ec] =
      std::from_chars(first, last, parsed, std::chars_format::general);
  if (ec != std::errc{} || ptr != last || !std::isfinite(parsed)) {
    return 0.0;
  }
  return parsed;
}

inline bool validate_double_token(std::string_view token) noexcept {
  const char* const first = token.data();
  const char* const last = first + token.size();
  double parsed = 0.0;
  const auto [ptr, ec] =
      std::from_chars(first, last, parsed, std::chars_format::general);
  return ec == std::errc{} && ptr == last && std::isfinite(parsed);
}

[[gnu::noinline]] inline decimal_tail_result decode_decimal_tail(
    bool negative, std::uint64_t mantissa, unsigned significant,
    const char* p, const char* end, double& out) noexcept {
  std::int64_t total_exp = 0;
  bool has_fraction = false;
  bool has_exponent = false;
  bool value_ok = significant <= 18U;
  if (p < end && *p == '.') {
    has_fraction = true;
    ++p;
    const char* const fraction_begin = p;
    while (p < end && decimal_digit(*p)) {
      const unsigned digit = static_cast<unsigned>(*p - '0');
      ++p;
      --total_exp;
      if (significant == 0 && digit == 0) {
        continue;
      }
      if (significant < 18U) {
        mantissa = mantissa * 10U + digit;
        ++significant;
      } else {
        value_ok = false;
        significant = 19U;
      }
    }
    if (p == fraction_begin) {
      return decimal_tail_result::syntax;
    }
  }
  if (p < end && (*p == 'e' || *p == 'E')) {
    has_exponent = true;
    ++p;
    bool exp_negative = false;
    if (p < end && (*p == '+' || *p == '-')) {
      exp_negative = (*p == '-');
      ++p;
    }
    const char* const exp_begin = p;
    std::int64_t exp_value = 0;
    while (p < end && decimal_digit(*p)) {
      if (exp_value <= 1000000) {
        exp_value = exp_value * 10 + (*p - '0');
      }
      ++p;
    }
    if (p == exp_begin) {
      return decimal_tail_result::syntax;
    }
    if (exp_value > 1000) {
      value_ok = false;
    }
    total_exp += exp_negative ? -exp_value : exp_value;
  }
  if (p != end || (!has_fraction && !has_exponent) || !value_ok) {
    return decimal_tail_result::value;
  }
  if (mantissa == 0) {
    out = negative ? -0.0 : 0.0;
    return decimal_tail_result::ok;
  }
  while (mantissa % 10U == 0U) {
    mantissa /= 10U;
    ++total_exp;
  }
  if (total_exp >= -22 && total_exp <= 22 &&
      mantissa <= (std::uint64_t{1} << 53U)) {
    double result = static_cast<double>(mantissa);
    if (total_exp > 0) {
      result *= decimal_scale_table[total_exp];
    } else if (total_exp < 0) {
      result /= decimal_scale_table[-total_exp];
    }
    if (negative) {
      result = -result;
    }
    out = result;
    return decimal_tail_result::ok;
  }
  if (total_exp >= -27 && total_exp <= 27) {
    double result = 0.0;
    if (!decode_wide_decimal(negative, mantissa, total_exp, result)) {
      return decimal_tail_result::value;
    }
    out = result;
    return decimal_tail_result::ok;
  }
  return decimal_tail_result::value;
}

// Decodes a validated floating token. The common decimal forms use exact
// integer or extended precision arithmetic with the same rounding as the
// general conversion routine; unusual forms fall back to that routine.
inline double decode_double_token(std::string_view token) noexcept {
  const char* p = token.data();
  const char* const end = p + token.size();
  bool negative = false;
  if (p < end && *p == '-') {
    negative = true;
    ++p;
  }
  if (p >= end) {
    return 0.0;
  }
  if (*p == '0') {
    ++p;
    if (p >= end) {
      return negative ? -0.0 : 0.0;
    }
    if (*p != '.' && *p != 'e' && *p != 'E') {
      return decode_double_slow(token);
    }
    double out = 0.0;
    const decimal_tail_result result =
        decode_decimal_tail(negative, 0, 0, p, end, out);
    return result == decimal_tail_result::ok ? out : decode_double_slow(token);
  }
  if (*p < '1' || *p > '9') {
    return decode_double_slow(token);
  }
  std::uint64_t mantissa = 0;
  std::size_t digits = 0;
  const char* scan = p;
  while (scan < end && decimal_digit(*scan)) {
    if (digits < 18U) {
      mantissa = mantissa * 10U + static_cast<std::uint64_t>(*scan - '0');
    }
    ++digits;
    ++scan;
  }
  if (scan < end && (*scan == '.' || *scan == 'e' || *scan == 'E')) {
    const bool fits = digits <= 18U;
    double out = 0.0;
    const decimal_tail_result result = decode_decimal_tail(
        negative, fits ? mantissa : 0, fits ? static_cast<unsigned>(digits) : 19U,
        scan, end, out);
    if (result == decimal_tail_result::ok) {
      return out;
    }
  }
  return decode_double_slow(token);
}

// Short key comparisons for DOM object lookups. Reads only the exact key
// bytes so arena slices and caller-owned views are both safe; the fixed-size
// variants let string-literal lookups compile to one or two wide loads.
[[gnu::always_inline]] inline bool key_bytes_equal(const char* left,
                                                   const char* right,
                                                   std::size_t size) noexcept {
  if (size == 8) {
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    std::memcpy(&a, left, 8);
    std::memcpy(&b, right, 8);
    return a == b;
  }
  if (size <= 8) {
    if (size >= 4) {
      std::uint32_t a = 0;
      std::uint32_t b = 0;
      std::memcpy(&a, left, 4);
      std::memcpy(&b, right, 4);
      if (a != b) {
        return false;
      }
      if (size == 4) {
        return true;
      }
      std::memcpy(&a, left + size - 4, 4);
      std::memcpy(&b, right + size - 4, 4);
      return a == b;
    }
    if (size >= 2) {
      std::uint16_t a = 0;
      std::uint16_t b = 0;
      std::memcpy(&a, left, 2);
      std::memcpy(&b, right, 2);
      if (a != b) {
        return false;
      }
      if (size == 2) {
        return true;
      }
      return left[2] == right[2];
    }
    if (size == 1) {
      return left[0] == right[0];
    }
    return true;
  }
  if (size <= 16) {
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    std::memcpy(&a, left, 8);
    std::memcpy(&b, right, 8);
    if (a != b) {
      return false;
    }
    std::memcpy(&a, left + size - 8, 8);
    std::memcpy(&b, right + size - 8, 8);
    return a == b;
  }
  return std::memcmp(left, right, size) == 0;
}

template <std::size_t Size>
[[gnu::always_inline]] inline bool key_bytes_equal_fixed(
    const char* left, const char* right) noexcept {
  if constexpr (Size == 0) {
    return true;
  } else if constexpr (Size == 1) {
    return left[0] == right[0];
  } else if constexpr (Size == 2) {
    std::uint16_t a = 0;
    std::uint16_t b = 0;
    std::memcpy(&a, left, 2);
    std::memcpy(&b, right, 2);
    return a == b;
  } else if constexpr (Size == 3) {
    std::uint16_t a = 0;
    std::uint16_t b = 0;
    std::memcpy(&a, left, 2);
    std::memcpy(&b, right, 2);
    return a == b && left[2] == right[2];
  } else if constexpr (Size == 4) {
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    std::memcpy(&a, left, 4);
    std::memcpy(&b, right, 4);
    return a == b;
  } else if constexpr (Size == 8) {
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    std::memcpy(&a, left, 8);
    std::memcpy(&b, right, 8);
    return a == b;
  } else if constexpr (Size < 8) {
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    std::memcpy(&a, left, 4);
    std::memcpy(&b, right, 4);
    if (a != b) {
      return false;
    }
    std::memcpy(&a, left + Size - 4, 4);
    std::memcpy(&b, right + Size - 4, 4);
    return a == b;
  } else if constexpr (Size <= 16) {
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    std::memcpy(&a, left, 8);
    std::memcpy(&b, right, 8);
    if (a != b) {
      return false;
    }
    std::memcpy(&a, left + Size - 8, 8);
    std::memcpy(&b, right + Size - 8, 8);
    return a == b;
  } else {
    return std::memcmp(left, right, Size) == 0;
  }
}

struct value_access;

}  // namespace detail

class value;

class document {
 public:
  document() = default;
  document(document&&) noexcept = default;
  document& operator=(document&&) noexcept = default;
  document(const document&) = delete;
  document& operator=(const document&) = delete;

  value root() const noexcept;
  std::size_t node_count() const noexcept;
  std::size_t capacity() const noexcept;
  std::size_t size() const noexcept;
  bool empty() const noexcept;
  kind type() const noexcept;
  bool contains(std::string_view key) const noexcept;
  value operator[](std::string_view key) const noexcept;
  template <std::size_t N>
  [[gnu::always_inline]] inline value operator[](const char (&key)[N])
      const noexcept;
  value operator[](std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  // Out-of-line hook bridge: builds the flat DOM witness and submits it to
  // the active ReflectSan runtime with the supplied static site id.
  void sanitize_dom(std::uint32_t site_id) const;
#endif

 private:
  friend class builder;
  friend class value;
  friend struct detail::value_access;

  struct slice {
    std::uint32_t offset = 0;
    std::uint32_t length = 0;
  };

  union payload {
    std::int64_t integer;
    double floating;
    slice range;
  };

  struct node {
    payload data;
    kind type = kind::null_value;
    bool flag = false;
  };

  static_assert(sizeof(node) <= 16, "document node must stay compact");

  struct member {
    std::uint32_t key_offset = 0;
    std::uint32_t key_length = 0;
    std::uint32_t value_index = 0;
  };

  std::vector<node, detail::pooled_allocator<node>> nodes_;
  std::vector<std::uint32_t, detail::pooled_allocator<std::uint32_t>> elements_;
  std::vector<member, detail::pooled_allocator<member>> members_;
  std::vector<char, detail::pooled_allocator<char>> text_;
  std::uint32_t root_ = 0;
};

#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
inline void document::sanitize_dom(std::uint32_t site_id) const {
  static_assert(static_cast<std::uint8_t>(kind::null_value) ==
                    static_cast<std::uint8_t>(
                        reflect::sanitize::core::node_kind::null_value),
                "engine and sanitize node kinds must agree");
  static_assert(static_cast<std::uint8_t>(kind::object) ==
                    static_cast<std::uint8_t>(
                        reflect::sanitize::core::node_kind::object),
                "engine and sanitize node kinds must agree");
  std::vector<reflect::sanitize::core::node_witness> nodes;
  nodes.reserve(nodes_.size());
  for (const node& entry : nodes_) {
    std::uint32_t offset = 0;
    std::uint32_t length = 0;
    if (entry.type == kind::string || entry.type == kind::array ||
        entry.type == kind::object ||
        (entry.type == kind::floating && entry.flag)) {
      offset = entry.data.range.offset;
      length = entry.data.range.length;
    }
    nodes.push_back(reflect::sanitize::core::node_witness{
        static_cast<reflect::sanitize::core::node_kind>(
            static_cast<std::uint8_t>(entry.type)),
        entry.flag, offset, length});
  }
  std::vector<reflect::sanitize::core::member_witness> members;
  members.reserve(members_.size());
  for (const member& entry : members_) {
    members.push_back(reflect::sanitize::core::member_witness{
        entry.key_offset, entry.key_length, entry.value_index});
  }
  const reflect::sanitize::core::dom_witness witness{
      std::span<const reflect::sanitize::core::node_witness>{nodes},
      std::span<const std::uint32_t>{elements_},
      std::span<const reflect::sanitize::core::member_witness>{members},
      text_.size(),
      root_,
  };
  reflect::sanitize::runtime::check_dom_witness(witness, site_id);
}
#endif

class value {
 public:
  value() noexcept = default;

  // True for handles that refer to a stored document node; false for
  // default-constructed handles and lookups that produce no node.
  bool valid() const noexcept;
  bool failed() const noexcept { return !valid(); }
  kind type() const noexcept;
  bool is_null() const noexcept;
  bool is_bool() const noexcept;
  bool is_int64() const noexcept;
  bool is_double() const noexcept;
  bool is_number() const noexcept;
  bool is_string() const noexcept;
  bool is_array() const noexcept;
  bool is_object() const noexcept;
  // True for null, boolean, number, and string values; false for arrays and
  // objects. A default-constructed or out-of-range handle reports
  // kind::null_value, so it is scalar.
  bool is_scalar() const noexcept;
  // Exact numeric classification; nullopt for non-number values.
  // signed_integer: kind::integer (int64 storage).
  // floating_point: kind::floating (including integer lexemes outside int64,
  // which the document model stores as double).
  // unsigned_integer: never produced by this document model.
  std::optional<reflect::engine::number_type> number_type() const noexcept;
  std::optional<reflect::engine::number_type> get_number_type() const noexcept {
    return number_type();
  }
  bool is_number_type(reflect::engine::number_type expected) const noexcept;
  // True for numbers with a negative sign. Integer -0 is stored as 0 and is
  // not negative; floating -0.0 keeps its sign bit and is negative.
  bool is_negative() const noexcept;

  bool as_bool() const noexcept;
  std::int64_t as_int64() const noexcept;
  double as_double() const noexcept;
  std::string_view as_string() const noexcept;

  std::size_t size() const noexcept;
  bool empty() const noexcept;
  bool contains(std::string_view key) const noexcept;

  value operator[](std::string_view key) const noexcept;
  template <std::size_t N>
  [[gnu::always_inline]] inline value operator[](
      const char (&key)[N]) const noexcept {
    return find_key_fixed<N - 1>(key);
  }
  value operator[](std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept {
    return (*this)[static_cast<std::size_t>(index)];
  }
  std::string_view key_at(std::size_t index) const noexcept;
  std::optional<value> find(std::string_view key) const noexcept;

 private:
  friend class document;
  friend class builder;
  friend struct detail::value_access;

  [[gnu::always_inline]] inline value(const document* doc,
                                     std::uint32_t index) noexcept
      : doc_(doc) {
    if (doc != nullptr &&
        static_cast<std::size_t>(index) < doc->nodes_.size()) {
      node_ = &doc->nodes_[index];
    }
  }

  value(const document* doc, const document::node* node) noexcept
      : doc_(doc), node_(node) {}

  [[gnu::always_inline]] inline const document::node* raw() const noexcept {
    return node_;
  }
  [[gnu::always_inline]] inline std::string_view string_view_for(
      std::uint32_t offset, std::uint32_t length) const noexcept;
  [[gnu::always_inline]] inline std::string_view key_view(
      const document::member& member) const noexcept;
  const document::member* find_member(std::string_view key) const noexcept;
  template <std::size_t FixedSize>
  value find_key_fixed(const char* key_data) const noexcept;

  const document* doc_ = nullptr;
  const document::node* node_ = nullptr;
};

namespace detail {

// Internal traversal view used by the serializer. Container bounds are
// validated once when the view is created; element offsets and child indexes
// keep the same fallback behavior as value::operator[] and value::key_at.
struct value_access {
  struct container {
    const document* doc = nullptr;
    const document::node* node = nullptr;
    std::uint32_t base = 0;
    std::uint32_t count = 0;
    bool valid = false;
  };

  [[gnu::always_inline]] inline static container array_children(
      const value& input) noexcept {
    container out;
    const auto* node = input.node_;
    if (input.doc_ == nullptr || node == nullptr ||
        node->type != kind::array) {
      return out;
    }
    out.doc = input.doc_;
    out.node = node;
    out.base = node->data.range.offset;
    out.count = node->data.range.length;
    const std::size_t total = input.doc_->elements_.size();
    out.valid = !(out.base > total || out.count > total - out.base);
    return out;
  }

  [[gnu::always_inline]] inline static container object_children(
      const value& input) noexcept {
    container out;
    const auto* node = input.node_;
    if (input.doc_ == nullptr || node == nullptr ||
        node->type != kind::object) {
      return out;
    }
    out.doc = input.doc_;
    out.node = node;
    out.base = node->data.range.offset;
    out.count = node->data.range.length;
    const std::size_t total = input.doc_->members_.size();
    out.valid = !(out.base > total || out.count > total - out.base);
    return out;
  }

  [[gnu::always_inline]] inline static value array_child(
      const container& view, std::size_t index) noexcept {
    if (!view.valid || index >= view.count) {
      return {};
    }
    const std::uint32_t child = view.doc->elements_[view.base + index];
    if (child >= view.doc->nodes_.size()) {
      return {};
    }
    return value{view.doc, &view.doc->nodes_[child]};
  }

  [[gnu::always_inline]] inline static value object_child(
      const container& view, std::size_t index) noexcept {
    if (!view.valid || index >= view.count) {
      return {};
    }
    const std::uint32_t child =
        view.doc->members_[view.base + index].value_index;
    if (child >= view.doc->nodes_.size()) {
      return {};
    }
    return value{view.doc, &view.doc->nodes_[child]};
  }

  [[gnu::always_inline]] inline static std::string_view object_key(
      const container& view, std::size_t index) noexcept {
    if (!view.valid || index >= view.count) {
      return {};
    }
    const document::member& member = view.doc->members_[view.base + index];
    if (member.key_length == 0) {
      return {};
    }
    const std::size_t text_size = view.doc->text_.size();
    if (member.key_offset > text_size ||
        member.key_length > text_size - member.key_offset) {
      return {};
    }
    return std::string_view{view.doc->text_.data() + member.key_offset,
                            member.key_length};
  }

  [[gnu::always_inline]] inline static bool bool_of(const value& input) noexcept {
    return input.node_->flag;
  }

  [[gnu::always_inline]] inline static std::int64_t int_of(
      const value& input) noexcept {
    return input.node_->data.integer;
  }

  [[gnu::always_inline]] inline static double double_of(const value& input) noexcept {
    const auto* node = input.node_;
    if (node->flag) {
      const std::string_view raw = input.string_view_for(
          node->data.range.offset, node->data.range.length);
      return raw.empty() ? 0.0 : detail::decode_double_token(raw);
    }
    return node->data.floating;
  }

  [[gnu::always_inline]] inline static std::string_view string_of(
      const value& input) noexcept {
    const auto* node = input.node_;
    return input.string_view_for(node->data.range.offset,
                                 node->data.range.length);
  }
};

}  // namespace detail

class builder {
 public:
  builder();

  std::uint32_t make_null();
  std::uint32_t make_bool(bool value);
  std::uint32_t make_int64(std::int64_t value);
  std::uint32_t make_double(double value);
  std::uint32_t make_double_range(std::uint32_t offset, std::uint32_t length);
  std::uint32_t make_string(std::string_view value);

  struct object_entry {
    std::string_view key;
    std::uint32_t value;
  };

  void reserve(std::size_t nodes, std::size_t text_bytes = 0,
               std::size_t elements = 0, std::size_t members = 0);

  std::uint32_t make_array(std::vector<std::uint32_t> elements);
  std::uint32_t make_array_from(const std::uint32_t* elements,
                                std::size_t count);
  std::uint32_t make_object(std::vector<object_entry> members);
  std::uint32_t make_object_from(const object_entry* members,
                                 std::size_t count);

  // Copies source bytes into the document text arena and returns the base
  // offset. String ranges created with make_string_range and
  // push_member_range refer to this arena and stay valid while the document
  // is alive, including across moves.
  std::uint32_t bind_source(std::string_view source);
  std::uint32_t make_string_range(std::uint32_t offset,
                                  std::uint32_t length);
  std::uint32_t append_text(std::string_view text);
  std::string_view text_view(std::uint32_t offset,
                             std::uint32_t length) const noexcept;

  // Direct append APIs avoid intermediate staging vectors. Marks snapshot
  // the current element or member store; callers append entries directly
  // only when no nested container appended to the same store in between.
  std::size_t element_mark() const noexcept;
  void push_element(std::uint32_t index);
  std::uint32_t element_at(std::size_t index) const noexcept;
  std::uint32_t make_array_since(std::size_t mark);

  std::size_t member_mark() const noexcept;
  void push_member(std::string_view key, std::uint32_t value);
  void push_member_range(std::uint32_t key_offset, std::uint32_t key_length,
                         std::uint32_t value);
  std::uint32_t make_object_since(std::size_t mark);

  struct range_entry {
    std::uint32_t key_offset = 0;
    std::uint32_t key_length = 0;
    std::uint32_t value_index = 0;
  };
  std::uint32_t make_object_from_ranges(const range_entry* entries,
                                        std::size_t count);

  // Read/patch accessors for members already appended to the document.
  std::size_t member_count() const noexcept;
  std::string_view member_key(std::size_t index) const noexcept;
  bool member_key_equals(std::size_t index, const char* bytes,
                         std::size_t length) const noexcept;
  std::size_t find_member_duplicate(std::size_t begin, std::size_t end,
                                    std::uint32_t key_offset,
                                    std::uint32_t key_length) const noexcept;
  bool text_range_equals(std::uint32_t left_offset, std::uint32_t left_length,
                         std::uint32_t right_offset,
                         std::uint32_t right_length) const noexcept;
  std::uint32_t member_key_offset(std::size_t index) const noexcept;
  std::uint32_t member_key_length(std::size_t index) const noexcept;
  std::uint32_t member_value_index(std::size_t index) const noexcept;
  void set_member_value_index(std::size_t index,
                              std::uint32_t value) noexcept;

  document finish(std::uint32_t root_index);

 private:
  std::uint32_t push(document::node node);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  void sanitize_size(std::size_t current_size,
                     std::size_t add_size) const noexcept;
  void sanitize_mark(std::size_t mark, std::size_t current_size,
                     bool array) noexcept;
  std::size_t witness_elements_floor_ = 0, witness_members_floor_ = 0;
#endif

  document doc_;
};

#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
inline void builder::sanitize_size(std::size_t current_size,
                                   std::size_t add_size) const noexcept {
  reflect::sanitize::runtime::check_builder_size_witness(
      current_size, add_size,
      reflect::sanitize::runtime::site_engine_builder_size);
}
#endif

[[gnu::always_inline]] inline std::string_view value::string_view_for(
    std::uint32_t offset, std::uint32_t length) const noexcept {
  if (doc_ == nullptr || length == 0) {
    return {};
  }
  const std::size_t text_size = doc_->text_.size();
  if (offset > text_size || length > text_size - offset) {
    return {};
  }
  return std::string_view{doc_->text_.data() + offset, length};
}

[[gnu::always_inline]] inline std::string_view value::key_view(
    const document::member& member) const noexcept {
  return string_view_for(member.key_offset, member.key_length);
}

inline const document::member* value::find_member(
    std::string_view key) const noexcept {
  const auto* node = raw();
  if (doc_ == nullptr || node == nullptr || node->type != kind::object) {
    return nullptr;
  }
  const auto base = static_cast<std::size_t>(node->data.range.offset);
  const auto count = node->data.range.length;
  const std::size_t total = doc_->members_.size();
  if (count == 0 || base > total || count > total - base) {
    return nullptr;
  }
  const auto* entries = doc_->members_.data() + base;
  const std::size_t key_size = key.size();
  if (key_size == 0) {
    for (std::uint32_t i = 0; i < count; ++i) {
      if (entries[i].key_length == 0) {
        return &entries[i];
      }
    }
    return nullptr;
  }
  const char first = key[0];
  const char* const text_data = doc_->text_.data();
  const std::size_t text_size = doc_->text_.size();
  for (std::uint32_t i = 0; i < count; ++i) {
    const auto& member = entries[i];
    if (member.key_length != key_size) {
      continue;
    }
    const std::size_t offset = member.key_offset;
    if (offset > text_size || key_size > text_size - offset) {
      continue;
    }
    const char* const stored = text_data + offset;
    if (stored[0] == first &&
        detail::key_bytes_equal(stored, key.data(), key_size)) {
      return &member;
    }
  }
  return nullptr;
}

template <std::size_t FixedSize>
[[gnu::always_inline]] inline value value::find_key_fixed(
    const char* key_data) const noexcept {
  const auto* node = raw();
  if (doc_ == nullptr || node == nullptr || node->type != kind::object) {
    return {};
  }
  const std::size_t total = doc_->members_.size();
  const std::size_t base = node->data.range.offset;
  const auto count = node->data.range.length;
  if (count != 0 && base <= total &&
      static_cast<std::size_t>(count) <= total - base) {
    const auto* const entries = doc_->members_.data() + base;
    const char* const text_data = doc_->text_.data();
    const std::size_t text_size = doc_->text_.size();
    for (std::uint32_t i = 0; i < count; ++i) {
      const auto& member = entries[i];
      if (member.key_length != FixedSize) {
        continue;
      }
      if constexpr (FixedSize == 0) {
        return value{doc_, member.value_index};
      } else {
        const std::size_t offset = member.key_offset;
        if (offset > text_size || FixedSize > text_size - offset) {
          continue;
        }
        if (detail::key_bytes_equal_fixed<FixedSize>(
                text_data + offset, key_data)) {
          return value{doc_, member.value_index};
        }
      }
    }
  }
  // Valid object handles resolve missing keys to the stored null node.
  return value{doc_, std::uint32_t{0}};
}

inline bool value::valid() const noexcept {
  return node_ != nullptr;
}

[[gnu::always_inline]] inline kind value::type() const noexcept {
  const auto* node = raw();
  return node == nullptr ? kind::null_value : node->type;
}

inline bool value::is_null() const noexcept {
  return type() == kind::null_value;
}

inline bool value::is_bool() const noexcept {
  return type() == kind::boolean;
}

inline bool value::is_int64() const noexcept {
  return type() == kind::integer;
}

inline bool value::is_double() const noexcept {
  return type() == kind::floating;
}

inline bool value::is_number() const noexcept {
  const auto current = type();
  return current == kind::integer || current == kind::floating;
}

inline bool value::is_string() const noexcept {
  return type() == kind::string;
}

inline bool value::is_scalar() const noexcept {
  const auto current = type();
  return current != kind::array && current != kind::object;
}

inline std::optional<reflect::engine::number_type> value::number_type()
    const noexcept {
  const auto current = type();
  if (current == kind::integer) {
    return reflect::engine::number_type::signed_integer;
  }
  if (current == kind::floating) {
    return reflect::engine::number_type::floating_point;
  }
  return std::nullopt;
}

inline bool value::is_number_type(
    reflect::engine::number_type expected) const noexcept {
  const std::optional<reflect::engine::number_type> classification =
      number_type();
  return classification.has_value() && *classification == expected;
}

inline bool value::is_negative() const noexcept {
  const auto* node = raw();
  if (node == nullptr) {
    return false;
  }
  if (node->type == kind::integer) {
    return node->data.integer < 0;
  }
  if (node->type == kind::floating) {
    return std::signbit(as_double());
  }
  return false;
}

[[gnu::always_inline]] inline bool value::is_array() const noexcept {
  return type() == kind::array;
}

[[gnu::always_inline]] inline bool value::is_object() const noexcept {
  return type() == kind::object;
}

[[gnu::always_inline]] inline bool value::as_bool() const noexcept {
  const auto* node = raw();
  return node != nullptr && node->type == kind::boolean && node->flag;
}

[[gnu::always_inline]] inline std::int64_t value::as_int64() const noexcept {
  const auto* node = raw();
  return node != nullptr && node->type == kind::integer ? node->data.integer : 0;
}

[[gnu::always_inline]] inline double value::as_double() const noexcept {
  const auto* node = raw();
  if (node == nullptr) {
    return 0.0;
  }
  if (node->type == kind::floating) {
    if (node->flag) {
      const std::string_view raw = string_view_for(
          node->data.range.offset, node->data.range.length);
      return raw.empty() ? 0.0 : detail::decode_double_token(raw);
    }
    return node->data.floating;
  }
  if (node->type == kind::integer) {
    return static_cast<double>(node->data.integer);
  }
  return 0.0;
}

[[gnu::always_inline]] inline std::string_view value::as_string() const noexcept {
  const auto* node = raw();
  if (node == nullptr || node->type != kind::string) {
    return {};
  }
  return string_view_for(node->data.range.offset, node->data.range.length);
}

[[gnu::always_inline]] inline std::size_t value::size() const noexcept {
  const auto* node = raw();
  if (node == nullptr) {
    return 0;
  }
  if (node->type == kind::array || node->type == kind::object ||
      node->type == kind::string) {
    return node->data.range.length;
  }
  return 0;
}

inline bool value::empty() const noexcept {
  return size() == 0;
}

inline bool value::contains(std::string_view key) const noexcept {
  return find_member(key) != nullptr;
}

inline value value::operator[](std::string_view key) const noexcept {
  if (const auto* member = find_member(key)) {
    return value{doc_, member->value_index};
  }
  const auto* node = raw();
  if (node == nullptr || node->type != kind::object) {
    return {};
  }
  return value{doc_, std::uint32_t{0}};
}

[[gnu::always_inline]] inline value value::operator[](std::size_t index) const noexcept {
  const auto* node = raw();
  if (node == nullptr) {
    return {};
  }
  if (node->type == kind::array) {
    const std::size_t base = node->data.range.offset;
    const std::size_t count = node->data.range.length;
    const std::size_t total = doc_->elements_.size();
    if (index >= count || base > total || count > total - base) {
      return {};
    }
    return value{doc_, doc_->elements_[base + index]};
  }
  if (node->type == kind::object) {
    const std::size_t base = node->data.range.offset;
    const std::size_t count = node->data.range.length;
    const std::size_t total = doc_->members_.size();
    if (index >= count || base > total || count > total - base) {
      return {};
    }
    return value{doc_, doc_->members_[base + index].value_index};
  }
  return {};
}

[[gnu::always_inline]] inline std::string_view value::key_at(std::size_t index) const noexcept {
  const auto* node = raw();
  if (node == nullptr || node->type != kind::object) {
    return {};
  }
  const std::size_t base = node->data.range.offset;
  const std::size_t count = node->data.range.length;
  const std::size_t total = doc_->members_.size();
  if (index >= count || base > total || count > total - base) {
    return {};
  }
  return key_view(doc_->members_[base + index]);
}

inline std::optional<value> value::find(std::string_view key) const noexcept {
  if (const auto* member = find_member(key)) {
    return value{doc_, member->value_index};
  }
  return std::nullopt;
}

inline value document::root() const noexcept {
  if (nodes_.empty()) {
    return {};
  }
  return value{this, root_};
}

inline std::size_t document::node_count() const noexcept {
  return nodes_.size();
}

inline std::size_t document::capacity() const noexcept {
  return nodes_.capacity();
}

inline std::size_t document::size() const noexcept {
  return root().size();
}

inline bool document::empty() const noexcept {
  return size() == 0;
}

inline kind document::type() const noexcept {
  return root().type();
}

inline bool document::contains(std::string_view key) const noexcept {
  return root().contains(key);
}

inline value document::operator[](std::string_view key) const noexcept {
  return root()[key];
}

template <std::size_t N>
[[gnu::always_inline]] inline value document::operator[](
    const char (&key)[N]) const noexcept {
  return root()[key];
}

inline value document::operator[](std::size_t index) const noexcept {
  return root()[index];
}

template <std::integral I>
  requires(!std::same_as<std::remove_cv_t<I>, bool> &&
           !std::same_as<std::remove_cv_t<I>, char>)
value document::operator[](I index) const noexcept {
  return (*this)[static_cast<std::size_t>(index)];
}

inline builder::builder() {
  doc_.nodes_.push_back(document::node{});
}

inline void builder::reserve(std::size_t nodes, std::size_t text_bytes,
                             std::size_t elements, std::size_t members) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(0, nodes);
  sanitize_size(0, text_bytes);
  sanitize_size(0, elements);
  sanitize_size(0, members);
#endif
  if (nodes > doc_.nodes_.capacity()) {
    doc_.nodes_.reserve(nodes);
  }
  if (text_bytes > doc_.text_.capacity()) {
    doc_.text_.reserve(text_bytes);
  }
  if (elements > doc_.elements_.capacity()) {
    doc_.elements_.reserve(elements);
  }
  if (members > doc_.members_.capacity()) {
    doc_.members_.reserve(members);
  }
}

[[gnu::always_inline]] inline std::uint32_t builder::push(document::node node) {
  if (doc_.nodes_.empty()) {
    doc_.nodes_.push_back(document::node{});
  }
  doc_.nodes_.push_back(node);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  reflect::sanitize::runtime::check_builder_node_index_witness(
      doc_.nodes_.size(), doc_.nodes_.size() - 1U,
      reflect::sanitize::runtime::site_engine_builder_push);
#endif
  return static_cast<std::uint32_t>(doc_.nodes_.size() - 1);
}

[[gnu::always_inline]] inline std::uint32_t builder::make_null() {
  return push(document::node{});
}

[[gnu::always_inline]] inline std::uint32_t builder::make_bool(bool value) {
  document::node node{};
  node.type = kind::boolean;
  node.flag = value;
  return push(node);
}

[[gnu::always_inline]] inline std::uint32_t builder::make_int64(std::int64_t value) {
  document::node node{};
  node.type = kind::integer;
  node.data.integer = value;
  return push(node);
}

[[gnu::always_inline]] inline std::uint32_t builder::make_double(double value) {
  document::node node{};
  node.type = kind::floating;
  node.data.floating = value;
  return push(node);
}

[[gnu::always_inline]] inline std::uint32_t builder::make_double_range(std::uint32_t offset,
                                                std::uint32_t length) {
  document::node node{};
  node.type = kind::floating;
  node.flag = true;
  node.data.range.offset = offset;
  node.data.range.length = length;
  return push(node);
}

inline std::uint32_t builder::make_string(std::string_view value) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.text_.size(), value.size());
#endif
  const auto offset = static_cast<std::uint32_t>(doc_.text_.size());
  detail::append_arena_text(doc_.text_, value);

  document::node node{};
  node.type = kind::string;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(value.size());
  return push(node);
}

inline std::uint32_t builder::make_array(std::vector<std::uint32_t> elements) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.elements_.size(), elements.size());
#endif
  const auto offset = static_cast<std::uint32_t>(doc_.elements_.size());
  const auto count = elements.size();
  detail::reserve_for_append(doc_.elements_, count);
  if (!elements.empty()) {
    doc_.elements_.insert(doc_.elements_.end(), elements.begin(),
                          elements.end());
  }

  document::node node{};
  node.type = kind::array;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  return push(node);
}

inline std::uint32_t builder::make_object(std::vector<object_entry> members) {
  const auto offset = static_cast<std::uint32_t>(doc_.members_.size());
  const char* const text_begin =
      doc_.text_.empty() ? nullptr : doc_.text_.data();
  const char* const text_end =
      text_begin == nullptr ? nullptr : text_begin + doc_.text_.size();
  std::size_t key_bytes = 0;
  bool aliased = false;
  for (const auto& entry : members) {
    key_bytes += entry.key.size();
    aliased = aliased ||
              detail::aliases_text(entry.key, text_begin, text_end);
  }
  std::vector<std::string> staged_keys;
  if (aliased) {
    staged_keys.reserve(members.size());
    for (const auto& entry : members) {
      staged_keys.emplace_back(entry.key);
    }
  }
  detail::reserve_for_append(doc_.members_, members.size());
  detail::reserve_for_append(doc_.text_, key_bytes);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.members_.size(), members.size());
  sanitize_size(doc_.text_.size(), key_bytes);
#endif
  for (std::size_t index = 0; index < members.size(); ++index) {
    const std::string_view key =
        aliased ? std::string_view{staged_keys[index]}
                : members[index].key;
    const auto key_offset = static_cast<std::uint32_t>(doc_.text_.size());
    detail::append_arena_text(doc_.text_, key);
    document::member member;
    member.key_offset = key_offset;
    member.key_length = static_cast<std::uint32_t>(key.size());
    member.value_index = members[index].value;
    doc_.members_.push_back(member);
  }

  document::node node{};
  node.type = kind::object;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(members.size());
  return push(node);
}

inline std::uint32_t builder::make_array_from(const std::uint32_t* elements,
                                              std::size_t count) {
  if (elements == nullptr) {
    count = 0;
  }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.elements_.size(), count);
#endif
  const auto offset = static_cast<std::uint32_t>(doc_.elements_.size());
  detail::reserve_for_append(doc_.elements_, count);
  if (count != 0) {
    doc_.elements_.insert(doc_.elements_.end(), elements, elements + count);
  }

  document::node node{};
  node.type = kind::array;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  return push(node);
}

inline std::uint32_t builder::make_object_from(const object_entry* members,
                                               std::size_t count) {
  if (members == nullptr) {
    count = 0;
  }
  const auto offset = static_cast<std::uint32_t>(doc_.members_.size());
  const char* const text_begin =
      doc_.text_.empty() ? nullptr : doc_.text_.data();
  const char* const text_end =
      text_begin == nullptr ? nullptr : text_begin + doc_.text_.size();
  std::size_t key_bytes = 0;
  bool aliased = false;
  for (std::size_t i = 0; i < count; ++i) {
    key_bytes += members[i].key.size();
    aliased = aliased ||
              detail::aliases_text(members[i].key, text_begin, text_end);
  }
  std::vector<std::string> staged_keys;
  if (aliased) {
    staged_keys.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
      staged_keys.emplace_back(members[i].key);
    }
  }
  detail::reserve_for_append(doc_.members_, count);
  detail::reserve_for_append(doc_.text_, key_bytes);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.members_.size(), count);
  sanitize_size(doc_.text_.size(), key_bytes);
#endif
  for (std::size_t i = 0; i < count; ++i) {
    const std::string_view key =
        aliased ? std::string_view{staged_keys[i]} : members[i].key;
    const auto key_offset = static_cast<std::uint32_t>(doc_.text_.size());
    detail::append_arena_text(doc_.text_, key);
    document::member member;
    member.key_offset = key_offset;
    member.key_length = static_cast<std::uint32_t>(key.size());
    member.value_index = members[i].value;
    doc_.members_.push_back(member);
  }

  document::node node{};
  node.type = kind::object;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  return push(node);
}

inline std::uint32_t builder::bind_source(std::string_view source) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.text_.size(), source.size());
#endif
  const auto base = static_cast<std::uint32_t>(doc_.text_.size());
  detail::append_arena_text(doc_.text_, source);
  return base;
}

[[gnu::always_inline]] inline std::uint32_t builder::make_string_range(std::uint32_t offset,
                                                std::uint32_t length) {
  document::node node{};
  node.type = kind::string;
  node.data.range.offset = offset;
  node.data.range.length = length;
  return push(node);
}

inline std::uint32_t builder::append_text(std::string_view text) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.text_.size(), text.size());
#endif
  const auto offset = static_cast<std::uint32_t>(doc_.text_.size());
  detail::append_arena_text(doc_.text_, text);
  return offset;
}

inline std::string_view builder::text_view(std::uint32_t offset,
                                           std::uint32_t length) const noexcept {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  reflect::sanitize::runtime::check_text_range_witness(
      doc_.text_.size(), offset, length,
      reflect::sanitize::runtime::site_engine_builder_text_view);
#endif
  if (length == 0 || offset > doc_.text_.size() ||
      length > doc_.text_.size() - offset) {
    return {};
  }
  return std::string_view{doc_.text_.data() + offset, length};
}

[[gnu::always_inline]] inline std::size_t builder::element_mark() const noexcept {
  return doc_.elements_.size();
}

[[gnu::always_inline]] inline void builder::push_element(std::uint32_t index) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.elements_.size(), 1);
#endif
  doc_.elements_.push_back(index);
}

[[gnu::always_inline]] inline std::uint32_t builder::element_at(std::size_t index) const noexcept {
  return index < doc_.elements_.size() ? doc_.elements_[index] : 0;
}

[[gnu::always_inline]] inline std::uint32_t builder::make_array_since(std::size_t mark) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_mark(mark, doc_.elements_.size(), true);
#endif
  const auto offset = static_cast<std::uint32_t>(mark);
  const std::size_t count =
      mark <= doc_.elements_.size() ? doc_.elements_.size() - mark : 0;
  document::node node{};
  node.type = kind::array;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  return push(node);
}

[[gnu::always_inline]] inline std::size_t builder::member_mark() const noexcept {
  return doc_.members_.size();
}

inline void builder::push_member(std::string_view key, std::uint32_t value) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.text_.size(), key.size());
  sanitize_size(doc_.members_.size(), 1);
#endif
  const auto key_offset = static_cast<std::uint32_t>(doc_.text_.size());
  detail::append_arena_text(doc_.text_, key);
  document::member entry;
  entry.key_offset = key_offset;
  entry.key_length = static_cast<std::uint32_t>(key.size());
  entry.value_index = value;
  doc_.members_.push_back(entry);
}

[[gnu::always_inline]] inline void builder::push_member_range(std::uint32_t key_offset,
                                       std::uint32_t key_length,
                                       std::uint32_t value) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.members_.size(), 1);
#endif
  document::member entry;
  entry.key_offset = key_offset;
  entry.key_length = key_length;
  entry.value_index = value;
  doc_.members_.push_back(entry);
}

[[gnu::always_inline]] inline std::uint32_t builder::make_object_since(std::size_t mark) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_mark(mark, doc_.members_.size(), false);
#endif
  const auto offset = static_cast<std::uint32_t>(mark);
  const std::size_t count =
      mark <= doc_.members_.size() ? doc_.members_.size() - mark : 0;
  document::node node{};
  node.type = kind::object;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  return push(node);
}

[[gnu::always_inline]] inline std::size_t builder::member_count() const noexcept {
  return doc_.members_.size();
}

inline std::uint32_t builder::make_object_from_ranges(
    const range_entry* entries, std::size_t count) {
  if (entries == nullptr) {
    count = 0;
  }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.members_.size(), count);
#endif
  const auto offset = static_cast<std::uint32_t>(doc_.members_.size());
  detail::reserve_for_append(doc_.members_, count);
  for (std::size_t i = 0; i < count; ++i) {
    document::member entry;
    entry.key_offset = entries[i].key_offset;
    entry.key_length = entries[i].key_length;
    entry.value_index = entries[i].value_index;
    doc_.members_.push_back(entry);
  }
  document::node node{};
  node.type = kind::object;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  return push(node);
}

inline std::string_view builder::member_key(std::size_t index) const noexcept {
  if (index >= doc_.members_.size()) {
    return {};
  }
  const document::member& entry = doc_.members_[index];
  if (entry.key_length == 0 || entry.key_offset > doc_.text_.size() ||
      entry.key_length > doc_.text_.size() - entry.key_offset) {
    return {};
  }
  return std::string_view{doc_.text_.data() + entry.key_offset,
                          entry.key_length};
}

inline bool builder::member_key_equals(std::size_t index, const char* bytes,
                                       std::size_t length) const noexcept {
  if (index >= doc_.members_.size()) {
    return false;
  }
  const document::member& entry = doc_.members_[index];
  if (entry.key_length != length) {
    return false;
  }
  if (length == 0) {
    return true;
  }
  if (bytes == nullptr || entry.key_offset > doc_.text_.size() ||
      length > doc_.text_.size() - entry.key_offset) {
    return false;
  }
  return std::memcmp(doc_.text_.data() + entry.key_offset, bytes, length) == 0;
}

[[gnu::always_inline]] inline std::size_t builder::find_member_duplicate(
    std::size_t begin, std::size_t end, std::uint32_t key_offset,
    std::uint32_t key_length) const noexcept {
  if (begin >= end || end > doc_.members_.size()) {
    return end;
  }
  const std::size_t text_size = doc_.text_.size();
  if (key_offset > text_size || key_length > text_size - key_offset) {
    return end;
  }
  const char* const bytes = doc_.text_.data();
  const char* const key = bytes + key_offset;
  const document::member* const entries = doc_.members_.data();
  for (std::size_t index = begin; index < end; ++index) {
    const document::member& entry = entries[index];
    if (entry.key_length != key_length) {
      continue;
    }
    if (key_length == 0) {
      return index;
    }
    if (entry.key_offset > text_size ||
        entry.key_length > text_size - entry.key_offset) {
      continue;
    }
    if (std::memcmp(bytes + entry.key_offset, key, key_length) == 0) {
      return index;
    }
  }
  return end;
}

[[gnu::always_inline]] inline bool builder::text_range_equals(
    std::uint32_t left_offset, std::uint32_t left_length,
    std::uint32_t right_offset, std::uint32_t right_length) const noexcept {
  if (left_length != right_length) {
    return false;
  }
  if (left_length == 0) {
    return true;
  }
  const std::size_t text_size = doc_.text_.size();
  if (left_offset > text_size || left_length > text_size - left_offset ||
      right_offset > text_size || right_length > text_size - right_offset) {
    return false;
  }
  return std::memcmp(doc_.text_.data() + left_offset,
                     doc_.text_.data() + right_offset, left_length) == 0;
}

[[gnu::always_inline]] inline std::uint32_t builder::member_key_offset(std::size_t index) const noexcept {
  return index < doc_.members_.size() ? doc_.members_[index].key_offset : 0;
}

inline std::uint32_t builder::member_key_length(std::size_t index) const noexcept {
  return index < doc_.members_.size() ? doc_.members_[index].key_length : 0;
}

inline std::uint32_t builder::member_value_index(std::size_t index) const noexcept {
  return index < doc_.members_.size() ? doc_.members_[index].value_index : 0;
}

inline void builder::set_member_value_index(std::size_t index,
                                            std::uint32_t value) noexcept {
  if (index < doc_.members_.size()) {
    doc_.members_[index].value_index = value;
  }
}

inline document builder::finish(std::uint32_t root_index) {
  if (doc_.nodes_.empty()) {
    doc_.nodes_.push_back(document::node{});
  }
  doc_.root_ = root_index < doc_.nodes_.size() ? root_index : 0;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  doc_.sanitize_dom(reflect::sanitize::runtime::site_engine_builder_finish);
#endif
  return std::move(doc_);
}

#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
inline void builder::sanitize_mark(std::size_t mark, std::size_t current_size,
                                   bool array) noexcept {
  std::size_t& floor =
      array ? witness_elements_floor_ : witness_members_floor_;
  const std::uint32_t site_id =
      array ? reflect::sanitize::runtime::site_engine_builder_make_array_since
            : reflect::sanitize::runtime::
                  site_engine_builder_make_object_since;
  reflect::sanitize::runtime::check_builder_mark_history_witness(
      mark, current_size, floor, site_id);
  if (mark <= current_size && mark >= floor) {
    floor = current_size;
  }
}
#endif

}  // namespace reflect::engine
