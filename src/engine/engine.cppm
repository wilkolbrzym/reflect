module;

#if defined(__GNUC__) || defined(__clang__)
#define REFLECT_NOINLINE [[gnu::noinline]]
#define REFLECT_ALWAYS_INLINE [[gnu::always_inline]] inline
#define REFLECT_COLD [[gnu::cold]]
#define REFLECT_UNLIKELY(condition) \
  __builtin_expect(static_cast<bool>(condition), 0)
#elif defined(_MSC_VER)
#define REFLECT_NOINLINE __declspec(noinline)
#define REFLECT_ALWAYS_INLINE __forceinline
#define REFLECT_COLD
#define REFLECT_UNLIKELY(condition) (condition)
#else
#define REFLECT_NOINLINE
#define REFLECT_ALWAYS_INLINE inline
#define REFLECT_COLD
#define REFLECT_UNLIKELY(condition) (condition)
#endif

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
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 16
// GCC 16 in C++26 mode zero-initializes automatic storage by default
// (P2795R5). Builder node values assign every field that is read before the
// node is stored, so opt out of the eager zero-fill on the release compiler.
#define REFLECT_ENGINE_INDETERMINATE [[indeterminate]]
#else
#define REFLECT_ENGINE_INDETERMINATE
#endif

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

// True for codes produced while scanning, parsing, or validating malformed
// input: syntax, unexpected_eof, invalid_literal, invalid_string,
// invalid_escape, invalid_utf8, invalid_number, number_out_of_range,
// max_depth, trailing_data, and duplicate_key. Access, conversion, patch,
// conflict, custom, and unknown numeric values return false.
inline constexpr bool is_syntax_error(error_code code) noexcept {
  switch (code) {
    case error_code::syntax:
    case error_code::unexpected_eof:
    case error_code::invalid_literal:
    case error_code::invalid_string:
    case error_code::invalid_escape:
    case error_code::invalid_utf8:
    case error_code::invalid_number:
    case error_code::number_out_of_range:
    case error_code::max_depth:
    case error_code::trailing_data:
    case error_code::duplicate_key:
      return true;
    default:
      return false;
  }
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

  // True when line/column were located. line == 0 is the unlocated sentinel;
  // offset == 0 may be a real location at byte 0, so callers must not use
  // offset alone to distinguish located and unlocated diagnostics.
  bool has_location() const noexcept { return line != 0; }
};

// Next 1-based line number for error locations. Saturates at the maximum
// value representable by error::line so a located error never wraps to 0
// (the not-located sentinel) or back to line 1.
inline constexpr std::uint32_t next_error_line(std::uint32_t line) noexcept {
  constexpr std::uint32_t maximum =
      std::numeric_limits<std::uint32_t>::max();
  return line >= maximum ? maximum : static_cast<std::uint32_t>(line + 1U);
}

namespace detail {

inline void advance_error_location(std::string_view input, std::size_t begin,
                                   std::size_t end, std::uint32_t& line,
                                   std::size_t& line_start) noexcept {
  for (std::size_t i = begin; i < end; ++i) {
    if (input[i] == '\n') {
      line = next_error_line(line);
      line_start = i + 1U;
    }
  }
}

inline void store_error_location(error& value, std::size_t limit,
                                 std::uint32_t line,
                                 std::size_t line_start) noexcept {
  constexpr std::size_t column_limit =
      static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max());
  const std::size_t column = limit - line_start + 1U;
  value.line = line;
  value.column = static_cast<std::uint32_t>(
      column > column_limit ? column_limit : column);
}

}  // namespace detail

// Fill line/column (1-based) from the byte offset when not already set.
// Offsets past the end clamp to input.size(); line saturates at uint32_t
// maximum and columns count bytes from the line start, clamped the same way.
inline void locate_error(std::string_view input, error& value) noexcept {
  if (value.line != 0) {
    return;
  }
  const std::size_t limit =
      value.offset > input.size() ? input.size() : value.offset;
  std::uint32_t current_line = 1;
  std::size_t line_start = 0;
  detail::advance_error_location(input, 0, limit, current_line, line_start);
  detail::store_error_location(value, limit, current_line, line_start);
}

// Incremental locator state for repeated diagnostics over one input view.
// locate_error(input, error, cache) produces exactly the same offsets, lines,
// and columns as locate_error(input, error). Repeated or increasing offsets
// scan each byte once; earlier offsets rescan from byte 0 without moving the
// cached cursor backwards. The backing buffer must remain unchanged while the
// cache is active: call reset() after mutating or rebinding it in place, even
// when the data pointer and size are unchanged. Passing a different input
// view resets the cache automatically.
struct error_location_cache {
  const char* data = nullptr;
  std::size_t size = 0;
  std::size_t scanned = 0;
  std::size_t line_start = 0;
  std::uint32_t line = 1;
  bool active = false;

  // Clear the cursor after changing the input buffer contents in place.
  void reset() noexcept {
    data = nullptr;
    size = 0;
    scanned = 0;
    line_start = 0;
    line = 1;
    active = false;
  }
};

inline void locate_error(std::string_view input, error& value,
                         error_location_cache& cache) noexcept {
  if (value.line != 0) {
    return;
  }
  const std::size_t limit =
      value.offset > input.size() ? input.size() : value.offset;
  std::uint32_t current_line = 1;
  std::size_t line_start = 0;
  const bool same_input =
      cache.active && cache.data == input.data() && cache.size == input.size();
  if (same_input && limit >= cache.scanned) {
    current_line = cache.line;
    line_start = cache.line_start;
    detail::advance_error_location(input, cache.scanned, limit, current_line,
                                   line_start);
    cache.scanned = limit;
    cache.line = current_line;
    cache.line_start = line_start;
  } else {
    detail::advance_error_location(input, 0, limit, current_line, line_start);
    if (!same_input) {
      cache.data = input.data();
      cache.size = input.size();
      cache.scanned = limit;
      cache.line = current_line;
      cache.line_start = line_start;
      cache.active = true;
    }
  }
  detail::store_error_location(value, limit, current_line, line_start);
}

// Render a compact diagnostic header without a source snippet:
// `line L, column C (byte B): message` when located, otherwise
// `byte B: message`, followed by ` at <path>` when path is nonempty.
inline std::string format_error(const error& value) {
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
  return out;
}

// Render a compact diagnostic with line/column, byte offset, optional path,
// and a caret line. Format-neutral: the engine only locates the reported byte.
inline std::string format_error(std::string_view input, const error& value) {
  std::string out = format_error(value);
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

inline constexpr std::size_t max_document_storage =
    std::numeric_limits<std::uint32_t>::max();
inline constexpr const char* builder_node_limit_message =
    "document nodes exceed 32-bit storage limit";
inline constexpr const char* builder_text_limit_message =
    "document text exceeds 32-bit storage limit";
inline constexpr const char* builder_element_limit_message =
    "document elements exceed 32-bit storage limit";
inline constexpr const char* builder_member_limit_message =
    "document members exceed 32-bit storage limit";

REFLECT_NOINLINE REFLECT_COLD inline void throw_builder_limit(
    const char* message) {
  throw std::length_error(message);
}

inline void check_builder_storage(std::size_t current, std::size_t add,
                                  const char* message) {
  if (REFLECT_UNLIKELY(add > max_document_storage ||
                        current > max_document_storage - add)) {
    throw_builder_limit(message);
  }
}

// Hot append paths only need to reject growth past the uint32_t storage
// ceiling; keep the cold throw out of line so parser and patch inner loops
// stay compact.
REFLECT_ALWAYS_INLINE void check_builder_growth(
    std::size_t current, const char* message) {
  if (REFLECT_UNLIKELY(current >= max_document_storage)) {
    throw_builder_limit(message);
  }
}

// Free lists for document storage. Repeated parses of similar documents reuse
// the same blocks instead of returning pages to the system on every document
// destruction, which avoids repeated page faults.
//
// Small requests use power-of-two size classes. Requests above the largest
// class are kept in an exact-size cache of the most recent large allocations:
// each large document owns at most one node, element, member, and text buffer,
// so a repeated parse of the same document reuses its buffers without
// reallocating or page-faulting them again. Small classes up to
// pool_thread_cache_classes are cached per thread first so repeated parses
// and buffer teardown avoid the shared spinlock; thread exit flushes those
// blocks back to the process-wide pool. A large request with no exact
// cached block releases stale cached blocks before allocating fresh storage, so
// cached memory stays bounded by one large document and the cache budget.
inline constexpr std::size_t pool_min_bytes = 16;
inline constexpr std::size_t pool_class_count = 19;
inline constexpr std::size_t pool_blocks_per_class = 2;
inline constexpr std::size_t pool_max_class_bytes =
    pool_min_bytes << (pool_class_count - 1);
inline constexpr std::size_t pool_large_slots = 8;
inline constexpr std::size_t pool_large_budget_bytes = std::size_t{2} << 30;
// Small-block free lists up to this many classes are cached per thread before
// falling back to the process-wide pool. Two blocks per class bound the
// per-thread cache to about 16 KiB while covering every buffer of a small
// document, so repeated parses and buffer teardown avoid the shared spinlock.
inline constexpr std::size_t pool_thread_cache_classes = 9;
static_assert(pool_thread_cache_classes <= pool_class_count,
              "thread cache classes must stay within the size-class table");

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

struct pool_cache {
  void* heads[pool_thread_cache_classes] = {};
  std::uint8_t counts[pool_thread_cache_classes] = {};
};

struct thread_pool_slot {
  pool_cache* cache;
  bool dead;
};

inline thread_pool_slot& thread_pool_cache_slot() noexcept {
  static thread_local thread_pool_slot slot{nullptr, false};
  return slot;
}

// Moves cached blocks back to the process-wide pool (or releases the excess)
// when a thread exits.
inline void release_pool_cache(pool_cache* cache) noexcept {
  pool_state* const state = document_pool();
  void* overflow[pool_thread_cache_classes * pool_blocks_per_class];
  std::size_t overflow_count = 0;
  if (state != nullptr) {
    lock_pool(state);
  }
  for (std::size_t index = 0; index < pool_thread_cache_classes; ++index) {
    void* block = cache->heads[index];
    cache->heads[index] = nullptr;
    cache->counts[index] = 0;
    while (block != nullptr) {
      void* const next = *static_cast<void**>(block);
      if (state != nullptr && state->counts[index] < pool_blocks_per_class) {
        *static_cast<void**>(block) = state->heads[index];
        state->heads[index] = block;
        ++state->counts[index];
      } else {
        overflow[overflow_count++] = block;
      }
      block = next;
    }
  }
  if (state != nullptr) {
    unlock_pool(state);
  }
  for (std::size_t index = 0; index < overflow_count; ++index) {
    std::free(overflow[index]);
  }
}

struct pool_cache_guard {
  pool_cache_guard() noexcept = default;
  ~pool_cache_guard() noexcept {
    thread_pool_slot& slot = thread_pool_cache_slot();
    pool_cache* const cache = slot.cache;
    slot.cache = nullptr;
    slot.dead = true;
    if (cache != nullptr) {
      release_pool_cache(cache);
      delete cache;
    }
  }
};

inline void register_pool_cache_guard() noexcept {
  thread_local pool_cache_guard guard;
  static_cast<void>(guard);
}

inline pool_cache* thread_pool_cache() noexcept {
  thread_pool_slot& slot = thread_pool_cache_slot();
  if (slot.cache != nullptr) {
    return slot.cache;
  }
  if (slot.dead) {
    return nullptr;
  }
  pool_cache* const cache = new (std::nothrow) pool_cache();
  if (cache == nullptr) {
    return nullptr;
  }
  slot.cache = cache;
  register_pool_cache_guard();
  return cache;
}

// Returns the power-of-two size class index, or pool_class_count when the
// request is larger than the largest pooled class.
inline std::size_t pool_size_class(std::size_t bytes) noexcept {
  if (bytes <= pool_min_bytes) {
    return 0;
  }
  const std::size_t bits =
      static_cast<std::size_t>(std::bit_width(bytes - 1U));
  if (bits > 4U + (pool_class_count - 1U)) {
    return pool_class_count;
  }
  return bits - 4U;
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

// True when a non-empty view overlaps the builder text arena. Appending or
// borrowing such a view directly could read a moved or overwritten buffer
// once the arena grows, so aliased bytes are staged before the arena is
// mutated or copied into it.
inline bool aliases_text(std::string_view value, const char* begin,
                         const char* end) noexcept {
  if (value.empty() || begin == end || value.data() == nullptr) {
    return false;
  }
  const std::less<const char*> before;
  const char* const value_end = value.data() + value.size();
  return before(value.data(), end) && before(begin, value_end);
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
      if (size_class < pool_thread_cache_classes) {
        if (pool_cache* const cache = thread_pool_cache();
            cache != nullptr) {
          if (void* const block = cache->heads[size_class]) {
            cache->heads[size_class] = *static_cast<void**>(block);
            --cache->counts[size_class];
            return static_cast<T*>(block);
          }
        }
      }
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
    if (bytes <= pool_max_class_bytes && state != nullptr) {
      const std::size_t size_class = pool_size_class(bytes);
      if (size_class < pool_thread_cache_classes) {
        if (pool_cache* const cache = thread_pool_cache();
            cache != nullptr &&
            cache->counts[size_class] < pool_blocks_per_class) {
          *reinterpret_cast<void**>(pointer) =
              cache->heads[size_class];
          cache->heads[size_class] = pointer;
          ++cache->counts[size_class];
          return;
        }
      }
      lock_pool(state);
      if (state->counts[size_class] < pool_blocks_per_class) {
        *reinterpret_cast<void**>(pointer) = state->heads[size_class];
        state->heads[size_class] = pointer;
        ++state->counts[size_class];
        unlock_pool(state);
        return;
      }
      unlock_pool(state);
      std::free(pointer);
      return;
    }
    auto* const header = reinterpret_cast<large_pool_header*>(
        static_cast<char*>(static_cast<void*>(pointer)) -
        large_pool_header_bytes);
    if (state != nullptr &&
        pool_put_large(state, static_cast<void*>(pointer), header->capacity)) {
      return;
    }
    std::free(header);
  }

  template <class U>
  bool operator==(const pooled_allocator<U>&) const noexcept {
    return true;
  }
};

inline constexpr double decimal_scale_table[23] = {
    1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
    1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};

inline bool decimal_digit(char value) noexcept {
  return value >= '0' && value <= '9';
}

inline std::uint64_t decimal_load_u64_le(const char* data) noexcept {
  std::uint64_t value = 0;
  std::memcpy(&value, data, sizeof(value));
  if constexpr (std::endian::native == std::endian::big) {
    value = std::byteswap(value);
  }
  return value;
}

inline bool decimal_all_digits8(std::uint64_t word,
                                std::uint64_t& value) noexcept {
  const std::uint64_t x = word ^ 0x3030303030303030ULL;
  if (((x | (x + 0x7676767676767676ULL)) & 0x8080808080808080ULL) != 0) {
    return false;
  }
  const std::uint64_t pairs =
      (x * 10U + (x >> 8)) & 0x00FF00FF00FF00FFULL;
  const std::uint64_t quads =
      (pairs * 100U + (pairs >> 16)) & 0x0000FFFF0000FFFFULL;
  value = static_cast<std::uint32_t>(quads * 10000U + (quads >> 32));
  return true;
}

// Normalized 128-bit approximations of 5^q for q in [-342, 308]. The pair of
// words at index 2 * (q + 342) is the high and low half of the approximation.
inline constexpr std::uint64_t eisel_lemire_powers_of_five[] = {
    0xeef453d6923bd65aULL, 0x113faa2906a13b3fULL, 0x9558b4661b6565f8ULL, 0x4ac7ca59a424c507ULL,
    0xbaaee17fa23ebf76ULL, 0x5d79bcf00d2df649ULL, 0xe95a99df8ace6f53ULL, 0xf4d82c2c107973dcULL,
    0x91d8a02bb6c10594ULL, 0x79071b9b8a4be869ULL, 0xb64ec836a47146f9ULL, 0x9748e2826cdee284ULL,
    0xe3e27a444d8d98b7ULL, 0xfd1b1b2308169b25ULL, 0x8e6d8c6ab0787f72ULL, 0xfe30f0f5e50e20f7ULL,
    0xb208ef855c969f4fULL, 0xbdbd2d335e51a935ULL, 0xde8b2b66b3bc4723ULL, 0xad2c788035e61382ULL,
    0x8b16fb203055ac76ULL, 0x4c3bcb5021afcc31ULL, 0xaddcb9e83c6b1793ULL, 0xdf4abe242a1bbf3dULL,
    0xd953e8624b85dd78ULL, 0xd71d6dad34a2af0dULL, 0x87d4713d6f33aa6bULL, 0x8672648c40e5ad68ULL,
    0xa9c98d8ccb009506ULL, 0x680efdaf511f18c2ULL, 0xd43bf0effdc0ba48ULL, 0x0212bd1b2566def2ULL,
    0x84a57695fe98746dULL, 0x014bb630f7604b57ULL, 0xa5ced43b7e3e9188ULL, 0x419ea3bd35385e2dULL,
    0xcf42894a5dce35eaULL, 0x52064cac828675b9ULL, 0x818995ce7aa0e1b2ULL, 0x7343efebd1940993ULL,
    0xa1ebfb4219491a1fULL, 0x1014ebe6c5f90bf8ULL, 0xca66fa129f9b60a6ULL, 0xd41a26e077774ef6ULL,
    0xfd00b897478238d0ULL, 0x8920b098955522b4ULL, 0x9e20735e8cb16382ULL, 0x55b46e5f5d5535b0ULL,
    0xc5a890362fddbc62ULL, 0xeb2189f734aa831dULL, 0xf712b443bbd52b7bULL, 0xa5e9ec7501d523e4ULL,
    0x9a6bb0aa55653b2dULL, 0x47b233c92125366eULL, 0xc1069cd4eabe89f8ULL, 0x999ec0bb696e840aULL,
    0xf148440a256e2c76ULL, 0xc00670ea43ca250dULL, 0x96cd2a865764dbcaULL, 0x380406926a5e5728ULL,
    0xbc807527ed3e12bcULL, 0xc605083704f5ecf2ULL, 0xeba09271e88d976bULL, 0xf7864a44c633682eULL,
    0x93445b8731587ea3ULL, 0x7ab3ee6afbe0211dULL, 0xb8157268fdae9e4cULL, 0x5960ea05bad82964ULL,
    0xe61acf033d1a45dfULL, 0x6fb92487298e33bdULL, 0x8fd0c16206306babULL, 0xa5d3b6d479f8e056ULL,
    0xb3c4f1ba87bc8696ULL, 0x8f48a4899877186cULL, 0xe0b62e2929aba83cULL, 0x331acdabfe94de87ULL,
    0x8c71dcd9ba0b4925ULL, 0x9ff0c08b7f1d0b14ULL, 0xaf8e5410288e1b6fULL, 0x07ecf0ae5ee44dd9ULL,
    0xdb71e91432b1a24aULL, 0xc9e82cd9f69d6150ULL, 0x892731ac9faf056eULL, 0xbe311c083a225cd2ULL,
    0xab70fe17c79ac6caULL, 0x6dbd630a48aaf406ULL, 0xd64d3d9db981787dULL, 0x092cbbccdad5b108ULL,
    0x85f0468293f0eb4eULL, 0x25bbf56008c58ea5ULL, 0xa76c582338ed2621ULL, 0xaf2af2b80af6f24eULL,
    0xd1476e2c07286faaULL, 0x1af5af660db4aee1ULL, 0x82cca4db847945caULL, 0x50d98d9fc890ed4dULL,
    0xa37fce126597973cULL, 0xe50ff107bab528a0ULL, 0xcc5fc196fefd7d0cULL, 0x1e53ed49a96272c8ULL,
    0xff77b1fcbebcdc4fULL, 0x25e8e89c13bb0f7aULL, 0x9faacf3df73609b1ULL, 0x77b191618c54e9acULL,
    0xc795830d75038c1dULL, 0xd59df5b9ef6a2417ULL, 0xf97ae3d0d2446f25ULL, 0x4b0573286b44ad1dULL,
    0x9becce62836ac577ULL, 0x4ee367f9430aec32ULL, 0xc2e801fb244576d5ULL, 0x229c41f793cda73fULL,
    0xf3a20279ed56d48aULL, 0x6b43527578c1110fULL, 0x9845418c345644d6ULL, 0x830a13896b78aaa9ULL,
    0xbe5691ef416bd60cULL, 0x23cc986bc656d553ULL, 0xedec366b11c6cb8fULL, 0x2cbfbe86b7ec8aa8ULL,
    0x94b3a202eb1c3f39ULL, 0x7bf7d71432f3d6a9ULL, 0xb9e08a83a5e34f07ULL, 0xdaf5ccd93fb0cc53ULL,
    0xe858ad248f5c22c9ULL, 0xd1b3400f8f9cff68ULL, 0x91376c36d99995beULL, 0x23100809b9c21fa1ULL,
    0xb58547448ffffb2dULL, 0xabd40a0c2832a78aULL, 0xe2e69915b3fff9f9ULL, 0x16c90c8f323f516cULL,
    0x8dd01fad907ffc3bULL, 0xae3da7d97f6792e3ULL, 0xb1442798f49ffb4aULL, 0x99cd11cfdf41779cULL,
    0xdd95317f31c7fa1dULL, 0x40405643d711d583ULL, 0x8a7d3eef7f1cfc52ULL, 0x482835ea666b2572ULL,
    0xad1c8eab5ee43b66ULL, 0xda3243650005eecfULL, 0xd863b256369d4a40ULL, 0x90bed43e40076a82ULL,
    0x873e4f75e2224e68ULL, 0x5a7744a6e804a291ULL, 0xa90de3535aaae202ULL, 0x711515d0a205cb36ULL,
    0xd3515c2831559a83ULL, 0x0d5a5b44ca873e03ULL, 0x8412d9991ed58091ULL, 0xe858790afe9486c2ULL,
    0xa5178fff668ae0b6ULL, 0x626e974dbe39a872ULL, 0xce5d73ff402d98e3ULL, 0xfb0a3d212dc8128fULL,
    0x80fa687f881c7f8eULL, 0x7ce66634bc9d0b99ULL, 0xa139029f6a239f72ULL, 0x1c1fffc1ebc44e80ULL,
    0xc987434744ac874eULL, 0xa327ffb266b56220ULL, 0xfbe9141915d7a922ULL, 0x4bf1ff9f0062baa8ULL,
    0x9d71ac8fada6c9b5ULL, 0x6f773fc3603db4a9ULL, 0xc4ce17b399107c22ULL, 0xcb550fb4384d21d3ULL,
    0xf6019da07f549b2bULL, 0x7e2a53a146606a48ULL, 0x99c102844f94e0fbULL, 0x2eda7444cbfc426dULL,
    0xc0314325637a1939ULL, 0xfa911155fefb5308ULL, 0xf03d93eebc589f88ULL, 0x793555ab7eba27caULL,
    0x96267c7535b763b5ULL, 0x4bc1558b2f3458deULL, 0xbbb01b9283253ca2ULL, 0x9eb1aaedfb016f16ULL,
    0xea9c227723ee8bcbULL, 0x465e15a979c1cadcULL, 0x92a1958a7675175fULL, 0x0bfacd89ec191ec9ULL,
    0xb749faed14125d36ULL, 0xcef980ec671f667bULL, 0xe51c79a85916f484ULL, 0x82b7e12780e7401aULL,
    0x8f31cc0937ae58d2ULL, 0xd1b2ecb8b0908810ULL, 0xb2fe3f0b8599ef07ULL, 0x861fa7e6dcb4aa15ULL,
    0xdfbdcece67006ac9ULL, 0x67a791e093e1d49aULL, 0x8bd6a141006042bdULL, 0xe0c8bb2c5c6d24e0ULL,
    0xaecc49914078536dULL, 0x58fae9f773886e18ULL, 0xda7f5bf590966848ULL, 0xaf39a475506a899eULL,
    0x888f99797a5e012dULL, 0x6d8406c952429603ULL, 0xaab37fd7d8f58178ULL, 0xc8e5087ba6d33b83ULL,
    0xd5605fcdcf32e1d6ULL, 0xfb1e4a9a90880a64ULL, 0x855c3be0a17fcd26ULL, 0x5cf2eea09a55067fULL,
    0xa6b34ad8c9dfc06fULL, 0xf42faa48c0ea481eULL, 0xd0601d8efc57b08bULL, 0xf13b94daf124da26ULL,
    0x823c12795db6ce57ULL, 0x76c53d08d6b70858ULL, 0xa2cb1717b52481edULL, 0x54768c4b0c64ca6eULL,
    0xcb7ddcdda26da268ULL, 0xa9942f5dcf7dfd09ULL, 0xfe5d54150b090b02ULL, 0xd3f93b35435d7c4cULL,
    0x9efa548d26e5a6e1ULL, 0xc47bc5014a1a6dafULL, 0xc6b8e9b0709f109aULL, 0x359ab6419ca1091bULL,
    0xf867241c8cc6d4c0ULL, 0xc30163d203c94b62ULL, 0x9b407691d7fc44f8ULL, 0x79e0de63425dcf1dULL,
    0xc21094364dfb5636ULL, 0x985915fc12f542e4ULL, 0xf294b943e17a2bc4ULL, 0x3e6f5b7b17b2939dULL,
    0x979cf3ca6cec5b5aULL, 0xa705992ceecf9c42ULL, 0xbd8430bd08277231ULL, 0x50c6ff782a838353ULL,
    0xece53cec4a314ebdULL, 0xa4f8bf5635246428ULL, 0x940f4613ae5ed136ULL, 0x871b7795e136be99ULL,
    0xb913179899f68584ULL, 0x28e2557b59846e3fULL, 0xe757dd7ec07426e5ULL, 0x331aeada2fe589cfULL,
    0x9096ea6f3848984fULL, 0x3ff0d2c85def7621ULL, 0xb4bca50b065abe63ULL, 0x0fed077a756b53a9ULL,
    0xe1ebce4dc7f16dfbULL, 0xd3e8495912c62894ULL, 0x8d3360f09cf6e4bdULL, 0x64712dd7abbbd95cULL,
    0xb080392cc4349decULL, 0xbd8d794d96aacfb3ULL, 0xdca04777f541c567ULL, 0xecf0d7a0fc5583a0ULL,
    0x89e42caaf9491b60ULL, 0xf41686c49db57244ULL, 0xac5d37d5b79b6239ULL, 0x311c2875c522ced5ULL,
    0xd77485cb25823ac7ULL, 0x7d633293366b828bULL, 0x86a8d39ef77164bcULL, 0xae5dff9c02033197ULL,
    0xa8530886b54dbdebULL, 0xd9f57f830283fdfcULL, 0xd267caa862a12d66ULL, 0xd072df63c324fd7bULL,
    0x8380dea93da4bc60ULL, 0x4247cb9e59f71e6dULL, 0xa46116538d0deb78ULL, 0x52d9be85f074e608ULL,
    0xcd795be870516656ULL, 0x67902e276c921f8bULL, 0x806bd9714632dff6ULL, 0x00ba1cd8a3db53b6ULL,
    0xa086cfcd97bf97f3ULL, 0x80e8a40eccd228a4ULL, 0xc8a883c0fdaf7df0ULL, 0x6122cd128006b2cdULL,
    0xfad2a4b13d1b5d6cULL, 0x796b805720085f81ULL, 0x9cc3a6eec6311a63ULL, 0xcbe3303674053bb0ULL,
    0xc3f490aa77bd60fcULL, 0xbedbfc4411068a9cULL, 0xf4f1b4d515acb93bULL, 0xee92fb5515482d44ULL,
    0x991711052d8bf3c5ULL, 0x751bdd152d4d1c4aULL, 0xbf5cd54678eef0b6ULL, 0xd262d45a78a0635dULL,
    0xef340a98172aace4ULL, 0x86fb897116c87c34ULL, 0x9580869f0e7aac0eULL, 0xd45d35e6ae3d4da0ULL,
    0xbae0a846d2195712ULL, 0x8974836059cca109ULL, 0xe998d258869facd7ULL, 0x2bd1a438703fc94bULL,
    0x91ff83775423cc06ULL, 0x7b6306a34627ddcfULL, 0xb67f6455292cbf08ULL, 0x1a3bc84c17b1d542ULL,
    0xe41f3d6a7377eecaULL, 0x20caba5f1d9e4a93ULL, 0x8e938662882af53eULL, 0x547eb47b7282ee9cULL,
    0xb23867fb2a35b28dULL, 0xe99e619a4f23aa43ULL, 0xdec681f9f4c31f31ULL, 0x6405fa00e2ec94d4ULL,
    0x8b3c113c38f9f37eULL, 0xde83bc408dd3dd04ULL, 0xae0b158b4738705eULL, 0x9624ab50b148d445ULL,
    0xd98ddaee19068c76ULL, 0x3badd624dd9b0957ULL, 0x87f8a8d4cfa417c9ULL, 0xe54ca5d70a80e5d6ULL,
    0xa9f6d30a038d1dbcULL, 0x5e9fcf4ccd211f4cULL, 0xd47487cc8470652bULL, 0x7647c3200069671fULL,
    0x84c8d4dfd2c63f3bULL, 0x29ecd9f40041e073ULL, 0xa5fb0a17c777cf09ULL, 0xf468107100525890ULL,
    0xcf79cc9db955c2ccULL, 0x7182148d4066eeb4ULL, 0x81ac1fe293d599bfULL, 0xc6f14cd848405530ULL,
    0xa21727db38cb002fULL, 0xb8ada00e5a506a7cULL, 0xca9cf1d206fdc03bULL, 0xa6d90811f0e4851cULL,
    0xfd442e4688bd304aULL, 0x908f4a166d1da663ULL, 0x9e4a9cec15763e2eULL, 0x9a598e4e043287feULL,
    0xc5dd44271ad3cdbaULL, 0x40eff1e1853f29fdULL, 0xf7549530e188c128ULL, 0xd12bee59e68ef47cULL,
    0x9a94dd3e8cf578b9ULL, 0x82bb74f8301958ceULL, 0xc13a148e3032d6e7ULL, 0xe36a52363c1faf01ULL,
    0xf18899b1bc3f8ca1ULL, 0xdc44e6c3cb279ac1ULL, 0x96f5600f15a7b7e5ULL, 0x29ab103a5ef8c0b9ULL,
    0xbcb2b812db11a5deULL, 0x7415d448f6b6f0e7ULL, 0xebdf661791d60f56ULL, 0x111b495b3464ad21ULL,
    0x936b9fcebb25c995ULL, 0xcab10dd900beec34ULL, 0xb84687c269ef3bfbULL, 0x3d5d514f40eea742ULL,
    0xe65829b3046b0afaULL, 0x0cb4a5a3112a5112ULL, 0x8ff71a0fe2c2e6dcULL, 0x47f0e785eaba72abULL,
    0xb3f4e093db73a093ULL, 0x59ed216765690f56ULL, 0xe0f218b8d25088b8ULL, 0x306869c13ec3532cULL,
    0x8c974f7383725573ULL, 0x1e414218c73a13fbULL, 0xafbd2350644eeacfULL, 0xe5d1929ef90898faULL,
    0xdbac6c247d62a583ULL, 0xdf45f746b74abf39ULL, 0x894bc396ce5da772ULL, 0x6b8bba8c328eb783ULL,
    0xab9eb47c81f5114fULL, 0x066ea92f3f326564ULL, 0xd686619ba27255a2ULL, 0xc80a537b0efefebdULL,
    0x8613fd0145877585ULL, 0xbd06742ce95f5f36ULL, 0xa798fc4196e952e7ULL, 0x2c48113823b73704ULL,
    0xd17f3b51fca3a7a0ULL, 0xf75a15862ca504c5ULL, 0x82ef85133de648c4ULL, 0x9a984d73dbe722fbULL,
    0xa3ab66580d5fdaf5ULL, 0xc13e60d0d2e0ebbaULL, 0xcc963fee10b7d1b3ULL, 0x318df905079926a8ULL,
    0xffbbcfe994e5c61fULL, 0xfdf17746497f7052ULL, 0x9fd561f1fd0f9bd3ULL, 0xfeb6ea8bedefa633ULL,
    0xc7caba6e7c5382c8ULL, 0xfe64a52ee96b8fc0ULL, 0xf9bd690a1b68637bULL, 0x3dfdce7aa3c673b0ULL,
    0x9c1661a651213e2dULL, 0x06bea10ca65c084eULL, 0xc31bfa0fe5698db8ULL, 0x486e494fcff30a62ULL,
    0xf3e2f893dec3f126ULL, 0x5a89dba3c3efccfaULL, 0x986ddb5c6b3a76b7ULL, 0xf89629465a75e01cULL,
    0xbe89523386091465ULL, 0xf6bbb397f1135823ULL, 0xee2ba6c0678b597fULL, 0x746aa07ded582e2cULL,
    0x94db483840b717efULL, 0xa8c2a44eb4571cdcULL, 0xba121a4650e4ddebULL, 0x92f34d62616ce413ULL,
    0xe896a0d7e51e1566ULL, 0x77b020baf9c81d17ULL, 0x915e2486ef32cd60ULL, 0x0ace1474dc1d122eULL,
    0xb5b5ada8aaff80b8ULL, 0x0d819992132456baULL, 0xe3231912d5bf60e6ULL, 0x10e1fff697ed6c69ULL,
    0x8df5efabc5979c8fULL, 0xca8d3ffa1ef463c1ULL, 0xb1736b96b6fd83b3ULL, 0xbd308ff8a6b17cb2ULL,
    0xddd0467c64bce4a0ULL, 0xac7cb3f6d05ddbdeULL, 0x8aa22c0dbef60ee4ULL, 0x6bcdf07a423aa96bULL,
    0xad4ab7112eb3929dULL, 0x86c16c98d2c953c6ULL, 0xd89d64d57a607744ULL, 0xe871c7bf077ba8b7ULL,
    0x87625f056c7c4a8bULL, 0x11471cd764ad4972ULL, 0xa93af6c6c79b5d2dULL, 0xd598e40d3dd89bcfULL,
    0xd389b47879823479ULL, 0x4aff1d108d4ec2c3ULL, 0x843610cb4bf160cbULL, 0xcedf722a585139baULL,
    0xa54394fe1eedb8feULL, 0xc2974eb4ee658828ULL, 0xce947a3da6a9273eULL, 0x733d226229feea32ULL,
    0x811ccc668829b887ULL, 0x0806357d5a3f525fULL, 0xa163ff802a3426a8ULL, 0xca07c2dcb0cf26f7ULL,
    0xc9bcff6034c13052ULL, 0xfc89b393dd02f0b5ULL, 0xfc2c3f3841f17c67ULL, 0xbbac2078d443ace2ULL,
    0x9d9ba7832936edc0ULL, 0xd54b944b84aa4c0dULL, 0xc5029163f384a931ULL, 0x0a9e795e65d4df11ULL,
    0xf64335bcf065d37dULL, 0x4d4617b5ff4a16d5ULL, 0x99ea0196163fa42eULL, 0x504bced1bf8e4e45ULL,
    0xc06481fb9bcf8d39ULL, 0xe45ec2862f71e1d6ULL, 0xf07da27a82c37088ULL, 0x5d767327bb4e5a4cULL,
    0x964e858c91ba2655ULL, 0x3a6a07f8d510f86fULL, 0xbbe226efb628afeaULL, 0x890489f70a55368bULL,
    0xeadab0aba3b2dbe5ULL, 0x2b45ac74ccea842eULL, 0x92c8ae6b464fc96fULL, 0x3b0b8bc90012929dULL,
    0xb77ada0617e3bbcbULL, 0x09ce6ebb40173744ULL, 0xe55990879ddcaabdULL, 0xcc420a6a101d0515ULL,
    0x8f57fa54c2a9eab6ULL, 0x9fa946824a12232dULL, 0xb32df8e9f3546564ULL, 0x47939822dc96abf9ULL,
    0xdff9772470297ebdULL, 0x59787e2b93bc56f7ULL, 0x8bfbea76c619ef36ULL, 0x57eb4edb3c55b65aULL,
    0xaefae51477a06b03ULL, 0xede622920b6b23f1ULL, 0xdab99e59958885c4ULL, 0xe95fab368e45ecedULL,
    0x88b402f7fd75539bULL, 0x11dbcb0218ebb414ULL, 0xaae103b5fcd2a881ULL, 0xd652bdc29f26a119ULL,
    0xd59944a37c0752a2ULL, 0x4be76d3346f0495fULL, 0x857fcae62d8493a5ULL, 0x6f70a4400c562ddbULL,
    0xa6dfbd9fb8e5b88eULL, 0xcb4ccd500f6bb952ULL, 0xd097ad07a71f26b2ULL, 0x7e2000a41346a7a7ULL,
    0x825ecc24c873782fULL, 0x8ed400668c0c28c8ULL, 0xa2f67f2dfa90563bULL, 0x728900802f0f32faULL,
    0xcbb41ef979346bcaULL, 0x4f2b40a03ad2ffb9ULL, 0xfea126b7d78186bcULL, 0xe2f610c84987bfa8ULL,
    0x9f24b832e6b0f436ULL, 0x0dd9ca7d2df4d7c9ULL, 0xc6ede63fa05d3143ULL, 0x91503d1c79720dbbULL,
    0xf8a95fcf88747d94ULL, 0x75a44c6397ce912aULL, 0x9b69dbe1b548ce7cULL, 0xc986afbe3ee11abaULL,
    0xc24452da229b021bULL, 0xfbe85badce996168ULL, 0xf2d56790ab41c2a2ULL, 0xfae27299423fb9c3ULL,
    0x97c560ba6b0919a5ULL, 0xdccd879fc967d41aULL, 0xbdb6b8e905cb600fULL, 0x5400e987bbc1c920ULL,
    0xed246723473e3813ULL, 0x290123e9aab23b68ULL, 0x9436c0760c86e30bULL, 0xf9a0b6720aaf6521ULL,
    0xb94470938fa89bceULL, 0xf808e40e8d5b3e69ULL, 0xe7958cb87392c2c2ULL, 0xb60b1d1230b20e04ULL,
    0x90bd77f3483bb9b9ULL, 0xb1c6f22b5e6f48c2ULL, 0xb4ecd5f01a4aa828ULL, 0x1e38aeb6360b1af3ULL,
    0xe2280b6c20dd5232ULL, 0x25c6da63c38de1b0ULL, 0x8d590723948a535fULL, 0x579c487e5a38ad0eULL,
    0xb0af48ec79ace837ULL, 0x2d835a9df0c6d851ULL, 0xdcdb1b2798182244ULL, 0xf8e431456cf88e65ULL,
    0x8a08f0f8bf0f156bULL, 0x1b8e9ecb641b58ffULL, 0xac8b2d36eed2dac5ULL, 0xe272467e3d222f3fULL,
    0xd7adf884aa879177ULL, 0x5b0ed81dcc6abb0fULL, 0x86ccbb52ea94baeaULL, 0x98e947129fc2b4e9ULL,
    0xa87fea27a539e9a5ULL, 0x3f2398d747b36224ULL, 0xd29fe4b18e88640eULL, 0x8eec7f0d19a03aadULL,
    0x83a3eeeef9153e89ULL, 0x1953cf68300424acULL, 0xa48ceaaab75a8e2bULL, 0x5fa8c3423c052dd7ULL,
    0xcdb02555653131b6ULL, 0x3792f412cb06794dULL, 0x808e17555f3ebf11ULL, 0xe2bbd88bbee40bd0ULL,
    0xa0b19d2ab70e6ed6ULL, 0x5b6aceaeae9d0ec4ULL, 0xc8de047564d20a8bULL, 0xf245825a5a445275ULL,
    0xfb158592be068d2eULL, 0xeed6e2f0f0d56712ULL, 0x9ced737bb6c4183dULL, 0x55464dd69685606bULL,
    0xc428d05aa4751e4cULL, 0xaa97e14c3c26b886ULL, 0xf53304714d9265dfULL, 0xd53dd99f4b3066a8ULL,
    0x993fe2c6d07b7fabULL, 0xe546a8038efe4029ULL, 0xbf8fdb78849a5f96ULL, 0xde98520472bdd033ULL,
    0xef73d256a5c0f77cULL, 0x963e66858f6d4440ULL, 0x95a8637627989aadULL, 0xdde7001379a44aa8ULL,
    0xbb127c53b17ec159ULL, 0x5560c018580d5d52ULL, 0xe9d71b689dde71afULL, 0xaab8f01e6e10b4a6ULL,
    0x9226712162ab070dULL, 0xcab3961304ca70e8ULL, 0xb6b00d69bb55c8d1ULL, 0x3d607b97c5fd0d22ULL,
    0xe45c10c42a2b3b05ULL, 0x8cb89a7db77c506aULL, 0x8eb98a7a9a5b04e3ULL, 0x77f3608e92adb242ULL,
    0xb267ed1940f1c61cULL, 0x55f038b237591ed3ULL, 0xdf01e85f912e37a3ULL, 0x6b6c46dec52f6688ULL,
    0x8b61313bbabce2c6ULL, 0x2323ac4b3b3da015ULL, 0xae397d8aa96c1b77ULL, 0xabec975e0a0d081aULL,
    0xd9c7dced53c72255ULL, 0x96e7bd358c904a21ULL, 0x881cea14545c7575ULL, 0x7e50d64177da2e54ULL,
    0xaa242499697392d2ULL, 0xdde50bd1d5d0b9e9ULL, 0xd4ad2dbfc3d07787ULL, 0x955e4ec64b44e864ULL,
    0x84ec3c97da624ab4ULL, 0xbd5af13bef0b113eULL, 0xa6274bbdd0fadd61ULL, 0xecb1ad8aeacdd58eULL,
    0xcfb11ead453994baULL, 0x67de18eda5814af2ULL, 0x81ceb32c4b43fcf4ULL, 0x80eacf948770ced7ULL,
    0xa2425ff75e14fc31ULL, 0xa1258379a94d028dULL, 0xcad2f7f5359a3b3eULL, 0x096ee45813a04330ULL,
    0xfd87b5f28300ca0dULL, 0x8bca9d6e188853fcULL, 0x9e74d1b791e07e48ULL, 0x775ea264cf55347eULL,
    0xc612062576589ddaULL, 0x95364afe032a819eULL, 0xf79687aed3eec551ULL, 0x3a83ddbd83f52205ULL,
    0x9abe14cd44753b52ULL, 0xc4926a9672793543ULL, 0xc16d9a0095928a27ULL, 0x75b7053c0f178294ULL,
    0xf1c90080baf72cb1ULL, 0x5324c68b12dd6339ULL, 0x971da05074da7beeULL, 0xd3f6fc16ebca5e04ULL,
    0xbce5086492111aeaULL, 0x88f4bb1ca6bcf585ULL, 0xec1e4a7db69561a5ULL, 0x2b31e9e3d06c32e6ULL,
    0x9392ee8e921d5d07ULL, 0x3aff322e62439fd0ULL, 0xb877aa3236a4b449ULL, 0x09befeb9fad487c3ULL,
    0xe69594bec44de15bULL, 0x4c2ebe687989a9b4ULL, 0x901d7cf73ab0acd9ULL, 0x0f9d37014bf60a11ULL,
    0xb424dc35095cd80fULL, 0x538484c19ef38c95ULL, 0xe12e13424bb40e13ULL, 0x2865a5f206b06fbaULL,
    0x8cbccc096f5088cbULL, 0xf93f87b7442e45d4ULL, 0xafebff0bcb24aafeULL, 0xf78f69a51539d749ULL,
    0xdbe6fecebdedd5beULL, 0xb573440e5a884d1cULL, 0x89705f4136b4a597ULL, 0x31680a88f8953031ULL,
    0xabcc77118461cefcULL, 0xfdc20d2b36ba7c3eULL, 0xd6bf94d5e57a42bcULL, 0x3d32907604691b4dULL,
    0x8637bd05af6c69b5ULL, 0xa63f9a49c2c1b110ULL, 0xa7c5ac471b478423ULL, 0x0fcf80dc33721d54ULL,
    0xd1b71758e219652bULL, 0xd3c36113404ea4a9ULL, 0x83126e978d4fdf3bULL, 0x645a1cac083126eaULL,
    0xa3d70a3d70a3d70aULL, 0x3d70a3d70a3d70a4ULL, 0xccccccccccccccccULL, 0xcccccccccccccccdULL,
    0x8000000000000000ULL, 0x0000000000000000ULL, 0xa000000000000000ULL, 0x0000000000000000ULL,
    0xc800000000000000ULL, 0x0000000000000000ULL, 0xfa00000000000000ULL, 0x0000000000000000ULL,
    0x9c40000000000000ULL, 0x0000000000000000ULL, 0xc350000000000000ULL, 0x0000000000000000ULL,
    0xf424000000000000ULL, 0x0000000000000000ULL, 0x9896800000000000ULL, 0x0000000000000000ULL,
    0xbebc200000000000ULL, 0x0000000000000000ULL, 0xee6b280000000000ULL, 0x0000000000000000ULL,
    0x9502f90000000000ULL, 0x0000000000000000ULL, 0xba43b74000000000ULL, 0x0000000000000000ULL,
    0xe8d4a51000000000ULL, 0x0000000000000000ULL, 0x9184e72a00000000ULL, 0x0000000000000000ULL,
    0xb5e620f480000000ULL, 0x0000000000000000ULL, 0xe35fa931a0000000ULL, 0x0000000000000000ULL,
    0x8e1bc9bf04000000ULL, 0x0000000000000000ULL, 0xb1a2bc2ec5000000ULL, 0x0000000000000000ULL,
    0xde0b6b3a76400000ULL, 0x0000000000000000ULL, 0x8ac7230489e80000ULL, 0x0000000000000000ULL,
    0xad78ebc5ac620000ULL, 0x0000000000000000ULL, 0xd8d726b7177a8000ULL, 0x0000000000000000ULL,
    0x878678326eac9000ULL, 0x0000000000000000ULL, 0xa968163f0a57b400ULL, 0x0000000000000000ULL,
    0xd3c21bcecceda100ULL, 0x0000000000000000ULL, 0x84595161401484a0ULL, 0x0000000000000000ULL,
    0xa56fa5b99019a5c8ULL, 0x0000000000000000ULL, 0xcecb8f27f4200f3aULL, 0x0000000000000000ULL,
    0x813f3978f8940984ULL, 0x4000000000000000ULL, 0xa18f07d736b90be5ULL, 0x5000000000000000ULL,
    0xc9f2c9cd04674edeULL, 0xa400000000000000ULL, 0xfc6f7c4045812296ULL, 0x4d00000000000000ULL,
    0x9dc5ada82b70b59dULL, 0xf020000000000000ULL, 0xc5371912364ce305ULL, 0x6c28000000000000ULL,
    0xf684df56c3e01bc6ULL, 0xc732000000000000ULL, 0x9a130b963a6c115cULL, 0x3c7f400000000000ULL,
    0xc097ce7bc90715b3ULL, 0x4b9f100000000000ULL, 0xf0bdc21abb48db20ULL, 0x1e86d40000000000ULL,
    0x96769950b50d88f4ULL, 0x1314448000000000ULL, 0xbc143fa4e250eb31ULL, 0x17d955a000000000ULL,
    0xeb194f8e1ae525fdULL, 0x5dcfab0800000000ULL, 0x92efd1b8d0cf37beULL, 0x5aa1cae500000000ULL,
    0xb7abc627050305adULL, 0xf14a3d9e40000000ULL, 0xe596b7b0c643c719ULL, 0x6d9ccd05d0000000ULL,
    0x8f7e32ce7bea5c6fULL, 0xe4820023a2000000ULL, 0xb35dbf821ae4f38bULL, 0xdda2802c8a800000ULL,
    0xe0352f62a19e306eULL, 0xd50b2037ad200000ULL, 0x8c213d9da502de45ULL, 0x4526f422cc340000ULL,
    0xaf298d050e4395d6ULL, 0x9670b12b7f410000ULL, 0xdaf3f04651d47b4cULL, 0x3c0cdd765f114000ULL,
    0x88d8762bf324cd0fULL, 0xa5880a69fb6ac800ULL, 0xab0e93b6efee0053ULL, 0x8eea0d047a457a00ULL,
    0xd5d238a4abe98068ULL, 0x72a4904598d6d880ULL, 0x85a36366eb71f041ULL, 0x47a6da2b7f864750ULL,
    0xa70c3c40a64e6c51ULL, 0x999090b65f67d924ULL, 0xd0cf4b50cfe20765ULL, 0xfff4b4e3f741cf6dULL,
    0x82818f1281ed449fULL, 0xbff8f10e7a8921a4ULL, 0xa321f2d7226895c7ULL, 0xaff72d52192b6a0dULL,
    0xcbea6f8ceb02bb39ULL, 0x9bf4f8a69f764490ULL, 0xfee50b7025c36a08ULL, 0x02f236d04753d5b4ULL,
    0x9f4f2726179a2245ULL, 0x01d762422c946590ULL, 0xc722f0ef9d80aad6ULL, 0x424d3ad2b7b97ef5ULL,
    0xf8ebad2b84e0d58bULL, 0xd2e0898765a7deb2ULL, 0x9b934c3b330c8577ULL, 0x63cc55f49f88eb2fULL,
    0xc2781f49ffcfa6d5ULL, 0x3cbf6b71c76b25fbULL, 0xf316271c7fc3908aULL, 0x8bef464e3945ef7aULL,
    0x97edd871cfda3a56ULL, 0x97758bf0e3cbb5acULL, 0xbde94e8e43d0c8ecULL, 0x3d52eeed1cbea317ULL,
    0xed63a231d4c4fb27ULL, 0x4ca7aaa863ee4bddULL, 0x945e455f24fb1cf8ULL, 0x8fe8caa93e74ef6aULL,
    0xb975d6b6ee39e436ULL, 0xb3e2fd538e122b44ULL, 0xe7d34c64a9c85d44ULL, 0x60dbbca87196b616ULL,
    0x90e40fbeea1d3a4aULL, 0xbc8955e946fe31cdULL, 0xb51d13aea4a488ddULL, 0x6babab6398bdbe41ULL,
    0xe264589a4dcdab14ULL, 0xc696963c7eed2dd1ULL, 0x8d7eb76070a08aecULL, 0xfc1e1de5cf543ca2ULL,
    0xb0de65388cc8ada8ULL, 0x3b25a55f43294bcbULL, 0xdd15fe86affad912ULL, 0x49ef0eb713f39ebeULL,
    0x8a2dbf142dfcc7abULL, 0x6e3569326c784337ULL, 0xacb92ed9397bf996ULL, 0x49c2c37f07965404ULL,
    0xd7e77a8f87daf7fbULL, 0xdc33745ec97be906ULL, 0x86f0ac99b4e8dafdULL, 0x69a028bb3ded71a3ULL,
    0xa8acd7c0222311bcULL, 0xc40832ea0d68ce0cULL, 0xd2d80db02aabd62bULL, 0xf50a3fa490c30190ULL,
    0x83c7088e1aab65dbULL, 0x792667c6da79e0faULL, 0xa4b8cab1a1563f52ULL, 0x577001b891185938ULL,
    0xcde6fd5e09abcf26ULL, 0xed4c0226b55e6f86ULL, 0x80b05e5ac60b6178ULL, 0x544f8158315b05b4ULL,
    0xa0dc75f1778e39d6ULL, 0x696361ae3db1c721ULL, 0xc913936dd571c84cULL, 0x03bc3a19cd1e38e9ULL,
    0xfb5878494ace3a5fULL, 0x04ab48a04065c723ULL, 0x9d174b2dcec0e47bULL, 0x62eb0d64283f9c76ULL,
    0xc45d1df942711d9aULL, 0x3ba5d0bd324f8394ULL, 0xf5746577930d6500ULL, 0xca8f44ec7ee36479ULL,
    0x9968bf6abbe85f20ULL, 0x7e998b13cf4e1ecbULL, 0xbfc2ef456ae276e8ULL, 0x9e3fedd8c321a67eULL,
    0xefb3ab16c59b14a2ULL, 0xc5cfe94ef3ea101eULL, 0x95d04aee3b80ece5ULL, 0xbba1f1d158724a12ULL,
    0xbb445da9ca61281fULL, 0x2a8a6e45ae8edc97ULL, 0xea1575143cf97226ULL, 0xf52d09d71a3293bdULL,
    0x924d692ca61be758ULL, 0x593c2626705f9c56ULL, 0xb6e0c377cfa2e12eULL, 0x6f8b2fb00c77836cULL,
    0xe498f455c38b997aULL, 0x0b6dfb9c0f956447ULL, 0x8edf98b59a373fecULL, 0x4724bd4189bd5eacULL,
    0xb2977ee300c50fe7ULL, 0x58edec91ec2cb657ULL, 0xdf3d5e9bc0f653e1ULL, 0x2f2967b66737e3edULL,
    0x8b865b215899f46cULL, 0xbd79e0d20082ee74ULL, 0xae67f1e9aec07187ULL, 0xecd8590680a3aa11ULL,
    0xda01ee641a708de9ULL, 0xe80e6f4820cc9495ULL, 0x884134fe908658b2ULL, 0x3109058d147fdcddULL,
    0xaa51823e34a7eedeULL, 0xbd4b46f0599fd415ULL, 0xd4e5e2cdc1d1ea96ULL, 0x6c9e18ac7007c91aULL,
    0x850fadc09923329eULL, 0x03e2cf6bc604ddb0ULL, 0xa6539930bf6bff45ULL, 0x84db8346b786151cULL,
    0xcfe87f7cef46ff16ULL, 0xe612641865679a63ULL, 0x81f14fae158c5f6eULL, 0x4fcb7e8f3f60c07eULL,
    0xa26da3999aef7749ULL, 0xe3be5e330f38f09dULL, 0xcb090c8001ab551cULL, 0x5cadf5bfd3072cc5ULL,
    0xfdcb4fa002162a63ULL, 0x73d9732fc7c8f7f6ULL, 0x9e9f11c4014dda7eULL, 0x2867e7fddcdd9afaULL,
    0xc646d63501a1511dULL, 0xb281e1fd541501b8ULL, 0xf7d88bc24209a565ULL, 0x1f225a7ca91a4226ULL,
    0x9ae757596946075fULL, 0x3375788de9b06958ULL, 0xc1a12d2fc3978937ULL, 0x0052d6b1641c83aeULL,
    0xf209787bb47d6b84ULL, 0xc0678c5dbd23a49aULL, 0x9745eb4d50ce6332ULL, 0xf840b7ba963646e0ULL,
    0xbd176620a501fbffULL, 0xb650e5a93bc3d898ULL, 0xec5d3fa8ce427affULL, 0xa3e51f138ab4cebeULL,
    0x93ba47c980e98cdfULL, 0xc66f336c36b10137ULL, 0xb8a8d9bbe123f017ULL, 0xb80b0047445d4184ULL,
    0xe6d3102ad96cec1dULL, 0xa60dc059157491e5ULL, 0x9043ea1ac7e41392ULL, 0x87c89837ad68db2fULL,
    0xb454e4a179dd1877ULL, 0x29babe4598c311fbULL, 0xe16a1dc9d8545e94ULL, 0xf4296dd6fef3d67aULL,
    0x8ce2529e2734bb1dULL, 0x1899e4a65f58660cULL, 0xb01ae745b101e9e4ULL, 0x5ec05dcff72e7f8fULL,
    0xdc21a1171d42645dULL, 0x76707543f4fa1f73ULL, 0x899504ae72497ebaULL, 0x6a06494a791c53a8ULL,
    0xabfa45da0edbde69ULL, 0x0487db9d17636892ULL, 0xd6f8d7509292d603ULL, 0x45a9d2845d3c42b6ULL,
    0x865b86925b9bc5c2ULL, 0x0b8a2392ba45a9b2ULL, 0xa7f26836f282b732ULL, 0x8e6cac7768d7141eULL,
    0xd1ef0244af2364ffULL, 0x3207d795430cd926ULL, 0x8335616aed761f1fULL, 0x7f44e6bd49e807b8ULL,
    0xa402b9c5a8d3a6e7ULL, 0x5f16206c9c6209a6ULL, 0xcd036837130890a1ULL, 0x36dba887c37a8c0fULL,
    0x802221226be55a64ULL, 0xc2494954da2c9789ULL, 0xa02aa96b06deb0fdULL, 0xf2db9baa10b7bd6cULL,
    0xc83553c5c8965d3dULL, 0x6f92829494e5acc7ULL, 0xfa42a8b73abbf48cULL, 0xcb772339ba1f17f9ULL,
    0x9c69a97284b578d7ULL, 0xff2a760414536efbULL, 0xc38413cf25e2d70dULL, 0xfef5138519684abaULL,
    0xf46518c2ef5b8cd1ULL, 0x7eb258665fc25d69ULL, 0x98bf2f79d5993802ULL, 0xef2f773ffbd97a61ULL,
    0xbeeefb584aff8603ULL, 0xaafb550ffacfd8faULL, 0xeeaaba2e5dbf6784ULL, 0x95ba2a53f983cf38ULL,
    0x952ab45cfa97a0b2ULL, 0xdd945a747bf26183ULL, 0xba756174393d88dfULL, 0x94f971119aeef9e4ULL,
    0xe912b9d1478ceb17ULL, 0x7a37cd5601aab85dULL, 0x91abb422ccb812eeULL, 0xac62e055c10ab33aULL,
    0xb616a12b7fe617aaULL, 0x577b986b314d6009ULL, 0xe39c49765fdf9d94ULL, 0xed5a7e85fda0b80bULL,
    0x8e41ade9fbebc27dULL, 0x14588f13be847307ULL, 0xb1d219647ae6b31cULL, 0x596eb2d8ae258fc8ULL,
    0xde469fbd99a05fe3ULL, 0x6fca5f8ed9aef3bbULL, 0x8aec23d680043beeULL, 0x25de7bb9480d5854ULL,
    0xada72ccc20054ae9ULL, 0xaf561aa79a10ae6aULL, 0xd910f7ff28069da4ULL, 0x1b2ba1518094da04ULL,
    0x87aa9aff79042286ULL, 0x90fb44d2f05d0842ULL, 0xa99541bf57452b28ULL, 0x353a1607ac744a53ULL,
    0xd3fa922f2d1675f2ULL, 0x42889b8997915ce8ULL, 0x847c9b5d7c2e09b7ULL, 0x69956135febada11ULL,
    0xa59bc234db398c25ULL, 0x43fab9837e699095ULL, 0xcf02b2c21207ef2eULL, 0x94f967e45e03f4bbULL,
    0x8161afb94b44f57dULL, 0x1d1be0eebac278f5ULL, 0xa1ba1ba79e1632dcULL, 0x6462d92a69731732ULL,
    0xca28a291859bbf93ULL, 0x7d7b8f7503cfdcfeULL, 0xfcb2cb35e702af78ULL, 0x5cda735244c3d43eULL,
    0x9defbf01b061adabULL, 0x3a0888136afa64a7ULL, 0xc56baec21c7a1916ULL, 0x088aaa1845b8fdd0ULL,
    0xf6c69a72a3989f5bULL, 0x8aad549e57273d45ULL, 0x9a3c2087a63f6399ULL, 0x36ac54e2f678864bULL,
    0xc0cb28a98fcf3c7fULL, 0x84576a1bb416a7ddULL, 0xf0fdf2d3f3c30b9fULL, 0x656d44a2a11c51d5ULL,
    0x969eb7c47859e743ULL, 0x9f644ae5a4b1b325ULL, 0xbc4665b596706114ULL, 0x873d5d9f0dde1feeULL,
    0xeb57ff22fc0c7959ULL, 0xa90cb506d155a7eaULL, 0x9316ff75dd87cbd8ULL, 0x09a7f12442d588f2ULL,
    0xb7dcbf5354e9beceULL, 0x0c11ed6d538aeb2fULL, 0xe5d3ef282a242e81ULL, 0x8f1668c8a86da5faULL,
    0x8fa475791a569d10ULL, 0xf96e017d694487bcULL, 0xb38d92d760ec4455ULL, 0x37c981dcc395a9acULL,
    0xe070f78d3927556aULL, 0x85bbe253f47b1417ULL, 0x8c469ab843b89562ULL, 0x93956d7478ccec8eULL,
    0xaf58416654a6babbULL, 0x387ac8d1970027b2ULL, 0xdb2e51bfe9d0696aULL, 0x06997b05fcc0319eULL,
    0x88fcf317f22241e2ULL, 0x441fece3bdf81f03ULL, 0xab3c2fddeeaad25aULL, 0xd527e81cad7626c3ULL,
    0xd60b3bd56a5586f1ULL, 0x8a71e223d8d3b074ULL, 0x85c7056562757456ULL, 0xf6872d5667844e49ULL,
    0xa738c6bebb12d16cULL, 0xb428f8ac016561dbULL, 0xd106f86e69d785c7ULL, 0xe13336d701beba52ULL,
    0x82a45b450226b39cULL, 0xecc0024661173473ULL, 0xa34d721642b06084ULL, 0x27f002d7f95d0190ULL,
    0xcc20ce9bd35c78a5ULL, 0x31ec038df7b441f4ULL, 0xff290242c83396ceULL, 0x7e67047175a15271ULL,
    0x9f79a169bd203e41ULL, 0x0f0062c6e984d386ULL, 0xc75809c42c684dd1ULL, 0x52c07b78a3e60868ULL,
    0xf92e0c3537826145ULL, 0xa7709a56ccdf8a82ULL, 0x9bbcc7a142b17ccbULL, 0x88a66076400bb691ULL,
    0xc2abf989935ddbfeULL, 0x6acff893d00ea435ULL, 0xf356f7ebf83552feULL, 0x0583f6b8c4124d43ULL,
    0x98165af37b2153deULL, 0xc3727a337a8b704aULL, 0xbe1bf1b059e9a8d6ULL, 0x744f18c0592e4c5cULL,
    0xeda2ee1c7064130cULL, 0x1162def06f79df73ULL, 0x9485d4d1c63e8be7ULL, 0x8addcb5645ac2ba8ULL,
    0xb9a74a0637ce2ee1ULL, 0x6d953e2bd7173692ULL, 0xe8111c87c5c1ba99ULL, 0xc8fa8db6ccdd0437ULL,
    0x910ab1d4db9914a0ULL, 0x1d9c9892400a22a2ULL, 0xb54d5e4a127f59c8ULL, 0x2503beb6d00cab4bULL,
    0xe2a0b5dc971f303aULL, 0x2e44ae64840fd61dULL, 0x8da471a9de737e24ULL, 0x5ceaecfed289e5d2ULL,
    0xb10d8e1456105dadULL, 0x7425a83e872c5f47ULL, 0xdd50f1996b947518ULL, 0xd12f124e28f77719ULL,
    0x8a5296ffe33cc92fULL, 0x82bd6b70d99aaa6fULL, 0xace73cbfdc0bfb7bULL, 0x636cc64d1001550bULL,
    0xd8210befd30efa5aULL, 0x3c47f7e05401aa4eULL, 0x8714a775e3e95c78ULL, 0x65acfaec34810a71ULL,
    0xa8d9d1535ce3b396ULL, 0x7f1839a741a14d0dULL, 0xd31045a8341ca07cULL, 0x1ede48111209a050ULL,
    0x83ea2b892091e44dULL, 0x934aed0aab460432ULL, 0xa4e4b66b68b65d60ULL, 0xf81da84d5617853fULL,
    0xce1de40642e3f4b9ULL, 0x36251260ab9d668eULL, 0x80d2ae83e9ce78f3ULL, 0xc1d72b7c6b426019ULL,
    0xa1075a24e4421730ULL, 0xb24cf65b8612f81fULL, 0xc94930ae1d529cfcULL, 0xdee033f26797b627ULL,
    0xfb9b7cd9a4a7443cULL, 0x169840ef017da3b1ULL, 0x9d412e0806e88aa5ULL, 0x8e1f289560ee864eULL,
    0xc491798a08a2ad4eULL, 0xf1a6f2bab92a27e2ULL, 0xf5b5d7ec8acb58a2ULL, 0xae10af696774b1dbULL,
    0x9991a6f3d6bf1765ULL, 0xacca6da1e0a8ef29ULL, 0xbff610b0cc6edd3fULL, 0x17fd090a58d32af3ULL,
    0xeff394dcff8a948eULL, 0xddfc4b4cef07f5b0ULL, 0x95f83d0a1fb69cd9ULL, 0x4abdaf101564f98eULL,
    0xbb764c4ca7a4440fULL, 0x9d6d1ad41abe37f1ULL, 0xea53df5fd18d5513ULL, 0x84c86189216dc5edULL,
    0x92746b9be2f8552cULL, 0x32fd3cf5b4e49bb4ULL, 0xb7118682dbb66a77ULL, 0x3fbc8c33221dc2a1ULL,
    0xe4d5e82392a40515ULL, 0x0fabaf3feaa5334aULL, 0x8f05b1163ba6832dULL, 0x29cb4d87f2a7400eULL,
    0xb2c71d5bca9023f8ULL, 0x743e20e9ef511012ULL, 0xdf78e4b2bd342cf6ULL, 0x914da9246b255416ULL,
    0x8bab8eefb6409c1aULL, 0x1ad089b6c2f7548eULL, 0xae9672aba3d0c320ULL, 0xa184ac2473b529b1ULL,
    0xda3c0f568cc4f3e8ULL, 0xc9e5d72d90a2741eULL, 0x8865899617fb1871ULL, 0x7e2fa67c7a658892ULL,
    0xaa7eebfb9df9de8dULL, 0xddbb901b98feeab7ULL, 0xd51ea6fa85785631ULL, 0x552a74227f3ea565ULL,
    0x8533285c936b35deULL, 0xd53a88958f87275fULL, 0xa67ff273b8460356ULL, 0x8a892abaf368f137ULL,
    0xd01fef10a657842cULL, 0x2d2b7569b0432d85ULL, 0x8213f56a67f6b29bULL, 0x9c3b29620e29fc73ULL,
    0xa298f2c501f45f42ULL, 0x8349f3ba91b47b8fULL, 0xcb3f2f7642717713ULL, 0x241c70a936219a73ULL,
    0xfe0efb53d30dd4d7ULL, 0xed238cd383aa0110ULL, 0x9ec95d1463e8a506ULL, 0xf4363804324a40aaULL,
    0xc67bb4597ce2ce48ULL, 0xb143c6053edcd0d5ULL, 0xf81aa16fdc1b81daULL, 0xdd94b7868e94050aULL,
    0x9b10a4e5e9913128ULL, 0xca7cf2b4191c8326ULL, 0xc1d4ce1f63f57d72ULL, 0xfd1c2f611f63a3f0ULL,
    0xf24a01a73cf2dccfULL, 0xbc633b39673c8cecULL, 0x976e41088617ca01ULL, 0xd5be0503e085d813ULL,
    0xbd49d14aa79dbc82ULL, 0x4b2d8644d8a74e18ULL, 0xec9c459d51852ba2ULL, 0xddf8e7d60ed1219eULL,
    0x93e1ab8252f33b45ULL, 0xcabb90e5c942b503ULL, 0xb8da1662e7b00a17ULL, 0x3d6a751f3b936243ULL,
    0xe7109bfba19c0c9dULL, 0x0cc512670a783ad4ULL, 0x906a617d450187e2ULL, 0x27fb2b80668b24c5ULL,
    0xb484f9dc9641e9daULL, 0xb1f9f660802dedf6ULL, 0xe1a63853bbd26451ULL, 0x5e7873f8a0396973ULL,
    0x8d07e33455637eb2ULL, 0xdb0b487b6423e1e8ULL, 0xb049dc016abc5e5fULL, 0x91ce1a9a3d2cda62ULL,
    0xdc5c5301c56b75f7ULL, 0x7641a140cc7810fbULL, 0x89b9b3e11b6329baULL, 0xa9e904c87fcb0a9dULL,
    0xac2820d9623bf429ULL, 0x546345fa9fbdcd44ULL, 0xd732290fbacaf133ULL, 0xa97c177947ad4095ULL,
    0x867f59a9d4bed6c0ULL, 0x49ed8eabcccc485dULL, 0xa81f301449ee8c70ULL, 0x5c68f256bfff5a74ULL,
    0xd226fc195c6a2f8cULL, 0x73832eec6fff3111ULL, 0x83585d8fd9c25db7ULL, 0xc831fd53c5ff7eabULL,
    0xa42e74f3d032f525ULL, 0xba3e7ca8b77f5e55ULL, 0xcd3a1230c43fb26fULL, 0x28ce1bd2e55f35ebULL,
    0x80444b5e7aa7cf85ULL, 0x7980d163cf5b81b3ULL, 0xa0555e361951c366ULL, 0xd7e105bcc332621fULL,
    0xc86ab5c39fa63440ULL, 0x8dd9472bf3fefaa7ULL, 0xfa856334878fc150ULL, 0xb14f98f6f0feb951ULL,
    0x9c935e00d4b9d8d2ULL, 0x6ed1bf9a569f33d3ULL, 0xc3b8358109e84f07ULL, 0x0a862f80ec4700c8ULL,
    0xf4a642e14c6262c8ULL, 0xcd27bb612758c0faULL, 0x98e7e9cccfbd7dbdULL, 0x8038d51cb897789cULL,
    0xbf21e44003acdd2cULL, 0xe0470a63e6bd56c3ULL, 0xeeea5d5004981478ULL, 0x1858ccfce06cac74ULL,
    0x95527a5202df0ccbULL, 0x0f37801e0c43ebc8ULL, 0xbaa718e68396cffdULL, 0xd30560258f54e6baULL,
    0xe950df20247c83fdULL, 0x47c6b82ef32a2069ULL, 0x91d28b7416cdd27eULL, 0x4cdc331d57fa5441ULL,
    0xb6472e511c81471dULL, 0xe0133fe4adf8e952ULL, 0xe3d8f9e563a198e5ULL, 0x58180fddd97723a6ULL,
    0x8e679c2f5e44ff8fULL, 0x570f09eaa7ea7648ULL,
};

// Exact Eisel-Lemire conversion for up to 19 significant decimal digits.
// A failed conversion (overflow, underflow to zero, or the rare ambiguous
// rounding case) returns false so the caller can fall back to std::from_chars
// and preserve all range and underflow policies.
#if defined(__SIZEOF_INT128__) && !defined(REFLECT_FORCE_PORTABLE_DECIMAL)
#define REFLECT_HAS_NATIVE_FAST_DECIMAL 1
__extension__ using decimal_wide_uint = unsigned __int128;

REFLECT_ALWAYS_INLINE bool eisel_lemire_to_double(
    std::uint64_t mantissa, std::int64_t decimal_power, double& out) noexcept {
  if (mantissa == 0 || decimal_power < -342 || decimal_power > 308) {
    return false;
  }
  const int leading = std::countl_zero(mantissa);
  const std::uint64_t w = mantissa << leading;
  const std::size_t index =
      static_cast<std::size_t>(decimal_power + 342) * 2U;
  const std::uint64_t high_word = eisel_lemire_powers_of_five[index];
  const std::uint64_t low_word = eisel_lemire_powers_of_five[index + 1];
  const decimal_wide_uint first =
      static_cast<decimal_wide_uint>(w) *
      static_cast<decimal_wide_uint>(high_word);
  std::uint64_t product_high = static_cast<std::uint64_t>(first >> 64);
  std::uint64_t product_low = static_cast<std::uint64_t>(first);
  if ((product_high & 0x1FFULL) == 0x1FFULL) {
    const decimal_wide_uint second =
        static_cast<decimal_wide_uint>(w) *
        static_cast<decimal_wide_uint>(low_word);
    const std::uint64_t second_high = static_cast<std::uint64_t>(second >> 64);
    product_low += second_high;
    if (product_low < second_high) {
      ++product_high;
    }
  }
  const int upperbit = static_cast<int>(product_high >> 63);
  const int shift = upperbit + 64 - 52 - 3;
  std::uint64_t result_mantissa = product_high >> shift;
  const int power = static_cast<int>(decimal_power);
  std::int32_t result_power =
      static_cast<std::int32_t>(((152170 + 65536) * power >> 16) + 63 +
                                upperbit - leading + 1023);
  if (result_power <= 0) {
    if (-result_power + 1 >= 64) {
      return false;
    }
    result_mantissa >>= -result_power + 1;
    result_mantissa += (result_mantissa & 1U);
    result_mantissa >>= 1;
    result_power = result_mantissa < (std::uint64_t{1} << 52) ? 0 : 1;
    if (result_mantissa == 0) {
      return false;
    }
  } else {
    if (product_low <= 1 && power >= -4 && power <= 23 &&
        (result_mantissa & 3U) == 1U &&
        (result_mantissa << shift) == product_high) {
      result_mantissa &= ~std::uint64_t{1};
    }
    result_mantissa += (result_mantissa & 1U);
    result_mantissa >>= 1;
    if (result_mantissa >= (std::uint64_t{2} << 52)) {
      result_mantissa = std::uint64_t{1} << 52;
      ++result_power;
    }
    result_mantissa &= ~(std::uint64_t{1} << 52);
    if (result_power >= 0x7FF) {
      return false;
    }
  }
  const std::uint64_t bits =
      (static_cast<std::uint64_t>(result_power) << 52) | result_mantissa;
  out = std::bit_cast<double>(bits);
  return true;
}
#else
#define REFLECT_HAS_NATIVE_FAST_DECIMAL 0
#endif

struct fast_decimal_parse_result {
  const char* end = nullptr;
  double value = 0.0;
  bool ok = false;
};

// Parses one decimal number token starting at `begin`. Returns ok only when
// the token is syntactically complete, has at most 19 significant digits, and
// converts exactly with the same rounding as std::from_chars. The end pointer
// marks the first byte after the token; callers decide whether trailing bytes
// are valid for their grammar.
template <bool UseNativeWide>
REFLECT_ALWAYS_INLINE fast_decimal_parse_result parse_fast_decimal_impl(
    const char* begin, const char* end) noexcept {
  fast_decimal_parse_result result;
  const char* p = begin;
  if (p == end) {
    return result;
  }
  bool negative = false;
  if (*p == '-') {
    negative = true;
    ++p;
    if (p == end) {
      return result;
    }
  }
  const char first = *p;
  if (first < '0' || first > '9') {
    return result;
  }
  std::uint64_t mantissa = 0;
  std::int64_t frac_digits = 0;
  std::size_t total_digits = 0;
  const char* digits_begin = nullptr;
  if (first == '0') {
    ++p;
    if (p < end && *p >= '0' && *p <= '9') {
      return result;
    }
  } else {
    digits_begin = p;
    while (static_cast<std::size_t>(end - p) >= 8U) {
      std::uint64_t chunk = 0;
      if (!decimal_all_digits8(decimal_load_u64_le(p), chunk)) {
        break;
      }
      mantissa = mantissa * 100000000ULL + chunk;
      p += 8;
    }
    while (p < end) {
      const char current = *p;
      if (current < '0' || current > '9') {
        break;
      }
      mantissa = mantissa * 10U + static_cast<std::uint64_t>(current - '0');
      ++p;
    }
    total_digits = static_cast<std::size_t>(p - digits_begin);
  }
  if (p < end && *p == '.') {
    ++p;
    const char* const fraction_begin = p;
    if (digits_begin == nullptr) {
      digits_begin = fraction_begin;
    }
    while (static_cast<std::size_t>(end - p) >= 8U) {
      std::uint64_t chunk = 0;
      if (!decimal_all_digits8(decimal_load_u64_le(p), chunk)) {
        break;
      }
      mantissa = mantissa * 100000000ULL + chunk;
      p += 8;
    }
    while (p < end) {
      const char current = *p;
      if (current < '0' || current > '9') {
        break;
      }
      mantissa = mantissa * 10U + static_cast<std::uint64_t>(current - '0');
      ++p;
    }
    if (p == fraction_begin) {
      return result;
    }
    const char* const fraction_end = p;
    frac_digits = static_cast<std::int64_t>(fraction_end - fraction_begin);
    total_digits += static_cast<std::size_t>(frac_digits);
  }
  const char* const mantissa_end = p;
  std::int64_t exponent = 0;
  bool exponent_saturated = false;
  if (p < end && (*p == 'e' || *p == 'E')) {
    ++p;
    bool exponent_negative = false;
    if (p < end && (*p == '+' || *p == '-')) {
      exponent_negative = (*p == '-');
      ++p;
    }
    const char* const exponent_begin = p;
    std::int64_t magnitude = 0;
    while (p < end) {
      const char current = *p;
      if (current < '0' || current > '9') {
        break;
      }
      ++p;
      if (magnitude <= 100000) {
        magnitude = magnitude * 10 + (current - '0');
      } else {
        exponent_saturated = true;
      }
    }
    if (p == exponent_begin) {
      return result;
    }
    if (magnitude > 100022) {
      exponent_saturated = true;
    }
    exponent = exponent_negative ? -magnitude : magnitude;
  }
  if (total_digits > 19U) {
    std::size_t significant = 0;
    bool seen_nonzero = false;
    for (const char* q = digits_begin; q < mantissa_end; ++q) {
      const char current = *q;
      if (current == '.') {
        continue;
      }
      if (current != '0') {
        seen_nonzero = true;
      }
      if (seen_nonzero) {
        ++significant;
      }
    }
    if (significant > 19U) {
      return result;
    }
  }
  if (mantissa == 0) {
    result.ok = true;
    result.end = p;
    result.value = negative ? -0.0 : 0.0;
    return result;
  }
  if (exponent_saturated) {
    return result;
  }
  const std::int64_t power = exponent - frac_digits;
  double value = 0.0;
  if (power >= -22 && power <= 22 &&
      mantissa <= (std::uint64_t{1} << 53U)) {
    value = static_cast<double>(mantissa);
    if (power > 0) {
      value *= decimal_scale_table[power];
    } else if (power < 0) {
      value /= decimal_scale_table[-power];
    }
  } else {
    if constexpr (UseNativeWide) {
#if REFLECT_HAS_NATIVE_FAST_DECIMAL
      if (!eisel_lemire_to_double(mantissa, power, value)) {
        return result;
      }
#else
      // Without native 128-bit integers, let the caller use std::from_chars
      // instead of approximating the conversion here.
      return result;
#endif
    } else {
      return result;
    }
  }
  result.ok = true;
  result.end = p;
  result.value = negative ? -value : value;
  return result;
}

inline fast_decimal_parse_result parse_fast_decimal(
    const char* begin, const char* end) noexcept {
#if REFLECT_HAS_NATIVE_FAST_DECIMAL
  return parse_fast_decimal_impl<true>(begin, end);
#else
  return parse_fast_decimal_impl<false>(begin, end);
#endif
}

template <bool UseNativeWide>
inline bool parse_fast_decimal_token_impl(std::string_view token,
                                          double& out) noexcept {
  const char* const begin = token.data();
  const char* const end = begin + token.size();
  const fast_decimal_parse_result parsed =
      parse_fast_decimal_impl<UseNativeWide>(begin, end);
  if (!parsed.ok || parsed.end != end) {
    return false;
  }
  out = parsed.value;
  return true;
}

inline bool parse_fast_decimal_token(std::string_view token,
                                     double& out) noexcept {
#if REFLECT_HAS_NATIVE_FAST_DECIMAL
  return parse_fast_decimal_token_impl<true>(token, out);
#else
  return parse_fast_decimal_token_impl<false>(token, out);
#endif
}

// Exposes the portable (no native 128-bit integer) selection for differential
// tests so both branches are compiled and verified on every Linux build.
inline bool parse_fast_decimal_token_portable(std::string_view token,
                                              double& out) noexcept {
  return parse_fast_decimal_token_impl<false>(token, out);
}

REFLECT_NOINLINE inline double decode_double_slow(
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
  double parsed = 0.0;
  if (parse_fast_decimal_token(token, parsed)) {
    return true;
  }
  const char* const first = token.data();
  const char* const last = first + token.size();
  const auto [ptr, ec] =
      std::from_chars(first, last, parsed, std::chars_format::general);
  return ec == std::errc{} && ptr == last && std::isfinite(parsed);
}

// Decodes a validated floating token. Common decimal forms use the exact
// Eisel-Lemire fast path; unusual forms fall back to std::from_chars.
inline double decode_double_token(std::string_view token) noexcept {
  double out = 0.0;
  if (parse_fast_decimal_token(token, out)) {
    return out;
  }
  return decode_double_slow(token);
}

inline bool validate_double_token_portable(std::string_view token) noexcept {
  double parsed = 0.0;
  if (parse_fast_decimal_token_portable(token, parsed)) {
    return true;
  }
  const char* const first = token.data();
  const char* const last = first + token.size();
  const auto [ptr, ec] =
      std::from_chars(first, last, parsed, std::chars_format::general);
  return ec == std::errc{} && ptr == last && std::isfinite(parsed);
}

inline double decode_double_token_portable(std::string_view token) noexcept {
  double out = 0.0;
  if (parse_fast_decimal_token_portable(token, out)) {
    return out;
  }
  return decode_double_slow(token);
}

// Short key comparisons for DOM object lookups. Reads only the exact key
// bytes so arena slices and caller-owned views are both safe; the fixed-size
// variants let string-literal lookups compile to one or two wide loads.
REFLECT_ALWAYS_INLINE bool key_bytes_equal(const char* left,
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
REFLECT_ALWAYS_INLINE bool key_bytes_equal_fixed(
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
class array_view;
class object_view;

class document {
 public:
  document() = default;
  document(document&& other) noexcept;
  document& operator=(document&& other) noexcept;
  ~document();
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
  REFLECT_ALWAYS_INLINE value operator[](const char (&key)[N])
      const noexcept;
  value operator[](std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept;
  bool is_null() const noexcept;
  bool is_bool() const noexcept;
  bool is_int64() const noexcept;
  bool is_integer() const noexcept;
  bool is_double() const noexcept;
  bool is_number() const noexcept;
  bool is_string() const noexcept;
  bool is_array() const noexcept;
  bool is_object() const noexcept;
  bool is_scalar() const noexcept;
  std::optional<reflect::engine::number_type> number_type() const noexcept;
  std::optional<reflect::engine::number_type> get_number_type() const noexcept;
  bool is_number_type(reflect::engine::number_type expected) const noexcept;
  bool is_negative() const noexcept;

  bool as_bool() const noexcept;
  std::int64_t as_int64() const noexcept;
  double as_double() const noexcept;
  std::string_view as_string() const noexcept;

  result<bool> get_bool() const;
  result<std::int64_t> get_int64() const;
  result<std::int32_t> get_int32() const;
  result<std::int16_t> get_int16() const;
  result<std::int8_t> get_int8() const;
  result<std::uint64_t> get_uint64() const;
  result<std::uint32_t> get_uint32() const;
  result<std::uint16_t> get_uint16() const;
  result<std::uint8_t> get_uint8() const;
  result<double> get_double() const;
  result<std::string_view> get_string() const;
  result<value> get_array() const;
  result<value> get_object() const;
  std::string_view key_at(std::size_t index) const noexcept;
  std::optional<value> find(std::string_view key) const noexcept;
  array_view elements() const noexcept;
  object_view members() const noexcept;
  object_view items() const noexcept;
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
    std::uint32_t offset;
    std::uint32_t length;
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

  // High bit of a text range offset selects the borrowed source buffer when
  // borrowed_source_ is active. Internal arena offsets stay below the flag;
  // owned documents never set it and keep the full 32-bit offset range.
  static constexpr std::uint32_t external_offset_flag = 0x80000000U;

  // Immutable published document storage shared by documents and handles.
  // A control owns one storage object for its lifetime; handles retain the
  // control so storage stays alive while any handle exists, and the atomic
  // valid flag is the publication/invalidation boundary for lock-free reads.
  struct storage {
    std::vector<node, detail::pooled_allocator<node>> nodes_;
    std::vector<std::uint32_t, detail::pooled_allocator<std::uint32_t>>
        elements_;
    std::vector<member, detail::pooled_allocator<member>> members_;
    std::vector<char, detail::pooled_allocator<char>> text_;
    std::string_view borrowed_source_{};
    bool text_external_ = false;
    std::uint32_t root_ = 0;
    storage* pool_next = nullptr;

    const char* resolve_text_pointer(std::uint32_t offset,
                                     std::uint32_t length) const noexcept {
      if (length == 0) {
        return nullptr;
      }
      if (text_external_ && (offset & external_offset_flag) != 0) {
        const std::uint32_t relative = offset & ~external_offset_flag;
        if (relative > borrowed_source_.size() ||
            length > borrowed_source_.size() - relative) {
          return nullptr;
        }
        return borrowed_source_.data() + relative;
      }
      if (offset > text_.size() || length > text_.size() - offset) {
        return nullptr;
      }
      return text_.data() + offset;
    }

    std::string_view resolve_text(std::uint32_t offset,
                                  std::uint32_t length) const noexcept {
      const char* const pointer = resolve_text_pointer(offset, length);
      return pointer == nullptr ? std::string_view{}
                                : std::string_view{pointer, length};
    }

    std::uint32_t witness_offset(std::uint32_t offset) const noexcept {
      if (text_external_ && (offset & external_offset_flag) != 0) {
        const std::size_t normalized =
            text_.size() +
            static_cast<std::size_t>(offset & ~external_offset_flag);
        return static_cast<std::uint32_t>(normalized);
      }
      return offset;
    }

    std::size_t witness_text_size() const noexcept {
      return text_.size() +
             (text_external_ ? borrowed_source_.size() : std::size_t{0});
    }

    void clear_contents() noexcept {
      nodes_.clear();
      elements_.clear();
      members_.clear();
      text_.clear();
      borrowed_source_ = {};
      text_external_ = false;
      root_ = 0;
    }

    void release_buffers() noexcept {
      clear_contents();
      std::vector<node, detail::pooled_allocator<node>>().swap(nodes_);
      std::vector<std::uint32_t,
                  detail::pooled_allocator<std::uint32_t>>()
          .swap(elements_);
      std::vector<member, detail::pooled_allocator<member>>().swap(members_);
      std::vector<char, detail::pooled_allocator<char>>().swap(text_);
    }
  };

  struct control {
    storage* data = nullptr;
    std::atomic<std::uint32_t> refs{0};
    std::atomic<bool> valid{false};
    control* pool_next = nullptr;
  };

  struct metadata_pool_state {
    std::atomic_flag lock = ATOMIC_FLAG_INIT;
    control* control_free = nullptr;
    std::size_t control_count = 0;
    storage* storage_free = nullptr;
    std::size_t storage_count = 0;
  };

  static constexpr std::size_t metadata_pool_limit = 32;

  static metadata_pool_state& metadata_pool() noexcept {
    static metadata_pool_state state;
    return state;
  }

  static void lock_metadata_pool(metadata_pool_state& state) noexcept {
    while (state.lock.test_and_set(std::memory_order_acquire)) {
    }
  }

  static void unlock_metadata_pool(metadata_pool_state& state) noexcept {
    state.lock.clear(std::memory_order_release);
  }

  static storage* acquire_storage();
  static void release_storage(storage* entry) noexcept;
  static control* acquire_control();
  static void retain_control_ref(control* entry) noexcept;
  static void release_control_ref(control* entry) noexcept;

  void publish_control();
  void release_state() noexcept;

  storage* storage_ptr() const noexcept {
    return active_control_ != nullptr ? active_control_->data : build_storage_;
  }

  storage& data() {
    if (storage* current = storage_ptr()) {
      return *current;
    }
    build_storage_ = acquire_storage();
    return *build_storage_;
  }

  const storage& data() const noexcept {
    if (const storage* current = storage_ptr()) {
      return *current;
    }
    static const storage empty{};
    return empty;
  }

  std::string_view resolve_text(std::uint32_t offset,
                                std::uint32_t length) const noexcept;
  std::uint32_t witness_offset(std::uint32_t offset) const noexcept;
  std::size_t witness_text_size() const noexcept;

  control* active_control_ = nullptr;
  storage* build_storage_ = nullptr;
};

inline document::document(document&& other) noexcept
    : active_control_(other.active_control_),
      build_storage_(other.build_storage_) {
  other.active_control_ = nullptr;
  other.build_storage_ = nullptr;
}

inline document& document::operator=(document&& other) noexcept {
  if (this == &other) {
    return *this;
  }
  release_state();
  active_control_ = other.active_control_;
  build_storage_ = other.build_storage_;
  other.active_control_ = nullptr;
  other.build_storage_ = nullptr;
  return *this;
}

inline document::~document() { release_state(); }

inline void document::release_state() noexcept {
  if (active_control_ != nullptr) {
    active_control_->valid.store(false, std::memory_order_release);
    release_control_ref(active_control_);
    active_control_ = nullptr;
  }
  if (build_storage_ != nullptr) {
    release_storage(build_storage_);
    build_storage_ = nullptr;
  }
}

inline document::storage* document::acquire_storage() {
  metadata_pool_state& pool = metadata_pool();
  lock_metadata_pool(pool);
  if (storage* entry = pool.storage_free) {
    pool.storage_free = entry->pool_next;
    --pool.storage_count;
    unlock_metadata_pool(pool);
    entry->pool_next = nullptr;
    return entry;
  }
  unlock_metadata_pool(pool);
  return new storage();
}

inline void document::release_storage(storage* entry) noexcept {
  if (entry == nullptr) {
    return;
  }
  entry->release_buffers();
  entry->pool_next = nullptr;
  metadata_pool_state& pool = metadata_pool();
  lock_metadata_pool(pool);
  if (pool.storage_count < metadata_pool_limit) {
    entry->pool_next = pool.storage_free;
    pool.storage_free = entry;
    ++pool.storage_count;
    unlock_metadata_pool(pool);
    return;
  }
  unlock_metadata_pool(pool);
  delete entry;
}

inline document::control* document::acquire_control() {
  metadata_pool_state& pool = metadata_pool();
  lock_metadata_pool(pool);
  if (control* entry = pool.control_free) {
    pool.control_free = entry->pool_next;
    --pool.control_count;
    unlock_metadata_pool(pool);
    entry->pool_next = nullptr;
    entry->data = nullptr;
    entry->refs.store(1, std::memory_order_relaxed);
    entry->valid.store(false, std::memory_order_relaxed);
    return entry;
  }
  unlock_metadata_pool(pool);
  control* fresh = new control();
  fresh->refs.store(1, std::memory_order_relaxed);
  return fresh;
}

inline void document::retain_control_ref(control* entry) noexcept {
  if (entry != nullptr) {
    entry->refs.fetch_add(1, std::memory_order_relaxed);
  }
}

inline void document::release_control_ref(control* entry) noexcept {
  if (entry == nullptr) {
    return;
  }
  if (entry->refs.fetch_sub(1, std::memory_order_acq_rel) != 1U) {
    return;
  }
  entry->valid.store(false, std::memory_order_release);
  storage* const data = entry->data;
  entry->data = nullptr;
  entry->refs.store(0, std::memory_order_relaxed);
  release_storage(data);
  metadata_pool_state& pool = metadata_pool();
  lock_metadata_pool(pool);
  if (pool.control_count < metadata_pool_limit) {
    entry->pool_next = pool.control_free;
    pool.control_free = entry;
    ++pool.control_count;
    unlock_metadata_pool(pool);
    return;
  }
  unlock_metadata_pool(pool);
  delete entry;
}

inline void document::publish_control() {
  if (active_control_ == nullptr) {
    if (build_storage_ == nullptr) {
      build_storage_ = acquire_storage();
    }
    control* const fresh = acquire_control();
    fresh->data = build_storage_;
    fresh->valid.store(false, std::memory_order_relaxed);
    build_storage_ = nullptr;
    active_control_ = fresh;
  }
  active_control_->valid.store(true, std::memory_order_release);
}

inline std::string_view document::resolve_text(
    std::uint32_t offset, std::uint32_t length) const noexcept {
  return data().resolve_text(offset, length);
}

inline std::uint32_t document::witness_offset(
    std::uint32_t offset) const noexcept {
  return data().witness_offset(offset);
}

inline std::size_t document::witness_text_size() const noexcept {
  return data().witness_text_size();
}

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
  const storage& current = data();
  std::vector<reflect::sanitize::core::node_witness> nodes;
  nodes.reserve(current.nodes_.size());
  for (const node& entry : current.nodes_) {
    std::uint32_t offset = 0;
    std::uint32_t length = 0;
    if (entry.type == kind::string || entry.type == kind::array ||
        entry.type == kind::object ||
        (entry.type == kind::floating && entry.flag)) {
      offset = entry.data.range.offset;
      length = entry.data.range.length;
      if (entry.type == kind::string ||
          (entry.type == kind::floating && entry.flag)) {
        offset = current.witness_offset(offset);
      }
    }
    nodes.push_back(reflect::sanitize::core::node_witness{
        static_cast<reflect::sanitize::core::node_kind>(
            static_cast<std::uint8_t>(entry.type)),
        entry.flag, offset, length});
  }
  std::vector<reflect::sanitize::core::member_witness> members;
  members.reserve(current.members_.size());
  for (const member& entry : current.members_) {
    members.push_back(reflect::sanitize::core::member_witness{
        current.witness_offset(entry.key_offset), entry.key_length,
        entry.value_index});
  }
  const reflect::sanitize::core::dom_witness witness{
      std::span<const reflect::sanitize::core::node_witness>{nodes},
      std::span<const std::uint32_t>{current.elements_},
      std::span<const reflect::sanitize::core::member_witness>{members},
      current.witness_text_size(),
      current.root_,
  };
  reflect::sanitize::runtime::check_dom_witness(witness, site_id);
}
#endif

class value {
 public:
  value() noexcept = default;
  value(const value& other) noexcept
      : control_(other.control_), node_(other.node_) {
    if (control_ != nullptr) {
      document::retain_control_ref(control_);
    }
  }
  value(value&& other) noexcept
      : control_(other.control_), node_(other.node_) {
    other.control_ = nullptr;
    other.node_ = nullptr;
  }
  value& operator=(const value& other) noexcept {
    if (this != &other) {
      if (control_ != nullptr) {
        document::release_control_ref(control_);
      }
      control_ = other.control_;
      node_ = other.node_;
      if (control_ != nullptr) {
        document::retain_control_ref(control_);
      }
    }
    return *this;
  }
  value& operator=(value&& other) noexcept {
    if (this != &other) {
      if (control_ != nullptr) {
        document::release_control_ref(control_);
      }
      control_ = other.control_;
      node_ = other.node_;
      other.control_ = nullptr;
      other.node_ = nullptr;
    }
    return *this;
  }
  ~value() {
    if (control_ != nullptr) {
      document::release_control_ref(control_);
    }
  }

  // True for handles that refer to a stored document node; false for
  // default-constructed handles and lookups that produce no node.
  bool valid() const noexcept;
  bool failed() const noexcept { return !valid(); }
  kind type() const noexcept;
  bool is_null() const noexcept;
  bool is_bool() const noexcept;
  bool is_int64() const noexcept;
  bool is_integer() const noexcept { return is_int64(); }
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

  // Checked accessors. Kind mismatches report type_mismatch with an empty
  // path and messages "expected boolean", "expected integer", "expected
  // number", "expected string", "expected unsigned integer", "expected
  // array", or "expected object"; default and failed handles are null and
  // therefore report type_mismatch. get_int64 requires kind::integer;
  // get_uint64 accepts non-negative integers and unsigned integer lexemes
  // stored as lazy floating ranges (the DOM stores values above int64_t as
  // floating); negative values other than the lexical "-0" and fractional or
  // exponent lexemes report type_mismatch, and values above uint64_t report
  // out_of_range ("integer out of range"). Narrow signed and unsigned
  // getters range-check after get_int64/get_uint64 and report out_of_range
  // ("integer out of range"). get_double accepts integer or floating storage
  // and reports number_out_of_range ("number out of range") for non-finite
  // low-level values. get_array and get_object return the checked handle.
  // All errors have offset, line, and column 0. get_string returns a view
  // valid while the owning document is alive.
  result<bool> get_bool() const;
  result<std::int64_t> get_int64() const;
  result<std::int32_t> get_int32() const;
  result<std::int16_t> get_int16() const;
  result<std::int8_t> get_int8() const;
  result<std::uint64_t> get_uint64() const;
  result<std::uint32_t> get_uint32() const;
  result<std::uint16_t> get_uint16() const;
  result<std::uint8_t> get_uint8() const;
  result<double> get_double() const;
  result<std::string_view> get_string() const;
  result<value> get_array() const;
  result<value> get_object() const;

  std::size_t size() const noexcept;
  bool empty() const noexcept;
  bool contains(std::string_view key) const noexcept;

  value operator[](std::string_view key) const noexcept;
  template <std::size_t N>
  REFLECT_ALWAYS_INLINE value operator[](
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
  array_view elements() const noexcept;
  object_view members() const noexcept;
  object_view items() const noexcept;

 private:
  friend class document;
  friend class builder;
  friend class array_view;
  friend class object_view;
  friend struct detail::value_access;

  REFLECT_ALWAYS_INLINE value(document::control* control,
                                     std::uint32_t index) noexcept {
    if (control != nullptr &&
        control->valid.load(std::memory_order_acquire)) {
      const document::storage* const data = control->data;
      if (data != nullptr &&
          static_cast<std::size_t>(index) < data->nodes_.size()) {
        control_ = control;
        node_ = &data->nodes_[index];
        document::retain_control_ref(control_);
      }
    }
  }

  REFLECT_ALWAYS_INLINE value(document::control* control,
                                     const document::node* node) noexcept {
    if (control != nullptr && node != nullptr &&
        control->valid.load(std::memory_order_acquire)) {
      control_ = control;
      node_ = node;
      document::retain_control_ref(control_);
    }
  }

  // Callers already observed the control's valid state and checked the node
  // belongs to its immutable storage. Skips the duplicate acquire load and
  // index bounds check while retaining the handle reference.
  REFLECT_ALWAYS_INLINE static value from_live(
      document::control* control, const document::node* node) noexcept {
    value out;
    out.control_ = control;
    out.node_ = node;
    document::retain_control_ref(control);
    return out;
  }

  REFLECT_ALWAYS_INLINE bool alive() const noexcept {
    return control_ != nullptr && node_ != nullptr &&
           control_->valid.load(std::memory_order_acquire);
  }

  REFLECT_ALWAYS_INLINE const document::node* raw() const noexcept {
    return alive() ? node_ : nullptr;
  }
  REFLECT_ALWAYS_INLINE std::string_view string_view_for(
      std::uint32_t offset, std::uint32_t length) const noexcept;
  REFLECT_ALWAYS_INLINE std::string_view key_view(
      const document::member& member) const noexcept;
  const document::member* find_member(std::string_view key) const noexcept;
  template <std::size_t FixedSize>
  value find_key_fixed(const char* key_data) const noexcept;

  document::control* control_ = nullptr;
  const document::node* node_ = nullptr;
};

// Member entry produced by object_view iteration.
struct member_view {
  std::string_view key;
  reflect::engine::value value;
};

// Non-owning iteration view over an array value. For non-array values and
// invalid handles the view is empty. Element handles refer to the same
// document and depend on its lifetime.
class array_view {
 public:
  class iterator {
   public:
    value operator*() const noexcept { return container_[index_]; }
    iterator& operator++() noexcept {
      ++index_;
      return *this;
    }
    bool operator==(const iterator& other) const noexcept {
      return index_ == other.index_;
    }
    bool operator!=(const iterator& other) const noexcept {
      return !(*this == other);
    }

   private:
    friend class array_view;
    iterator(value container, std::size_t index) noexcept
        : container_(container), index_(index) {}
    value container_;
    std::size_t index_ = 0;
  };

  array_view() noexcept = default;
  iterator begin() const noexcept { return iterator{container_, 0}; }
  iterator end() const noexcept { return iterator{container_, valid_size()}; }
  std::size_t size() const noexcept { return valid_size(); }
  bool empty() const noexcept { return valid_size() == 0; }

 private:
  std::size_t valid_size() const noexcept {
    return container_.alive() && container_.is_array() ? size_ : 0;
  }

 public:

 private:
  friend class value;
  array_view(value container, std::size_t size) noexcept
      : container_(container), size_(size) {}
  value container_;
  std::size_t size_ = 0;
};

// Non-owning iteration view over an object value. For non-object values and
// invalid handles the view is empty. Members are visited in stored order,
// preserving duplicate keys in low-level documents.
class object_view {
 public:
  class iterator {
   public:
    member_view operator*() const noexcept {
      return member_view{container_.key_at(index_),
                         container_[std::size_t{index_}]};
    }
    iterator& operator++() noexcept {
      ++index_;
      return *this;
    }
    bool operator==(const iterator& other) const noexcept {
      return index_ == other.index_;
    }
    bool operator!=(const iterator& other) const noexcept {
      return !(*this == other);
    }

   private:
    friend class object_view;
    iterator(value container, std::size_t index) noexcept
        : container_(container), index_(index) {}
    value container_;
    std::size_t index_ = 0;
  };

  object_view() noexcept = default;
  iterator begin() const noexcept { return iterator{container_, 0}; }
  iterator end() const noexcept { return iterator{container_, valid_size()}; }
  std::size_t size() const noexcept { return valid_size(); }
  bool empty() const noexcept { return valid_size() == 0; }

 private:
  std::size_t valid_size() const noexcept {
    return container_.alive() && container_.is_object() ? size_ : 0;
  }

 public:

 private:
  friend class value;
  object_view(value container, std::size_t size) noexcept
      : container_(container), size_(size) {}
  value container_;
  std::size_t size_ = 0;
};

namespace detail {

// Internal traversal view used by the serializer. Container bounds are
// validated once when the view is created; element offsets and child indexes
// keep the same fallback behavior as value::operator[] and value::key_at.
struct value_access {
  struct container {
    document::control* control = nullptr;
    std::uint32_t base = 0;
    std::uint32_t count = 0;
    bool valid = false;
  };

  // Borrowed document source view, empty for owned documents and invalid
  // handles. Serializers use it to detect destination aliasing before
  // clearing the output buffer.
  REFLECT_ALWAYS_INLINE static std::string_view borrowed_source(
      const document& doc) noexcept {
    return doc.data().borrowed_source_;
  }

  REFLECT_ALWAYS_INLINE static std::string_view borrowed_source(
      const value& input) noexcept {
    return input.alive() ? input.control_->data->borrowed_source_
                         : std::string_view{};
  }

  REFLECT_ALWAYS_INLINE static container array_children(
      const value& input) noexcept {
    container out;
    const auto* node = input.raw();
    if (node == nullptr || node->type != kind::array) {
      return out;
    }
    out.control = input.control_;
    out.base = node->data.range.offset;
    out.count = node->data.range.length;
    const std::size_t total = input.control_->data->elements_.size();
    out.valid = !(out.base > total || out.count > total - out.base);
    return out;
  }

  REFLECT_ALWAYS_INLINE static container object_children(
      const value& input) noexcept {
    container out;
    const auto* node = input.raw();
    if (node == nullptr || node->type != kind::object) {
      return out;
    }
    out.control = input.control_;
    out.base = node->data.range.offset;
    out.count = node->data.range.length;
    const std::size_t total = input.control_->data->members_.size();
    out.valid = !(out.base > total || out.count > total - out.base);
    return out;
  }

  REFLECT_ALWAYS_INLINE static value array_child(
      const container& view, std::size_t index) noexcept {
    if (!view.valid || index >= view.count) {
      return {};
    }
    const document::storage* const data = view.control->data;
    const std::uint32_t child = data->elements_[view.base + index];
    if (child >= data->nodes_.size()) {
      return {};
    }
    return value{view.control, child};
  }

  REFLECT_ALWAYS_INLINE static value object_child(
      const container& view, std::size_t index) noexcept {
    if (!view.valid || index >= view.count) {
      return {};
    }
    const document::storage* const data = view.control->data;
    const std::uint32_t child =
        data->members_[view.base + index].value_index;
    if (child >= data->nodes_.size()) {
      return {};
    }
    return value{view.control, child};
  }

  REFLECT_ALWAYS_INLINE static std::string_view object_key(
      const container& view, std::size_t index) noexcept {
    if (!view.valid || index >= view.count) {
      return {};
    }
    const document::storage* const data = view.control->data;
    const document::member& member = data->members_[view.base + index];
    if (member.key_length == 0) {
      return {};
    }
    return data->resolve_text(member.key_offset, member.key_length);
  }

  REFLECT_ALWAYS_INLINE static bool bool_of(const value& input) noexcept {
    const auto* node = input.raw();
    return node != nullptr && node->flag;
  }

  REFLECT_ALWAYS_INLINE static std::int64_t int_of(
      const value& input) noexcept {
    const auto* node = input.raw();
    return node != nullptr ? node->data.integer : std::int64_t{0};
  }

  REFLECT_ALWAYS_INLINE static double double_of(const value& input) noexcept {
    const auto* node = input.raw();
    if (node == nullptr) {
      return 0.0;
    }
    if (node->flag) {
      const std::string_view raw = input.string_view_for(
          node->data.range.offset, node->data.range.length);
      return raw.empty() ? 0.0 : detail::decode_double_token(raw);
    }
    return node->data.floating;
  }

  REFLECT_ALWAYS_INLINE static std::string_view string_of(
      const value& input) noexcept {
    const auto* node = input.raw();
    if (node == nullptr) {
      return {};
    }
    return input.string_view_for(node->data.range.offset,
                                 node->data.range.length);
  }
};

}  // namespace detail

namespace detail {

[[nodiscard]] inline std::unexpected<error> checked_access_failure(
    error_code code, std::string_view message) {
  return std::unexpected<error>{
      error{0, std::string{message}, code, 0, 0, {}}};
}

template <class Int>
[[nodiscard]] inline result<Int> narrow_signed_integer(
    result<std::int64_t> raw) {
  if (!raw) {
    return std::unexpected<error>{std::move(raw.error())};
  }
  if (*raw < static_cast<std::int64_t>(std::numeric_limits<Int>::min()) ||
      *raw > static_cast<std::int64_t>(std::numeric_limits<Int>::max())) {
    return checked_access_failure(error_code::out_of_range,
                                  "integer out of range");
  }
  return static_cast<Int>(*raw);
}

template <class Int>
[[nodiscard]] inline result<Int> narrow_unsigned_integer(
    result<std::uint64_t> raw) {
  if (!raw) {
    return std::unexpected<error>{std::move(raw.error())};
  }
  if (*raw > static_cast<std::uint64_t>(std::numeric_limits<Int>::max())) {
    return checked_access_failure(error_code::out_of_range,
                                  "integer out of range");
  }
  return static_cast<Int>(*raw);
}

}  // namespace detail

class builder {
 public:
  builder();
  // Reuses the node, element, member, and text capacity of `storage` and
  // resets its contents before building. Callers that parse repeatedly into
  // one document slot avoid reallocating its structural vectors.
  void adopt(document&& storage);
  // Moves the in-progress document out without finishing it. The builder is
  // left empty; parser fallbacks use this to preserve reusable capacity.
  document release_document();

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
  // offset. String ranges created with make_string_range, make_double_range,
  // and push_member_range refer to this arena and stay valid while the
  // document is alive, including across moves.
  std::uint32_t bind_source(std::string_view source);
  // References source bytes from the document without copying them. Unescaped
  // string, key, and raw number ranges refer directly to `source`; escaped and
  // decoded text still uses the document text arena. The caller must keep
  // `source` alive and unmodified until the document is destroyed. Sources of
  // external_offset_flag bytes or more fall back to bind_source().
  std::uint32_t bind_source_external(std::string_view source);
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
  // Drops member entries appended at or after mark. Marks beyond the current
  // member count are ignored.
  void truncate_members(std::size_t mark) noexcept;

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

REFLECT_ALWAYS_INLINE std::string_view value::string_view_for(
    std::uint32_t offset, std::uint32_t length) const noexcept {
  if (!alive()) {
    return {};
  }
  return control_->data->resolve_text(offset, length);
}

REFLECT_ALWAYS_INLINE std::string_view value::key_view(
    const document::member& member) const noexcept {
  return string_view_for(member.key_offset, member.key_length);
}

inline const document::member* value::find_member(
    std::string_view key) const noexcept {
  const auto* node = raw();
  if (node == nullptr || node->type != kind::object) {
    return nullptr;
  }
  const document::storage* const data = control_->data;
  const auto base = static_cast<std::size_t>(node->data.range.offset);
  const auto count = node->data.range.length;
  const std::size_t total = data->members_.size();
  if (count == 0 || base > total || count > total - base) {
    return nullptr;
  }
  const auto* entries = data->members_.data() + base;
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
  for (std::uint32_t i = 0; i < count; ++i) {
    const auto& member = entries[i];
    if (member.key_length != key_size) {
      continue;
    }
    const char* const stored =
        data->resolve_text_pointer(member.key_offset, member.key_length);
    if (stored == nullptr) {
      continue;
    }
    if (stored[0] == first &&
        detail::key_bytes_equal(stored, key.data(), key_size)) {
      return &member;
    }
  }
  return nullptr;
}

template <std::size_t FixedSize>
REFLECT_ALWAYS_INLINE value value::find_key_fixed(
    const char* key_data) const noexcept {
  const auto* node = raw();
  if (node == nullptr || node->type != kind::object) {
    return {};
  }
  document::control* const ctrl = control_;
  const document::storage* const data = ctrl->data;
  const std::size_t total = data->members_.size();
  const std::size_t base = node->data.range.offset;
  const auto count = node->data.range.length;
  const document::node* const nodes = data->nodes_.data();
  const std::size_t node_total = data->nodes_.size();
  if (count != 0 && base <= total &&
      static_cast<std::size_t>(count) <= total - base) {
    const auto* const entries = data->members_.data() + base;
    for (std::uint32_t i = 0; i < count; ++i) {
      const auto& member = entries[i];
      if (member.key_length != FixedSize) {
        continue;
      }
      if constexpr (FixedSize == 0) {
        if (member.value_index < node_total) {
          return from_live(ctrl, nodes + member.value_index);
        }
        return {};
      } else {
        const char* const stored =
            data->resolve_text_pointer(member.key_offset, member.key_length);
        if (stored == nullptr) {
          continue;
        }
        if (detail::key_bytes_equal_fixed<FixedSize>(stored, key_data)) {
          if (member.value_index < node_total) {
            return from_live(ctrl, nodes + member.value_index);
          }
          return {};
        }
      }
    }
  }
  // Valid object handles resolve missing keys to the stored null node.
  if (node_total != 0) {
    return from_live(ctrl, nodes);
  }
  return {};
}

inline bool value::valid() const noexcept {
  return raw() != nullptr;
}

REFLECT_ALWAYS_INLINE kind value::type() const noexcept {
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

REFLECT_ALWAYS_INLINE bool value::is_array() const noexcept {
  return type() == kind::array;
}

REFLECT_ALWAYS_INLINE bool value::is_object() const noexcept {
  return type() == kind::object;
}

REFLECT_ALWAYS_INLINE bool value::as_bool() const noexcept {
  const auto* node = raw();
  return node != nullptr && node->type == kind::boolean && node->flag;
}

REFLECT_ALWAYS_INLINE std::int64_t value::as_int64() const noexcept {
  const auto* node = raw();
  return node != nullptr && node->type == kind::integer ? node->data.integer : 0;
}

REFLECT_ALWAYS_INLINE double value::as_double() const noexcept {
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

REFLECT_ALWAYS_INLINE std::string_view value::as_string() const noexcept {
  const auto* node = raw();
  if (node == nullptr || node->type != kind::string) {
    return {};
  }
  return string_view_for(node->data.range.offset, node->data.range.length);
}

inline result<bool> value::get_bool() const {
  if (!is_bool()) {
    return detail::checked_access_failure(error_code::type_mismatch,
                                          "expected boolean");
  }
  return as_bool();
}

inline result<std::int64_t> value::get_int64() const {
  if (!is_int64()) {
    return detail::checked_access_failure(error_code::type_mismatch,
                                          "expected integer");
  }
  return as_int64();
}

inline result<double> value::get_double() const {
  if (!is_number()) {
    return detail::checked_access_failure(error_code::type_mismatch,
                                          "expected number");
  }
  const double parsed = as_double();
  if (!std::isfinite(parsed)) {
    return detail::checked_access_failure(error_code::number_out_of_range,
                                          "number out of range");
  }
  return parsed;
}

inline result<std::string_view> value::get_string() const {
  if (!is_string()) {
    return detail::checked_access_failure(error_code::type_mismatch,
                                          "expected string");
  }
  return as_string();
}

inline result<std::uint64_t> value::get_uint64() const {
  const auto* node = raw();
  if (node != nullptr && node->type == kind::integer) {
    if (node->data.integer < 0) {
      return detail::checked_access_failure(error_code::type_mismatch,
                                            "expected unsigned integer");
    }
    return static_cast<std::uint64_t>(node->data.integer);
  }
  if (node != nullptr && node->type == kind::floating && node->flag) {
    const std::string_view text =
        string_view_for(node->data.range.offset, node->data.range.length);
    if (!text.empty() && text.front() == '-') {
      if (text.size() == 2 && text[1] == '0') {
        return std::uint64_t{0};
      }
      return detail::checked_access_failure(error_code::type_mismatch,
                                            "expected unsigned integer");
    }
    if (!text.empty() && text.front() >= '0' && text.front() <= '9') {
      bool digits_only = true;
      for (const char c : text) {
        if (c < '0' || c > '9') {
          digits_only = false;
          break;
        }
      }
      if (digits_only) {
        std::uint64_t parsed = 0;
        const char* const begin = text.data();
        const char* const end = begin + text.size();
        const auto converted = std::from_chars(begin, end, parsed, 10);
        if (converted.ec == std::errc{} && converted.ptr == end) {
          return parsed;
        }
        if (converted.ec == std::errc::result_out_of_range) {
          return detail::checked_access_failure(error_code::out_of_range,
                                                "integer out of range");
        }
      }
    }
  }
  return detail::checked_access_failure(error_code::type_mismatch,
                                        "expected unsigned integer");
}

inline result<std::int32_t> value::get_int32() const {
  return detail::narrow_signed_integer<std::int32_t>(get_int64());
}

inline result<std::int16_t> value::get_int16() const {
  return detail::narrow_signed_integer<std::int16_t>(get_int64());
}

inline result<std::int8_t> value::get_int8() const {
  return detail::narrow_signed_integer<std::int8_t>(get_int64());
}

inline result<std::uint32_t> value::get_uint32() const {
  return detail::narrow_unsigned_integer<std::uint32_t>(get_uint64());
}

inline result<std::uint16_t> value::get_uint16() const {
  return detail::narrow_unsigned_integer<std::uint16_t>(get_uint64());
}

inline result<std::uint8_t> value::get_uint8() const {
  return detail::narrow_unsigned_integer<std::uint8_t>(get_uint64());
}

inline result<value> value::get_array() const {
  if (!is_array()) {
    return detail::checked_access_failure(error_code::type_mismatch,
                                          "expected array");
  }
  return *this;
}

inline result<value> value::get_object() const {
  if (!is_object()) {
    return detail::checked_access_failure(error_code::type_mismatch,
                                          "expected object");
  }
  return *this;
}

REFLECT_ALWAYS_INLINE std::size_t value::size() const noexcept {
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
    const document::storage* const data = control_->data;
    const std::size_t node_total = data->nodes_.size();
    if (static_cast<std::size_t>(member->value_index) < node_total) {
      return from_live(control_, data->nodes_.data() + member->value_index);
    }
    return {};
  }
  const auto* node = raw();
  if (node == nullptr || node->type != kind::object) {
    return {};
  }
  return value{control_, std::uint32_t{0}};
}

REFLECT_ALWAYS_INLINE value value::operator[](std::size_t index) const noexcept {
  const auto* node = raw();
  if (node == nullptr) {
    return {};
  }
  const document::storage* const data = control_->data;
  if (node->type == kind::array) {
    const std::size_t base = node->data.range.offset;
    const std::size_t count = node->data.range.length;
    const std::size_t total = data->elements_.size();
    if (index >= count || base > total || count > total - base) {
      return {};
    }
    return value{control_, data->elements_[base + index]};
  }
  if (node->type == kind::object) {
    const std::size_t base = node->data.range.offset;
    const std::size_t count = node->data.range.length;
    const std::size_t total = data->members_.size();
    if (index >= count || base > total || count > total - base) {
      return {};
    }
    return value{control_, data->members_[base + index].value_index};
  }
  return {};
}

REFLECT_ALWAYS_INLINE std::string_view value::key_at(std::size_t index) const noexcept {
  const auto* node = raw();
  if (node == nullptr || node->type != kind::object) {
    return {};
  }
  const document::storage* const data = control_->data;
  const std::size_t base = node->data.range.offset;
  const std::size_t count = node->data.range.length;
  const std::size_t total = data->members_.size();
  if (index >= count || base > total || count > total - base) {
    return {};
  }
  return key_view(data->members_[base + index]);
}

inline std::optional<value> value::find(std::string_view key) const noexcept {
  if (const auto* member = find_member(key)) {
    return value{control_, member->value_index};
  }
  return std::nullopt;
}

inline array_view value::elements() const noexcept {
  if (is_array()) {
    return array_view{*this, size()};
  }
  return {};
}

inline object_view value::members() const noexcept {
  if (is_object()) {
    return object_view{*this, size()};
  }
  return {};
}

inline object_view value::items() const noexcept {
  return members();
}

inline value document::root() const noexcept {
  if (active_control_ == nullptr ||
      !active_control_->valid.load(std::memory_order_acquire)) {
    return {};
  }
  const storage* const current = active_control_->data;
  if (current == nullptr ||
      static_cast<std::size_t>(current->root_) >= current->nodes_.size()) {
    return {};
  }
  return value::from_live(active_control_,
                          current->nodes_.data() + current->root_);
}

inline std::size_t document::node_count() const noexcept {
  const storage* const current = storage_ptr();
  return current != nullptr ? current->nodes_.size() : std::size_t{0};
}

inline std::size_t document::capacity() const noexcept {
  const storage* const current = storage_ptr();
  return current != nullptr ? current->nodes_.capacity() : std::size_t{0};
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
REFLECT_ALWAYS_INLINE value document::operator[](
    const char (&key)[N]) const noexcept {
  return root()[key];
}

inline value document::operator[](std::size_t index) const noexcept {
  return root()[index];
}

inline std::string_view document::key_at(std::size_t index) const noexcept {
  return root().key_at(index);
}

inline std::optional<value> document::find(std::string_view key) const noexcept {
  return root().find(key);
}

inline array_view document::elements() const noexcept {
  return root().elements();
}

inline object_view document::members() const noexcept {
  return root().members();
}

inline object_view document::items() const noexcept {
  return root().items();
}

template <std::integral I>
  requires(!std::same_as<std::remove_cv_t<I>, bool> &&
           !std::same_as<std::remove_cv_t<I>, char>)
value document::operator[](I index) const noexcept {
  return (*this)[static_cast<std::size_t>(index)];
}

inline bool document::is_null() const noexcept {
  return root().is_null();
}

inline bool document::is_bool() const noexcept {
  return root().is_bool();
}

inline bool document::is_int64() const noexcept {
  return root().is_int64();
}

inline bool document::is_integer() const noexcept {
  return root().is_integer();
}

inline bool document::is_double() const noexcept {
  return root().is_double();
}

inline bool document::is_number() const noexcept {
  return root().is_number();
}

inline bool document::is_string() const noexcept {
  return root().is_string();
}

inline bool document::is_array() const noexcept {
  return root().is_array();
}

inline bool document::is_object() const noexcept {
  return root().is_object();
}

inline bool document::is_scalar() const noexcept {
  return root().is_scalar();
}

inline std::optional<reflect::engine::number_type> document::number_type()
    const noexcept {
  return root().number_type();
}

inline std::optional<reflect::engine::number_type> document::get_number_type()
    const noexcept {
  return root().number_type();
}

inline bool document::is_number_type(
    reflect::engine::number_type expected) const noexcept {
  return root().is_number_type(expected);
}

inline bool document::is_negative() const noexcept {
  return root().is_negative();
}

inline bool document::as_bool() const noexcept {
  return root().as_bool();
}

inline std::int64_t document::as_int64() const noexcept {
  return root().as_int64();
}

inline double document::as_double() const noexcept {
  return root().as_double();
}

inline std::string_view document::as_string() const noexcept {
  return root().as_string();
}

inline result<bool> document::get_bool() const {
  return root().get_bool();
}

inline result<std::int64_t> document::get_int64() const {
  return root().get_int64();
}

inline result<std::int32_t> document::get_int32() const {
  return root().get_int32();
}

inline result<std::int16_t> document::get_int16() const {
  return root().get_int16();
}

inline result<std::int8_t> document::get_int8() const {
  return root().get_int8();
}

inline result<std::uint64_t> document::get_uint64() const {
  return root().get_uint64();
}

inline result<std::uint32_t> document::get_uint32() const {
  return root().get_uint32();
}

inline result<std::uint16_t> document::get_uint16() const {
  return root().get_uint16();
}

inline result<std::uint8_t> document::get_uint8() const {
  return root().get_uint8();
}

inline result<double> document::get_double() const {
  return root().get_double();
}

inline result<std::string_view> document::get_string() const {
  return root().get_string();
}

inline result<value> document::get_array() const {
  return root().get_array();
}

inline result<value> document::get_object() const {
  return root().get_object();
}

inline builder::builder() = default;

inline void builder::adopt(document&& storage) {
  doc_.release_state();
  document::control* const incoming = storage.active_control_;
  if (incoming != nullptr) {
    if (incoming->refs.load(std::memory_order_acquire) == 1U) {
      storage.active_control_ = nullptr;
      doc_.active_control_ = incoming;
      incoming->valid.store(false, std::memory_order_release);
      document::storage& data = *incoming->data;
      data.clear_contents();
      data.nodes_.push_back(document::node{});
    } else {
      incoming->valid.store(false, std::memory_order_release);
      storage.active_control_ = nullptr;
      document::release_control_ref(incoming);
      doc_.build_storage_ = document::acquire_storage();
      doc_.build_storage_->nodes_.push_back(document::node{});
    }
  } else if (storage.build_storage_ != nullptr) {
    doc_.build_storage_ = storage.build_storage_;
    storage.build_storage_ = nullptr;
    document::storage& data = *doc_.build_storage_;
    data.clear_contents();
    data.nodes_.push_back(document::node{});
  } else {
    doc_.build_storage_ = document::acquire_storage();
    doc_.build_storage_->nodes_.push_back(document::node{});
  }
}

inline document builder::release_document() {
  const document::storage* const current = doc_.storage_ptr();
  if (current != nullptr && !current->nodes_.empty()) {
    doc_.publish_control();
  }
  document out = std::move(doc_);
  doc_ = document{};
  return out;
}

inline void builder::reserve(std::size_t nodes, std::size_t text_bytes,
                             std::size_t elements, std::size_t members) {
  if (nodes > detail::max_document_storage) {
    throw std::length_error(detail::builder_node_limit_message);
  }
  if (text_bytes > detail::max_document_storage) {
    throw std::length_error(detail::builder_text_limit_message);
  }
  if (elements > detail::max_document_storage) {
    throw std::length_error(detail::builder_element_limit_message);
  }
  if (members > detail::max_document_storage) {
    throw std::length_error(detail::builder_member_limit_message);
  }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(0, nodes);
  sanitize_size(0, text_bytes);
  sanitize_size(0, elements);
  sanitize_size(0, members);
#endif
  if (nodes > doc_.data().nodes_.capacity()) {
    doc_.data().nodes_.reserve(nodes);
  }
  if (text_bytes > doc_.data().text_.capacity()) {
    doc_.data().text_.reserve(text_bytes);
  }
  if (elements > doc_.data().elements_.capacity()) {
    doc_.data().elements_.reserve(elements);
  }
  if (members > doc_.data().members_.capacity()) {
    doc_.data().members_.reserve(members);
  }
}

REFLECT_ALWAYS_INLINE std::uint32_t builder::push(document::node node) {
  if (doc_.data().nodes_.empty()) {
    REFLECT_ENGINE_INDETERMINATE document::node placeholder;
    placeholder.data.integer = 0;
    placeholder.type = kind::null_value;
    placeholder.flag = false;
    doc_.data().nodes_.push_back(placeholder);
  }
  doc_.data().nodes_.push_back(node);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  reflect::sanitize::runtime::check_builder_node_index_witness(
      doc_.data().nodes_.size(), doc_.data().nodes_.size() - 1U,
      reflect::sanitize::runtime::site_engine_builder_push);
#endif
  return static_cast<std::uint32_t>(doc_.data().nodes_.size() - 1);
}

REFLECT_ALWAYS_INLINE std::uint32_t builder::make_null() {
  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.integer = 0;
  node.type = kind::null_value;
  node.flag = false;
  return push(node);
}

REFLECT_ALWAYS_INLINE std::uint32_t builder::make_bool(bool value) {
  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.integer = 0;
  node.type = kind::boolean;
  node.flag = value;
  return push(node);
}

REFLECT_ALWAYS_INLINE std::uint32_t builder::make_int64(std::int64_t value) {
  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.integer = value;
  node.type = kind::integer;
  node.flag = false;
  return push(node);
}

REFLECT_ALWAYS_INLINE std::uint32_t builder::make_double(double value) {
  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.floating = value;
  node.type = kind::floating;
  node.flag = false;
  return push(node);
}

REFLECT_ALWAYS_INLINE std::uint32_t builder::make_double_range(std::uint32_t offset,
                                                std::uint32_t length) {
  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.range.offset = offset;
  node.data.range.length = length;
  node.type = kind::floating;
  node.flag = true;
  return push(node);
}

inline std::uint32_t builder::make_string(std::string_view value) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.data().text_.size(), value.size());
#endif
  const auto offset = static_cast<std::uint32_t>(doc_.data().text_.size());
  detail::append_arena_text(doc_.data().text_, value);

  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(value.size());
  node.type = kind::string;
  node.flag = false;
  return push(node);
}

inline std::uint32_t builder::make_array(std::vector<std::uint32_t> elements) {
  detail::check_builder_storage(doc_.data().elements_.size(), elements.size(),
                                detail::builder_element_limit_message);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.data().elements_.size(), elements.size());
#endif
  const auto offset = static_cast<std::uint32_t>(doc_.data().elements_.size());
  const auto count = elements.size();
  detail::reserve_for_append(doc_.data().elements_, count);
  if (!elements.empty()) {
    doc_.data().elements_.insert(doc_.data().elements_.end(), elements.begin(),
                          elements.end());
  }

  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  node.type = kind::array;
  node.flag = false;
  return push(node);
}

inline std::uint32_t builder::make_object(std::vector<object_entry> members) {
  detail::check_builder_storage(doc_.data().members_.size(), members.size(),
                                detail::builder_member_limit_message);
  const auto offset = static_cast<std::uint32_t>(doc_.data().members_.size());
  const char* const text_begin =
      doc_.data().text_.empty() ? nullptr : doc_.data().text_.data();
  const char* const text_end =
      text_begin == nullptr ? nullptr : text_begin + doc_.data().text_.size();
  std::size_t key_bytes = 0;
  bool aliased = false;
  for (const auto& entry : members) {
    detail::check_builder_storage(key_bytes, entry.key.size(),
                                  detail::builder_text_limit_message);
    key_bytes += entry.key.size();
    aliased = aliased ||
              detail::aliases_text(entry.key, text_begin, text_end);
  }
  detail::check_builder_storage(doc_.data().text_.size(), key_bytes,
                                detail::builder_text_limit_message);
  std::vector<std::string> staged_keys;
  if (aliased) {
    staged_keys.reserve(members.size());
    for (const auto& entry : members) {
      staged_keys.emplace_back(entry.key);
    }
  }
  detail::reserve_for_append(doc_.data().members_, members.size());
  detail::reserve_for_append(doc_.data().text_, key_bytes);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.data().members_.size(), members.size());
  sanitize_size(doc_.data().text_.size(), key_bytes);
#endif
  for (std::size_t index = 0; index < members.size(); ++index) {
    const std::string_view key =
        aliased ? std::string_view{staged_keys[index]}
                : members[index].key;
    const auto key_offset = static_cast<std::uint32_t>(doc_.data().text_.size());
    detail::append_arena_text(doc_.data().text_, key);
    document::member member;
    member.key_offset = key_offset;
    member.key_length = static_cast<std::uint32_t>(key.size());
    member.value_index = members[index].value;
    doc_.data().members_.push_back(member);
  }

  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(members.size());
  node.type = kind::object;
  node.flag = false;
  return push(node);
}

inline std::uint32_t builder::make_array_from(const std::uint32_t* elements,
                                              std::size_t count) {
  if (elements == nullptr) {
    count = 0;
  }
  detail::check_builder_storage(doc_.data().elements_.size(), count,
                                detail::builder_element_limit_message);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.data().elements_.size(), count);
#endif
  const auto offset = static_cast<std::uint32_t>(doc_.data().elements_.size());
  detail::reserve_for_append(doc_.data().elements_, count);
  if (count != 0) {
    doc_.data().elements_.insert(doc_.data().elements_.end(), elements, elements + count);
  }

  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  node.type = kind::array;
  node.flag = false;
  return push(node);
}

inline std::uint32_t builder::make_object_from(const object_entry* members,
                                               std::size_t count) {
  if (members == nullptr) {
    count = 0;
  }
  detail::check_builder_storage(doc_.data().members_.size(), count,
                                detail::builder_member_limit_message);
  const auto offset = static_cast<std::uint32_t>(doc_.data().members_.size());
  const char* const text_begin =
      doc_.data().text_.empty() ? nullptr : doc_.data().text_.data();
  const char* const text_end =
      text_begin == nullptr ? nullptr : text_begin + doc_.data().text_.size();
  std::size_t key_bytes = 0;
  bool aliased = false;
  for (std::size_t i = 0; i < count; ++i) {
    detail::check_builder_storage(key_bytes, members[i].key.size(),
                                  detail::builder_text_limit_message);
    key_bytes += members[i].key.size();
    aliased = aliased ||
              detail::aliases_text(members[i].key, text_begin, text_end);
  }
  detail::check_builder_storage(doc_.data().text_.size(), key_bytes,
                                detail::builder_text_limit_message);
  std::vector<std::string> staged_keys;
  if (aliased) {
    staged_keys.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
      staged_keys.emplace_back(members[i].key);
    }
  }
  detail::reserve_for_append(doc_.data().members_, count);
  detail::reserve_for_append(doc_.data().text_, key_bytes);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.data().members_.size(), count);
  sanitize_size(doc_.data().text_.size(), key_bytes);
#endif
  for (std::size_t i = 0; i < count; ++i) {
    const std::string_view key =
        aliased ? std::string_view{staged_keys[i]} : members[i].key;
    const auto key_offset = static_cast<std::uint32_t>(doc_.data().text_.size());
    detail::append_arena_text(doc_.data().text_, key);
    document::member member;
    member.key_offset = key_offset;
    member.key_length = static_cast<std::uint32_t>(key.size());
    member.value_index = members[i].value;
    doc_.data().members_.push_back(member);
  }

  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  node.type = kind::object;
  node.flag = false;
  return push(node);
}

inline std::uint32_t builder::bind_source(std::string_view source) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.data().text_.size(), source.size());
#endif
  const auto base = static_cast<std::uint32_t>(doc_.data().text_.size());
  detail::append_arena_text(doc_.data().text_, source);
  return base;
}

inline std::uint32_t builder::bind_source_external(std::string_view source) {
  if (source.size() >= document::external_offset_flag) {
    return bind_source(source);
  }
  document::storage& storage = doc_.data();
  const char* const text_begin =
      storage.text_.empty() ? nullptr : storage.text_.data();
  const char* const text_end =
      text_begin == nullptr ? nullptr : text_begin + storage.text_.size();
  if (detail::aliases_text(source, text_begin, text_end)) {
    // A view into the builder's own text arena cannot stay borrowed: growing
    // the arena would reallocate and dangle it. Copy it into the arena
    // instead, preserving the bytes and returning an arena base offset.
    return bind_source(source);
  }
  if (storage.text_external_ &&
      (storage.borrowed_source_.data() != source.data() ||
       storage.borrowed_source_.size() != source.size())) {
    // A document has a single external source. Preserve ranges already bound
    // to the previous source and copy this new source into the text arena.
    return bind_source(source);
  }
  storage.borrowed_source_ = source;
  storage.text_external_ = true;
  return document::external_offset_flag;
}

REFLECT_ALWAYS_INLINE std::uint32_t builder::make_string_range(std::uint32_t offset,
                                                std::uint32_t length) {
  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.range.offset = offset;
  node.data.range.length = length;
  node.type = kind::string;
  node.flag = false;
  return push(node);
}

inline std::uint32_t builder::append_text(std::string_view text) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.data().text_.size(), text.size());
#endif
  const auto offset = static_cast<std::uint32_t>(doc_.data().text_.size());
  detail::append_arena_text(doc_.data().text_, text);
  return offset;
}

inline std::string_view builder::text_view(std::uint32_t offset,
                                           std::uint32_t length) const noexcept {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  reflect::sanitize::runtime::check_text_range_witness(
      doc_.data().witness_text_size(), doc_.data().witness_offset(offset), length,
      reflect::sanitize::runtime::site_engine_builder_text_view);
#endif
  return doc_.data().resolve_text(offset, length);
}

REFLECT_ALWAYS_INLINE std::size_t builder::element_mark() const noexcept {
  return doc_.data().elements_.size();
}

REFLECT_ALWAYS_INLINE void builder::push_element(std::uint32_t index) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.data().elements_.size(), 1);
#endif
  doc_.data().elements_.push_back(index);
}

REFLECT_ALWAYS_INLINE std::uint32_t builder::element_at(std::size_t index) const noexcept {
  return index < doc_.data().elements_.size() ? doc_.data().elements_[index] : 0;
}

REFLECT_ALWAYS_INLINE std::uint32_t builder::make_array_since(std::size_t mark) {
  if (mark > detail::max_document_storage ||
      doc_.data().elements_.size() > detail::max_document_storage) {
    throw std::length_error(detail::builder_element_limit_message);
  }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_mark(mark, doc_.data().elements_.size(), true);
#endif
  const auto offset = static_cast<std::uint32_t>(mark);
  const std::size_t count =
      mark <= doc_.data().elements_.size() ? doc_.data().elements_.size() - mark : 0;
  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  node.type = kind::array;
  node.flag = false;
  return push(node);
}

REFLECT_ALWAYS_INLINE std::size_t builder::member_mark() const noexcept {
  return doc_.data().members_.size();
}

inline void builder::push_member(std::string_view key, std::uint32_t value) {
  detail::check_builder_storage(doc_.data().text_.size(), key.size(),
                                detail::builder_text_limit_message);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.data().text_.size(), key.size());
  sanitize_size(doc_.data().members_.size(), 1);
#endif
  const auto key_offset = static_cast<std::uint32_t>(doc_.data().text_.size());
  detail::append_arena_text(doc_.data().text_, key);
  document::member entry;
  entry.key_offset = key_offset;
  entry.key_length = static_cast<std::uint32_t>(key.size());
  entry.value_index = value;
  doc_.data().members_.push_back(entry);
}

REFLECT_ALWAYS_INLINE void builder::push_member_range(std::uint32_t key_offset,
                                       std::uint32_t key_length,
                                       std::uint32_t value) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.data().members_.size(), 1);
#endif
  document::member entry;
  entry.key_offset = key_offset;
  entry.key_length = key_length;
  entry.value_index = value;
  doc_.data().members_.push_back(entry);
}

REFLECT_ALWAYS_INLINE void builder::truncate_members(std::size_t mark) noexcept {
  if (mark <= doc_.data().members_.size()) {
    doc_.data().members_.resize(mark);
  }
}

REFLECT_ALWAYS_INLINE std::uint32_t builder::make_object_since(std::size_t mark) {
  if (mark > detail::max_document_storage ||
      doc_.data().members_.size() > detail::max_document_storage) {
    throw std::length_error(detail::builder_member_limit_message);
  }
  if (doc_.data().text_.size() > detail::max_document_storage) {
    throw std::length_error(detail::builder_text_limit_message);
  }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_mark(mark, doc_.data().members_.size(), false);
#endif
  const auto offset = static_cast<std::uint32_t>(mark);
  const std::size_t count =
      mark <= doc_.data().members_.size() ? doc_.data().members_.size() - mark : 0;
  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  node.type = kind::object;
  node.flag = false;
  return push(node);
}

REFLECT_ALWAYS_INLINE std::size_t builder::member_count() const noexcept {
  return doc_.data().members_.size();
}

REFLECT_ALWAYS_INLINE std::uint32_t builder::make_object_from_ranges(
    const range_entry* entries, std::size_t count) {
  if (entries == nullptr) {
    count = 0;
  }
  detail::check_builder_storage(doc_.data().members_.size(), count,
                                detail::builder_member_limit_message);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  sanitize_size(doc_.data().members_.size(), count);
#endif
  const auto offset = static_cast<std::uint32_t>(doc_.data().members_.size());
  detail::reserve_for_append(doc_.data().members_, count);
  for (std::size_t i = 0; i < count; ++i) {
    document::member entry;
    entry.key_offset = entries[i].key_offset;
    entry.key_length = entries[i].key_length;
    entry.value_index = entries[i].value_index;
    doc_.data().members_.push_back(entry);
  }
  REFLECT_ENGINE_INDETERMINATE document::node node;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  node.type = kind::object;
  node.flag = false;
  return push(node);
}

inline std::string_view builder::member_key(std::size_t index) const noexcept {
  if (index >= doc_.data().members_.size()) {
    return {};
  }
  const document::member& entry = doc_.data().members_[index];
  return doc_.data().resolve_text(entry.key_offset, entry.key_length);
}

inline bool builder::member_key_equals(std::size_t index, const char* bytes,
                                       std::size_t length) const noexcept {
  if (index >= doc_.data().members_.size()) {
    return false;
  }
  const document::member& entry = doc_.data().members_[index];
  if (entry.key_length != length) {
    return false;
  }
  if (length == 0) {
    return true;
  }
  if (bytes == nullptr) {
    return false;
  }
  const std::string_view existing =
      doc_.data().resolve_text(entry.key_offset, entry.key_length);
  if (existing.size() != length) {
    return false;
  }
  return std::memcmp(existing.data(), bytes, length) == 0;
}

REFLECT_ALWAYS_INLINE std::size_t builder::find_member_duplicate(
    std::size_t begin, std::size_t end, std::uint32_t key_offset,
    std::uint32_t key_length) const noexcept {
  if (begin >= end || end > doc_.data().members_.size()) {
    return end;
  }
  if (key_length == 0) {
    const document::member* const entries = doc_.data().members_.data();
    for (std::size_t index = begin; index < end; ++index) {
      if (entries[index].key_length == 0) {
        return index;
      }
    }
    return end;
  }
  const std::string_view key = doc_.data().resolve_text(key_offset, key_length);
  if (key.size() != key_length) {
    return end;
  }
  const document::member* const entries = doc_.data().members_.data();
  for (std::size_t index = begin; index < end; ++index) {
    const document::member& entry = entries[index];
    if (entry.key_length != key_length) {
      continue;
    }
    const std::string_view existing =
        doc_.data().resolve_text(entry.key_offset, entry.key_length);
    if (existing.size() != key_length) {
      continue;
    }
    if (std::memcmp(existing.data(), key.data(), key_length) == 0) {
      return index;
    }
  }
  return end;
}

REFLECT_ALWAYS_INLINE bool builder::text_range_equals(
    std::uint32_t left_offset, std::uint32_t left_length,
    std::uint32_t right_offset, std::uint32_t right_length) const noexcept {
  if (left_length != right_length) {
    return false;
  }
  if (left_length == 0) {
    return true;
  }
  const std::string_view left = doc_.data().resolve_text(left_offset, left_length);
  if (left.size() != left_length) {
    return false;
  }
  const std::string_view right = doc_.data().resolve_text(right_offset, right_length);
  if (right.size() != right_length) {
    return false;
  }
  return std::memcmp(left.data(), right.data(), left_length) == 0;
}

REFLECT_ALWAYS_INLINE std::uint32_t builder::member_key_offset(std::size_t index) const noexcept {
  return index < doc_.data().members_.size() ? doc_.data().members_[index].key_offset : 0;
}

inline std::uint32_t builder::member_key_length(std::size_t index) const noexcept {
  return index < doc_.data().members_.size() ? doc_.data().members_[index].key_length : 0;
}

inline std::uint32_t builder::member_value_index(std::size_t index) const noexcept {
  return index < doc_.data().members_.size() ? doc_.data().members_[index].value_index : 0;
}

inline void builder::set_member_value_index(std::size_t index,
                                            std::uint32_t value) noexcept {
  if (index < doc_.data().members_.size()) {
    doc_.data().members_[index].value_index = value;
  }
}

inline document builder::finish(std::uint32_t root_index) {
  detail::check_builder_storage(doc_.data().nodes_.size(), 0,
                                detail::builder_node_limit_message);
  detail::check_builder_storage(doc_.data().text_.size(), 0,
                                detail::builder_text_limit_message);
  detail::check_builder_storage(doc_.data().elements_.size(), 0,
                                detail::builder_element_limit_message);
  detail::check_builder_storage(doc_.data().members_.size(), 0,
                                detail::builder_member_limit_message);
  if (doc_.data().nodes_.empty()) {
    REFLECT_ENGINE_INDETERMINATE document::node placeholder;
    placeholder.data.integer = 0;
    placeholder.type = kind::null_value;
    placeholder.flag = false;
    doc_.data().nodes_.push_back(placeholder);
  }
  doc_.data().root_ = root_index < doc_.data().nodes_.size() ? root_index : 0;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  doc_.sanitize_dom(reflect::sanitize::runtime::site_engine_builder_finish);
#endif
  doc_.publish_control();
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
