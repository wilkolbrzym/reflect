module;

#if defined(__GNUC__) || defined(__clang__)
#define REFLECT_NOINLINE [[gnu::noinline]]
#define REFLECT_ALWAYS_INLINE [[gnu::always_inline]] inline
#define REFLECT_COLD [[gnu::cold]]
#elif defined(_MSC_VER)
#define REFLECT_NOINLINE __declspec(noinline)
#define REFLECT_ALWAYS_INLINE __forceinline
#define REFLECT_COLD
#else
#define REFLECT_NOINLINE
#define REFLECT_ALWAYS_INLINE inline
#define REFLECT_COLD
#endif

#include <atomic>
#include <bit>
#include <charconv>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <new>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

export module reflect.json.ondemand;

import reflect.engine;
import reflect.engine.format;
import reflect.engine.reflection;
import reflect.json.scanner;
import reflect.json.pointer;
import reflect.simd;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
import reflect.sanitize.runtime;
#endif

export namespace reflect::json::ondemand {

class document;
class value;
class array_view;
class object_view;
class raw_json_string;
class object_lookup;

// Exact classification of a numeric token for the new typed integer APIs.
// Legacy kind()/is_int64()/is_double() keep their historical behavior, where
// integers outside int64 are reported as floating. number_type() instead
// reports the integer range so callers can discover uint64 values:
//   signed_integer   - integer lexeme in [-2^63, 2^63 - 1]
//   unsigned_integer - integer lexeme in [2^63, 2^64 - 1]
//   floating_point   - lexeme with fraction/exponent, or integer outside
//                      both 64-bit ranges (converted through double)
enum class number_type : std::uint8_t {
  signed_integer,
  unsigned_integer,
  floating_point,
};

namespace detail {
template <class T>
engine::result<T> read_ondemand(const value& input);
template <class T>
engine::result<T> read_token(const document* doc, std::uint32_t token_index);
struct value_access;
inline engine::result<value> resolve_pointer(const value& root,
                                             std::string_view pointer);

// Shared tape control metadata referenced by every handle. A document owns
// one control slot; handles refer to it by a packed slot-index/generation id.
// The control slot is never freed while its segment exists, so stale handles
// stay safe to inspect after a document is moved from, overwritten, or
// destroyed without any per-handle reference-count traffic. The owner pointer
// is updated by document moves and cleared before the owning document returns
// its slot to the free list; handles therefore follow moved storage and become
// deterministically invalid when their storage is overwritten or destroyed.
// Slot reuse bumps the slot generation, so a stale handle id can never match
// a later document that occupies the same slot.
inline constexpr std::size_t tape_control_segment_size = 64;
inline constexpr std::size_t tape_control_max_segments = 4096;
inline constexpr std::size_t tape_control_max_slots =
    tape_control_segment_size * tape_control_max_segments;
inline constexpr std::size_t tape_control_index_bits = 18;
inline constexpr std::uint64_t tape_control_index_mask =
    (std::uint64_t{1} << tape_control_index_bits) - 1U;
inline constexpr std::uint64_t tape_control_generation_limit =
    std::uint64_t{1} << (64U - tape_control_index_bits);
inline constexpr std::uint32_t tape_control_no_slot = 0xFFFFFFFFU;

struct tape_control_slot {
  std::atomic<std::uint64_t> generation{0};
  std::atomic<const document*> owner{nullptr};
  std::uint32_t next_free = tape_control_no_slot;
};

struct tape_control_segment {
  std::array<tape_control_slot, tape_control_segment_size> slots{};
};

inline std::array<std::atomic<tape_control_segment*>, tape_control_max_segments>
    tape_control_segments{};

struct tape_control_pool_state {
  std::atomic_flag lock = ATOMIC_FLAG_INIT;
  std::uint32_t free_head = tape_control_no_slot;
  std::uint32_t next_index = 0;
};

inline tape_control_pool_state& tape_control_pool() noexcept {
  static tape_control_pool_state state;
  return state;
}

struct tape_control_pool_guard {
  explicit tape_control_pool_guard(tape_control_pool_state& target) noexcept
      : pool(target) {
    while (pool.lock.test_and_set(std::memory_order_acquire)) {
    }
  }
  ~tape_control_pool_guard() {
    pool.lock.clear(std::memory_order_release);
  }
  tape_control_pool_guard(const tape_control_pool_guard&) = delete;
  tape_control_pool_guard& operator=(const tape_control_pool_guard&) = delete;
  tape_control_pool_state& pool;
};

inline tape_control_slot* tape_control_slot_at(
    std::uint32_t index) noexcept {
  const tape_control_segment* const segment =
      tape_control_segments[index / tape_control_segment_size].load(
          std::memory_order_acquire);
  if (segment == nullptr) {
    return nullptr;
  }
  return const_cast<tape_control_slot*>(
      &segment->slots[index % tape_control_segment_size]);
}

inline std::uint64_t pack_tape_control(std::uint32_t index,
                                       std::uint64_t generation) noexcept {
  return (generation << tape_control_index_bits) |
         static_cast<std::uint64_t>(index);
}

inline std::uint32_t tape_control_index(std::uint64_t id) noexcept {
  return static_cast<std::uint32_t>(id & tape_control_index_mask);
}

inline std::uint64_t tape_control_generation(std::uint64_t id) noexcept {
  return id >> tape_control_index_bits;
}

inline std::uint64_t acquire_tape_control(const document* owner) {
  tape_control_pool_state& pool = tape_control_pool();
  tape_control_pool_guard guard{pool};
  std::uint32_t index = pool.free_head;
  tape_control_slot* slot = nullptr;
  if (index != tape_control_no_slot) {
    slot = tape_control_slot_at(index);
    pool.free_head = slot->next_free;
    slot->next_free = tape_control_no_slot;
  } else {
    if (pool.next_index >= tape_control_max_slots) {
      throw std::bad_alloc{};
    }
    index = pool.next_index;
    const std::size_t segment_index = index / tape_control_segment_size;
    if (tape_control_segments[segment_index].load(std::memory_order_relaxed) ==
        nullptr) {
      tape_control_segment* const segment = new tape_control_segment{};
      tape_control_segments[segment_index].store(
          segment, std::memory_order_release);
    }
    ++pool.next_index;
    slot = tape_control_slot_at(index);
  }
  std::uint64_t generation =
      slot->generation.load(std::memory_order_relaxed) + 1U;
  if (generation >= tape_control_generation_limit) {
    generation = 1U;
  }
  slot->generation.store(generation, std::memory_order_release);
  slot->owner.store(owner, std::memory_order_release);
  return pack_tape_control(index, generation);
}

inline void bind_tape_control(std::uint64_t id, const document* owner) noexcept {
  if (id == 0) {
    return;
  }
  tape_control_slot* const slot = tape_control_slot_at(tape_control_index(id));
  if (slot != nullptr) {
    slot->owner.store(owner, std::memory_order_release);
  }
}

inline void release_tape_control(std::uint64_t id) noexcept {
  if (id == 0) {
    return;
  }
  const std::uint32_t index = tape_control_index(id);
  tape_control_slot* const slot = tape_control_slot_at(index);
  if (slot == nullptr) {
    return;
  }
  slot->owner.store(nullptr, std::memory_order_release);
  tape_control_pool_state& pool = tape_control_pool();
  tape_control_pool_guard guard{pool};
  slot->next_free = pool.free_head;
  pool.free_head = index;
}

inline const document* tape_control_owner(std::uint64_t id) noexcept {
  if (id == 0) {
    return nullptr;
  }
  const std::uint64_t generation = tape_control_generation(id);
  tape_control_slot* const slot = tape_control_slot_at(tape_control_index(id));
  if (slot == nullptr) {
    return nullptr;
  }
  if (slot->generation.load(std::memory_order_acquire) != generation) {
    return nullptr;
  }
  const document* const owner = slot->owner.load(std::memory_order_acquire);
  if (owner == nullptr ||
      slot->generation.load(std::memory_order_acquire) != generation) {
    return nullptr;
  }
  return owner;
}

// Trivially copyable handle reference to a document control slot. Copying or
// destroying a handle does not touch shared state, matching the lifetime
// semantics of the previous retained-control handles while keeping hot tape
// traversal free of atomic reference-count updates.
struct tape_ref {
  std::uint64_t control_ = 0;

  tape_ref() noexcept = default;
  explicit tape_ref(std::uint64_t control) noexcept : control_(control) {}

  const document* doc() const noexcept {
    return tape_control_owner(control_);
  }
};
}

namespace detail {

// Local always-inline wrappers: scanner::token's helper methods live in an
// imported module and are not inlined by GCC without LTO, so hot tape loops
// inspect the token kind directly instead.
REFLECT_ALWAYS_INLINE bool token_is_container(
    const scanner::token& item) noexcept {
  return item.kind == scanner::token_kind::array ||
         item.kind == scanner::token_kind::object;
}

REFLECT_ALWAYS_INLINE bool token_is_string(
    const scanner::token& item) noexcept {
  return item.kind == scanner::token_kind::string ||
         item.kind == scanner::token_kind::string_escaped;
}

template <class T>
inline constexpr bool unsupported = false;

template <class T>
constexpr auto reflect_fields(const T&) = delete;

template <class T>
constexpr auto reflect_bases(const T&) = delete;

template <class T>
using bare_t = std::remove_cvref_t<T>;

template <class T>
struct optional_traits : std::false_type {};

template <class T>
struct optional_traits<std::optional<T>> : std::true_type {
  using value_type = T;
};

template <class T>
inline constexpr bool is_optional_v = optional_traits<T>::value;

template <class T>
struct vector_traits : std::false_type {};

template <class T, class Allocator>
struct vector_traits<std::vector<T, Allocator>> : std::true_type {
  using value_type = T;
};

template <class T>
inline constexpr bool is_vector_v = vector_traits<T>::value;

template <class T>
struct array_traits : std::false_type {};

template <class T, std::size_t N>
struct array_traits<std::array<T, N>> : std::true_type {
  using value_type = T;
};

template <class T>
inline constexpr bool is_array_v = array_traits<T>::value;

template <class T>
struct pair_traits : std::false_type {};

template <class A, class B>
struct pair_traits<std::pair<A, B>> : std::true_type {};

template <class T>
inline constexpr bool is_pair_v = pair_traits<T>::value;

template <class T>
struct tuple_traits : std::false_type {};

template <class... Ts>
struct tuple_traits<std::tuple<Ts...>> : std::true_type {};

template <class T>
inline constexpr bool is_tuple_v = tuple_traits<T>::value;

template <class T>
inline constexpr bool is_fixed_sequence_v =
    is_array_v<T> || is_pair_v<T> || is_tuple_v<T>;

template <class T>
inline constexpr bool is_fast_scalar_v =
    std::is_same_v<T, bool> || std::is_integral_v<T> ||
    std::is_floating_point_v<T> || std::is_same_v<T, std::string> ||
    std::is_same_v<T, std::string_view>;

template <class T>
struct map_traits : std::false_type {};

template <class Key, class Mapped, class Compare, class Allocator>
struct map_traits<std::map<Key, Mapped, Compare, Allocator>> : std::true_type {
  using key_type = Key;
  using mapped_type = Mapped;
};

template <class Key, class Mapped, class Hash, class Equal, class Allocator>
struct map_traits<std::unordered_map<Key, Mapped, Hash, Equal, Allocator>>
    : std::true_type {
  using key_type = Key;
  using mapped_type = Mapped;
};

template <class T>
inline constexpr bool is_map_v = map_traits<T>::value;

template <class T>
inline constexpr bool is_string_key_v =
    std::is_same_v<bare_t<T>, std::string> ||
    std::is_same_v<bare_t<T>, std::string_view>;

template <class E>
concept has_enum_table = std::is_enum_v<E> && requires(const E& value_ref) {
  reflect_enum(value_ref);
};

template <class E>
const auto& enum_table() {
  static const auto entries = reflect_enum(E{});
  return entries;
}

template <std::size_t... Index, class Function>
void for_each_index_impl(Function&& function, std::index_sequence<Index...>) {
  (function(std::integral_constant<std::size_t, Index>{}), ...);
}

template <std::size_t Count, class Function>
void for_each_index(Function&& function) {
  for_each_index_impl(std::forward<Function>(function),
                      std::make_index_sequence<Count>{});
}

template <class T>
concept reflectable = requires(const T& value_ref) { reflect_fields(value_ref); };

template <class T>
concept has_bases = requires(const T& value_ref) { reflect_bases(value_ref); };

template <class Pointer>
struct member_value {};

template <class M, class C>
struct member_value<M C::*> {
  using type = M;
};

// Typed support mirrors reflect.engine.reflection, including inherited and
// diamond base traversal, so both DOM and on-demand paths accept the same
// type set.
template <class T>
consteval bool reflection_supported() {
  return engine::detail::reflection_supported<T>();
}

template <class T>
inline constexpr bool reflection_supported_v =
    engine::detail::reflection_supported_v<T>;

template <class T>
consteval std::string_view unsupported_type_message() {
  return __PRETTY_FUNCTION__;
}

template <class Parent, class Member>
consteval std::string_view unsupported_field_message() {
  return __PRETTY_FUNCTION__;
}

template <class T, class Descriptor>
using field_member_t =
    std::remove_cvref_t<decltype(std::declval<T&>().*(
        std::declval<const Descriptor&>().member))>;

template <class T, class Tuple, std::size_t I>
constexpr std::uint64_t required_field_bit() {
  using descriptor_type = std::tuple_element_t<I, Tuple>;
  return is_optional_v<field_member_t<T, descriptor_type>>
             ? 0ULL
             : (std::uint64_t{1} << I);
}

template <class T, class Tuple, std::size_t... Index>
constexpr std::uint64_t required_field_mask(std::index_sequence<Index...>) {
  return (required_field_bit<T, Tuple, Index>() | ... | 0ULL);
}

[[nodiscard]] inline std::unexpected<engine::error> failure(
    std::size_t offset, engine::error_code code, std::string message,
    std::string path = {}) {
  return std::unexpected<engine::error>{
      engine::error{offset, std::move(message), code, 0, 0, std::move(path)}};
}

inline std::string escape_pointer_token(std::string_view token) {
  return reflect::json::pointer::detail::escape_token(token);
}

inline bool has_fraction_or_exponent(std::string_view lexeme) noexcept {
  for (const char c : lexeme) {
    if (c == '.' || c == 'e' || c == 'E') {
      return true;
    }
  }
  return false;
}

// Short decimal integer parse for validated number tokens. Handles the full
// signed 64-bit range with an inline digit loop so hot on-demand reads do not
// cross the module boundary for the SIMD digit core.
REFLECT_ALWAYS_INLINE bool parse_i64_ascii_short(
    const char* data, std::size_t size, std::int64_t& out) noexcept {
  if (size == 0) {
    return false;
  }
  std::size_t index = 0;
  bool negative = false;
  if (data[0] == '-') {
    negative = true;
    index = 1;
    if (size == 1) {
      return false;
    }
  }
  const std::size_t digits = size - index;
  if (digits > 19) {
    return false;
  }
  if (digits <= 4) {
    std::uint32_t value = 0;
    for (std::size_t i = index; i < size; ++i) {
      const unsigned int digit = static_cast<unsigned int>(
          static_cast<unsigned char>(data[i] - '0'));
      if (digit > 9U) {
        return false;
      }
      value = value * 10U + digit;
    }
    out = negative ? -static_cast<std::int64_t>(value)
                   : static_cast<std::int64_t>(value);
    return true;
  }
  std::uint64_t value = 0;
  if (digits <= 18) {
    for (std::size_t i = index; i < size; ++i) {
      const unsigned char digit =
          static_cast<unsigned char>(data[i] - '0');
      if (digit > 9U) {
        return false;
      }
      value = value * 10U + digit;
    }
  } else {
    constexpr std::uint64_t positive_limit =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    constexpr std::uint64_t negative_limit = positive_limit + 1ULL;
    const std::uint64_t limit = negative ? negative_limit : positive_limit;
    for (std::size_t i = index; i < size; ++i) {
      const unsigned char digit =
          static_cast<unsigned char>(data[i] - '0');
      if (digit > 9U) {
        return false;
      }
      if (value > (limit - digit) / 10U) {
        return false;
      }
      value = value * 10U + digit;
    }
  }
  if (negative) {
    if (value == static_cast<std::uint64_t>(
                     std::numeric_limits<std::int64_t>::max()) +
                     1ULL) {
      out = std::numeric_limits<std::int64_t>::min();
    } else {
      out = -static_cast<std::int64_t>(value);
    }
  } else {
    out = static_cast<std::int64_t>(value);
  }
  return true;
}

inline bool parse_u64_lexeme(std::string_view lexeme,
                             std::uint64_t& out) noexcept {
  if (lexeme.empty() || lexeme.size() > 20) {
    return false;
  }
  std::uint64_t value = 0;
  const bool check_overflow = lexeme.size() > 19;
  for (const char c : lexeme) {
    if (c < '0' || c > '9') {
      return false;
    }
    const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
    if (check_overflow &&
        value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
      return false;
    }
    value = value * 10 + digit;
  }
  out = value;
  return true;
}

inline std::optional<number_type> classify_number_lexeme(
    std::string_view lexeme) noexcept {
  if (lexeme.empty()) {
    return std::nullopt;
  }
  std::int64_t signed_value = 0;
  if (parse_i64_ascii_short(lexeme.data(), lexeme.size(), signed_value)) {
    return number_type::signed_integer;
  }
  if (has_fraction_or_exponent(lexeme)) {
    return number_type::floating_point;
  }
  if (lexeme.front() == '-') {
    return number_type::floating_point;
  }
  std::uint64_t unsigned_value = 0;
  if (parse_u64_lexeme(lexeme, unsigned_value)) {
    return number_type::unsigned_integer;
  }
  return number_type::floating_point;
}

// Short byte equality used for interning-free desktop field names. Avoids a
// libc memcmp call for the common 1..16 byte key case with exact or
// overlapping loads.
REFLECT_ALWAYS_INLINE bool bytes_equal(const char* left,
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

// Compile-time-sized key comparison for the common literal member lookup.
template <std::size_t Size>
REFLECT_ALWAYS_INLINE bool bytes_equal_fixed(const char* left,
                                                     const char* right) noexcept {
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

// Loads a compile-time-sized key once so literal comparisons in object scans
// compare against register values instead of re-reading the key on every
// member. Sizes above 16 keep using bytes_equal_fixed/memcmp directly.
template <std::size_t Size>
struct fixed_key_words {
  std::uint64_t first = 0;
  std::uint64_t second = 0;
};

template <std::size_t Size>
REFLECT_ALWAYS_INLINE fixed_key_words<Size> load_fixed_key(
    const char* data) noexcept {
  fixed_key_words<Size> out;
  if constexpr (Size == 1) {
    out.first = static_cast<unsigned char>(data[0]);
  } else if constexpr (Size == 2) {
    std::uint16_t value = 0;
    std::memcpy(&value, data, 2);
    out.first = value;
  } else if constexpr (Size == 3) {
    std::uint16_t value = 0;
    std::memcpy(&value, data, 2);
    out.first = static_cast<std::uint64_t>(value) |
                (static_cast<std::uint64_t>(
                     static_cast<unsigned char>(data[2]))
                 << 16U);
  } else if constexpr (Size == 4) {
    std::uint32_t value = 0;
    std::memcpy(&value, data, 4);
    out.first = value;
  } else if constexpr (Size == 8) {
    std::uint64_t value = 0;
    std::memcpy(&value, data, 8);
    out.first = value;
  } else if constexpr (Size > 4 && Size < 8) {
    std::uint32_t low = 0;
    std::uint32_t high = 0;
    std::memcpy(&low, data, 4);
    std::memcpy(&high, data + Size - 4, 4);
    out.first = (static_cast<std::uint64_t>(high) << 32U) | low;
  } else if constexpr (Size > 8 && Size <= 16) {
    std::memcpy(&out.first, data, 8);
    std::memcpy(&out.second, data + Size - 8, 8);
  }
  return out;
}

// Deterministic key hash for the on-demand object lookup cache. Reads only
// the exact key bytes (never past the end) so caller-owned string_views and
// unpadded input slices are both safe. Equal byte strings always hash equal.
REFLECT_ALWAYS_INLINE std::uint32_t hash_key_bytes(
    const char* data, std::size_t size) noexcept {
  constexpr std::uint64_t mix_constant = 0xbf58476d1ce4e5b9ULL;
  if (size <= 8) {
    std::uint64_t word = 0;
    if (size >= 4) {
      std::uint32_t low = 0;
      std::uint32_t high = 0;
      std::memcpy(&low, data, 4);
      std::memcpy(&high, data + size - 4, 4);
      word = (static_cast<std::uint64_t>(high) << 32) | low;
    } else {
      for (std::size_t index = 0; index < size; ++index) {
        word |= static_cast<std::uint64_t>(
                    static_cast<unsigned char>(data[index]))
                << (8U * index);
      }
    }
    word ^= (static_cast<std::uint64_t>(size) << 56) ^
            (static_cast<std::uint64_t>(size) << 40);
    word ^= word >> 23;
    word *= mix_constant;
    word ^= word >> 29;
    return static_cast<std::uint32_t>((word >> 32) ^ word);
  }
  std::uint64_t hash = 0x9e3779b97f4a7c15ULL ^
                       static_cast<std::uint64_t>(size);
  std::size_t offset = 0;
  while (offset + 8 <= size) {
    std::uint64_t word = 0;
    std::memcpy(&word, data + offset, 8);
    hash ^= word;
    hash ^= hash >> 23;
    hash *= mix_constant;
    hash ^= hash >> 29;
    offset += 8;
  }
  if (offset < size) {
    std::uint64_t word = 0;
    std::memcpy(&word, data + size - 8, 8);
    hash ^= word;
    hash ^= hash >> 23;
    hash *= mix_constant;
    hash ^= hash >> 29;
  }
  return static_cast<std::uint32_t>((hash >> 32) ^ hash);
}

// Cached per-type field lookup metadata. Built once per descriptor tuple on
// first typed extraction, then reused by both the direct reader and the tape
// reader. Structs with up to 64 fields get a first-character dispatch; names
// sharing a first byte use a deterministic hash table instead of a linear
// scan. Collision metadata copies names once and checks them exactly per
// object so dynamic reflect_fields hooks keep the linear fallback when live
// names differ from the cached snapshot.
struct field_metadata {
  static constexpr std::uint8_t no_field = 0xFF;
  static constexpr std::size_t max_fields = 64;
  static constexpr std::size_t hash_table_size = 128;
  static constexpr std::size_t hash_table_mask = hash_table_size - 1;
  std::array<std::int8_t, 256> unique_first{};
  std::int8_t first_empty = -1;
  std::array<std::uint64_t, max_fields> name_shapes{};
  std::array<std::uint32_t, max_fields> name_offsets{};
  std::array<std::uint32_t, max_fields> name_lengths{};
  std::string names_bytes;
  std::array<std::uint8_t, hash_table_size> hash_slots{};
  std::size_t count = 0;
  bool has_collisions = false;
  bool usable = false;
};

inline std::uint64_t field_name_shape(std::string_view name) noexcept {
  const std::uint64_t first =
      name.empty() ? 0ULL
                   : static_cast<std::uint64_t>(
                         static_cast<unsigned char>(name.front()));
  return (static_cast<std::uint64_t>(name.size()) << 8U) | first;
}

inline std::uint64_t field_name_hash(std::string_view name) noexcept {
  std::uint64_t hash =
      14695981039346656037ULL ^ static_cast<std::uint64_t>(name.size());
  for (const char c : name) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 1099511628211ULL;
  }
  hash ^= hash >> 33U;
  hash *= 0xff51afd7ed558ccdULL;
  hash ^= hash >> 33U;
  return hash;
}

template <class Tuple, std::size_t... Index>
field_metadata build_field_metadata(const Tuple& descriptors,
                                    std::index_sequence<Index...>) {
  field_metadata meta;
  meta.unique_first.fill(-1);
  meta.hash_slots.fill(field_metadata::no_field);
  meta.count = sizeof...(Index);
  constexpr std::size_t count = sizeof...(Index);
  if constexpr (count <= field_metadata::max_fields) {
    const std::array<std::string_view, count> names{
        std::get<Index>(descriptors).name...};
    meta.usable = true;
    for (std::size_t i = 0; i < count; ++i) {
      const std::string_view name = names[i];
      meta.name_shapes[i] = field_name_shape(name);
      if (name.empty()) {
        if (meta.first_empty < 0) {
          meta.first_empty = static_cast<std::int8_t>(i);
        }
        continue;
      }
      const unsigned char first =
          static_cast<unsigned char>(name.front());
      const std::int8_t slot = meta.unique_first[first];
      if (slot == -1) {
        meta.unique_first[first] = static_cast<std::int8_t>(i);
      } else if (slot >= 0) {
        meta.unique_first[first] = -2;
        meta.has_collisions = true;
      }
    }
    if (meta.has_collisions) {
      std::size_t total_bytes = 0;
      for (const std::string_view name : names) {
        total_bytes += name.size();
      }
      meta.names_bytes.reserve(total_bytes);
      for (std::size_t i = 0; i < count; ++i) {
        const std::string_view name = names[i];
        meta.name_offsets[i] =
            static_cast<std::uint32_t>(meta.names_bytes.size());
        meta.name_lengths[i] = static_cast<std::uint32_t>(name.size());
        if (!name.empty()) {
          meta.names_bytes.append(name.data(), name.size());
        }
        std::size_t slot = static_cast<std::size_t>(
                               field_name_hash(name)) &
                           field_metadata::hash_table_mask;
        while (meta.hash_slots[slot] != field_metadata::no_field) {
          slot = (slot + 1U) & field_metadata::hash_table_mask;
        }
        meta.hash_slots[slot] = static_cast<std::uint8_t>(i);
      }
    }
  } else {
    meta.names_bytes.clear();
  }
  return meta;
}

template <class Tuple>
const field_metadata& metadata_for(const Tuple& descriptors) {
  static const field_metadata meta = build_field_metadata(
      descriptors, std::make_index_sequence<std::tuple_size_v<Tuple>>{});
  return meta;
}

template <class Tuple, std::size_t... Index>
std::array<std::string_view, sizeof...(Index)> collect_field_names(
    const Tuple& descriptors, std::index_sequence<Index...>) {
  return std::array<std::string_view, sizeof...(Index)>{
      std::get<Index>(descriptors).name...};
}

template <class Tuple>
auto collect_field_names(const Tuple& descriptors) {
  return collect_field_names(
      descriptors, std::make_index_sequence<std::tuple_size_v<Tuple>>{});
}

template <std::size_t Count>
inline bool field_names_match_metadata(
    const field_metadata& meta,
    const std::array<std::string_view, Count>& names) noexcept {
  if (!meta.usable || meta.count != Count) {
    return false;
  }
  for (std::size_t i = 0; i < Count; ++i) {
    if (field_name_shape(names[i]) != meta.name_shapes[i]) {
      return false;
    }
  }
  if (!meta.has_collisions) {
    return true;
  }
  for (std::size_t i = 0; i < Count; ++i) {
    const std::uint32_t length = meta.name_lengths[i];
    if (names[i].size() != length) {
      return false;
    }
    if (length != 0 &&
        !bytes_equal(names[i].data(),
                     meta.names_bytes.data() + meta.name_offsets[i], length)) {
      return false;
    }
  }
  return true;
}

template <std::size_t Count>
inline std::uint8_t lookup_field(
    const field_metadata& meta,
    const std::array<std::string_view, Count>& names, bool names_match,
    std::string_view key) noexcept {
  if constexpr (Count == 0) {
    static_cast<void>(meta);
    static_cast<void>(names);
    static_cast<void>(names_match);
    static_cast<void>(key);
    return field_metadata::no_field;
  } else {
    if (key.empty()) {
      if (names_match && meta.first_empty >= 0 &&
          static_cast<std::size_t>(meta.first_empty) < Count) {
        return static_cast<std::uint8_t>(meta.first_empty);
      }
      for (std::size_t i = 0; i < Count; ++i) {
        if (names[i].empty()) {
          return static_cast<std::uint8_t>(i);
        }
      }
      return field_metadata::no_field;
    }
    if (names_match) {
      const std::int8_t hint =
          meta.unique_first[static_cast<unsigned char>(key.front())];
      if (hint != -2) {
        if (hint < 0 || static_cast<std::size_t>(hint) >= Count) {
          return field_metadata::no_field;
        }
        const std::size_t index = static_cast<std::size_t>(hint);
        const std::string_view name = names[index];
        if (name.size() == key.size() && !name.empty() &&
            name.front() == key.front() &&
            bytes_equal(name.data(), key.data(), key.size())) {
          return static_cast<std::uint8_t>(index);
        }
        return field_metadata::no_field;
      }
      if (meta.has_collisions) {
        std::size_t slot = static_cast<std::size_t>(
                               field_name_hash(key)) &
                           field_metadata::hash_table_mask;
        for (;;) {
          const std::uint8_t index = meta.hash_slots[slot];
          if (index == field_metadata::no_field) {
            return field_metadata::no_field;
          }
          if (static_cast<std::size_t>(index) < Count) {
            const std::string_view name = names[index];
            if (name.size() == key.size() && !name.empty() &&
                name.front() == key.front() &&
                bytes_equal(name.data(), key.data(), key.size())) {
              return index;
            }
          }
          slot = (slot + 1U) & field_metadata::hash_table_mask;
        }
      }
    }
    for (std::size_t i = 0; i < Count; ++i) {
      const std::string_view name = names[i];
      if (name.size() == key.size() && !name.empty() &&
          name.front() == key.front() &&
          bytes_equal(name.data(), key.data(), key.size())) {
        return static_cast<std::uint8_t>(i);
      }
    }
    return field_metadata::no_field;
  }
}

template <class Function, std::size_t... Index>
bool dispatch_field_index(std::size_t index, Function&& function,
                          std::index_sequence<Index...>) {
  return ((index == Index
               ? (function(std::integral_constant<std::size_t, Index>{}),
                  true)
               : false) ||
          ...);
}

inline bool decimal_digit(char value) noexcept {
  return value >= '0' && value <= '9';
}

enum class out_of_range_magnitude : std::uint8_t {
  zero,
  overflow,
  underflow,
};

inline out_of_range_magnitude classify_out_of_range(
    std::string_view lexeme) noexcept {
  const std::size_t size = lexeme.size();
  std::size_t i = 0;
  if (i < size && lexeme[i] == '-') {
    ++i;
  }
  std::size_t integer_digits = 0;
  std::size_t first_significant = static_cast<std::size_t>(-1);
  std::size_t digit_position = 0;
  while (i < size && decimal_digit(lexeme[i])) {
    if (first_significant == static_cast<std::size_t>(-1) &&
        lexeme[i] != '0') {
      first_significant = digit_position;
    }
    ++digit_position;
    ++integer_digits;
    ++i;
  }
  if (i < size && lexeme[i] == '.') {
    ++i;
    while (i < size && decimal_digit(lexeme[i])) {
      if (first_significant == static_cast<std::size_t>(-1) &&
          lexeme[i] != '0') {
        first_significant = digit_position;
      }
      ++digit_position;
      ++i;
    }
  }
  if (first_significant == static_cast<std::size_t>(-1)) {
    return out_of_range_magnitude::zero;
  }
  std::int64_t exponent = 0;
  if (i < size && (lexeme[i] == 'e' || lexeme[i] == 'E')) {
    ++i;
    bool negative = false;
    if (i < size && (lexeme[i] == '+' || lexeme[i] == '-')) {
      negative = lexeme[i] == '-';
      ++i;
    }
    constexpr std::int64_t cap = 1000000000;
    while (i < size && decimal_digit(lexeme[i])) {
      if (exponent < cap) {
        exponent =
            exponent * 10 + static_cast<std::int64_t>(lexeme[i] - '0');
      }
      ++i;
    }
    if (negative) {
      exponent = -exponent;
    }
  }
  const std::int64_t order =
      static_cast<std::int64_t>(integer_digits) - 1 -
      static_cast<std::int64_t>(first_significant);
  return order + exponent >= 0 ? out_of_range_magnitude::overflow
                               : out_of_range_magnitude::underflow;
}

// Fast path for decimal tokens with up to 19 significant digits. The shared
// engine parser accumulates the mantissa with SWAR digit chunks and applies
// exact Eisel-Lemire scaling; anything it declines falls back to the general
// conversion routine so range and underflow policies stay unchanged.
inline bool fast_decimal_to_double(std::string_view text,
                                   double& out) noexcept {
  return engine::detail::parse_fast_decimal_token(text, out);
}

REFLECT_NOINLINE inline double parse_double_lexeme_slow(
    std::string_view lexeme) noexcept {
  std::int64_t integer = 0;
  if (parse_i64_ascii_short(lexeme.data(), lexeme.size(), integer)) {
    if (integer == 0 && lexeme.front() == '-') {
      return -0.0;
    }
    return static_cast<double>(integer);
  }
  double parsed = 0.0;
  const char* const first = lexeme.data();
  const char* const last = first + lexeme.size();
  const std::from_chars_result result =
      std::from_chars(first, last, parsed, std::chars_format::general);
  if (result.ec == std::errc{} && result.ptr == last) {
    return parsed;
  }
  if (result.ec == std::errc::result_out_of_range) {
    const bool negative = lexeme.front() == '-';
    const out_of_range_magnitude magnitude =
        classify_out_of_range(lexeme);
    if (magnitude == out_of_range_magnitude::overflow) {
      return negative ? -std::numeric_limits<double>::infinity()
                      : std::numeric_limits<double>::infinity();
    }
    return negative ? -0.0 : 0.0;
  }
  return 0.0;
}

inline double parse_double_lexeme(std::string_view lexeme) noexcept {
  if (lexeme.empty()) {
    return 0.0;
  }
  double fast = 0.0;
  if (fast_decimal_to_double(lexeme, fast)) {
    return fast;
  }
  return parse_double_lexeme_slow(lexeme);
}

// Strict UTF-8 validation for one non-ASCII sequence, matching the scanner's
// decoder (rejects overlong, surrogate, truncated, and out-of-range forms).
// Returns the sequence length in bytes or 0 when invalid.
REFLECT_ALWAYS_INLINE std::size_t utf8_sequence_length(
    const char* bytes, const char* end) noexcept {
  const unsigned char lead = static_cast<unsigned char>(*bytes);
  if (lead < 0xC2U || lead > 0xF4U) {
    return 0;
  }
  std::size_t length = 2;
  unsigned low = 0x80U;
  unsigned high = 0xBFU;
  if (lead >= 0xE0U) {
    length = 3;
    if (lead == 0xE0U) {
      low = 0xA0U;
    } else if (lead == 0xEDU) {
      high = 0x9FU;
    } else if (lead > 0xEFU) {
      length = 4;
      if (lead == 0xF0U) {
        low = 0x90U;
      } else if (lead == 0xF4U) {
        high = 0x8FU;
      }
    }
  }
  if (static_cast<std::size_t>(end - bytes) < length) {
    return 0;
  }
  const unsigned char second = static_cast<unsigned char>(bytes[1]);
  if (second < low || second > high) {
    return 0;
  }
  for (std::size_t offset = 2; offset < length; ++offset) {
    const unsigned char continuation =
        static_cast<unsigned char>(bytes[offset]);
    if ((continuation & 0xC0U) != 0x80U) {
      return 0;
    }
  }
  return length;
}

inline std::uint64_t special_string_bytes(std::uint64_t word) noexcept {
  constexpr std::uint64_t high = 0x8080808080808080ULL;
  constexpr std::uint64_t ones = 0x0101010101010101ULL;
  const std::uint64_t quote = word ^ 0x2222222222222222ULL;
  const std::uint64_t backslash = word ^ 0x5C5C5C5C5C5C5C5CULL;
  const std::uint64_t quote_hit = (quote - ones) & ~quote & high;
  const std::uint64_t slash_hit = (backslash - ones) & ~backslash & high;
  const std::uint64_t control_hit =
      (word - 0x2020202020202020ULL) & high;
  return (word & high) | control_hit | quote_hit | slash_hit;
}


// Single-pass typed reader over plain ASCII JSON. It accepts only inputs it
// can convert exactly and aborts on anything unusual; callers then rerun the
// full scanner/parser path so every diagnostic and policy stays unchanged.
class direct_reader {
 public:
  direct_reader(std::string_view input,
                const engine::format::parse_options& options) noexcept
      : data_{input.data()},
        size_{input.size()},
        max_depth_{engine::format::effective_max_depth(options)},
        validate_utf8_{options.validate_utf8} {}

  template <class T>
  REFLECT_ALWAYS_INLINE bool read(T& out) {
    return parse_value(out) && pos_ == size_;
  }

 private:
  REFLECT_ALWAYS_INLINE bool consume(char expected) noexcept {
    if (pos_ < size_ && data_[pos_] == expected) {
      ++pos_;
      return true;
    }
    return false;
  }

  REFLECT_ALWAYS_INLINE bool enter() noexcept {
    if (depth_ >= max_depth_) {
      return false;
    }
    ++depth_;
    return true;
  }

  REFLECT_ALWAYS_INLINE void leave() noexcept { --depth_; }

  REFLECT_ALWAYS_INLINE bool read_bool(bool& out) noexcept {
    const char* const cursor = data_ + pos_;
    if (size_ - pos_ >= 4U && cursor[0] == 't' && cursor[1] == 'r' &&
        cursor[2] == 'u' && cursor[3] == 'e') {
      pos_ += 4;
      out = true;
      return true;
    }
    if (size_ - pos_ >= 5U && cursor[0] == 'f' && cursor[1] == 'a' &&
        cursor[2] == 'l' && cursor[3] == 's' && cursor[4] == 'e') {
      pos_ += 5;
      out = false;
      return true;
    }
    return false;
  }

  REFLECT_ALWAYS_INLINE bool try_null() noexcept {
    const char* const cursor = data_ + pos_;
    if (size_ - pos_ >= 4U && cursor[0] == 'n' && cursor[1] == 'u' &&
        cursor[2] == 'l' && cursor[3] == 'l') {
      pos_ += 4;
      return true;
    }
    return false;
  }

  // Finds the closing quote of a plain (unescaped) JSON string starting at
  // `start`. Valid UTF-8 is accepted without decoding; escapes, control bytes,
  // and (when enabled) invalid UTF-8 return false so the canonical scanner
  // reports the exact diagnostic.
  //
  // Short runs use word-at-a-time SWAR. Once a run exceeds the bounded
  // 64-byte SWAR prefix and at least 64 bytes of input remain, scanning moves
  // to reflect::simd::scan_plain_run (runtime-dispatched AVX2/SSE2/SWAR) with
  // identical stop-byte semantics. Runs shorter than that keep using SWAR so
  // the SIMD kernel's scalar tail never replaces faster word scans. The
  // out-of-line continuation keeps the short-string hot path unchanged.
  REFLECT_ALWAYS_INLINE bool find_string_end(const char* start,
                                                     const char*& end_out) noexcept {
    const char* const base = data_;
    const char* const end = base + size_;
    const char* cursor = start;
    const char* segment_start = start;
    while (static_cast<std::size_t>(end - cursor) >= 8U) {
      const std::uint64_t word =
          reflect::simd::detail::load_u64_le(cursor);
      const std::uint64_t hit = special_string_bytes(word);
      if (hit == 0) {
        cursor += 8;
        if (static_cast<std::size_t>(cursor - segment_start) >= 64U &&
            static_cast<std::size_t>(end - cursor) >= 64U) {
          return find_string_end_simd(cursor, end_out);
        }
        continue;
      }
      cursor += static_cast<std::size_t>(std::countr_zero(hit)) / 8U;
      const unsigned char byte = static_cast<unsigned char>(*cursor);
      if (byte == '"') {
        end_out = cursor;
        return true;
      }
      if (byte == '\\' || byte < 0x20U) {
        return false;
      }
      if (!validate_utf8_) {
        if (byte < 0x80U) {
          return false;
        }
        do {
          ++cursor;
        } while (cursor < end &&
                 static_cast<unsigned char>(*cursor) >= 0x80U);
        segment_start = cursor;
        continue;
      }
      if (byte < 0x80U) {
        return false;
      }
      const std::size_t length = utf8_sequence_length(cursor, end);
      if (length == 0) {
        return false;
      }
      cursor += length;
      segment_start = cursor;
    }
    while (cursor < end) {
      const unsigned char byte = static_cast<unsigned char>(*cursor);
      if (byte == '"') {
        end_out = cursor;
        return true;
      }
      if (byte == '\\' || byte < 0x20U) {
        return false;
      }
      if (byte < 0x80U) {
        ++cursor;
        continue;
      }
      if (!validate_utf8_) {
        ++cursor;
        continue;
      }
      const std::size_t length = utf8_sequence_length(cursor, end);
      if (length == 0) {
        return false;
      }
      cursor += length;
    }
    return false;
  }

  // Out-of-line continuation for strings that passed the bounded SWAR prefix.
  // The first segment starts in SIMD mode because the caller already scanned
  // 64 plain bytes; segments introduced after a UTF-8 sequence use a fresh
  // 64-byte SWAR prefix before dispatching to SIMD again.
  REFLECT_NOINLINE bool find_string_end_simd(const char* start,
                                              const char*& end_out) noexcept {
    const char* const base = data_;
    const char* const end = base + size_;
    const std::string_view full{base, size_};
    const char* cursor = start;
    bool simd_segment = true;
    for (;;) {
      if (cursor >= end) {
        return false;
      }
      const char* const segment_start = cursor;
      bool special_found = false;
      if (simd_segment) {
        cursor = base + reflect::simd::scan_plain_run(
                            full, static_cast<std::size_t>(cursor - base));
        special_found = cursor < end;
      } else {
        while (static_cast<std::size_t>(end - cursor) >= 8U &&
               (static_cast<std::size_t>(cursor - segment_start) < 64U ||
                static_cast<std::size_t>(end - cursor) < 64U)) {
          const std::uint64_t word =
              reflect::simd::detail::load_u64_le(cursor);
          const std::uint64_t hit = special_string_bytes(word);
          if (hit != 0) {
            cursor += static_cast<std::size_t>(std::countr_zero(hit)) / 8U;
            special_found = true;
            break;
          }
          cursor += 8;
        }
        if (!special_found) {
          if (static_cast<std::size_t>(end - cursor) >= 64U) {
            cursor = base + reflect::simd::scan_plain_run(
                                full, static_cast<std::size_t>(cursor - base));
            special_found = cursor < end;
          } else {
            while (cursor < end) {
              const unsigned char byte =
                  static_cast<unsigned char>(*cursor);
              if (byte < 0x20U || byte >= 0x80U || byte == '"' ||
                  byte == '\\') {
                break;
              }
              ++cursor;
            }
            special_found = cursor < end;
          }
        }
      }
      if (!special_found) {
        return false;
      }
      const unsigned char byte = static_cast<unsigned char>(*cursor);
      if (byte == '"') {
        end_out = cursor;
        return true;
      }
      if (byte == '\\' || byte < 0x20U) {
        return false;
      }
      if (!validate_utf8_) {
        if (byte < 0x80U) {
          return false;
        }
        do {
          ++cursor;
        } while (cursor < end &&
                 static_cast<unsigned char>(*cursor) >= 0x80U);
        simd_segment = false;
        continue;
      }
      if (byte < 0x80U) {
        return false;
      }
      const std::size_t length = utf8_sequence_length(cursor, end);
      if (length == 0) {
        return false;
      }
      cursor += length;
      simd_segment = false;
    }
  }

  REFLECT_ALWAYS_INLINE bool read_plain_string(std::string_view& out) noexcept {
    if (pos_ >= size_ || data_[pos_] != '"') {
      return false;
    }
    const char* const base = data_;
    const char* const start = base + pos_ + 1;
    const char* stop = nullptr;
    if (!find_string_end(start, stop)) {
      return false;
    }
    out = std::string_view{start, static_cast<std::size_t>(stop - start)};
    pos_ = static_cast<std::size_t>(stop - base) + 1;
    return true;
  }

  REFLECT_ALWAYS_INLINE bool read_uint(std::uint64_t& out, bool& negative) noexcept {
    if (pos_ >= size_) {
      return false;
    }
    const char* const base = data_;
    const char* const end = base + size_;
    const char* cursor = base + pos_;
    negative = false;
    if (*cursor == '-') {
      negative = true;
      ++cursor;
      if (cursor >= end) {
        return false;
      }
    }
    if (*cursor < '0' || *cursor > '9') {
      return false;
    }
    std::uint64_t value = 0;
    if (*cursor == '0') {
      ++cursor;
      if (cursor < end && *cursor >= '0' && *cursor <= '9') {
        return false;
      }
    } else {
      // Up to 19 decimal digits always fit in uint64_t. Twenty-digit tokens
      // (including UINT64_MAX) abort to the canonical parser.
      unsigned digits = 0;
      do {
        if (digits == 19U) {
          return false;
        }
        value = value * 10U + static_cast<unsigned>(*cursor - '0');
        ++digits;
        ++cursor;
      } while (cursor < end && *cursor >= '0' && *cursor <= '9');
    }
    if (cursor < end) {
      const char next = *cursor;
      if (next == '.' || next == 'e' || next == 'E') {
        return false;
      }
    }
    out = value;
    pos_ = static_cast<std::size_t>(cursor - base);
    return true;
  }

  REFLECT_ALWAYS_INLINE bool read_i64(std::int64_t& out) noexcept {
    std::uint64_t magnitude = 0;
    bool negative = false;
    if (!read_uint(magnitude, negative)) {
      return false;
    }
    constexpr std::uint64_t positive_limit =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    constexpr std::uint64_t negative_limit = positive_limit + 1ULL;
    if (negative) {
      if (magnitude > negative_limit) {
        return false;
      }
      out = magnitude == negative_limit
                ? std::numeric_limits<std::int64_t>::min()
                : -static_cast<std::int64_t>(magnitude);
      return true;
    }
    if (magnitude > positive_limit) {
      return false;
    }
    out = static_cast<std::int64_t>(magnitude);
    return true;
  }

  REFLECT_ALWAYS_INLINE bool read_double(double& out) noexcept {
    if (pos_ >= size_) {
      return false;
    }
    const char* const base = data_;
    const char* const end = base + size_;
    const engine::detail::fast_decimal_parse_result parsed =
        engine::detail::parse_fast_decimal(base + pos_, end);
    if (!parsed.ok) {
      return false;
    }
    if (parsed.end < end) {
      const char next = *parsed.end;
      if (next == '.' || next == 'e' || next == 'E' ||
          (next >= '0' && next <= '9')) {
        return false;
      }
    }
    out = parsed.value;
    pos_ = static_cast<std::size_t>(parsed.end - base);
    return true;
  }
  REFLECT_ALWAYS_INLINE static bool same_bytes(std::string_view left,
                         std::string_view right) noexcept {
    return left.size() == right.size() &&
           (left.empty() ||
            bytes_equal(left.data(), right.data(), left.size()));
  }



  REFLECT_NOINLINE bool match_key_general(std::string_view expected) noexcept {
    if (pos_ >= size_ || data_[pos_] != '"') {
      return false;
    }
    const char* const base = data_;
    const char* const start = base + pos_ + 1;
    const char* stop = nullptr;
    if (!find_string_end(start, stop)) {
      return false;
    }
    const std::size_t length = static_cast<std::size_t>(stop - start);
    if (length != expected.size() ||
        (length != 0 && !bytes_equal(start, expected.data(), length))) {
      return false;
    }
    pos_ = static_cast<std::size_t>(stop - base) + 1;
    return true;
  }

  REFLECT_ALWAYS_INLINE bool match_key(std::string_view expected) noexcept {
    if (pos_ >= size_ || data_[pos_] != '"') {
      return false;
    }
    const std::size_t length = expected.size();
    if (size_ - pos_ < length + 2U) {
      return false;
    }
    const char* const start = data_ + pos_ + 1;
    for (std::size_t index = 0; index < length; ++index) {
      const unsigned char byte =
          static_cast<unsigned char>(expected[index]);
      if (byte < 0x20U || byte >= 0x80U || byte == '"' || byte == '\\') {
        return match_key_general(expected);
      }
      if (static_cast<unsigned char>(start[index]) != byte) {
        return false;
      }
    }
    if (start[length] != '"') {
      return false;
    }
    pos_ += length + 2U;
    return true;
  }

  template <std::size_t FieldIndex, std::size_t FieldCount, class T,
            class Tuple>
  REFLECT_ALWAYS_INLINE bool parse_struct_field(
      T& out, const Tuple& descriptors) {
    if constexpr (FieldIndex >= FieldCount) {
      return true;
    } else {
      if constexpr (FieldIndex != 0) {
        if (pos_ >= size_ || data_[pos_] != ',') {
          return false;
        }
        ++pos_;
      }
      const auto& descriptor = std::get<FieldIndex>(descriptors);
      if (!match_key(descriptor.name) || !consume(':')) {
        return false;
      }
      if (!parse_value(out.*(descriptor.member))) {
        return false;
      }
      return parse_struct_field<FieldIndex + 1, FieldCount>(out, descriptors);
    }
  }

  template <class T, class Tuple, std::size_t... Index>
  REFLECT_ALWAYS_INLINE bool parse_struct(T& out, const Tuple& descriptors,
                    std::index_sequence<Index...>) {
    if (!consume('{')) {
      return false;
    }
    if (!parse_struct_field<0, sizeof...(Index)>(out, descriptors)) {
      return false;
    }
    if (pos_ >= size_ || data_[pos_] != '}') {
      return false;
    }
    ++pos_;
    return true;
  }

  template <std::size_t ElementIndex, std::size_t ElementCount, class T>
  REFLECT_ALWAYS_INLINE bool parse_fixed_element(T& out) {
    if constexpr (ElementIndex >= ElementCount) {
      return true;
    } else {
      if constexpr (ElementIndex != 0) {
        if (pos_ >= size_ || data_[pos_] != ',') {
          return false;
        }
        ++pos_;
      }
      if (!parse_value(std::get<ElementIndex>(out))) {
        return false;
      }
      return parse_fixed_element<ElementIndex + 1, ElementCount>(out);
    }
  }

  template <class T, std::size_t... Index>
  REFLECT_ALWAYS_INLINE bool parse_fixed(T& out, std::index_sequence<Index...>) {
    if (!consume('[')) {
      return false;
    }
    if (!parse_fixed_element<0, sizeof...(Index)>(out)) {
      return false;
    }
    if (pos_ >= size_ || data_[pos_] != ']') {
      return false;
    }
    ++pos_;
    return true;
  }

  template <class T>
  REFLECT_ALWAYS_INLINE bool parse_vector(T& out) {
    using element_type = typename vector_traits<T>::value_type;
    out.clear();
    if (!consume('[')) {
      return false;
    }
    if (!enter()) {
      return false;
    }
    if (pos_ < size_ && data_[pos_] == ']') {
      ++pos_;
      leave();
      return true;
    }
    if (depth_ == 1) {
      std::size_t estimate = size_ / 32U + 8U;
      if (estimate > (1U << 20U)) {
        estimate = 1U << 20U;
      }
      out.reserve(estimate);
    }
    for (;;) {
      if constexpr (std::is_same_v<element_type, bool>) {
        bool element = false;
        if (!parse_value(element)) {
          return false;
        }
        out.push_back(element);
      } else {
        out.emplace_back();
        if (!parse_value(out.back())) {
          return false;
        }
      }
        if (pos_ >= size_) {
        return false;
      }
      const char separator = data_[pos_];
      if (separator == ',') {
        ++pos_;
        continue;
      }
      if (separator == ']') {
        ++pos_;
        leave();
        return true;
      }
      return false;
    }
  }

  template <class T>
  REFLECT_ALWAYS_INLINE bool parse_map(T& out) {
    using key_type = typename map_traits<T>::key_type;
    if constexpr (!is_string_key_v<key_type> ||
                  !std::is_same_v<bare_t<key_type>, std::string>) {
      return false;
    } else {
      out.clear();
      if (!consume('{')) {
        return false;
      }
      if (!enter()) {
        return false;
      }
        if (pos_ < size_ && data_[pos_] == '}') {
        ++pos_;
        leave();
        return true;
      }
      for (;;) {
            std::string_view key_text;
        if (!read_plain_string(key_text)) {
          return false;
        }
        if (!consume(':')) {
          return false;
        }
        std::string key{key_text};
        const auto [entry, inserted] = out.try_emplace(std::move(key));
        if (!inserted) {
          return false;
        }
        if (!parse_value(entry->second)) {
          return false;
        }
            if (pos_ >= size_) {
          return false;
        }
        const char separator = data_[pos_];
        if (separator == ',') {
          ++pos_;
          continue;
        }
        if (separator == '}') {
          ++pos_;
          leave();
          return true;
        }
        return false;
      }
    }
  }

  template <class E>
  REFLECT_ALWAYS_INLINE bool parse_enum(E& out) {
    if constexpr (has_enum_table<E>) {
      std::string_view text;
      if (!read_plain_string(text)) {
        return false;
      }
      const auto& entries = enum_table<E>();
      bool found = false;
      E value{};
      std::apply(
          [&](const auto&... entry) {
            ((!found && entry.name == text
                  ? (value = entry.value, found = true)
                  : false),
             ...);
          },
          entries);
      if (!found) {
        return false;
      }
      out = value;
      return true;
    } else {
      using underlying = std::underlying_type_t<E>;
      underlying raw{};
      if (!parse_value(raw)) {
        return false;
      }
      out = static_cast<E>(raw);
      return true;
    }
  }

  template <class T>
  REFLECT_ALWAYS_INLINE bool parse_optional(T& out) {
    if (try_null()) {
      out = std::nullopt;
      return true;
    }
    out.emplace();
    return parse_value(*out);
  }

  template <class T>
  REFLECT_ALWAYS_INLINE bool parse_value(T& out) {
    using bare = bare_t<T>;
    if constexpr (std::is_same_v<bare, bool>) {
      return read_bool(out);
    } else if constexpr (std::is_integral_v<bare>) {
      std::uint64_t magnitude = 0;
      bool negative = false;
      if (!read_uint(magnitude, negative)) {
        return false;
      }
      if constexpr (std::is_unsigned_v<bare>) {
        if (negative && magnitude != 0) {
          return false;
        }
        if (magnitude >
            static_cast<std::uint64_t>(std::numeric_limits<bare>::max())) {
          return false;
        }
        out = static_cast<T>(magnitude);
        return true;
      } else {
        constexpr std::uint64_t positive_limit = static_cast<std::uint64_t>(
            std::numeric_limits<std::int64_t>::max());
        constexpr std::uint64_t negative_limit = positive_limit + 1ULL;
        std::int64_t value = 0;
        if (negative) {
          if (magnitude > negative_limit) {
            return false;
          }
          value = magnitude == negative_limit
                      ? std::numeric_limits<std::int64_t>::min()
                      : -static_cast<std::int64_t>(magnitude);
        } else {
          if (magnitude > positive_limit) {
            return false;
          }
          value = static_cast<std::int64_t>(magnitude);
        }
        if (value < static_cast<std::int64_t>(
                        std::numeric_limits<bare>::min()) ||
            value > static_cast<std::int64_t>(
                        std::numeric_limits<bare>::max())) {
          return false;
        }
        out = static_cast<T>(value);
        return true;
      }
    } else if constexpr (std::is_floating_point_v<bare>) {
      double value = 0.0;
      if (!read_double(value) || !std::isfinite(value)) {
        return false;
      }
      const bare narrowed = static_cast<bare>(value);
      if (!std::isfinite(static_cast<double>(narrowed))) {
        return false;
      }
      out = narrowed;
      return true;
    } else if constexpr (std::is_same_v<bare, std::string>) {
      std::string_view text;
      if (!read_plain_string(text)) {
        return false;
      }
      out.assign(text.data(), text.size());
      return true;
    } else if constexpr (std::is_same_v<bare, std::string_view>) {
      return false;
    } else if constexpr (is_optional_v<bare>) {
      return parse_optional(out);
    } else if constexpr (is_vector_v<bare>) {
      return parse_vector(out);
    } else if constexpr (is_fixed_sequence_v<bare>) {
      if (!enter()) {
        return false;
      }
      const bool parsed = parse_fixed(
          out, std::make_index_sequence<std::tuple_size_v<bare>>{});
      if (!parsed) {
        return false;
      }
      leave();
      return true;
    } else if constexpr (is_map_v<bare>) {
      return parse_map(out);
    } else if constexpr (std::is_enum_v<bare>) {
      return parse_enum(out);
    } else if constexpr (has_bases<bare>) {
      // Inherited types always take the full scanner path so base fields are
      // never dropped by this plain-ASCII shortcut.
      return false;
    } else if constexpr (reflectable<bare>) {
      using descriptors_type = std::remove_cvref_t<
          decltype(reflect_fields(std::declval<const bare&>()))>;
      constexpr std::size_t field_count =
          std::tuple_size_v<descriptors_type>;
      if constexpr (field_count <= 16) {
        if (!enter()) {
          return false;
        }
        const auto& descriptors = reflect_fields(out);
        if (!parse_struct(out, descriptors,
                          std::make_index_sequence<field_count>{})) {
          return false;
        }
        leave();
        return true;
      } else {
        return false;
      }
    } else {
      return false;
    }
  }

  const char* data_ = nullptr;
  std::size_t size_ = 0;
  std::size_t pos_ = 0;
  std::size_t max_depth_ = 0;
  std::size_t depth_ = 0;
  bool validate_utf8_ = true;
};

template <class T>
bool direct_parse(std::string_view input,
                  const engine::format::parse_options& options, T& out);

}  // namespace detail

using detail::token_is_container;
using detail::token_is_string;

// Convenience alias so callers may write `using reflect::json::ondemand::field`.
template <class T>
using field = reflect::engine::field<T>;

template <class T>
using base = reflect::engine::base<T>;

template <class T>
using base_descriptor = reflect::engine::base_descriptor<T>;

template <class E>
using enum_entry = reflect::engine::enum_entry<E>;

class document {
 public:
  document() = default;
  document(document&& other) noexcept
      : input_(other.input_),
        index_(std::move(other.index_)),
        control_(other.control_),
        decoded_cache_(std::move(other.decoded_cache_)),
        decoded_table_(std::move(other.decoded_table_)),
        duplicate_policy_(other.duplicate_policy_),
        validate_utf8_(other.validate_utf8_),
        lookup_cache_(std::move(other.lookup_cache_)),
        lookup_cache_next_(other.lookup_cache_next_),
        position_cache_(std::move(other.position_cache_)),
        location_cache_(std::move(other.location_cache_)) {
    refresh_token_view();
    detail::bind_tape_control(control_, this);
    other.control_ = 0;
    other.tokens_ = nullptr;
    other.token_count_ = 0;
  }
  document& operator=(document&& other) noexcept {
    if (this != &other) {
      invalidate_control();
      input_ = other.input_;
      index_ = std::move(other.index_);
      decoded_cache_ = std::move(other.decoded_cache_);
      decoded_table_ = std::move(other.decoded_table_);
      duplicate_policy_ = other.duplicate_policy_;
      validate_utf8_ = other.validate_utf8_;
      lookup_cache_ = std::move(other.lookup_cache_);
      lookup_cache_next_ = other.lookup_cache_next_;
      position_cache_ = std::move(other.position_cache_);
      location_cache_ = std::move(other.location_cache_);
      control_ = other.control_;
      other.control_ = 0;
      refresh_token_view();
      detail::bind_tape_control(control_, this);
      other.tokens_ = nullptr;
      other.token_count_ = 0;
    }
    return *this;
  }
  ~document();
  document(const document&) = delete;
  document& operator=(const document&) = delete;

  // Validate the full input and build a compact structural tape. No DOM
  // nodes or unescaped string copies are allocated.
  static engine::result<document> parse(
      std::string_view input,
      const engine::format::parse_options& options = {});

  // Internal: used by owning_document after moving its backing storage.
  void rebind_input(std::string_view input) noexcept {
    input_ = input;
    location_cache_.reset();
  }

  std::string_view input() const noexcept { return input_; }
  std::size_t size() const noexcept { return input_.size(); }
  bool empty() const noexcept { return input_.empty(); }
  bool valid() const noexcept { return token_count_ != 0; }

  value root() const noexcept;
  // Tape-backed documents are immutable and stateless, so rewind() is a
  // deterministic no-op provided for single-pass cursor interface parity.
  void rewind() const noexcept {}
  value operator[](std::string_view key) const noexcept;
  template <std::size_t N>
  value operator[](const char (&key)[N]) const noexcept;
  value operator[](std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept;

  value at(std::string_view pointer) const noexcept;
  value at(std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value at(I index) const noexcept;
  value at_pointer(std::string_view pointer) const noexcept;
  bool contains(std::string_view key) const noexcept;

  engine::kind type() const noexcept;
  std::string_view raw() const noexcept;
  std::string_view raw_json() const noexcept { return raw(); }
  std::string to_debug_string() const;
  std::optional<reflect::json::ondemand::number_type> number_type() const
      noexcept;
  std::optional<reflect::json::ondemand::number_type> get_number_type() const
      noexcept {
    return number_type();
  }
  bool is_number_type(reflect::json::ondemand::number_type expected) const
      noexcept {
    const std::optional<reflect::json::ondemand::number_type> classification =
        number_type();
    return classification.has_value() && *classification == expected;
  }
  bool is_scalar() const noexcept;
  bool is_integer() const noexcept;
  bool is_negative() const noexcept;
  std::size_t count_elements() const noexcept;
  std::size_t current_depth() const noexcept;
  const char* current_location() const noexcept;
  // Root-container and raw-string handles. These mirror value/owning_document
  // and report the same errors as the corresponding root() call.
  engine::result<raw_json_string> get_raw_json_string() const;
  engine::result<array_view> get_array() const noexcept;
  engine::result<object_view> get_object() const noexcept;
  // Stateful lookup cursor over the root value; see object_lookup.
  object_lookup lookup() const noexcept;
  // Order-insensitive root-object lookups; aliases of root().find().
  std::optional<value> find_field(std::string_view key) const noexcept;
  std::optional<value> find_field_unordered(std::string_view key) const
      noexcept;
  template <std::size_t N>
  std::optional<value> find_field(const char (&key)[N]) const noexcept;
  template <std::size_t N>
  std::optional<value> find_field_unordered(const char (&key)[N]) const
      noexcept;

  engine::result<std::string_view> get_string() const;
  engine::result<std::int64_t> get_int64() const;
  engine::result<std::int32_t> get_int32() const;
  engine::result<std::int16_t> get_int16() const;
  engine::result<std::int8_t> get_int8() const;
  engine::result<std::uint64_t> get_uint64() const;
  engine::result<std::uint32_t> get_uint32() const;
  engine::result<std::uint16_t> get_uint16() const;
  engine::result<std::uint8_t> get_uint8() const;
  engine::result<double> get_double() const;
  engine::result<bool> get_bool() const;

  template <class T>
  engine::result<T> get() const;
  template <class T>
  engine::result<T> get(std::string_view key) const;
  template <class T, std::size_t N>
  engine::result<T> get(const char (&key)[N]) const {
    if constexpr (N == 1) {
      return get<T>(std::string_view{});
    } else {
      return get<T>(std::string_view{key, N - 1});
    }
  }
  template <class T>
  engine::result<T> get_path(std::string_view pointer) const;
  template <class T>
  engine::result<T> to() const;

  engine::format::duplicate_keys duplicate_policy() const noexcept {
    return duplicate_policy_;
  }

  const scanner::structural_index& index() const noexcept { return index_; }
  std::size_t token_count() const noexcept { return token_count_; }

 private:
  friend class value;
  friend class raw_json_string;
  friend class array_view;
  friend class object_view;
  friend class object_lookup;
  friend class owning_document;
  friend struct detail::value_access;

  void invalidate_control() noexcept {
    if (control_ != 0) {
      detail::release_tape_control(control_);
      control_ = 0;
    }
  }

  void refresh_token_view() noexcept {
    const std::vector<scanner::token>& tokens = index_.tokens();
    token_count_ = tokens.size();
    tokens_ = token_count_ == 0 ? nullptr : tokens.data();
  }

  const scanner::token* token_at(std::uint32_t token_index) const noexcept {
    if (token_index >= token_count_) {
      return nullptr;
    }
    return tokens_ + token_index;
  }

  std::string_view slice(const scanner::token& item) const noexcept {
    return std::string_view{input_.data() + item.begin,
                            static_cast<std::size_t>(item.end - item.begin)};
  }

  // Decodes an escaped string token into the per-document cache. Throws
  // std::bad_alloc when the decode or cache growth cannot allocate. The
  // noexcept overload reports allocation failure through its return value so
  // noexcept accessors never treat a failed decode as an empty string.
  std::string_view decode_token(const scanner::token& item) const;
  bool try_decode_token(const scanner::token& item,
                        std::string_view& decoded) const noexcept;
  std::string_view string_content(const scanner::token& item) const;
  bool try_string_content(const scanner::token& item,
                          std::string_view& decoded) const noexcept;

  static constexpr std::uint32_t no_cache_token = 0xFFFFFFFFU;
  static constexpr std::uint32_t cache_slots = 4U;
  // Exact arity cutoff: below this member count a direct tape scan is cheaper
  // than building a per-object lookup index.
  static constexpr std::uint32_t lookup_cache_min_members = 8U;
  // Inline positional cache entries are published under a seqlock so repeated
  // indexed access avoids both tape rescans and the cache spinlock. Entries
  // beyond the inline window fall back to the locked overflow table.
  static constexpr std::uint32_t position_cache_inline = 16U;

  struct lookup_cache_entry {
    std::uint32_t hash = 0;
    std::uint32_t key_token = 0;
  };
  struct lookup_cache_slot {
    std::uint32_t object_token = no_cache_token;
    std::vector<lookup_cache_entry> table;
  };
  struct position_cache_slot {
    mutable std::atomic<std::uint32_t> sequence{0};
    std::atomic<std::uint32_t> container_token{no_cache_token};
    std::array<std::atomic<std::uint32_t>, position_cache_inline>
        inline_tokens{};
    std::atomic<std::uint32_t> inline_size{0};
    std::vector<std::uint32_t> overflow_tokens;

    position_cache_slot() noexcept = default;
    position_cache_slot(const position_cache_slot&) = delete;
    position_cache_slot& operator=(const position_cache_slot&) = delete;
    position_cache_slot(position_cache_slot&& other) noexcept {
      const std::uint32_t inline_count =
          other.inline_size.load(std::memory_order_relaxed);
      if (inline_count != 0 ||
          other.container_token.load(std::memory_order_relaxed) !=
              no_cache_token) {
        sequence.store(other.sequence.load(std::memory_order_relaxed),
                       std::memory_order_relaxed);
        container_token.store(
            other.container_token.load(std::memory_order_relaxed),
            std::memory_order_relaxed);
        inline_size.store(inline_count, std::memory_order_relaxed);
        for (std::size_t index = 0; index < position_cache_inline; ++index) {
          inline_tokens[index].store(
              other.inline_tokens[index].load(std::memory_order_relaxed),
              std::memory_order_relaxed);
        }
      }
      overflow_tokens = std::move(other.overflow_tokens);
    }
    position_cache_slot& operator=(position_cache_slot&& other) noexcept {
      if (this != &other) {
        const std::uint32_t inline_count =
            other.inline_size.load(std::memory_order_relaxed);
        if (inline_count != 0 ||
            other.container_token.load(std::memory_order_relaxed) !=
                no_cache_token) {
          sequence.store(other.sequence.load(std::memory_order_relaxed),
                         std::memory_order_relaxed);
          container_token.store(
              other.container_token.load(std::memory_order_relaxed),
              std::memory_order_relaxed);
          inline_size.store(inline_count, std::memory_order_relaxed);
          for (std::size_t index = 0; index < position_cache_inline; ++index) {
            inline_tokens[index].store(
                other.inline_tokens[index].load(std::memory_order_relaxed),
                std::memory_order_relaxed);
          }
        } else {
          sequence.store(0, std::memory_order_relaxed);
          container_token.store(no_cache_token, std::memory_order_relaxed);
          inline_size.store(0, std::memory_order_relaxed);
        }
        overflow_tokens = std::move(other.overflow_tokens);
      }
      return *this;
    }

    void begin_write() noexcept {
      sequence.fetch_add(1U, std::memory_order_seq_cst);
    }
    void end_write() noexcept {
      sequence.fetch_add(1U, std::memory_order_release);
    }
    void reset_locked() noexcept {
      container_token.store(no_cache_token, std::memory_order_relaxed);
      inline_size.store(0, std::memory_order_relaxed);
      overflow_tokens.clear();
    }
    std::size_t size_locked() const noexcept {
      return overflow_tokens.empty()
                 ? static_cast<std::size_t>(
                       inline_size.load(std::memory_order_relaxed))
                 : static_cast<std::size_t>(position_cache_inline) +
                       overflow_tokens.size();
    }
    std::uint32_t at_locked(std::size_t index) const noexcept {
      return index < position_cache_inline
                 ? inline_tokens[index].load(std::memory_order_relaxed)
                 : overflow_tokens[index - position_cache_inline];
    }
    std::uint32_t back_locked() const noexcept {
      return at_locked(size_locked() - 1U);
    }
    bool push_locked(std::uint32_t token, std::size_t target_index) {
      const std::uint32_t inline_count =
          inline_size.load(std::memory_order_relaxed);
      if (overflow_tokens.empty() &&
          inline_count < position_cache_inline) {
        inline_tokens[inline_count].store(token, std::memory_order_relaxed);
        inline_size.store(inline_count + 1U, std::memory_order_relaxed);
        return true;
      }
      if (overflow_tokens.empty()) {
        overflow_tokens.reserve(target_index + 1U - position_cache_inline);
      }
      overflow_tokens.push_back(token);
      return true;
    }
  };
  struct position_cache_write_guard {
    explicit position_cache_write_guard(position_cache_slot& target) noexcept
        : slot(target) {
      slot.begin_write();
    }
    ~position_cache_write_guard() noexcept { slot.end_write(); }
    position_cache_write_guard(const position_cache_write_guard&) = delete;
    position_cache_write_guard& operator=(
        const position_cache_write_guard&) = delete;
    position_cache_slot& slot;
  };
  // Root positions use slot 0; nested containers deterministically map to
  // slots 1..3 by token index and are checked first on the fast path.
  static constexpr std::uint32_t position_slot_for(
      std::uint32_t container_index) noexcept {
    return container_index == 0U
               ? 0U
               : 1U + (container_index % (cache_slots - 1U));
  }
  REFLECT_ALWAYS_INLINE static bool position_slot_lookup(
      const position_cache_slot& slot, std::uint32_t container_index,
      std::uint32_t target, std::uint32_t& out_token) noexcept {
    if (slot.container_token.load(std::memory_order_relaxed) !=
        container_index) {
      return false;
    }
    const std::uint32_t sequence =
        slot.sequence.load(std::memory_order_acquire);
    if ((sequence & 1U) != 0U) {
      return false;
    }
    if (slot.container_token.load(std::memory_order_relaxed) !=
        container_index) {
      return false;
    }
    const std::uint32_t cached =
        slot.inline_size.load(std::memory_order_relaxed);
    if (target >= cached) {
      return false;
    }
    const std::uint32_t token =
        slot.inline_tokens[target].load(std::memory_order_relaxed);
    if (slot.sequence.load(std::memory_order_acquire) != sequence) {
      return false;
    }
    out_token = token;
    return true;
  }
  // Per-cache spin locks guard the mutable lazy caches reached from const
  // accessors. Lock order is lookup_cache_lock_ -> decode_cache_lock_;
  // decode and positional paths never acquire a second lock, so cache
  // rebuilds that decode escaped keys cannot deadlock or recurse.
  struct cache_guard {
    explicit cache_guard(std::atomic_flag& target) noexcept : flag(target) {
      while (flag.test_and_set(std::memory_order_acquire)) {
      }
    }
    ~cache_guard() noexcept { flag.clear(std::memory_order_release); }
    cache_guard(const cache_guard&) = delete;
    cache_guard& operator=(const cache_guard&) = delete;
    std::atomic_flag& flag;
  };

  bool lookup_cache_matches(std::uint32_t key_token_index,
                            const char* key_data,
                            std::size_t key_size) const noexcept;
  bool lookup_cache_rebuild(lookup_cache_slot& slot,
                            const scanner::token& object,
                            std::uint32_t object_index) const noexcept;
  bool lookup_cached(const scanner::token& object, std::uint32_t object_index,
                     const char* key_data, std::size_t key_size,
                     value& out) const noexcept;
  bool lookup_cached_impl(const scanner::token& object,
                          std::uint32_t object_index, const char* key_data,
                          std::size_t key_size, value& out) const noexcept;
  bool locate_child_cached(const scanner::token& container,
                           std::uint32_t container_index,
                           std::size_t target_index, bool object_keys,
                           std::uint32_t& out_token) const noexcept;
  bool locate_child_cached_fast(std::uint32_t container_index,
                                std::size_t target_index,
                                std::uint32_t& out_token) const noexcept;
  bool locate_root_child_cached_fast(std::size_t target_index,
                                     std::uint32_t& out_token) const noexcept;
  bool locate_child_cached_impl(const scanner::token& container,
                                std::uint32_t container_index,
                                std::size_t target_index, bool object_keys,
                                std::uint32_t& out_token) const noexcept;
  bool locate_child_direct(const scanner::token& container,
                           std::uint32_t container_index,
                           std::size_t target_index, bool object_keys,
                           std::uint32_t& out_token) const noexcept;
  void locate_error(engine::error& out) const noexcept;

  std::string_view input_;
  scanner::structural_index index_;
  std::uint64_t control_ = 0;
  const scanner::token* tokens_ = nullptr;
  std::size_t token_count_ = 0;
  struct decoded_entry {
    std::uint32_t begin = 0;
    std::string text;
  };
  // Stable per-token decoded-string cache (references survive rehash).
  // The cache is constructed on the first escaped-string decode so parsing
  // documents that never decode escapes allocates nothing for it. Entries
  // live behind stable pointers so stored text addresses stay stable when the
  // cache grows or its index rehashes; decoded_table_ is an open-addressing
  // index into the entries. Keeping the pointer vector inside an optional
  // also keeps document moves allocation-free, unlike a deque whose move
  // constructor allocates.
  mutable std::optional<std::vector<std::unique_ptr<decoded_entry>>>
      decoded_cache_;
  mutable std::vector<std::uint32_t> decoded_table_;
  engine::format::duplicate_keys duplicate_policy_ =
      engine::format::duplicate_keys::last_wins;
  bool validate_utf8_ = true;
  // Small deterministic caches used by lookups and positional access. They
  // only hold token indices and key hashes, so document moves and input
  // rebinding never invalidate them. Exact byte comparisons and the
  // duplicate policy remain authoritative on every probe. Cache mutation is
  // synchronized per cache so concurrent const readers may share a document;
  // the locks are initialized clear by the destination on moves, which
  // require exclusive access. location_cache_ reuses the incremental locator
  // cursor for repeated failure diagnostics and its lock is a leaf.
  mutable std::atomic_flag decode_cache_lock_ = ATOMIC_FLAG_INIT;
  mutable std::atomic_flag lookup_cache_lock_ = ATOMIC_FLAG_INIT;
  mutable std::atomic_flag position_cache_lock_ = ATOMIC_FLAG_INIT;
  mutable std::atomic_flag location_cache_lock_ = ATOMIC_FLAG_INIT;
  mutable std::array<lookup_cache_slot, cache_slots> lookup_cache_;
  mutable std::uint32_t lookup_cache_next_ = 0;
  mutable std::array<position_cache_slot, cache_slots> position_cache_;
  mutable engine::error_location_cache location_cache_;
};

inline document::~document() { invalidate_control(); }

// Raw string token handle with both raw (still escaped) and decoded views.
// Born from value::get_raw_json_string(). The handle retains the shared tape
// control exactly like value, follows moved document storage, and reports
// invalid/empty views after its storage is overwritten or destroyed. Raw
// views point into the caller-owned input.
class raw_json_string {
 public:
  raw_json_string() noexcept = default;

  bool valid() const noexcept;
  bool is_escaped() const noexcept;
  bool empty() const noexcept;
  std::size_t size() const noexcept;

  // Bytes between the quotes without decoding; valid JSON escapes remain.
  std::string_view raw() const noexcept;
  // Decoded UTF-8 content. Escaped strings are decoded once and cached by
  // the owning document, so the returned view stays stable.
  std::string_view value() const noexcept;
  std::string_view unescape() const noexcept { return value(); }

  bool operator==(std::string_view other) const noexcept {
    return value() == other;
  }

 private:
  friend class value;
  friend class document;
  raw_json_string(const document* doc,
                  const scanner::token* token) noexcept
      : ref_(doc == nullptr ? std::uint64_t{0} : doc->control_), token_(token) {}

  detail::tape_ref ref_;
  const scanner::token* token_ = nullptr;
};

class value {
 public:
  value() noexcept = default;
  value(const document* doc, std::uint32_t token_index) noexcept
      : ref_(doc == nullptr ? std::uint64_t{0} : doc->control_),
        token_(doc == nullptr ? nullptr : doc->token_at(token_index)) {}
  value(const document* doc, const scanner::token* token) noexcept
      : ref_(doc == nullptr ? std::uint64_t{0} : doc->control_),
        token_(doc == nullptr ? nullptr : token) {}

  bool valid() const noexcept { return token() != nullptr; }
  bool failed() const noexcept { return !valid(); }
  std::size_t offset() const noexcept;
  std::string_view source() const noexcept;
  // Pointer to the first byte of this value in the input, or nullptr when
  // the value is invalid.
  const char* current_location() const noexcept;

  engine::kind type() const noexcept;
  bool is_null() const noexcept;
  bool is_bool() const noexcept;
  bool is_int64() const noexcept;
  bool is_double() const noexcept;
  bool is_number() const noexcept;
  bool is_string() const noexcept;
  bool is_array() const noexcept;
  bool is_object() const noexcept;
  // True for null, boolean, number, and string values; false for arrays,
  // objects, and invalid handles.
  bool is_scalar() const noexcept;

  // Exact numeric range classification. Returns nullopt for non-numbers.
  // See number_type for the contract; legacy is_int64()/is_double() keep
  // their historical behavior where integers above INT64_MAX count as double.
  std::optional<reflect::json::ondemand::number_type> number_type() const
      noexcept;
  std::optional<reflect::json::ondemand::number_type> get_number_type() const
      noexcept {
    return number_type();
  }
  bool is_number_type(reflect::json::ondemand::number_type expected) const
      noexcept;
  bool is_integer() const noexcept;
  bool is_negative() const noexcept;
  // Nesting depth of this value relative to the document root (root is 0).
  // Computed from the compact tape in document order: complete subtrees that
  // do not contain this value are skipped through subtree_end, so the cost is
  // O(ancestors + siblings before this value), not a full subtree walk.
  std::size_t current_depth() const noexcept;

  bool as_bool() const noexcept;
  std::int64_t as_int64() const noexcept;
  double as_double() const noexcept;
  std::string_view as_string() const noexcept;
  array_view as_array() const noexcept;
  object_view as_object() const noexcept;

  engine::result<std::string_view> get_string() const;
  engine::result<std::int64_t> get_int64() const;
  engine::result<std::int32_t> get_int32() const;
  engine::result<std::int16_t> get_int16() const;
  engine::result<std::int8_t> get_int8() const;
  engine::result<std::uint64_t> get_uint64() const;
  engine::result<std::uint32_t> get_uint32() const;
  engine::result<std::uint16_t> get_uint16() const;
  engine::result<std::uint8_t> get_uint8() const;
  engine::result<double> get_double() const;
  engine::result<bool> get_bool() const;
  engine::result<raw_json_string> get_raw_json_string() const;
  engine::result<array_view> get_array() const noexcept;
  engine::result<object_view> get_object() const noexcept;

  std::string_view raw() const noexcept;
  std::string_view raw_json() const noexcept { return raw(); }
  std::string_view raw_string() const noexcept;
  std::string_view raw_json_token() const noexcept { return raw(); }
  // Diagnostic rendering: "<invalid>" for failed handles, JSON literal text
  // for scalars and strings, and "<array count=N>"/"<object count=N>" for
  // containers. Stable and allocation-light for logs and test failures.
  std::string to_debug_string() const;

  std::size_t size() const noexcept;
  // Alias of size(): container arity, 0 for scalars.
  std::size_t count_elements() const noexcept { return size(); }
  bool empty() const noexcept;
  bool contains(std::string_view key) const noexcept;

  value operator[](std::string_view key) const noexcept;
  template <std::size_t N>
  value operator[](const char (&key)[N]) const noexcept {
    if constexpr (N == 1) {
      return (*this)[std::string_view{}];
    } else {
      return find_key_scan<N - 1>(key, N - 1);
    }
  }
  value operator[](std::size_t element_index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I element_index) const noexcept {
    return (*this)[static_cast<std::size_t>(element_index)];
  }
  value at(std::string_view pointer) const noexcept;
  value at(std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value at(I index) const noexcept {
    return at(static_cast<std::size_t>(index));
  }
  value at_pointer(std::string_view pointer) const noexcept {
    return at(pointer);
  }
  std::string_view key_at(std::size_t member_index) const noexcept;
  // Stateless order-insensitive lookups. Both scan the whole object and honor
  // the document duplicate_keys policy: first_wins returns the first match,
  // last_wins returns the last, and reject is rejected at parse time.
  // find_field and find_field_unordered are interchangeable aliases for
  // find(); they exist for callers migrating from streaming interfaces.
  std::optional<value> find(std::string_view key) const noexcept;
  std::optional<value> find_field(std::string_view key) const noexcept {
    return find(key);
  }
  std::optional<value> find_field_unordered(
      std::string_view key) const noexcept {
    return find(key);
  }
  template <std::size_t N>
  std::optional<value> find_field(const char (&key)[N]) const noexcept {
    value found = (*this)[key];
    if (!found.valid()) {
      return std::nullopt;
    }
    return found;
  }
  template <std::size_t N>
  std::optional<value> find_field_unordered(
      const char (&key)[N]) const noexcept {
    return find_field(key);
  }
  // Stateful ordered/unordered key lookup cursor over this object value.
  // See object_lookup for progression, rewind, duplicate, and error rules.
  object_lookup lookup() const noexcept;
  // Values are immutable stateless handles; reset() is a documented no-op
  // provided for interface parity with streaming parsers.
  void reset() noexcept {}

  array_view elements() const noexcept;
  object_view members() const noexcept;
  object_view items() const noexcept;

  template <class T>
  engine::result<T> get() const;
  template <class T>
  engine::result<T> get(std::string_view key) const;
  template <class T, std::size_t N>
  engine::result<T> get(const char (&key)[N]) const {
    if constexpr (N == 1) {
      return get<T>(std::string_view{});
    } else {
      return get<T>(std::string_view{key, N - 1});
    }
  }
  template <class T>
  engine::result<T> get_path(std::string_view pointer) const;
  template <class T>
  engine::result<T> to() const;

 private:
  friend class document;
  friend class array_view;
  friend class object_view;
  friend class raw_json_string;
  friend struct member_view;
  friend struct detail::value_access;

  const scanner::token* token() const noexcept;
  template <std::size_t FixedSize>
  value find_key_scan(const char* key_data, std::size_t key_size) const
      noexcept;

  detail::tape_ref ref_;
  const scanner::token* token_ = nullptr;
};

namespace detail {

// Raw access to the owning document and its structural tape. Used by the
// typed extraction loops to avoid repeated bounds checks and value wrapping.
struct value_access {
  static const document* doc_of(const value& input) noexcept {
    return input.ref_.doc();
  }

  static std::uint64_t control_of(const document& doc) noexcept {
    return doc.control_;
  }

  static std::uint32_t index_of(const value& input) noexcept {
    const document* const doc = input.ref_.doc();
    if (doc == nullptr || input.token_ == nullptr) {
      return 0;
    }
    const scanner::token* const base = doc->tokens_;
    return static_cast<std::uint32_t>(input.token_ - base);
  }

  static std::uint32_t token_count(const document& doc) noexcept {
    return static_cast<std::uint32_t>(doc.token_count_);
  }

  static const scanner::token* token_data(const document& doc) noexcept {
    return doc.tokens_;
  }

  static std::string_view input_of(const document& doc) noexcept {
    return doc.input_;
  }

  static const char* input_data(const document& doc) noexcept {
    return doc.input_.data();
  }

  static const scanner::token* token_data_of(const document& doc) noexcept {
    return doc.tokens_;
  }

  static std::uint32_t token_size_of(const document& doc) noexcept {
    return static_cast<std::uint32_t>(doc.token_count_);
  }

  static std::string_view slice_of(const document& doc,
                                   const scanner::token& item) noexcept {
    return std::string_view{doc.input_.data() + item.begin,
                            static_cast<std::size_t>(item.end - item.begin)};
  }

  static std::string_view content_of(const document& doc,
                                     const scanner::token& item) {
    return doc.string_content(item);
  }

  static bool try_content_of(const document& doc,
                             const scanner::token& item,
                             std::string_view& decoded) noexcept {
    return doc.try_string_content(item, decoded);
  }

  static engine::format::duplicate_keys policy_of(const document& doc) noexcept {
    return doc.duplicate_policy_;
  }

  static void locate_error(const value& input, engine::error& out) noexcept {
    const document* const doc = input.ref_.doc();
    if (doc != nullptr) {
      doc->locate_error(out);
    } else {
      engine::locate_error(std::string_view{}, out);
    }
  }
};

[[nodiscard]] inline std::unexpected<engine::error> fail_on(
    const value& input, engine::error_code code, std::string message,
    std::string path = {}) {
  engine::error out{input.offset(), std::move(message), code, 0, 0,
                    std::move(path)};
  value_access::locate_error(input, out);
  return std::unexpected<engine::error>{std::move(out)};
}

// Copies a short fixed diagnostic without attempting a heap allocation. The
// copy is performed only when the empty string's existing inline capacity can
// hold the literal; otherwise the result stays empty. Used by noexcept
// allocation-failure fallbacks so they never allocate a message.
inline std::string allocation_free_message(std::string_view text) noexcept {
  std::string out;
  if (text.size() <= out.capacity()) {
    out.assign(text.data(), text.size());
  }
  return out;
}

template <class Int>
inline engine::result<Int> narrow_signed_integer(
    const value& input, engine::result<std::int64_t> raw) {
  if (!raw) {
    return std::unexpected<engine::error>{std::move(raw.error())};
  }
  if (*raw < static_cast<std::int64_t>(std::numeric_limits<Int>::min()) ||
      *raw > static_cast<std::int64_t>(std::numeric_limits<Int>::max())) {
    return fail_on(input, engine::error_code::out_of_range,
                   "integer out of range");
  }
  return static_cast<Int>(*raw);
}

template <class Int>
inline engine::result<Int> narrow_unsigned_integer(
    const value& input, engine::result<std::uint64_t> raw) {
  if (!raw) {
    return std::unexpected<engine::error>{std::move(raw.error())};
  }
  if (*raw >
      static_cast<std::uint64_t>(std::numeric_limits<Int>::max())) {
    return fail_on(input, engine::error_code::out_of_range,
                   "integer out of range");
  }
  return static_cast<Int>(*raw);
}

}  // namespace detail

struct member_view {
  std::string_view key;
  reflect::json::ondemand::value value;
};

class array_view {
 public:
  class iterator {
   public:
    iterator() noexcept = default;

    value operator*() const noexcept;
    iterator& operator++() noexcept;
    bool operator==(const iterator& other) const noexcept {
      return ref_.control_ == other.ref_.control_ &&
             current_ == other.current_ && end_ == other.end_;
    }
    bool operator!=(const iterator& other) const noexcept {
      return !(*this == other);
    }

   private:
    friend class array_view;
    iterator(std::uint64_t control,
             const scanner::token* current,
             const scanner::token* end) noexcept
        : ref_(control), current_(current), end_(end) {}
    detail::tape_ref ref_;
    const scanner::token* current_ = nullptr;
    const scanner::token* end_ = nullptr;
  };

  array_view() noexcept = default;
  iterator begin() const noexcept {
    if (ref_.doc() == nullptr) {
      return iterator{};
    }
    return iterator(ref_.control_, first_, end_);
  }
  iterator end() const noexcept {
    if (ref_.doc() == nullptr) {
      return iterator{};
    }
    return iterator(ref_.control_, end_, end_);
  }
  std::size_t size() const noexcept {
    return ref_.doc() == nullptr ? 0 : static_cast<std::size_t>(count_);
  }
  std::size_t count_elements() const noexcept { return size(); }
  bool empty() const noexcept { return size() == 0; }
  // Positional access by element index. Resolves through the owning
  // document's bounded positional cache, so repeated at() calls and rewinds
  // reuse cached child token positions instead of rescanning from the start.
  value at(std::size_t element_index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value at(I element_index) const noexcept {
    return at(static_cast<std::size_t>(element_index));
  }

 private:
  friend class value;
  array_view(const document* doc, const scanner::token* array_token,
             const scanner::token* first, const scanner::token* end,
             std::uint32_t count) noexcept
      : ref_(doc == nullptr ? std::uint64_t{0} : doc->control_),
        array_token_(array_token),
        first_(first),
        end_(end),
        count_(count) {}
  detail::tape_ref ref_;
  const scanner::token* array_token_ = nullptr;
  const scanner::token* first_ = nullptr;
  const scanner::token* end_ = nullptr;
  std::uint32_t count_ = 0;
};

class object_view {
 public:
  class iterator {
   public:
    iterator() noexcept = default;

    member_view operator*() const noexcept;
    iterator& operator++() noexcept;
    bool operator==(const iterator& other) const noexcept {
      return ref_.control_ == other.ref_.control_ &&
             key_ == other.key_ && end_ == other.end_;
    }
    bool operator!=(const iterator& other) const noexcept {
      return !(*this == other);
    }

   private:
    friend class object_view;
    iterator(std::uint64_t control,
             const scanner::token* key,
             const scanner::token* end) noexcept
        : ref_(control), key_(key), end_(end) {}
    detail::tape_ref ref_;
    const scanner::token* key_ = nullptr;
    const scanner::token* end_ = nullptr;
  };

  object_view() noexcept = default;
  iterator begin() const noexcept {
    if (ref_.doc() == nullptr) {
      return iterator{};
    }
    return iterator(ref_.control_, first_, end_);
  }
  iterator end() const noexcept {
    if (ref_.doc() == nullptr) {
      return iterator{};
    }
    return iterator(ref_.control_, end_, end_);
  }
  std::size_t size() const noexcept {
    return ref_.doc() == nullptr ? 0 : static_cast<std::size_t>(count_);
  }
  std::size_t count_elements() const noexcept { return size(); }
  bool empty() const noexcept { return size() == 0; }

 private:
  friend class value;
  object_view(const document* doc, const scanner::token* first,
              const scanner::token* end, std::uint32_t count) noexcept
      : ref_(doc == nullptr ? std::uint64_t{0} : doc->control_),
        first_(first),
        end_(end),
        count_(count) {}
  detail::tape_ref ref_;
  const scanner::token* first_ = nullptr;
  const scanner::token* end_ = nullptr;
  std::uint32_t count_ = 0;
};

// Stateful lookup cursor over one validated on-demand object value.
//
// The cursor starts at the first member. find_field() scans forward only and
// never revisits consumed members; find_field_unordered() scans the remaining
// suffix first and rewinds only when the suffix has no match. Both compare
// decoded key bytes, return the first matching member in scan order, and
// advance the cursor past every examined member. Misses leave the cursor at
// the end; rewind()/reset() restore the first member. Copies have independent
// cursor state and share the immutable document.
class object_lookup {
 public:
  object_lookup() noexcept = default;
  explicit object_lookup(const value& object) noexcept;

  bool valid() const noexcept {
    return ref_.doc() != nullptr && object_valid_;
  }
  bool is_object() const noexcept { return valid(); }
  std::size_t size() const noexcept {
    return valid() ? static_cast<std::size_t>(count_) : 0;
  }
  std::size_t count_elements() const noexcept { return size(); }
  bool empty() const noexcept { return size() == 0; }
  // Member index of the next unread member; equals size() at end.
  std::size_t position() const noexcept {
    return ref_.doc() == nullptr ? 0 : static_cast<std::size_t>(position_);
  }
  bool at_end() const noexcept {
    return ref_.doc() == nullptr || position_ >= count_;
  }

  // Rewind to the first member.
  void rewind() noexcept {
    if (ref_.doc() == nullptr) {
      cursor_ = nullptr;
      position_ = 0;
      return;
    }
    cursor_ = first_;
    position_ = 0;
  }
  void reset() noexcept { rewind(); }

  // Ordered lookup: scan from the current cursor to the end; a key located
  // before the cursor is reported missing. Advances past the match or to end.
  engine::result<value> find_field(std::string_view key) noexcept {
    return find_field_impl<0>(key.data(), key.size(), false);
  }
  // Unordered lookup: scan the remaining suffix, and rewind to scan the
  // consumed prefix only when the suffix has no match.
  engine::result<value> find_field_unordered(std::string_view key) noexcept {
    return find_field_impl<0>(key.data(), key.size(), true);
  }
  template <std::size_t N>
  engine::result<value> find_field(const char (&key)[N]) noexcept {
    if constexpr (N == 1) {
      return find_field_impl<0>(key, 0, false);
    } else {
      return find_field_impl<N - 1>(key, N - 1, false);
    }
  }
  template <std::size_t N>
  engine::result<value> find_field_unordered(const char (&key)[N]) noexcept {
    if constexpr (N == 1) {
      return find_field_impl<0>(key, 0, true);
    } else {
      return find_field_impl<N - 1>(key, N - 1, true);
    }
  }

 private:
  template <std::size_t FixedSize>
  bool key_matches(const document* doc, const scanner::token& key_token,
                   const char* key_data, std::size_t key_size) const noexcept;
  void advance(const document* doc) noexcept;
  template <std::size_t FixedSize>
  engine::result<value> find_field_impl(const char* key_data,
                                        std::size_t key_size,
                                        bool unordered) noexcept;

  detail::tape_ref ref_;
  const scanner::token* object_ = nullptr;
  const scanner::token* base_ = nullptr;
  const scanner::token* first_ = nullptr;
  const scanner::token* cursor_ = nullptr;
  const scanner::token* end_ = nullptr;
  std::uint32_t count_ = 0;
  std::uint32_t position_ = 0;
  bool object_valid_ = false;
};

class owning_document {
 public:
  owning_document() = default;
  owning_document(const owning_document&) = delete;
  owning_document& operator=(const owning_document&) = delete;
  owning_document(owning_document&& other) noexcept
      : storage_(std::move(other.storage_)),
        document_(std::move(other.document_)) {
    document_.rebind_input(storage_);
  }
  owning_document& operator=(owning_document&& other) noexcept {
    if (this != &other) {
      storage_ = std::move(other.storage_);
      document_ = std::move(other.document_);
      document_.rebind_input(storage_);
    }
    return *this;
  }

  std::string_view input() const noexcept { return storage_; }
  std::size_t size() const noexcept { return storage_.size(); }
  bool empty() const noexcept { return storage_.empty(); }
  bool valid() const noexcept { return document_.valid(); }
  value root() const noexcept { return document_.root(); }
  void rewind() const noexcept {}
  value operator[](std::string_view key) const noexcept {
    return document_[key];
  }
  template <std::size_t N>
  value operator[](const char (&key)[N]) const noexcept {
    return document_[key];
  }
  value operator[](std::size_t index) const noexcept {
    return document_[index];
  }
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept {
    return document_[static_cast<std::size_t>(index)];
  }
  value at(std::string_view pointer) const noexcept {
    return document_.at(pointer);
  }
  value at(std::size_t index) const noexcept {
    return document_.at(index);
  }
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value at(I index) const noexcept {
    return document_.at(static_cast<std::size_t>(index));
  }
  value at_pointer(std::string_view pointer) const noexcept {
    return document_.at(pointer);
  }
  bool contains(std::string_view key) const noexcept {
    return document_.contains(key);
  }
  std::optional<value> find_field(std::string_view key) const noexcept {
    return document_.find_field(key);
  }
  std::optional<value> find_field_unordered(
      std::string_view key) const noexcept {
    return document_.find_field_unordered(key);
  }
  template <std::size_t N>
  std::optional<value> find_field(const char (&key)[N]) const noexcept {
    return document_.find_field(key);
  }
  template <std::size_t N>
  std::optional<value> find_field_unordered(
      const char (&key)[N]) const noexcept {
    return document_.find_field_unordered(key);
  }
  object_lookup lookup() const noexcept;
  engine::kind type() const noexcept { return document_.type(); }
  std::string_view raw() const noexcept { return document_.raw(); }
  std::string_view raw_json() const noexcept { return document_.raw(); }
  std::string to_debug_string() const {
    return document_.to_debug_string();
  }
  std::optional<reflect::json::ondemand::number_type> number_type() const
      noexcept {
    return document_.number_type();
  }
  std::optional<reflect::json::ondemand::number_type> get_number_type() const
      noexcept {
    return document_.number_type();
  }
  bool is_number_type(reflect::json::ondemand::number_type expected) const
      noexcept {
    return document_.is_number_type(expected);
  }
  bool is_scalar() const noexcept { return document_.is_scalar(); }
  bool is_integer() const noexcept { return document_.is_integer(); }
  bool is_negative() const noexcept { return document_.is_negative(); }
  std::size_t count_elements() const noexcept {
    return document_.count_elements();
  }
  std::size_t current_depth() const noexcept {
    return document_.current_depth();
  }
  const char* current_location() const noexcept {
    return document_.current_location();
  }
  engine::format::duplicate_keys duplicate_policy() const noexcept {
    return document_.duplicate_policy();
  }
  const scanner::structural_index& index() const noexcept {
    return document_.index();
  }
  std::size_t token_count() const noexcept { return document_.token_count(); }
  engine::result<std::string_view> get_string() const {
    return document_.get_string();
  }
  engine::result<std::int64_t> get_int64() const {
    return document_.get_int64();
  }
  engine::result<std::int32_t> get_int32() const {
    return document_.get_int32();
  }
  engine::result<std::int16_t> get_int16() const {
    return document_.get_int16();
  }
  engine::result<std::int8_t> get_int8() const {
    return document_.get_int8();
  }
  engine::result<std::uint64_t> get_uint64() const {
    return document_.get_uint64();
  }
  engine::result<std::uint32_t> get_uint32() const {
    return document_.get_uint32();
  }
  engine::result<std::uint16_t> get_uint16() const {
    return document_.get_uint16();
  }
  engine::result<std::uint8_t> get_uint8() const {
    return document_.get_uint8();
  }
  engine::result<double> get_double() const { return document_.get_double(); }
  engine::result<bool> get_bool() const { return document_.get_bool(); }
  engine::result<raw_json_string> get_raw_json_string() const {
    return document_.root().get_raw_json_string();
  }
  engine::result<array_view> get_array() const noexcept {
    return document_.root().get_array();
  }
  engine::result<object_view> get_object() const noexcept {
    return document_.root().get_object();
  }
  template <class T>
  engine::result<T> get() const {
    return document_.template get<T>();
  }
  template <class T>
  engine::result<T> get(std::string_view key) const {
    return document_.template get<T>(key);
  }
  template <class T, std::size_t N>
  engine::result<T> get(const char (&key)[N]) const {
    return document_.template get<T>(key);
  }
  template <class T>
  engine::result<T> get_path(std::string_view pointer) const {
    return document_.template get_path<T>(pointer);
  }
  template <class T>
  engine::result<T> to() const {
    return document_.template get<T>();
  }
  const document& as_document() const noexcept { return document_; }
  document& as_document() noexcept { return document_; }

 private:
  friend engine::result<owning_document> parse_owning(std::string input);
  friend engine::result<owning_document> parse_owning(
      std::string input, const engine::format::parse_options& options);
  std::string storage_;
  document document_;
};

// ---------------------------------------------------------------------------
// raw_json_string definitions

inline bool raw_json_string::valid() const noexcept {
  return ref_.doc() != nullptr && token_ != nullptr && token_is_string(*token_);
}

inline bool raw_json_string::is_escaped() const noexcept {
  return ref_.doc() != nullptr && token_ != nullptr &&
         token_->kind == scanner::token_kind::string_escaped;
}

inline std::string_view raw_json_string::raw() const noexcept {
  if (ref_.doc() == nullptr || token_ == nullptr || !token_is_string(*token_)) {
    return {};
  }
  return std::string_view{
      ref_.doc()->input_.data() + token_->begin + 1,
      static_cast<std::size_t>(token_->end - token_->begin - 2)};
}

inline std::string_view raw_json_string::value() const noexcept {
  if (ref_.doc() == nullptr || token_ == nullptr || !token_is_string(*token_)) {
    return {};
  }
  std::string_view decoded;
  if (!ref_.doc()->try_string_content(*token_, decoded)) {
    return {};
  }
  return decoded;
}

inline bool raw_json_string::empty() const noexcept {
  return value().empty();
}

inline std::size_t raw_json_string::size() const noexcept {
  return value().size();
}

// ---------------------------------------------------------------------------
// value definitions

inline const scanner::token* value::token() const noexcept {
  return ref_.doc() == nullptr ? nullptr : token_;
}

inline std::size_t value::offset() const noexcept {
  const scanner::token* item = token();
  return item == nullptr ? 0 : static_cast<std::size_t>(item->begin);
}

inline std::string_view value::source() const noexcept {
  return ref_.doc() == nullptr ? std::string_view{} : ref_.doc()->input_;
}

inline const char* value::current_location() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || ref_.doc() == nullptr) {
    return nullptr;
  }
  return ref_.doc()->input_.data() + item->begin;
}

inline engine::kind value::type() const noexcept {
  // Failed lookups report null_value for historical compatibility while
  // is_null() stays false so invalid and explicit null remain distinguishable.
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  if (item == nullptr) {
    return engine::kind::null_value;
  }
  switch (item->kind) {
    case scanner::token_kind::null_value:
      return engine::kind::null_value;
    case scanner::token_kind::false_value:
    case scanner::token_kind::true_value:
      return engine::kind::boolean;
    case scanner::token_kind::number: {
      const std::string_view text = doc->slice(*item);
      std::int64_t parsed = 0;
      if (!detail::parse_i64_ascii_short(text.data(), text.size(), parsed)) {
        return engine::kind::floating;
      }
      return engine::kind::integer;
    }
    case scanner::token_kind::string:
    case scanner::token_kind::string_escaped:
      return engine::kind::string;
    case scanner::token_kind::array:
      return engine::kind::array;
    case scanner::token_kind::object:
      return engine::kind::object;
  }
  return engine::kind::null_value;
}

inline bool value::is_null() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  return item != nullptr && item->kind == scanner::token_kind::null_value;
}

inline bool value::is_bool() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  return item != nullptr &&
         (item->kind == scanner::token_kind::true_value ||
          item->kind == scanner::token_kind::false_value);
}

inline bool value::is_int64() const noexcept {
  const scanner::token* const item = token();
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return false;
  }
  const document* const doc = ref_.doc();
  if (doc == nullptr) {
    return false;
  }
  const std::string_view text = doc->slice(*item);
  std::int64_t parsed = 0;
  return detail::parse_i64_ascii_short(text.data(), text.size(), parsed);
}

inline bool value::is_double() const noexcept {
  return type() == engine::kind::floating;
}

inline bool value::is_number() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  return item != nullptr && item->kind == scanner::token_kind::number;
}

inline bool value::is_string() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  return item != nullptr && token_is_string(*item);
}

inline bool value::is_array() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  return item != nullptr && item->kind == scanner::token_kind::array;
}

inline bool value::is_object() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  return item != nullptr && item->kind == scanner::token_kind::object;
}

inline bool value::is_scalar() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  return item != nullptr && !token_is_container(*item);
}

inline std::optional<reflect::json::ondemand::number_type>
value::number_type() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return std::nullopt;
  }
  return detail::classify_number_lexeme(doc->slice(*item));
}

inline bool value::is_integer() const noexcept {
  const std::optional<reflect::json::ondemand::number_type> classification =
      number_type();
  return classification.has_value() &&
         *classification !=
             reflect::json::ondemand::number_type::floating_point;
}

inline bool value::is_negative() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  if (item == nullptr || item->kind != scanner::token_kind::number ||
      item->begin >= item->end) {
    return false;
  }
  return doc->input_[item->begin] == '-';
}

inline bool value::is_number_type(
    reflect::json::ondemand::number_type expected) const noexcept {
  const std::optional<reflect::json::ondemand::number_type> classification =
      number_type();
  return classification.has_value() && *classification == expected;
}

inline std::size_t value::current_depth() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || ref_.doc() == nullptr) {
    return 0;
  }
  const scanner::token* const base = ref_.doc()->tokens_;
  const std::size_t pointer_offset =
      static_cast<std::size_t>(item - base);
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  reflect::sanitize::runtime::check_ondemand_token_pointer_witness(
      ref_.doc()->token_count_, pointer_offset,
      reflect::sanitize::runtime::site_ondemand_token_pointer);
#endif
  const std::uint32_t self_index =
      static_cast<std::uint32_t>(pointer_offset);
  if (self_index >= ref_.doc()->token_count_) {
    return 0;
  }
  const std::uint32_t token_total =
      static_cast<std::uint32_t>(ref_.doc()->token_count_);
  const scanner::token* const tokens = base;
  std::size_t depth = 0;
  std::uint32_t position = 0;
  while (position < self_index) {
    const scanner::token& current = tokens[position];
    if (token_is_container(current)) {
      const std::uint32_t subtree_end = current.subtree_end;
      if (subtree_end > position + 1 && subtree_end <= token_total) {
        if (self_index < subtree_end) {
          ++depth;
          ++position;
          continue;
        }
        position = subtree_end;
        continue;
      }
    }
    ++position;
  }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  reflect::sanitize::runtime::check_ondemand_depth_walk_witness(
      ref_.doc()->token_count_, static_cast<std::size_t>(self_index), depth,
      reflect::sanitize::runtime::site_ondemand_depth_walk);
#endif
  return depth;
}

inline bool value::as_bool() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  return item != nullptr && item->kind == scanner::token_kind::true_value;
}

inline std::int64_t value::as_int64() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return 0;
  }
  const std::string_view text = doc->slice(*item);
  std::int64_t parsed = 0;
  if (!detail::parse_i64_ascii_short(text.data(), text.size(), parsed)) {
    return 0;
  }
  return parsed;
}

inline double value::as_double() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return 0.0;
  }
  return detail::parse_double_lexeme(doc->slice(*item));
}

inline std::string_view value::as_string() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  if (item == nullptr || !token_is_string(*item)) {
    return {};
  }
  std::string_view decoded;
  if (!doc->try_string_content(*item, decoded)) {
    return {};
  }
  return decoded;
}

inline array_view value::as_array() const noexcept { return elements(); }

inline object_view value::as_object() const noexcept { return members(); }

inline engine::result<std::string_view> value::get_string() const {
  const scanner::token* item = token();
  if (item == nullptr || ref_.doc() == nullptr || !token_is_string(*item)) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected string");
  }
  return ref_.doc()->string_content(*item);
}

inline engine::result<std::int64_t> value::get_int64() const {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected integer");
  }
  const std::string_view text = ref_.doc()->slice(*item);
  std::int64_t parsed = 0;
  if (detail::parse_i64_ascii_short(text.data(), text.size(), parsed)) {
    return parsed;
  }
  if (detail::has_fraction_or_exponent(text)) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected integer");
  }
  return detail::fail_on(*this, engine::error_code::out_of_range,
                         "integer out of range");
}

inline engine::result<double> value::get_double() const {
  if (!is_number()) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected number");
  }
  const double parsed = as_double();
  if (!std::isfinite(parsed)) {
    return detail::fail_on(*this, engine::error_code::number_out_of_range,
                           "number out of range");
  }
  return parsed;
}

inline engine::result<std::uint64_t> value::get_uint64() const {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected unsigned integer");
  }
  const std::string_view text = ref_.doc()->slice(*item);
  if (text.empty()) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected unsigned integer");
  }
  if (text.front() == '-') {
    if (text.size() == 2 && text[1] == '0') {
      return std::uint64_t{0};
    }
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected unsigned integer");
  }
  std::uint64_t parsed = 0;
  if (detail::parse_u64_lexeme(text, parsed)) {
    return parsed;
  }
  if (detail::has_fraction_or_exponent(text)) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected unsigned integer");
  }
  return detail::fail_on(*this, engine::error_code::out_of_range,
                         "integer out of range");
}

inline engine::result<std::int32_t> value::get_int32() const {
  return detail::narrow_signed_integer<std::int32_t>(*this, get_int64());
}

inline engine::result<std::int16_t> value::get_int16() const {
  return detail::narrow_signed_integer<std::int16_t>(*this, get_int64());
}

inline engine::result<std::int8_t> value::get_int8() const {
  return detail::narrow_signed_integer<std::int8_t>(*this, get_int64());
}

inline engine::result<std::uint32_t> value::get_uint32() const {
  return detail::narrow_unsigned_integer<std::uint32_t>(*this, get_uint64());
}

inline engine::result<std::uint16_t> value::get_uint16() const {
  return detail::narrow_unsigned_integer<std::uint16_t>(*this, get_uint64());
}

inline engine::result<std::uint8_t> value::get_uint8() const {
  return detail::narrow_unsigned_integer<std::uint8_t>(*this, get_uint64());
}

inline engine::result<bool> value::get_bool() const {
  const scanner::token* item = token();
  if (item == nullptr ||
      (item->kind != scanner::token_kind::true_value &&
       item->kind != scanner::token_kind::false_value)) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected boolean");
  }
  return item->kind == scanner::token_kind::true_value;
}

inline engine::result<raw_json_string> value::get_raw_json_string() const {
  const scanner::token* item = token();
  if (item == nullptr || !token_is_string(*item)) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected string");
  }
  return raw_json_string(ref_.doc(), token_);
}

inline engine::result<array_view> value::get_array() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::array) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected array");
  }
  return elements();
}

inline engine::result<object_view> value::get_object() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::object) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected object");
  }
  return members();
}

inline std::string_view value::raw() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  if (item == nullptr) {
    return {};
  }
  return doc->slice(*item);
}

inline std::string_view value::raw_string() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  if (item == nullptr || !token_is_string(*item)) {
    return {};
  }
  return std::string_view{
      doc->input_.data() + item->begin + 1,
      static_cast<std::size_t>(item->end - item->begin - 2)};
}

inline std::string value::to_debug_string() const {
  const scanner::token* item = token();
  if (item == nullptr) {
    return "<invalid>";
  }
  switch (item->kind) {
    case scanner::token_kind::null_value:
      return "null";
    case scanner::token_kind::false_value:
      return "false";
    case scanner::token_kind::true_value:
      return "true";
    case scanner::token_kind::number:
    case scanner::token_kind::string:
    case scanner::token_kind::string_escaped:
      return std::string{raw()};
    case scanner::token_kind::array:
      return "<array count=" + std::to_string(item->count) + ">";
    case scanner::token_kind::object:
      return "<object count=" + std::to_string(item->count) + ">";
  }
  return "<invalid>";
}

inline std::size_t value::size() const noexcept {
  // Container arity only: arrays and objects return their element/member
  // count; scalars (including strings) return 0.
  const scanner::token* item = token();
  if (item == nullptr || !token_is_container(*item)) {
    return 0;
  }
  return item->count;
}

inline bool value::empty() const noexcept { return size() == 0; }

template <std::size_t FixedSize>
REFLECT_ALWAYS_INLINE value value::find_key_scan(
    const char* key_data, std::size_t key_size) const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  if (item == nullptr || item->kind != scanner::token_kind::object) {
    return {};
  }
  const std::uint32_t token_total =
      static_cast<std::uint32_t>(doc->token_count_);
  const std::uint32_t end = item->subtree_end;
  if (token_total == 0 || end > token_total) {
    return {};
  }
  const scanner::token* const tokens = doc->tokens_;
  if (tokens == nullptr || item < tokens) {
    return {};
  }
  const scanner::token* const stop = tokens + end;
  if (item + 1 > stop) {
    return {};
  }
  if (item->count >= document::lookup_cache_min_members) {
    value cached;
    if (doc->lookup_cached(*item,
                            static_cast<std::uint32_t>(item - tokens),
                            key_data, key_size, cached)) {
      return cached;
    }
  }
  const scanner::token* cursor = item + 1;
  const bool first_wins = doc->duplicate_policy_ ==
                          engine::format::duplicate_keys::first_wins;
  const char* const input_data = doc->input_.data();
  const char key_first = key_size == 0 ? '\0' : key_data[0];
  detail::fixed_key_words<FixedSize> expected_words;
  if constexpr (FixedSize != 0 && FixedSize <= 16) {
    expected_words = detail::load_fixed_key<FixedSize>(key_data);
  }
  value matched;
  while (cursor + 1 < stop) {
    const scanner::token& key_token = cursor[0];
    const scanner::token& value_token = cursor[1];
    bool matches = false;
    std::string_view decoded;
    if (key_token.kind == scanner::token_kind::string) {
      const std::size_t length =
          static_cast<std::size_t>(key_token.end - key_token.begin - 2);
      const char* const stored = input_data + key_token.begin + 1;
      if constexpr (FixedSize != 0) {
        if (length == FixedSize) {
          if constexpr (FixedSize <= 16) {
            const detail::fixed_key_words<FixedSize> candidate =
                detail::load_fixed_key<FixedSize>(stored);
            if constexpr (FixedSize <= 8) {
              matches = candidate.first == expected_words.first;
            } else {
              matches = candidate.first == expected_words.first &&
                        candidate.second == expected_words.second;
            }
          } else {
            matches = detail::bytes_equal_fixed<FixedSize>(stored, key_data);
          }
        }
      } else {
        matches =
            length == key_size &&
            (key_size == 0 ||
             (stored[0] == key_first &&
              detail::bytes_equal(stored, key_data, key_size)));
      }
    } else if (doc->try_string_content(key_token, decoded)) {
      if constexpr (FixedSize != 0) {
        if (decoded.size() == FixedSize) {
          if constexpr (FixedSize <= 16) {
            const detail::fixed_key_words<FixedSize> candidate =
                detail::load_fixed_key<FixedSize>(decoded.data());
            if constexpr (FixedSize <= 8) {
              matches = candidate.first == expected_words.first;
            } else {
              matches = candidate.first == expected_words.first &&
                        candidate.second == expected_words.second;
            }
          } else {
            matches = detail::bytes_equal_fixed<FixedSize>(decoded.data(),
                                                           key_data);
          }
        }
      } else {
        matches = decoded.size() == key_size &&
                  (key_size == 0 ||
                   (decoded.front() == key_first &&
                    detail::bytes_equal(decoded.data(), key_data, key_size)));
      }
    }
    if (matches) {
      if (first_wins) {
        return value(doc, cursor + 1);
      }
      matched = value(doc, cursor + 1);
    }
    if (value_token.subtree_end != 0) {
      const std::uint32_t next = value_token.subtree_end;
      if (next <= static_cast<std::uint32_t>(cursor - tokens) ||
          next > end) {
        return {};
      }
      cursor = tokens + next;
    } else {
      cursor += 2;
    }
  }
  return matched;
}

inline value value::operator[](std::string_view key) const noexcept {
  return find_key_scan<0>(key.data(), key.size());
}

inline value value::at(std::size_t element_index) const noexcept {
  return (*this)[element_index];
}

inline value value::operator[](std::size_t element_index) const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  if (item == nullptr || item->kind != scanner::token_kind::array ||
      element_index >= item->count) {
    return {};
  }
  const scanner::token* const tokens = doc->tokens_;
  const std::uint32_t token_total =
      static_cast<std::uint32_t>(doc->token_count_);
  const std::uint32_t end = item->subtree_end;
  if (tokens == nullptr || item < tokens || end > token_total) {
    return {};
  }
  const std::uint32_t self_index =
      static_cast<std::uint32_t>(item - tokens);
  std::uint32_t child_index = 0;
  if (!doc->locate_child_cached(*item, self_index, element_index, false,
                                 child_index) &&
      !doc->locate_child_direct(*item, self_index, element_index, false,
                                 child_index)) {
    return {};
  }
  return value(doc, tokens + child_index);
}

inline bool value::contains(std::string_view key) const noexcept {
  return find(key).has_value();
}

inline std::optional<value> value::find(std::string_view key) const noexcept {
  value found = (*this)[key];
  if (!found.valid()) {
    return std::nullopt;
  }
  return found;
}

namespace detail {

// Shared RFC 6901 walk over an on-demand tape. Diagnostics stay at zero
// location for pointer parity; the existing located helpers pass a callback
// that attaches source offsets.
inline engine::result<value> resolve_pointer_raw(const value& root,
                                                 std::string_view pointer) {
  return reflect::json::pointer::detail::walk_pointer_tokens(
      root, pointer,
      [&](const value&, engine::error_code code, std::string message) {
        return reflect::json::pointer::detail::pointer_error(
            code, std::move(message), pointer);
      });
}

}  // namespace detail

inline engine::result<value> detail::resolve_pointer(
    const value& root, std::string_view pointer) {
  return reflect::json::pointer::detail::walk_pointer_tokens(
      root, pointer,
      [&](const value& at, engine::error_code code, std::string message) {
        engine::error out{at.offset(), std::move(message), code, 0, 0,
                          std::string{pointer}};
        engine::locate_error(root.source(), out);
        return std::unexpected<engine::error>{std::move(out)};
      });
}

// Public on-demand pointer queries. Diagnostics match reflect.json.pointer
// exactly: same codes and messages, raw pointer bytes as path, and a zero
// offset/line/column. The existing at()/get_path() helpers retain their
// located diagnostics.
inline engine::result<value> resolve(const value& root,
                                     std::string_view pointer) {
  return detail::resolve_pointer_raw(root, pointer);
}

inline engine::result<value> resolve(const document& doc,
                                     std::string_view pointer) {
  return resolve(doc.root(), pointer);
}

inline engine::result<value> resolve(const owning_document& doc,
                                     std::string_view pointer) {
  return resolve(doc.as_document(), pointer);
}

inline std::optional<value> find(const value& root,
                                 std::string_view pointer) {
  engine::result<value> resolved = detail::resolve_pointer_raw(root, pointer);
  if (!resolved) {
    return std::nullopt;
  }
  return *resolved;
}

inline std::optional<value> find(const document& doc,
                                 std::string_view pointer) {
  return find(doc.root(), pointer);
}

inline std::optional<value> find(const owning_document& doc,
                                 std::string_view pointer) {
  return find(doc.as_document(), pointer);
}

inline bool contains(const value& root, std::string_view pointer) {
  return find(root, pointer).has_value();
}

inline bool contains(const document& doc, std::string_view pointer) {
  return contains(doc.root(), pointer);
}

inline bool contains(const owning_document& doc, std::string_view pointer) {
  return contains(doc.as_document(), pointer);
}

inline value value::at(std::string_view pointer) const noexcept {
  // Pointer decoding and lookup diagnostics allocate; keep this noexcept
  // accessor from terminating on allocation failure and return an invalid
  // handle instead.
  try {
    engine::result<value> resolved = detail::resolve_pointer(*this, pointer);
    if (!resolved) {
      return {};
    }
    return *resolved;
  } catch (const std::bad_alloc&) {
    return {};
  }
}

inline std::string_view value::key_at(
    std::size_t member_index) const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::object ||
      member_index >= item->count || ref_.doc() == nullptr) {
    return {};
  }
  const scanner::token* const base = ref_.doc()->tokens_;
  if (base == nullptr || item < base) {
    return {};
  }
  const std::uint32_t self_index =
      static_cast<std::uint32_t>(item - base);
  std::uint32_t key_index = 0;
  if (!ref_.doc()->locate_child_cached(*item, self_index, member_index, true,
                                 key_index) &&
      !ref_.doc()->locate_child_direct(*item, self_index, member_index, true,
                                 key_index)) {
    return {};
  }
  const scanner::token* key_token = ref_.doc()->token_at(key_index);
  if (key_token == nullptr) {
    return {};
  }
  std::string_view decoded;
  if (!ref_.doc()->try_string_content(*key_token, decoded)) {
    return {};
  }
  return decoded;
}

inline array_view value::elements() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  if (item == nullptr || item->kind != scanner::token_kind::array) {
    return array_view{};
  }
  const scanner::token* const base = doc->tokens_;
  return array_view(doc, item, item + 1, base + item->subtree_end,
                    item->count);
}

inline object_view value::members() const noexcept {
  const document* const doc = ref_.doc();
  const scanner::token* const item = doc == nullptr ? nullptr : token_;
  if (item == nullptr || item->kind != scanner::token_kind::object) {
    return object_view{};
  }
  const scanner::token* const base = doc->tokens_;
  return object_view(doc, item + 1, base + item->subtree_end, item->count);
}

inline object_view value::items() const noexcept { return members(); }

inline value array_view::at(std::size_t element_index) const noexcept {
  const document* const doc = ref_.doc();
  if (doc == nullptr || array_token_ == nullptr ||
      element_index >= count_) {
    return {};
  }
  const scanner::token* const base = doc->tokens_;
  if (base == nullptr || array_token_ < base) {
    return {};
  }
  const std::uint32_t self_index =
      static_cast<std::uint32_t>(array_token_ - base);
  std::uint32_t child_index = 0;
  bool found = array_token_ == base &&
               doc->locate_root_child_cached_fast(element_index,
                                                   child_index);
  if (!found) {
    found = doc->locate_child_cached(*array_token_, self_index, element_index,
                                      false, child_index);
  }
  if (!found) {
    found = doc->locate_child_direct(*array_token_, self_index, element_index,
                                      false, child_index);
  }
  if (!found) {
    return {};
  }
  return value(doc, base + child_index);
}

inline value array_view::iterator::operator*() const noexcept {
  const document* const doc = ref_.doc();
  if (doc == nullptr || current_ == nullptr) {
    return {};
  }
  return value(doc, current_);
}

inline array_view::iterator& array_view::iterator::operator++() noexcept {
  const document* const doc = ref_.doc();
  if (doc != nullptr && current_ != nullptr && current_ < end_) {
    if (current_->subtree_end != 0) {
      const scanner::token* const base = doc->tokens_;
      const scanner::token* const next = base + current_->subtree_end;
      current_ = (next > current_ && next <= end_) ? next : end_;
    } else {
      ++current_;
    }
  }
  return *this;
}

inline member_view object_view::iterator::operator*() const noexcept {
  const document* const doc = ref_.doc();
  if (doc == nullptr || key_ == nullptr) {
    return member_view{std::string_view{}, value{}};
  }
  const scanner::token& key_token = *key_;
  std::string_view decoded;
  if (!doc->try_string_content(key_token, decoded)) {
    return member_view{std::string_view{}, value{}};
  }
  return member_view{decoded, value(doc, key_ + 1)};
}

inline object_view::iterator& object_view::iterator::operator++() noexcept {
  const document* const doc = ref_.doc();
  if (doc != nullptr && key_ != nullptr && key_ < end_) {
    if (key_ + 1 >= end_) {
      key_ = end_;
      return *this;
    }
    const scanner::token& value_token = key_[1];
    if (value_token.subtree_end != 0) {
      const scanner::token* const base = doc->tokens_;
      const scanner::token* const next = base + value_token.subtree_end;
      key_ = (next > key_ && next <= end_) ? next : end_;
    } else {
      key_ += 2;
    }
  }
  return *this;
}


// ---------------------------------------------------------------------------
// object_lookup definitions

inline object_lookup::object_lookup(const value& object) noexcept {
  const document* const doc = detail::value_access::doc_of(object);
  if (doc == nullptr) {
    return;
  }
  const scanner::token* const base = detail::value_access::token_data(*doc);
  const std::uint32_t total = detail::value_access::token_size_of(*doc);
  if (base == nullptr || !object.valid()) {
    return;
  }
  const std::uint32_t index = detail::value_access::index_of(object);
  if (index >= total) {
    return;
  }
  ref_ = detail::tape_ref(detail::value_access::control_of(*doc));
  object_ = base + index;
  if (object_->kind != scanner::token_kind::object) {
    return;
  }
  const std::uint32_t end_index = object_->subtree_end;
  if (end_index > total || index + 1U > end_index) {
    return;
  }
  base_ = base;
  first_ = base + index + 1U;
  end_ = base + end_index;
  cursor_ = first_;
  count_ = object_->count;
  position_ = 0;
  object_valid_ = true;
}

template <std::size_t FixedSize>
inline bool object_lookup::key_matches(const document* doc,
                                       const scanner::token& key_token,
                                       const char* key_data,
                                       std::size_t key_size) const noexcept {
  if (doc == nullptr) {
    return false;
  }
  if (key_token.kind == scanner::token_kind::string) {
    if (key_token.end < key_token.begin + 2U) {
      return false;
    }
    const std::size_t length =
        static_cast<std::size_t>(key_token.end - key_token.begin - 2U);
    const char* const stored = doc->input_.data() + key_token.begin + 1U;
    if constexpr (FixedSize != 0) {
      return length == FixedSize &&
             detail::bytes_equal_fixed<FixedSize>(stored, key_data);
    } else {
      if (length != key_size) {
        return false;
      }
      if (key_size == 0) {
        return true;
      }
      return stored[0] == key_data[0] &&
             detail::bytes_equal(stored, key_data, key_size);
    }
  }
  if (key_token.kind == scanner::token_kind::string_escaped) {
    std::string_view decoded;
    if (!detail::value_access::try_content_of(*doc, key_token, decoded)) {
      return false;
    }
    if constexpr (FixedSize != 0) {
      return decoded.size() == FixedSize &&
             detail::bytes_equal_fixed<FixedSize>(decoded.data(), key_data);
    } else {
      if (decoded.size() != key_size) {
        return false;
      }
      if (key_size == 0) {
        return true;
      }
      return decoded.front() == key_data[0] &&
             detail::bytes_equal(decoded.data(), key_data, key_size);
    }
  }
  return false;
}

REFLECT_ALWAYS_INLINE void object_lookup::advance(
    const document* doc) noexcept {
  if (doc == nullptr) {
    cursor_ = nullptr;
    position_ = count_;
    return;
  }
  if (cursor_ == nullptr || cursor_ >= end_ || cursor_ + 1 >= end_) {
    cursor_ = end_;
    position_ = count_;
    return;
  }
  const scanner::token& value_token = cursor_[1];
  const scanner::token* next = nullptr;
  if (detail::token_is_container(value_token)) {
    const std::uint32_t next_index = value_token.subtree_end;
    const std::uint32_t current_index =
        static_cast<std::uint32_t>(cursor_ - base_);
    const std::uint32_t end_index =
        static_cast<std::uint32_t>(end_ - base_);
    if (next_index <= current_index || next_index > end_index) {
      next = end_;
    } else {
      next = base_ + next_index;
    }
  } else {
    next = cursor_ + 2;
    if (next > end_) {
      next = end_;
    }
  }
  cursor_ = next;
  if (cursor_ >= end_) {
    cursor_ = end_;
    position_ = count_;
  } else if (position_ < count_) {
    ++position_;
  }
}

template <std::size_t FixedSize>
inline engine::result<value> object_lookup::find_field_impl(
    const char* key_data, std::size_t key_size, bool unordered) noexcept {
  // Decoding escaped keys and building missing-key diagnostics can allocate.
  // Keep the noexcept cursor from terminating on std::bad_alloc and fall back
  // to a deterministic error result with the source location preserved. The
  // fallback messages are short fixed literals copied without attempting a
  // heap allocation: type_mismatch keeps "expected object", while missing_key
  // uses "missing key" when the full "missing key '<key>'" diagnostic cannot
  // be allocated.
  try {
    const document* const doc = ref_.doc();
    if (doc == nullptr || !object_valid_) {
      value invalid_handle = doc == nullptr ? value{} : value(doc, object_);
      return detail::fail_on(
          invalid_handle, engine::error_code::type_mismatch,
          detail::allocation_free_message("expected object"));
    }
    const scanner::token* const resume = cursor_;
    while (cursor_ < end_) {
      if (cursor_ + 1 >= end_) {
        cursor_ = end_;
        position_ = count_;
        break;
      }
      const scanner::token* const matched = cursor_;
      if (key_matches<FixedSize>(doc, matched[0], key_data, key_size)) {
        advance(doc);
        return value(doc, matched + 1);
      }
      advance(doc);
    }
    if (unordered) {
      if (resume > first_) {
        cursor_ = first_;
        position_ = 0;
        while (cursor_ < resume && cursor_ + 1 < end_) {
          const scanner::token* const matched = cursor_;
          if (key_matches<FixedSize>(doc, matched[0], key_data, key_size)) {
            advance(doc);
            return value(doc, matched + 1);
          }
          advance(doc);
        }
      }
      cursor_ = end_;
      position_ = count_;
    }
    std::string message = "missing key '";
    if (key_size != 0 && key_data != nullptr) {
      message.append(key_data, key_size);
    }
    message.push_back('\'');
    return detail::fail_on(value(doc, object_),
                           engine::error_code::missing_key,
                           std::move(message));
  } catch (const std::bad_alloc&) {
    const document* const doc = ref_.doc();
    value at = doc == nullptr ? value{} : value(doc, object_);
    const bool valid_object = doc != nullptr && object_valid_;
    engine::error fallback{
        at.offset(),
        detail::allocation_free_message(valid_object ? "missing key"
                                                     : "expected object"),
        valid_object ? engine::error_code::missing_key
                     : engine::error_code::type_mismatch,
        0,
        0,
        std::string{}};
    engine::locate_error(at.source(), fallback);
    return std::unexpected<engine::error>{std::move(fallback)};
  }
}

inline object_lookup value::lookup() const noexcept {
  return object_lookup(*this);
}

inline object_lookup document::lookup() const noexcept {
  return root().lookup();
}

inline object_lookup owning_document::lookup() const noexcept {
  return document_.root().lookup();
}

template <class T>
engine::result<T> value::get() const {
  return detail::read_ondemand<T>(*this);
}

template <class T>
engine::result<T> value::get(std::string_view key) const {
  if (!is_object()) {
    return detail::fail_on(*this, engine::error_code::type_mismatch,
                           "expected object",
                           "/" + detail::escape_pointer_token(key));
  }
  std::optional<value> found = find(key);
  if (!found.has_value()) {
    return detail::fail_on(*this, engine::error_code::missing_key,
                           "missing key '" + std::string{key} + "'",
                           "/" + detail::escape_pointer_token(key));
  }
  engine::result<T> parsed = detail::read_ondemand<T>(*found);
  if (!parsed) {
    engine::error problem = std::move(parsed.error());
    problem.path = "/" + detail::escape_pointer_token(key) + problem.path;
    return std::unexpected<engine::error>{std::move(problem)};
  }
  return parsed;
}

template <class T>
engine::result<T> value::get_path(std::string_view pointer) const {
  engine::result<value> resolved = detail::resolve_pointer(*this, pointer);
  if (!resolved) {
    return std::unexpected<engine::error>{std::move(resolved.error())};
  }
  engine::result<T> parsed = detail::read_ondemand<T>(*resolved);
  if (!parsed) {
    engine::error problem = std::move(parsed.error());
    problem.path = std::string{pointer} + problem.path;
    return std::unexpected<engine::error>{std::move(problem)};
  }
  return parsed;
}

template <class T>
engine::result<T> value::to() const {
  return detail::read_ondemand<T>(*this);
}

// ---------------------------------------------------------------------------
// document definitions

inline std::string_view document::decode_token(
    const scanner::token& item) const {
  const cache_guard guard{decode_cache_lock_};
  const std::size_t mask =
      decoded_table_.empty() ? 0 : decoded_table_.size() - 1;
  if (!decoded_table_.empty() && decoded_cache_) {
    const std::vector<std::unique_ptr<decoded_entry>>& cache =
        *decoded_cache_;
    std::size_t slot =
        (static_cast<std::uint64_t>(item.begin) * 0x9E3779B97F4A7C15ULL) >>
        32 & mask;
    for (;;) {
      const std::uint32_t entry = decoded_table_[slot];
      if (entry == 0) {
        break;
      }
      const decoded_entry& cached =
          *cache[static_cast<std::size_t>(entry - 1)];
      if (cached.begin == item.begin) {
        return cached.text;
      }
      slot = (slot + 1) & mask;
    }
  }
  const std::string_view body = input_.substr(
      item.begin + 1,
      static_cast<std::size_t>(item.end - item.begin - 2));
  std::string storage;
  if (body.size() > 15U) {
    storage.reserve(body.size());
  }
  engine::error error;
  if (!scanner::decode_string(body,
                              static_cast<std::size_t>(item.begin) + 1,
                              storage, error, validate_utf8_)) {
    return {};
  }
  // Allocate the entry and any table growth before mutating the cache or
  // index so a failed decode leaves the document state intact.
  auto entry = std::make_unique<decoded_entry>(
      decoded_entry{item.begin, std::move(storage)});
  if (!decoded_cache_) {
    decoded_cache_.emplace();
  }
  auto& cache = *decoded_cache_;
  const std::size_t new_index = cache.size() + 1U;
  const std::uint32_t new_entry = static_cast<std::uint32_t>(new_index);
  const auto insert_index = [](std::vector<std::uint32_t>& table,
                               std::uint32_t index,
                               std::uint32_t begin) {
    const std::size_t table_mask = table.size() - 1U;
    std::size_t slot =
        (static_cast<std::uint64_t>(begin) * 0x9E3779B97F4A7C15ULL) >>
        32 & table_mask;
    while (table[slot] != 0) {
      slot = (slot + 1U) & table_mask;
    }
    table[slot] = index;
  };
  if (decoded_table_.empty()) {
    std::vector<std::uint32_t> initial(16U, 0);
    insert_index(initial, new_entry, item.begin);
    cache.push_back(std::move(entry));
    decoded_table_.swap(initial);
  } else if (new_index * 2U > decoded_table_.size()) {
    std::vector<std::uint32_t> grown(decoded_table_.size() * 2U, 0);
    for (std::uint32_t i = 1; i < new_entry; ++i) {
      insert_index(grown, i,
                   cache[static_cast<std::size_t>(i - 1)]->begin);
    }
    insert_index(grown, new_entry, item.begin);
    cache.push_back(std::move(entry));
    decoded_table_.swap(grown);
  } else {
    cache.push_back(std::move(entry));
    insert_index(decoded_table_, new_entry, item.begin);
  }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  if (validate_utf8_) {
    reflect::sanitize::runtime::check_utf8_witness(
        cache.back()->text,
        reflect::sanitize::runtime::site_ondemand_decode_token);
  }
#endif
  return cache.back()->text;
}

inline bool document::try_decode_token(
    const scanner::token& item, std::string_view& decoded) const noexcept {
  try {
    decoded = decode_token(item);
  } catch (const std::bad_alloc&) {
    return false;
  }
  // A validated escaped token decodes to at least one byte; an empty result
  // means the decode failed and must not be compared as an empty key.
  if (decoded.empty() && item.end > item.begin + 2U) {
    return false;
  }
  return true;
}

inline std::string_view document::string_content(
    const scanner::token& item) const {
  if (item.kind == scanner::token_kind::string_escaped) {
    return decode_token(item);
  }
  return std::string_view{
      input_.data() + item.begin + 1,
      static_cast<std::size_t>(item.end - item.begin - 2)};
}

inline bool document::try_string_content(
    const scanner::token& item, std::string_view& decoded) const noexcept {
  if (item.kind == scanner::token_kind::string_escaped) {
    return try_decode_token(item, decoded);
  }
  decoded = std::string_view{
      input_.data() + item.begin + 1,
      static_cast<std::size_t>(item.end - item.begin - 2)};
  return true;
}

inline bool document::lookup_cache_matches(std::uint32_t key_token_index,
                                           const char* key_data,
                                           std::size_t key_size) const noexcept {
  if (tokens_ == nullptr || key_token_index >= token_count_) {
    return false;
  }
  const scanner::token& key_token = tokens_[key_token_index];
  if (key_token.kind == scanner::token_kind::string) {
    if (key_token.end < key_token.begin + 2U) {
      return false;
    }
    const std::size_t length =
        static_cast<std::size_t>(key_token.end - key_token.begin - 2U);
    return length == key_size &&
           (key_size == 0 ||
            detail::bytes_equal(input_.data() + key_token.begin + 1U,
                                key_data, key_size));
  }
  std::string_view stored;
  if (!try_string_content(key_token, stored)) {
    return false;
  }
  return stored.size() == key_size &&
         (key_size == 0 ||
          detail::bytes_equal(stored.data(), key_data, key_size));
}

inline bool document::lookup_cache_rebuild(
    lookup_cache_slot& slot, const scanner::token& object,
    std::uint32_t object_index) const noexcept {
  try {
    const std::uint32_t token_total =
        static_cast<std::uint32_t>(token_count_);
    const std::uint32_t end = object.subtree_end;
    if (tokens_ == nullptr || object_index >= token_total ||
        end > token_total || object_index + 1U > end) {
      return false;
    }
    const scanner::token* const stop = tokens_ + end;
    const scanner::token* cursor = tokens_ + object_index + 1U;
    if (cursor > stop) {
      return false;
    }
    std::size_t needed = static_cast<std::size_t>(object.count) * 2U;
    if (needed < 8U) {
      needed = 8U;
    }
    std::size_t table_size = 8U;
    while (table_size < needed) {
      table_size <<= 1U;
    }
    slot.table.assign(table_size, lookup_cache_entry{});
    const std::size_t mask = table_size - 1U;
    const bool first_wins =
        duplicate_policy_ == engine::format::duplicate_keys::first_wins;
    while (cursor < stop) {
      if (cursor + 1 >= stop) {
        return false;
      }
      const scanner::token& key_token = cursor[0];
      const scanner::token& value_token = cursor[1];
      std::string_view key_view;
      if (key_token.kind == scanner::token_kind::string) {
        if (key_token.end < key_token.begin + 2U) {
          return false;
        }
        key_view = std::string_view{
            input_.data() + key_token.begin + 1U,
            static_cast<std::size_t>(key_token.end - key_token.begin - 2U)};
      } else if (key_token.kind == scanner::token_kind::string_escaped) {
        if (!try_string_content(key_token, key_view)) {
          return false;
        }
        if (key_view.empty() && key_token.end > key_token.begin + 2U) {
          return false;
        }
      } else {
        return false;
      }
      const std::uint32_t hash =
          detail::hash_key_bytes(key_view.data(), key_view.size());
      const std::uint32_t key_index =
          static_cast<std::uint32_t>(cursor - tokens_);
      std::size_t position = static_cast<std::size_t>(hash) & mask;
      bool duplicate = false;
      while (slot.table[position].key_token != 0) {
        const lookup_cache_entry& entry = slot.table[position];
        if (entry.hash == hash &&
            lookup_cache_matches(entry.key_token, key_view.data(),
                                 key_view.size())) {
          if (!first_wins) {
            slot.table[position].key_token = key_index;
          }
          duplicate = true;
          break;
        }
        position = (position + 1U) & mask;
      }
      if (!duplicate) {
        slot.table[position] = lookup_cache_entry{hash, key_index};
      }
      if (value_token.subtree_end != 0) {
        const std::uint32_t next = value_token.subtree_end;
        const std::uint32_t current =
            static_cast<std::uint32_t>(cursor - tokens_);
        if (next <= current || next > end) {
          return false;
        }
        cursor = tokens_ + next;
      } else {
        cursor += 2;
      }
    }
    return true;
  } catch (const std::bad_alloc&) {
    slot.table.clear();
    return false;
  }
}

REFLECT_ALWAYS_INLINE bool document::lookup_cached(
    const scanner::token& object, std::uint32_t object_index,
    const char* key_data, std::size_t key_size, value& out) const noexcept {
  if (object.count < lookup_cache_min_members) {
    return false;
  }
  return lookup_cached_impl(object, object_index, key_data, key_size, out);
}

inline bool document::lookup_cached_impl(const scanner::token& object,
                                         std::uint32_t object_index,
                                         const char* key_data,
                                         std::size_t key_size,
                                         value& out) const noexcept {
  const cache_guard guard{lookup_cache_lock_};
  lookup_cache_slot* slot = nullptr;
  for (auto& candidate : lookup_cache_) {
    if (candidate.object_token == object_index) {
      slot = &candidate;
      break;
    }
  }
  if (slot == nullptr) {
    slot = &lookup_cache_[lookup_cache_next_ % cache_slots];
    lookup_cache_next_ = (lookup_cache_next_ + 1U) % cache_slots;
    slot->object_token = no_cache_token;
    if (!lookup_cache_rebuild(*slot, object, object_index)) {
      slot->table.clear();
      return false;
    }
    slot->object_token = object_index;
  }
  if (slot->table.empty()) {
    return false;
  }
  const std::size_t mask = slot->table.size() - 1U;
  const std::uint32_t hash =
      detail::hash_key_bytes(key_data, key_size);
  std::size_t position = static_cast<std::size_t>(hash) & mask;
  for (;;) {
    const lookup_cache_entry& entry = slot->table[position];
    if (entry.key_token == 0) {
      out = value{};
      return true;
    }
    if (entry.hash == hash &&
        lookup_cache_matches(entry.key_token, key_data, key_size)) {
      out = value(this, entry.key_token + 1U);
      return true;
    }
    position = (position + 1U) & mask;
  }
}

inline bool document::locate_child_direct(const scanner::token& container,
                                         std::uint32_t container_index,
                                         std::size_t target_index,
                                         bool object_keys,
                                         std::uint32_t& out_token) const
    noexcept {
  const std::uint32_t token_total =
      static_cast<std::uint32_t>(token_count_);
  const std::uint32_t end = container.subtree_end;
  if (tokens_ == nullptr || container_index >= token_total ||
      end > token_total) {
    return false;
  }
  std::uint32_t current = container_index + 1U;
  for (std::size_t index = 0; index < target_index; ++index) {
    if (current >= end) {
      return false;
    }
    if (object_keys) {
      if (current + 1U >= end) {
        return false;
      }
      const scanner::token& value_token = tokens_[current + 1U];
      if (value_token.subtree_end != 0) {
        const std::uint32_t next = value_token.subtree_end;
        if (next <= current + 1U || next > end) {
          return false;
        }
        current = next;
      } else {
        current += 2U;
      }
    } else {
      const scanner::token& child = tokens_[current];
      if (child.subtree_end != 0) {
        const std::uint32_t next = child.subtree_end;
        if (next <= current || next > end) {
          return false;
        }
        current = next;
      } else {
        ++current;
      }
    }
  }
  if (current >= end) {
    return false;
  }
  out_token = current;
  return true;
}

REFLECT_ALWAYS_INLINE bool document::locate_child_cached_fast(
    std::uint32_t container_index, std::size_t target_index,
    std::uint32_t& out_token) const noexcept {
  if (target_index >= position_cache_inline) {
    return false;
  }
  const std::uint32_t target = static_cast<std::uint32_t>(target_index);
  const std::uint32_t preferred = position_slot_for(container_index);
  if (position_slot_lookup(position_cache_[preferred], container_index, target,
                           out_token)) {
    return true;
  }
  for (std::uint32_t index = 0; index < cache_slots; ++index) {
    if (index != preferred &&
        position_slot_lookup(position_cache_[index], container_index, target,
                             out_token)) {
      return true;
    }
  }
  return false;
}

REFLECT_ALWAYS_INLINE bool document::locate_root_child_cached_fast(
    std::size_t target_index, std::uint32_t& out_token) const noexcept {
  if (target_index >= position_cache_inline) {
    return false;
  }
  const position_cache_slot& slot = position_cache_[0];
  const std::uint32_t sequence =
      slot.sequence.load(std::memory_order_acquire);
  if ((sequence & 1U) != 0U) {
    return false;
  }
  const std::uint32_t cached =
      slot.inline_size.load(std::memory_order_relaxed);
  if (target_index >= cached) {
    return false;
  }
  const std::uint32_t target = static_cast<std::uint32_t>(target_index);
  const std::uint32_t token =
      slot.inline_tokens[target].load(std::memory_order_relaxed);
  if (slot.sequence.load(std::memory_order_acquire) != sequence) {
    return false;
  }
  out_token = token;
  return true;
}

REFLECT_ALWAYS_INLINE bool document::locate_child_cached(
    const scanner::token& container, std::uint32_t container_index,
    std::size_t target_index, bool object_keys,
    std::uint32_t& out_token) const noexcept {
  if (locate_child_cached_fast(container_index, target_index, out_token)) {
    return true;
  }
  return locate_child_cached_impl(container, container_index, target_index,
                                  object_keys, out_token);
}

inline bool document::locate_child_cached_impl(
    const scanner::token& container, std::uint32_t container_index,
    std::size_t target_index, bool object_keys,
    std::uint32_t& out_token) const noexcept {
  const std::uint32_t token_total =
      static_cast<std::uint32_t>(token_count_);
  const std::uint32_t end = container.subtree_end;
  if (tokens_ == nullptr || container_index >= token_total ||
      end > token_total) {
    return false;
  }
  const cache_guard guard{position_cache_lock_};
  const std::uint32_t preferred = position_slot_for(container_index);
  position_cache_slot* slot = nullptr;
  if (position_cache_[preferred].container_token.load(
          std::memory_order_relaxed) == container_index) {
    slot = &position_cache_[preferred];
  } else {
    for (auto& candidate : position_cache_) {
      if (candidate.container_token.load(std::memory_order_relaxed) ==
          container_index) {
        slot = &candidate;
        break;
      }
    }
  }
  bool fresh = false;
  if (slot == nullptr) {
    slot = &position_cache_[preferred];
    fresh = true;
  } else {
    const std::size_t cached = slot->size_locked();
    if (target_index < cached) {
      out_token = slot->at_locked(target_index);
      return true;
    }
  }
  const position_cache_write_guard write_guard{*slot};
  if (fresh) {
    slot->reset_locked();
  }
  try {
    const std::size_t cached = fresh ? 0U : slot->size_locked();
    std::uint32_t current =
        cached == 0U ? container_index + 1U : slot->back_locked();
    std::size_t produced = cached;
    while (produced <= target_index) {
      if (produced != 0) {
        if (current >= end) {
          slot->reset_locked();
          return false;
        }
        const scanner::token& previous = tokens_[current];
        if (object_keys) {
          if (current + 1U >= end) {
            slot->reset_locked();
            return false;
          }
          const scanner::token& value_token = tokens_[current + 1U];
          if (value_token.subtree_end != 0) {
            const std::uint32_t next = value_token.subtree_end;
            if (next <= current + 1U || next > end) {
              slot->reset_locked();
              return false;
            }
            current = next;
          } else {
            current += 2U;
          }
        } else {
          if (previous.subtree_end != 0) {
            const std::uint32_t next = previous.subtree_end;
            if (next <= current || next > end) {
              slot->reset_locked();
              return false;
            }
            current = next;
          } else {
            current += 1U;
          }
        }
      }
      if (current >= end) {
        slot->reset_locked();
        return false;
      }
      slot->push_locked(current, target_index);
      ++produced;
    }
    out_token = slot->at_locked(target_index);
    slot->container_token.store(container_index, std::memory_order_relaxed);
    return true;
  } catch (const std::bad_alloc&) {
    slot->reset_locked();
    return false;
  }
}

inline engine::result<document> document::parse(
    std::string_view input, const engine::format::parse_options& options) {
  engine::result<scanner::structural_index> built =
      scanner::build(input, options);
  if (!built) {
    return std::unexpected<engine::error>{std::move(built.error())};
  }
  document doc;
  doc.input_ = input;
  doc.index_ = std::move(*built);
  doc.refresh_token_view();
  doc.duplicate_policy_ = options.duplicates;
  doc.validate_utf8_ = options.validate_utf8;
  doc.control_ = detail::acquire_tape_control(&doc);
  return doc;
}

inline void document::locate_error(engine::error& out) const noexcept {
  const cache_guard guard{location_cache_lock_};
  engine::locate_error(input_, out, location_cache_);
}

inline value document::root() const noexcept {
  if (token_count_ == 0) {
    return {};
  }
  return value(this, std::uint32_t{0});
}

inline value document::operator[](std::string_view key) const noexcept {
  return root()[key];
}

template <std::size_t N>
inline value document::operator[](const char (&key)[N]) const noexcept {
  if constexpr (N == 1) {
    return root()[std::string_view{}];
  } else {
    return root()[key];
  }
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

inline value document::at(std::string_view pointer) const noexcept {
  return root().at(pointer);
}

inline value document::at(std::size_t index) const noexcept {
  if (tokens_ == nullptr || token_count_ == 0) {
    return {};
  }
  const scanner::token& root_token = tokens_[0];
  if (root_token.kind != scanner::token_kind::array ||
      index >= root_token.count) {
    return {};
  }
  std::uint32_t child_index = 0;
  bool found = locate_root_child_cached_fast(index, child_index);
  if (!found) {
    found = locate_child_cached(root_token, 0U, index, false, child_index);
  }
  if (!found) {
    found = locate_child_direct(root_token, 0U, index, false, child_index);
  }
  if (!found) {
    return {};
  }
  return value(this, tokens_ + child_index);
}

template <std::integral I>
  requires(!std::same_as<std::remove_cv_t<I>, bool> &&
           !std::same_as<std::remove_cv_t<I>, char>)
value document::at(I index) const noexcept {
  return at(static_cast<std::size_t>(index));
}

inline value document::at_pointer(std::string_view pointer) const noexcept {
  return root().at(pointer);
}

inline bool document::contains(std::string_view key) const noexcept {
  return root().contains(key);
}


inline engine::kind document::type() const noexcept { return root().type(); }

inline std::string_view document::raw() const noexcept { return root().raw(); }

inline std::optional<reflect::json::ondemand::number_type>
document::number_type() const noexcept {
  return root().number_type();
}

inline bool document::is_scalar() const noexcept {
  return root().is_scalar();
}

inline bool document::is_integer() const noexcept {
  return root().is_integer();
}

inline bool document::is_negative() const noexcept {
  return root().is_negative();
}

inline std::size_t document::count_elements() const noexcept {
  return root().size();
}

inline std::size_t document::current_depth() const noexcept {
  return root().current_depth();
}

inline std::string document::to_debug_string() const {
  return root().to_debug_string();
}

inline const char* document::current_location() const noexcept {
  return root().current_location();
}

inline engine::result<std::string_view> document::get_string() const {
  return root().get_string();
}

inline engine::result<std::int64_t> document::get_int64() const {
  return root().get_int64();
}

inline engine::result<std::int32_t> document::get_int32() const {
  return root().get_int32();
}

inline engine::result<std::int16_t> document::get_int16() const {
  return root().get_int16();
}

inline engine::result<std::int8_t> document::get_int8() const {
  return root().get_int8();
}

inline engine::result<std::uint64_t> document::get_uint64() const {
  return root().get_uint64();
}

inline engine::result<std::uint32_t> document::get_uint32() const {
  return root().get_uint32();
}

inline engine::result<std::uint16_t> document::get_uint16() const {
  return root().get_uint16();
}

inline engine::result<std::uint8_t> document::get_uint8() const {
  return root().get_uint8();
}

inline engine::result<double> document::get_double() const {
  return root().get_double();
}

inline engine::result<bool> document::get_bool() const {
  return root().get_bool();
}

inline engine::result<raw_json_string> document::get_raw_json_string() const {
  return root().get_raw_json_string();
}

inline engine::result<array_view> document::get_array() const noexcept {
  return root().get_array();
}

inline engine::result<object_view> document::get_object() const noexcept {
  return root().get_object();
}

inline std::optional<value> document::find_field(
    std::string_view key) const noexcept {
  return root().find_field(key);
}

inline std::optional<value> document::find_field_unordered(
    std::string_view key) const noexcept {
  return root().find_field_unordered(key);
}

template <std::size_t N>
inline std::optional<value> document::find_field(
    const char (&key)[N]) const noexcept {
  return root().find_field(key);
}

template <std::size_t N>
inline std::optional<value> document::find_field_unordered(
    const char (&key)[N]) const noexcept {
  return root().find_field_unordered(key);
}


template <class T>
engine::result<T> document::get() const {
  return root().template get<T>();
}

template <class T>
engine::result<T> document::get(std::string_view key) const {
  return root().template get<T>(key);
}

template <class T>
engine::result<T> document::get_path(std::string_view pointer) const {
  return root().template get_path<T>(pointer);
}

template <class T>
engine::result<T> document::to() const {
  return root().template get<T>();
}

inline engine::result<document> parse(std::string_view input) {
  return document::parse(input);
}

inline engine::result<document> parse(
    std::string_view input, const engine::format::parse_options& options) {
  return document::parse(input, options);
}

inline engine::result<owning_document> parse_owning(
    std::string input, const engine::format::parse_options& options) {
  engine::result<document> parsed =
      document::parse(std::string_view{input}, options);
  if (!parsed) {
    return std::unexpected<engine::error>{std::move(parsed.error())};
  }
  owning_document out;
  out.storage_ = std::move(input);
  out.document_ = std::move(*parsed);
  out.document_.rebind_input(out.storage_);
  return out;
}

inline engine::result<owning_document> parse_owning(std::string input) {
  return parse_owning(std::move(input), engine::format::parse_options{});
}

// ---------------------------------------------------------------------------
// Typed extraction

namespace detail {

template <class T>
engine::result<T> fail_token(const document* doc, const scanner::token* item,
                             engine::error_code code, std::string message,
                             std::string path = {}) {
  const std::size_t offset =
      item == nullptr ? 0 : static_cast<std::size_t>(item->begin);
  const std::string_view source =
      doc == nullptr ? std::string_view{} : value_access::input_of(*doc);
  engine::error out{offset, std::move(message), code, 0, 0, std::move(path)};
  engine::locate_error(source, out);
  return std::unexpected<engine::error>{std::move(out)};
}

struct read_context {
  const document* doc = nullptr;
  const scanner::token* tokens = nullptr;
  std::uint32_t token_count = 0;
  const char* data = nullptr;
  bool first_wins = false;
  // Set only by the success-only direct_parse path: floating tokens whose
  // nonzero lexeme underflows to zero are rejected so DOM callers fall back
  // to their canonical parser instead of silently changing underflow policy.
  bool strict_underflow = false;
};

inline read_context document_read_context(const document& doc,
                                          bool strict_underflow) noexcept {
  read_context ctx;
  ctx.doc = &doc;
  ctx.tokens = value_access::token_data_of(doc);
  ctx.token_count = value_access::token_size_of(doc);
  ctx.data = value_access::input_data(doc);
  ctx.first_wins =
      value_access::policy_of(doc) ==
      engine::format::duplicate_keys::first_wins;
  ctx.strict_underflow = strict_underflow;
  return ctx;
}

inline bool lexeme_has_nonzero_digit(std::string_view text) noexcept {
  for (const char c : text) {
    if (c >= '1' && c <= '9') {
      return true;
    }
  }
  return false;
}

template <class T>
engine::result<T> read_token_ctx(const read_context& ctx,
                                 std::uint32_t token_index);

template <class T>
engine::result<T> read_object_legacy(const read_context& ctx,
                                     std::uint32_t token_index);

template <class T>
engine::result<T> read_inherited_object(const read_context& ctx,
                                        std::uint32_t token_index);

inline std::string_view token_slice(const read_context& ctx,
                                    const scanner::token& item) noexcept {
  return std::string_view{ctx.data + item.begin,
                          static_cast<std::size_t>(item.end - item.begin)};
}

inline std::string_view token_content(const read_context& ctx,
                                      const scanner::token& item) {
  if (item.kind == scanner::token_kind::string_escaped) {
    return value_access::content_of(*ctx.doc, item);
  }
  return std::string_view{
      ctx.data + item.begin + 1,
      static_cast<std::size_t>(item.end - item.begin - 2)};
}

// Success-only scalar decode used on the typed hot path. Any failure or edge
// case falls back to read_token_ctx so diagnostics and policies stay exact.
template <class T>
inline bool read_scalar_token_fast(const read_context& ctx,
                                   const scanner::token& token, T& out) {
  using bare = bare_t<T>;
  if constexpr (std::is_same_v<bare, bool>) {
    if (token.kind == scanner::token_kind::true_value) {
      out = true;
      return true;
    }
    if (token.kind == scanner::token_kind::false_value) {
      out = false;
      return true;
    }
    return false;
  } else if constexpr (std::is_integral_v<bare>) {
    if (token.kind != scanner::token_kind::number) {
      return false;
    }
    const std::string_view text = token_slice(ctx, token);
    if constexpr (std::is_unsigned_v<bare>) {
      if (!text.empty() && text.front() == '-') {
        if (text.size() == 2 && text[1] == '0') {
          out = static_cast<T>(0);
          return true;
        }
        return false;
      }
      std::uint64_t raw = 0;
      if (!parse_u64_lexeme(text, raw)) {
        return false;
      }
      if (raw >
          static_cast<std::uint64_t>(std::numeric_limits<bare>::max())) {
        return false;
      }
      out = static_cast<T>(raw);
      return true;
    } else {
      std::int64_t raw = 0;
      if (!parse_i64_ascii_short(text.data(), text.size(), raw)) {
        return false;
      }
      if (raw < static_cast<std::int64_t>(std::numeric_limits<bare>::min()) ||
          raw > static_cast<std::int64_t>(std::numeric_limits<bare>::max())) {
        return false;
      }
      out = static_cast<T>(raw);
      return true;
    }
  } else if constexpr (std::is_floating_point_v<bare>) {
    if (token.kind != scanner::token_kind::number) {
      return false;
    }
    const std::string_view text = token_slice(ctx, token);
    const double raw = parse_double_lexeme(text);
    if (!std::isfinite(raw)) {
      return false;
    }
    if (raw == 0.0 && lexeme_has_nonzero_digit(text)) {
      // A nonzero token that underflowed to zero must fall back so the
      // caller's canonical path can report or document the underflow policy
      // exactly as before.
      return false;
    }
    const bare narrowed = static_cast<bare>(raw);
    if (!std::isfinite(static_cast<double>(narrowed))) {
      return false;
    }
    out = narrowed;
    return true;
  } else if constexpr (std::is_same_v<bare, std::string>) {
    if (token.kind == scanner::token_kind::string) {
      out.assign(ctx.data + token.begin + 1,
                 static_cast<std::size_t>(token.end - token.begin - 2));
      return true;
    }
    if (token.kind != scanner::token_kind::string_escaped) {
      return false;
    }
    const std::string_view content =
        value_access::content_of(*ctx.doc, token);
    out.assign(content.data(), content.size());
    return true;
  } else if constexpr (std::is_same_v<bare, std::string_view>) {
    if (token.kind == scanner::token_kind::string) {
      out = std::string_view{
          ctx.data + token.begin + 1,
          static_cast<std::size_t>(token.end - token.begin - 2)};
      return true;
    }
    if (token.kind != scanner::token_kind::string_escaped) {
      return false;
    }
    out = value_access::content_of(*ctx.doc, token);
    return true;
  } else {
    static_assert(unsupported<bare>, "not a scalar token type");
    return false;
  }
}

template <class T, std::size_t I>
bool read_fixed_element_tokens(const read_context& ctx,
                               std::uint32_t& current, std::uint32_t end,
                               T& out, engine::error& problem) {
  using element_type = std::tuple_element_t<I, T>;
  if (current >= end) {
    return false;
  }
  engine::result<element_type> parsed =
      read_token_ctx<element_type>(ctx, current);
  if (!parsed) {
    problem = std::move(parsed.error());
    problem.path = "/" + std::to_string(I) + problem.path;
    return false;
  }
  std::get<I>(out) = std::move(*parsed);
  const scanner::token* child = ctx.tokens + current;
  current = child->subtree_end != 0 ? child->subtree_end : current + 1;
  return true;
}

inline bool map_key_matches(const read_context& ctx,
                            const scanner::token& key_token,
                            std::string_view key) {
  if (!key_token.is_string()) {
    return false;
  }
  if (key_token.kind == scanner::token_kind::string) {
    const std::size_t length =
        static_cast<std::size_t>(key_token.end - key_token.begin - 2);
    const char* const stored = ctx.data + key_token.begin + 1;
    return length == key.size() &&
           (length == 0 ||
            (stored[0] == key.front() &&
             bytes_equal(stored, key.data(), length)));
  }
  const std::string_view decoded = token_content(ctx, key_token);
  return decoded.size() == key.size() &&
         (key.size() == 0 ||
          (decoded.front() == key.front() &&
           bytes_equal(decoded.data(), key.data(), key.size())));
}

inline bool has_later_map_key(const read_context& ctx, std::uint32_t start,
                              std::uint32_t end, std::string_view key) {
  const scanner::token* const tokens = ctx.tokens;
  std::uint32_t current = start;
  while (current < end) {
    if (current + 1 >= end) {
      return false;
    }
    const scanner::token* key_token = tokens + current;
    const scanner::token* value_token = tokens + current + 1;
    if (map_key_matches(ctx, *key_token, key)) {
      return true;
    }
    current = value_token->subtree_end != 0 ? value_token->subtree_end
                                            : current + 2;
  }
  return false;
}

template <class T>
engine::result<T> read_map_tokens(const read_context& ctx,
                                  std::uint32_t token_index,
                                  const scanner::token& token) {
  using key_type = typename map_traits<T>::key_type;
  using mapped_type = typename map_traits<T>::mapped_type;
  const std::uint32_t end = token.subtree_end;
  if (end > ctx.token_count) {
    return fail_token<T>(ctx.doc, &token, engine::error_code::syntax,
                         "invalid object bounds");
  }
  T out{};
  const scanner::token* const tokens = ctx.tokens;
  std::uint32_t current = token_index + 1;
  while (current < end) {
    if (current + 1 >= end) {
      return fail_token<T>(ctx.doc, &token, engine::error_code::syntax,
                           "invalid object bounds");
    }
    const scanner::token* key_token = tokens + current;
    const scanner::token* value_token = tokens + current + 1;
    if (key_token->kind != scanner::token_kind::string &&
        key_token->kind != scanner::token_kind::string_escaped) {
      return fail_token<T>(ctx.doc, key_token,
                           engine::error_code::type_mismatch,
                           "expected object key");
    }
    const std::string_view key_text = token_content(ctx, *key_token);
    key_type key{key_text};
    if (ctx.first_wins && out.find(key) != out.end()) {
      current = value_token->subtree_end != 0 ? value_token->subtree_end
                                              : current + 2;
      continue;
    }
    engine::result<mapped_type> parsed =
        read_token_ctx<mapped_type>(ctx, current + 1);
    if (!parsed) {
      const std::uint32_t next =
          value_token->subtree_end != 0 ? value_token->subtree_end
                                        : current + 2;
      if (!ctx.first_wins &&
          has_later_map_key(ctx, next, end, key_text)) {
        current = next;
        continue;
      }
      engine::error problem = std::move(parsed.error());
      std::string message = "field '";
      message.append(key_text.data(), key_text.size());
      message += "': ";
      message += problem.message;
      problem.message = std::move(message);
      problem.path = "/" + escape_pointer_token(key_text) + problem.path;
      return std::unexpected<engine::error>{std::move(problem)};
    }
    out.insert_or_assign(std::move(key), std::move(*parsed));
    current = value_token->subtree_end != 0 ? value_token->subtree_end
                                            : current + 2;
  }
  return out;
}

inline constexpr std::uint32_t no_object_member =
    std::numeric_limits<std::uint32_t>::max();

// Reads a reflected object from the token tape in descriptor order. The key
// scan selects one value token per descriptor according to the document
// duplicate policy and the descriptor metadata; the descriptor loop then
// parses each selected value once. On failure the first descriptor-order
// error is returned with the same code, message, path, offset, and line/column
// as the legacy reader. Optional fields omitted from the input remain default
// initialized, and duplicate keys follow last-wins or first-wins exactly.
template <class T, class Tuple>
bool read_object_fields(const read_context& ctx, std::uint32_t token_index,
                        const scanner::token& object_token, T& out,
                        const Tuple& descriptors, const field_metadata& meta,
                        engine::error& problem) {
  using bare = std::remove_cvref_t<T>;
  using descriptors_type = std::remove_cvref_t<Tuple>;
  constexpr std::size_t field_count = std::tuple_size_v<descriptors_type>;
  const auto names = collect_field_names(descriptors);
  const bool names_match = field_names_match_metadata(meta, names);
  std::array<std::uint32_t, field_count> selected{};
  selected.fill(no_object_member);
  const std::uint32_t end = object_token.subtree_end;
  if (ctx.tokens != nullptr && end <= ctx.token_count && end > token_index) {
    const scanner::token* const tokens = ctx.tokens;
    std::uint32_t current = token_index + 1;
    while (current < end) {
      if (current + 1 >= end) {
        break;
      }
      const scanner::token& key_token = tokens[current];
      const scanner::token& value_token = tokens[current + 1];
      if (token_is_string(key_token)) {
        const std::string_view key = token_content(ctx, key_token);
        const std::uint8_t field_index =
            lookup_field(meta, names, names_match, key);
        if (field_index != field_metadata::no_field &&
            (!ctx.first_wins ||
             selected[field_index] == no_object_member)) {
          selected[field_index] = current + 1;
        }
      }
      const std::uint32_t next =
          value_token.subtree_end != 0 ? value_token.subtree_end
                                       : current + 2;
      if (next <= current || next > end) {
        break;
      }
      current = next;
    }
  }
  bool ok = true;
  for_each_index<field_count>([&](auto constant) {
    if (!ok) {
      return;
    }
    constexpr std::size_t FieldIndex = decltype(constant)::value;
    const auto& descriptor = std::get<FieldIndex>(descriptors);
    using member_type =
        field_member_t<bare, std::remove_cvref_t<decltype(descriptor)>>;
    const std::string_view name = descriptor.name;
    std::uint32_t value_index = selected[FieldIndex];
    if constexpr (!is_optional_v<member_type>) {
      if (value_index == no_object_member) {
        // Runtime reflect_fields hooks may expose duplicate live field names.
        // The legacy lookup resolves every descriptor by name, so a required
        // duplicate consumes the occurrence selected for the earlier
        // descriptor with the same name. Optional duplicates keep the
        // first-match behavior of typed extraction.
        for (std::size_t earlier = 0; earlier < FieldIndex; ++earlier) {
          if (selected[earlier] != no_object_member &&
              names[earlier] == name) {
            value_index = selected[earlier];
            break;
          }
        }
      }
    }
    if (value_index == no_object_member) {
      if constexpr (!is_optional_v<member_type>) {
        problem = engine::error{};
        problem.offset = ctx.doc == nullptr
                             ? 0
                             : static_cast<std::size_t>(object_token.begin);
        problem.code = engine::error_code::missing_field;
        problem.message = "missing field '";
        problem.message.append(name.data(), name.size());
        problem.message += "'";
        problem.path = "/" + escape_pointer_token(name);
        const std::string_view source =
            ctx.doc == nullptr ? std::string_view{}
                               : value_access::input_of(*ctx.doc);
        engine::locate_error(source, problem);
        ok = false;
      }
      return;
    }
    const auto fail_field = [&](engine::error inner) {
      std::string detail = std::move(inner.message);
      inner.message = "field '";
      inner.message.append(name.data(), name.size());
      inner.message += "': ";
      inner.message += detail;
      inner.path = "/" + escape_pointer_token(name) + inner.path;
      problem = std::move(inner);
      ok = false;
    };
    const scanner::token& value_token = ctx.tokens[value_index];
    if constexpr (is_fast_scalar_v<member_type>) {
      member_type& slot = out.*(descriptor.member);
      if (read_scalar_token_fast(ctx, value_token, slot)) {
        return;
      }
      engine::result<member_type> parsed =
          read_token_ctx<member_type>(ctx, value_index);
      if (!parsed) {
        fail_field(std::move(parsed.error()));
        return;
      }
      slot = std::move(*parsed);
      return;
    }
    engine::result<member_type> parsed =
        read_token_ctx<member_type>(ctx, value_index);
    if (!parsed) {
      fail_field(std::move(parsed.error()));
      return;
    }
    out.*(descriptor.member) = std::move(*parsed);
  });
  return ok;
}

template <class T>
engine::result<T> read_token_ctx(const read_context& ctx,
                                 std::uint32_t token_index) {
  using bare = bare_t<T>;
  const scanner::token* token = nullptr;
  if (ctx.tokens != nullptr && token_index < ctx.token_count) {
    token = ctx.tokens + token_index;
  }
  if constexpr (std::is_same_v<bare, bool>) {
    if (token == nullptr ||
        (token->kind != scanner::token_kind::true_value &&
         token->kind != scanner::token_kind::false_value)) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected boolean");
    }
    return static_cast<T>(token->kind == scanner::token_kind::true_value);
  } else if constexpr (std::is_integral_v<bare> &&
                       !std::is_same_v<bare, bool>) {
    if (token == nullptr || token->kind != scanner::token_kind::number) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected integer");
    }
    const std::string_view text = token_slice(ctx, *token);
    if constexpr (std::is_unsigned_v<bare>) {
      if (!text.empty() && text.front() == '-') {
        if (text.size() == 2 && text[1] == '0') {
          return static_cast<T>(0);
        }
        return fail_token<T>(ctx.doc, token, engine::error_code::out_of_range,
                             "integer out of range");
      }
      std::uint64_t raw = 0;
      if (!parse_u64_lexeme(text, raw)) {
        if (has_fraction_or_exponent(text)) {
          return fail_token<T>(ctx.doc, token,
                               engine::error_code::type_mismatch,
                               "expected integer");
        }
        return fail_token<T>(ctx.doc, token, engine::error_code::out_of_range,
                             "integer out of range");
      }
      if (raw >
          static_cast<std::uint64_t>(std::numeric_limits<bare>::max())) {
        return fail_token<T>(ctx.doc, token, engine::error_code::out_of_range,
                             "integer out of range");
      }
      return static_cast<T>(raw);
    } else {
      std::int64_t raw = 0;
      if (!parse_i64_ascii_short(text.data(), text.size(), raw)) {
        if (has_fraction_or_exponent(text)) {
          return fail_token<T>(ctx.doc, token,
                               engine::error_code::type_mismatch,
                               "expected integer");
        }
        return fail_token<T>(ctx.doc, token, engine::error_code::out_of_range,
                             "integer out of range");
      }
      if (raw < static_cast<std::int64_t>(std::numeric_limits<bare>::min()) ||
          raw > static_cast<std::int64_t>(std::numeric_limits<bare>::max())) {
        return fail_token<T>(ctx.doc, token,
                             engine::error_code::out_of_range,
                             "integer out of range");
      }
      return static_cast<T>(raw);
    }
  } else if constexpr (std::is_floating_point_v<bare>) {
    if (token == nullptr || token->kind != scanner::token_kind::number) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected number");
    }
    const std::string_view text = token_slice(ctx, *token);
    const double raw = parse_double_lexeme(text);
    if (ctx.strict_underflow && raw == 0.0 &&
        lexeme_has_nonzero_digit(text)) {
      return fail_token<T>(ctx.doc, token,
                           engine::error_code::number_out_of_range,
                           "number out of range");
    }
    if (!std::isfinite(raw)) {
      return fail_token<T>(ctx.doc, token,
                           engine::error_code::number_out_of_range,
                           "number out of range");
    }
    const bare narrowed = static_cast<bare>(raw);
    if (!std::isfinite(static_cast<double>(narrowed))) {
      return fail_token<T>(ctx.doc, token,
                           engine::error_code::number_out_of_range,
                           "number out of range");
    }
    return narrowed;
  } else if constexpr (std::is_same_v<bare, std::string>) {
    if (token == nullptr || !token_is_string(*token)) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected string");
    }
    return T{token_content(ctx, *token)};
  } else if constexpr (std::is_same_v<bare, std::string_view>) {
    if (token == nullptr || !token_is_string(*token)) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected string");
    }
    return T{token_content(ctx, *token)};
  } else if constexpr (is_optional_v<bare>) {
    using inner_type = typename optional_traits<bare>::value_type;
    if (token == nullptr) {
      return fail_token<T>(ctx.doc, token, engine::error_code::missing_key,
                           "missing value");
    }
    if (token->kind == scanner::token_kind::null_value) {
      return T{std::nullopt};
    }
    engine::result<inner_type> inner =
        read_token_ctx<inner_type>(ctx, token_index);
    if (!inner) {
      return std::unexpected<engine::error>{std::move(inner.error())};
    }
    return T{std::move(*inner)};
  } else if constexpr (is_vector_v<bare>) {
    using element_type = typename vector_traits<bare>::value_type;
    if (token == nullptr || token->kind != scanner::token_kind::array) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected array");
    }
    T out{};
    out.reserve(token->count);
    const std::uint32_t end = token->subtree_end;
    if (end > ctx.token_count) {
      return fail_token<T>(ctx.doc, token, engine::error_code::syntax,
                           "invalid array bounds");
    }
    const scanner::token* const tokens = ctx.tokens;
    std::uint32_t current = token_index + 1;
    std::size_t element_index = 0;
    const field_metadata* element_meta = nullptr;
    while (current < end) {
      const scanner::token* child = tokens + current;
      if constexpr (is_fast_scalar_v<element_type>) {
        element_type slot{};
        if (read_scalar_token_fast(ctx, *child, slot)) {
          out.push_back(std::move(slot));
          ++element_index;
          current = child->subtree_end != 0 ? child->subtree_end : current + 1;
          continue;
        }
      }
      if constexpr (reflectable<element_type> && !has_bases<element_type>) {
        using descriptors_type = std::remove_cvref_t<decltype(
            reflect_fields(std::declval<const element_type&>()))>;
        constexpr std::size_t element_fields =
            std::tuple_size_v<descriptors_type>;
        if (child->kind == scanner::token_kind::object &&
            element_fields <= 64) {
          out.emplace_back();
          element_type& slot = out.back();
          const auto& descriptors = reflect_fields(slot);
          if (element_meta == nullptr) {
            element_meta = &metadata_for(descriptors);
          }
          engine::error problem;
          if (read_object_fields(ctx, current, *child, slot, descriptors,
                                 *element_meta, problem)) {
            ++element_index;
            current = child->subtree_end;
            continue;
          }
          out.pop_back();
          problem.path = "/" + std::to_string(element_index) + problem.path;
          return std::unexpected<engine::error>{std::move(problem)};
        }
      }
      engine::result<element_type> parsed =
          read_token_ctx<element_type>(ctx, current);
      if (!parsed) {
        engine::error problem = std::move(parsed.error());
        problem.path = "/" + std::to_string(element_index) + problem.path;
        return std::unexpected<engine::error>{std::move(problem)};
      }
      out.push_back(std::move(*parsed));
      ++element_index;
      current = child->subtree_end != 0 ? child->subtree_end : current + 1;
    }
    return out;
  } else if constexpr (is_fixed_sequence_v<bare>) {
    if (token == nullptr || token->kind != scanner::token_kind::array) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected array");
    }
    constexpr std::size_t expected = std::tuple_size_v<bare>;
    if (token->count != expected) {
      return fail_token<T>(
          ctx.doc, token, engine::error_code::type_mismatch,
          "array size mismatch: expected " + std::to_string(expected));
    }
    const std::uint32_t end = token->subtree_end;
    if (end > ctx.token_count) {
      return fail_token<T>(ctx.doc, token, engine::error_code::syntax,
                           "invalid array bounds");
    }
    T out{};
    std::uint32_t current = token_index + 1;
    bool ok = true;
    engine::error problem;
    for_each_index<expected>([&](auto constant) {
      constexpr std::size_t Index = decltype(constant)::value;
      if (!ok) {
        return;
      }
      ok = read_fixed_element_tokens<bare, Index>(ctx, current, end, out,
                                                  problem);
    });
    if (!ok) {
      if (problem.message.empty()) {
        return fail_token<T>(ctx.doc, token, engine::error_code::syntax,
                             "invalid array bounds");
      }
      return std::unexpected<engine::error>{std::move(problem)};
    }
    if (current != end) {
      return fail_token<T>(ctx.doc, token, engine::error_code::syntax,
                           "invalid array bounds");
    }
    return out;
  } else if constexpr (is_map_v<bare>) {
    using key_type = typename map_traits<bare>::key_type;
    if constexpr (!is_string_key_v<key_type>) {
      static_assert(unsupported<key_type>,
                    "map key type must be std::string or std::string_view");
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "map key type is not supported by reflection");
    } else {
      if (token == nullptr || token->kind != scanner::token_kind::object) {
        return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                             "expected object");
      }
      return read_map_tokens<bare>(ctx, token_index, *token);
    }
  } else if constexpr (std::is_enum_v<bare>) {
    if constexpr (has_enum_table<bare>) {
      if (token == nullptr || !token_is_string(*token)) {
        return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                             "expected enum name");
      }
      const std::string_view text = token_content(ctx, *token);
      const auto& entries = enum_table<bare>();
      bool found = false;
      bare result_value{};
      std::apply(
          [&](const auto&... entry) {
            ((!found && entry.name == text
                  ? (result_value = entry.value, found = true)
                  : false),
             ...);
          },
          entries);
      if (!found) {
        return fail_token<T>(
            ctx.doc, token, engine::error_code::type_mismatch,
            "unknown enum value '" + std::string{text} + "'");
      }
      return result_value;
    } else {
      using underlying = std::underlying_type_t<bare>;
      engine::result<underlying> parsed =
          read_token_ctx<underlying>(ctx, token_index);
      if (!parsed) {
        return std::unexpected<engine::error>{std::move(parsed.error())};
      }
      return static_cast<bare>(*parsed);
    }
  } else if constexpr (has_bases<bare>) {
    if (token == nullptr || token->kind != scanner::token_kind::object) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected object");
    }
    return read_inherited_object<bare>(ctx, token_index);
  } else if constexpr (reflectable<bare>) {
    if (token == nullptr || token->kind != scanner::token_kind::object) {
      return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                           "expected object");
    }
    bare out{};
    static_assert(
        engine::detail::inheritance_names_unique<bare>(),
        "reflect.engine.reflection: duplicate serialized field name across "
        "inherited and own reflected fields; every field name must be unique "
        "across the base hierarchy and the derived type");
    const auto& descriptors = reflect_fields(out);
    using descriptors_type = std::remove_cvref_t<decltype(descriptors)>;
    constexpr std::size_t field_count = std::tuple_size_v<descriptors_type>;
    if constexpr (field_count <= 64) {
      const field_metadata& meta = metadata_for(descriptors);
      engine::error problem;
      if (read_object_fields(ctx, token_index, *token, out, descriptors, meta,
                             problem)) {
        return out;
      }
      return std::unexpected<engine::error>{std::move(problem)};
    }
    return read_object_legacy<bare>(ctx, token_index);
  } else {
    static_assert(unsupported<bare>, unsupported_type_message<bare>());
    return fail_token<T>(ctx.doc, token, engine::error_code::type_mismatch,
                         "type is not supported by reflection");
  }
}

template <class T>
engine::result<T> read_token(const document* doc, std::uint32_t token_index) {
  read_context ctx;
  if (doc != nullptr) {
    ctx.doc = doc;
    ctx.tokens = value_access::token_data_of(*doc);
    ctx.token_count = value_access::token_size_of(*doc);
    ctx.data = value_access::input_data(*doc);
    ctx.first_wins =
        value_access::policy_of(*doc) ==
        engine::format::duplicate_keys::first_wins;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    if (ctx.token_count != 0U) {
      reflect::sanitize::runtime::check_ondemand_token_index_witness(
          ctx.token_count, token_index,
          reflect::sanitize::runtime::site_ondemand_token_index);
    }
#endif
  }
  return read_token_ctx<T>(ctx, token_index);
}

template <class T>
engine::result<T> read_ondemand(const value& input) {
  return read_token<T>(value_access::doc_of(input),
                       value_access::index_of(input));
}

// Success-only direct typed parse. The structural scanner validates syntax,
// options, and duplicate policies once, then the typed extractor runs over
// the compact tape. Any failure returns false so callers can run their full
// parser/DOM path and reproduce canonical diagnostics and offsets.
template <class T>
bool direct_parse(std::string_view input,
                  const engine::format::parse_options& options, T& out) {
  direct_reader reader{input, options};
  if (reader.read(out)) {
    return true;
  }
  engine::result<document> doc = document::parse(input, options);
  if (!doc) {
    return false;
  }
  const read_context ctx = document_read_context(*doc, true);
  engine::result<T> parsed = read_token_ctx<T>(ctx, 0);
  if (!parsed) {
    return false;
  }
  out = std::move(*parsed);
  return true;
}

// Typed on-demand parse with at most one scanner pass and one tape extraction
// after the direct reader declines the input. Repeated extraction on failure
// would multiply diagnostics work and slow deep malformed inputs.
template <class T>
engine::result<T> parse_ondemand_typed(
    std::string_view input, const engine::format::parse_options& options) {
  direct_reader reader{input, options};
  T candidate{};
  if (reader.read(candidate)) {
    return candidate;
  }
  engine::result<document> doc = document::parse(input, options);
  if (!doc) {
    return std::unexpected<engine::error>{std::move(doc.error())};
  }
  return read_token<T>(&*doc, 0);
}

template <class T>
engine::result<T> read_object_legacy(const read_context& ctx,
                                     std::uint32_t token_index) {
  using bare = bare_t<T>;
  const value input{ctx.doc, token_index};
  bare out{};
  const auto& descriptors = reflect_fields(out);
  engine::error current;
  bool ok = true;
  std::apply(
      [&](const auto&... descriptor) {
        auto convert_field = [&](const auto& item) {
          if (!ok) {
            return;
          }
          using member_type =
              std::remove_cvref_t<decltype(out.*(item.member))>;
          static_assert(reflection_supported_v<member_type>,
                        unsupported_field_message<T, member_type>());
          std::optional<value> found = input.find(item.name);
          if (!found.has_value()) {
            if constexpr (!is_optional_v<member_type>) {
              current = engine::error{};
              current.offset = input.offset();
              current.code = engine::error_code::missing_field;
              current.message = "missing field '";
              current.message.append(item.name.data(), item.name.size());
              current.message += "'";
              current.path = "/" + escape_pointer_token(item.name);
              engine::locate_error(input.source(), current);
              ok = false;
            }
            return;
          }
          engine::result<member_type> parsed = read_token_ctx<member_type>(
              ctx, value_access::index_of(*found));
          if (!parsed) {
            engine::error problem = std::move(parsed.error());
            std::string detail_message = std::move(problem.message);
            current = std::move(problem);
            current.message = "field '";
            current.message.append(item.name.data(), item.name.size());
            current.message += "': ";
            current.message += detail_message;
            current.path =
                "/" + escape_pointer_token(item.name) + current.path;
            ok = false;
            return;
          }
          out.*(item.member) = std::move(*parsed);
        };
        (convert_field(descriptor), ...);
      },
      descriptors);
  if (!ok) {
    return std::unexpected<engine::error>{std::move(current)};
  }
  return out;
}

template <class T>
engine::result<T> read_inherited_object(const read_context& ctx,
                                        std::uint32_t token_index) {
  using bare = bare_t<T>;
  const value input{ctx.doc, token_index};
  bare out{};
  engine::error current;
  std::vector<std::string_view> declared_names;
  const bool finished = engine::detail::for_each_field_while(
      out, [&](std::string_view name, auto& member) -> bool {
        for (const std::string_view existing : declared_names) {
          if (existing == name) {
            current = engine::error{};
            current.offset = input.offset();
            current.code = engine::error_code::duplicate_key;
            current.message = "duplicate reflected field name '";
            current.message.append(name.data(), name.size());
            current.message += "'";
            current.path = "/" + escape_pointer_token(name);
            engine::locate_error(input.source(), current);
            return false;
          }
        }
        declared_names.push_back(name);
        using member_type = std::remove_cvref_t<decltype(member)>;
        static_assert(reflection_supported_v<member_type>,
                      unsupported_field_message<bare, member_type>());
        std::optional<value> found = input.find(name);
        if (!found.has_value()) {
          if constexpr (!is_optional_v<member_type>) {
            current = engine::error{};
            current.offset = input.offset();
            current.code = engine::error_code::missing_field;
            current.message = "missing field '";
            current.message.append(name.data(), name.size());
            current.message += "'";
            current.path = "/" + escape_pointer_token(name);
            engine::locate_error(input.source(), current);
            return false;
          }
          return true;
        }
        engine::result<member_type> parsed = read_token_ctx<member_type>(
            ctx, value_access::index_of(*found));
        if (!parsed) {
          engine::error problem = std::move(parsed.error());
          std::string detail_message = std::move(problem.message);
          current = std::move(problem);
          current.message = "field '";
          current.message.append(name.data(), name.size());
          current.message += "': ";
          current.message += detail_message;
          current.path =
              "/" + escape_pointer_token(name) + current.path;
          return false;
        }
        member = std::move(*parsed);
        return true;
      });
  if (!finished) {
    return std::unexpected<engine::error>{std::move(current)};
  }
  return out;
}

}  // namespace detail

template <class T>
engine::result<T> parse(std::string_view input,
                        const engine::format::parse_options& options) {
  static_assert(
      !engine::contains_string_view_v<T>,
      "reflect::json::ondemand::parse<T> cannot return string_view members: "
      "escaped strings are decoded into a temporary document; use "
      "from_document/get on a live document or store strings as std::string");
  return detail::parse_ondemand_typed<T>(input, options);
}

// Compatibility specialization for the historical top-level string_view use
// case: unescaped strings are zero-copy views into the caller-owned input.
// Escaped strings would require a temporary decode buffer and are rejected.
template <>
inline engine::result<std::string_view> parse<std::string_view>(
    std::string_view input, const engine::format::parse_options& options) {
  engine::result<document> doc = document::parse(input, options);
  if (!doc) {
    return std::unexpected<engine::error>{std::move(doc.error())};
  }
  const value root_value = doc->root();
  if (!root_value.is_string()) {
    return detail::fail_on(root_value, engine::error_code::type_mismatch,
                           "expected string");
  }
  const std::string_view raw = root_value.raw_string();
  if (raw.find('\\') != std::string_view::npos) {
    return detail::fail_on(root_value, engine::error_code::type_mismatch,
                           "escaped string cannot be returned as string_view");
  }
  return raw;
}

template <class T>
engine::result<T> parse(std::string_view input) {
  return parse<T>(input, engine::format::parse_options{});
}

}  // namespace reflect::json::ondemand
