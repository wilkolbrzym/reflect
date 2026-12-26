module;

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

export module reflect.sanitize.shadow;

import reflect.sanitize.core;

export namespace reflect::sanitize::shadow {

using core::code;
using core::diagnostic;
using core::no_value;

inline constexpr std::size_t default_allocation_capacity = 64;
inline constexpr std::size_t default_quarantine_entries = 64;
inline constexpr std::size_t default_provenance_capacity = 128;
inline constexpr std::size_t default_shadow_window_bytes = 32768;
inline constexpr std::size_t default_quarantine_bytes = 1048576;
inline constexpr std::uint32_t max_provenance_depth = 16;

// Shadow cell values. Values 0..7 are the number of addressable bytes in the
// 8-byte granule (0 means all eight). Higher values are poison states.
inline constexpr std::uint8_t shadow_redzone = 0xF1;
inline constexpr std::uint8_t shadow_scope_left = 0xF2;
inline constexpr std::uint8_t shadow_frame_returned = 0xF3;
inline constexpr std::uint8_t shadow_quarantined = 0xF4;

enum class region_kind : std::uint8_t {
  heap,
  stack,
  global,
  arena,
  return_slot,
};

inline constexpr std::string_view region_name(region_kind value) noexcept {
  switch (value) {
    case region_kind::heap:
      return "heap";
    case region_kind::stack:
      return "stack";
    case region_kind::global:
      return "global";
    case region_kind::arena:
      return "arena";
    case region_kind::return_slot:
      return "return_slot";
  }
  return "unknown";
}

enum class allocation_state : std::uint8_t {
  live,
  freed,
  quarantined,
  recycled,
  scope_left,
  frame_returned,
};

inline constexpr std::string_view allocation_state_name(
    allocation_state value) noexcept {
  switch (value) {
    case allocation_state::live:
      return "live";
    case allocation_state::freed:
      return "freed";
    case allocation_state::quarantined:
      return "quarantined";
    case allocation_state::recycled:
      return "recycled";
    case allocation_state::scope_left:
      return "scope_left";
    case allocation_state::frame_returned:
      return "frame_returned";
  }
  return "unknown";
}

enum class provenance_kind : std::uint8_t {
  alloc,
  free,
  scope,
  arena,
  epoch,
  copy,
};

inline constexpr std::string_view provenance_kind_name(
    provenance_kind value) noexcept {
  switch (value) {
    case provenance_kind::alloc:
      return "alloc";
    case provenance_kind::free:
      return "free";
    case provenance_kind::scope:
      return "scope";
    case provenance_kind::arena:
      return "arena";
    case provenance_kind::epoch:
      return "epoch";
    case provenance_kind::copy:
      return "copy";
  }
  return "unknown";
}

struct allocation_record {
  std::uint64_t id = 0;
  std::uintptr_t base = 0;
  std::size_t size = 0;
  region_kind region = region_kind::heap;
  allocation_state state = allocation_state::live;
  std::uint64_t generation = 1;
  std::uint32_t allocator_tag = 0;
  std::uint32_t alloc_site_id = 0;
  std::uint32_t free_site_id = 0;
  std::uint32_t scope_id = 0;
  std::uint32_t frame_id = 0;
  std::uint32_t arena_id = 0;
  std::uint64_t arena_epoch = 0;
  std::int32_t provenance = -1;
};

struct provenance_node {
  provenance_kind kind = provenance_kind::alloc;
  std::uint32_t site_id = 0;
  std::int32_t parent = -1;
  std::uint32_t depth = 0;
};

struct quarantine_entry {
  std::uint64_t id = 0;
  std::uintptr_t base = 0;
  std::size_t size = 0;
  std::uint64_t generation = 0;
  std::uint32_t free_site_id = 0;
};

struct access_query {
  std::uintptr_t address = 0;
  std::size_t size = 0;
  std::size_t alignment = 1;
  std::uint64_t expected_generation = 0;
  std::int32_t provenance = -1;
  std::uint32_t arena_id = 0;
  std::uint64_t arena_epoch = 0;
};

using record_result = std::expected<const allocation_record*, diagnostic>;
using provenance_result = std::expected<std::int32_t, diagnostic>;
using count_result = std::expected<std::size_t, diagnostic>;
using check_result = std::expected<void, diagnostic>;

namespace detail {

inline constexpr std::size_t align_granule = 8;

inline constexpr bool is_power_of_two(std::size_t value) noexcept {
  return value != 0U && (value & (value - 1U)) == 0U;
}

inline constexpr std::uint8_t granule_value(std::size_t addressable) noexcept {
  return addressable >= 8U ? 0U
                           : static_cast<std::uint8_t>(addressable);
}

}  // namespace detail

// Deterministic fixed-capacity shadow, allocation state, provenance, and
// quarantine slice. Addresses are caller-supplied numeric values; the slice
// never dereferences memory and never allocates. Regions are tracked in a
// fixed table with monotonic ids. State transitions are:
//   allocate -> live
//   live -> freed (quarantine disabled)
//   live -> quarantined -> recycled (FIFO bytes capacity, generation++)
//   live -> recycled immediately when size exceeds quarantine capacity
//   live stack -> scope_left / frame_returned on scope or frame exit
// Recycled allocation slots are reused deterministically in slot order with a
// new id and an incremented generation. Table exhaustion fails closed with
// runtime table overflow diagnostics.
template <std::size_t MaxAllocations = default_allocation_capacity,
          std::size_t MaxQuarantine = default_quarantine_entries,
          std::size_t MaxProvenance = default_provenance_capacity,
          std::size_t ShadowWindowBytes = default_shadow_window_bytes>
class shadow_runtime {
  static_assert(MaxAllocations > 0U, "allocation table must be non-empty");
  static_assert(MaxQuarantine > 0U, "quarantine ring must be non-empty");
  static_assert(MaxProvenance > 0U, "provenance table must be non-empty");
  static_assert(ShadowWindowBytes >= detail::align_granule &&
                    (ShadowWindowBytes % detail::align_granule) == 0U,
                "shadow window must be a multiple of the granule size");

 public:
  static constexpr std::size_t allocation_capacity = MaxAllocations;
  static constexpr std::size_t quarantine_capacity = MaxQuarantine;
  static constexpr std::size_t provenance_capacity = MaxProvenance;
  static constexpr std::size_t shadow_window_bytes = ShadowWindowBytes;
  static constexpr std::size_t shadow_cell_count =
      ShadowWindowBytes / detail::align_granule;

  explicit shadow_runtime(
      std::size_t quarantine_bytes = default_quarantine_bytes,
      std::uintptr_t window_base = 0x100000) noexcept
      : window_base_(window_base),
        quarantine_capacity_bytes_(quarantine_bytes) {
    shadow_.fill(shadow_redzone);
  }

  [[nodiscard]] std::uintptr_t window_base() const noexcept {
    return window_base_;
  }

  [[nodiscard]] std::size_t quarantine_limit_bytes() const noexcept {
    return quarantine_capacity_bytes_;
  }

  [[nodiscard]] std::size_t quarantine_bytes() const noexcept {
    return quarantine_used_bytes_;
  }

  [[nodiscard]] std::size_t quarantine_count() const noexcept {
    return quarantine_count_;
  }

  [[nodiscard]] std::size_t record_count() const noexcept {
    return record_count_;
  }

  [[nodiscard]] std::size_t provenance_count() const noexcept {
    return provenance_count_;
  }

  [[nodiscard]] std::span<const allocation_record> records() const noexcept {
    return std::span<const allocation_record>{records_.data(),
                                               record_count_};
  }

  [[nodiscard]] const allocation_record* record_by_id(
      std::uint64_t id) const noexcept {
    for (std::size_t index = 0; index < record_count_; ++index) {
      if (records_[index].id == id) {
        return &records_[index];
      }
    }
    return nullptr;
  }

  [[nodiscard]] std::span<const provenance_node> provenance_nodes()
      const noexcept {
    return std::span<const provenance_node>{provenance_.data(),
                                            provenance_count_};
  }

  // Append one provenance node. parent -1 starts a chain; -1 is also the
  // unknown sentinel used by access queries. Parent indexes must refer to an
  // existing node and chain depth is bounded.
  provenance_result append_provenance(provenance_kind kind,
                                      std::uint32_t site_id,
                                      std::int32_t parent = -1) noexcept {
    if (provenance_count_ >= MaxProvenance) {
      return std::unexpected<diagnostic>{diagnostic{
          code::runtime_provenance_overflow, provenance_count_, no_value,
          no_value, MaxProvenance,
          "provenance table capacity is exhausted"}};
    }
    std::uint32_t depth = 0;
    if (parent != -1) {
      if (parent < 0 ||
          static_cast<std::size_t>(parent) >= provenance_count_) {
        return std::unexpected<diagnostic>{diagnostic{
            code::shadow_provenance_mismatch, provenance_count_, no_value,
            no_value, provenance_count_,
            "provenance parent is outside the table"}};
      }
      depth = provenance_[static_cast<std::size_t>(parent)].depth + 1U;
      if (depth >= max_provenance_depth) {
        return std::unexpected<diagnostic>{diagnostic{
            code::shadow_provenance_mismatch, provenance_count_,
            static_cast<std::size_t>(parent), no_value, max_provenance_depth,
            "provenance chain exceeds the depth limit"}};
      }
    }
    const std::int32_t result = static_cast<std::int32_t>(provenance_count_);
    provenance_[provenance_count_] = provenance_node{kind, site_id, parent, depth};
    ++provenance_count_;
    return result;
  }

  // Create a live allocation record. Base must be 8-byte aligned, the range
  // must stay inside the shadow window, and it must not overlap any occupied
  // record. Freed and recycled records do not reserve their range; reuse
  // replaces the first matching reusable slot with a new id and incremented
  // generation. When the table is full, the first reusable slot is reused.
  record_result allocate(std::uintptr_t base, std::size_t size,
                         region_kind region, std::uint32_t allocator_tag,
                         std::uint32_t alloc_site_id,
                         std::int32_t provenance = -1,
                         std::uint32_t scope_id = 0,
                         std::uint32_t frame_id = 0,
                         std::uint32_t arena_id = 0,
                         std::uint64_t arena_epoch = 0) noexcept {
    if (base == 0U) {
      return std::unexpected<diagnostic>{diagnostic{
          code::shadow_null_access, no_value, 0, size, no_value,
          "allocation base must not be null"}};
    }
    if ((base % detail::align_granule) != 0U ||
        base > std::numeric_limits<std::uintptr_t>::max() - size) {
      return std::unexpected<diagnostic>{diagnostic{
          code::shadow_misaligned_access, no_value, base, size, no_value,
          "allocation base is not aligned or the range overflows"}};
    }
    if (base < window_base_ ||
        (base - window_base_) > ShadowWindowBytes ||
        size > ShadowWindowBytes - (base - window_base_)) {
      return std::unexpected<diagnostic>{diagnostic{
          code::runtime_shadow_window_overflow, no_value, base, size,
          ShadowWindowBytes, "allocation is outside the shadow window"}};
    }
    if (provenance != -1 &&
        (provenance < 0 ||
         static_cast<std::size_t>(provenance) >= provenance_count_)) {
      return std::unexpected<diagnostic>{diagnostic{
          code::shadow_provenance_mismatch, no_value, base, size,
          provenance_count_, "allocation provenance is outside the table"}};
    }
    const allocation_record probe{0, base, size, region, allocation_state::live,
                                  1, allocator_tag, alloc_site_id, 0,
                                  scope_id, frame_id, arena_id, arena_epoch,
                                  provenance};
    std::size_t reusable_slot = MaxAllocations;
    std::size_t first_reusable_slot = MaxAllocations;
    for (std::size_t index = 0; index < record_count_; ++index) {
      const allocation_record& existing = records_[index];
      if (!reusable_state(existing.state)) {
        continue;
      }
      if (first_reusable_slot == MaxAllocations) {
        first_reusable_slot = index;
      }
      if (reusable_slot == MaxAllocations &&
          ranges_overlap(probe, existing)) {
        reusable_slot = index;
      }
    }
    if (reusable_slot == MaxAllocations &&
        record_count_ >= MaxAllocations) {
      if (first_reusable_slot == MaxAllocations) {
        return std::unexpected<diagnostic>{diagnostic{
            code::runtime_allocation_table_overflow, record_count_, base, size,
            MaxAllocations, "allocation table capacity is exhausted"}};
      }
      reusable_slot = first_reusable_slot;
    }
    for (std::size_t index = 0; index < record_count_; ++index) {
      if (index == reusable_slot) {
        continue;
      }
      const allocation_record& existing = records_[index];
      if (!reusable_state(existing.state) &&
          ranges_overlap(probe, existing)) {
        return std::unexpected<diagnostic>{diagnostic{
            code::shadow_overlapping_allocation, index, base, size,
            existing.size, "allocation overlaps an occupied record"}};
      }
    }
    std::size_t slot = record_count_;
    std::uint64_t generation = 1;
    if (reusable_slot != MaxAllocations) {
      slot = reusable_slot;
      generation = records_[slot].generation + 1U;
    } else {
      ++record_count_;
    }
    const std::uint64_t id = next_id_;
    ++next_id_;
    allocation_record record = probe;
    record.id = id;
    record.generation = generation;
    records_[slot] = record;
    mark_live_shadow(record);
    return static_cast<const allocation_record*>(&records_[slot]);
  }

  // Validate and free an allocation by exact base. Interior pointers, stack,
  // global, null, mismatched allocator tags, and repeated frees are rejected
  // with stable temporal or free-validity codes. Frees enter the deterministic
  // FIFO quarantine ring unless quarantine is disabled or the allocation is
  // larger than the ring capacity.
  record_result free_block(std::uintptr_t base, std::uint32_t allocator_tag,
                           std::uint32_t free_site_id) noexcept {
    if (base == 0U) {
      return std::unexpected<diagnostic>{diagnostic{
          code::shadow_null_access, no_value, 0, no_value, no_value,
          "free base must not be null"}};
    }
    allocation_record* found = nullptr;
    std::size_t found_index = 0;
    for (std::size_t index = 0; index < record_count_; ++index) {
      if (records_[index].base == base) {
        found = &records_[index];
        found_index = index;
        break;
      }
    }
    if (found == nullptr || found->state == allocation_state::recycled) {
      return std::unexpected<diagnostic>{diagnostic{
          code::shadow_invalid_free, no_value, base, no_value, no_value,
          "free base does not name an active allocation"}};
    }
    if (found->region != region_kind::heap &&
        found->region != region_kind::arena) {
      return std::unexpected<diagnostic>{diagnostic{
          code::shadow_invalid_free, found_index, base, no_value, no_value,
          "only heap and arena allocations can be freed"}};
    }
    if (found->allocator_tag != allocator_tag) {
      return std::unexpected<diagnostic>{diagnostic{
          code::shadow_mismatched_free, found_index, base, no_value,
          found->allocator_tag,
          "free allocator tag does not match the allocation"}};
    }
    if (found->state != allocation_state::live) {
      return std::unexpected<diagnostic>{diagnostic{
          code::shadow_double_free, found_index, base, found->size,
          static_cast<std::size_t>(found->state),
          "allocation is not live when freed"}};
    }
    found->free_site_id = free_site_id;
    poison_shadow(*found, shadow_redzone);
    if (quarantine_capacity_bytes_ == 0U) {
      found->state = allocation_state::freed;
      return static_cast<const allocation_record*>(found);
    }
    if (found->size > quarantine_capacity_bytes_) {
      found->state = allocation_state::recycled;
      ++found->generation;
      return static_cast<const allocation_record*>(found);
    }
    while (quarantine_count_ == MaxQuarantine ||
           quarantine_used_bytes_ >
               quarantine_capacity_bytes_ - found->size) {
      if (quarantine_count_ == 0U) {
        break;
      }
      evict_oldest_quarantine();
    }
    quarantine_[quarantine_tail_] =
        quarantine_entry{found->id, found->base, found->size,
                         found->generation, free_site_id};
    quarantine_tail_ = (quarantine_tail_ + 1U) % MaxQuarantine;
    ++quarantine_count_;
    quarantine_used_bytes_ += found->size;
    found->state = allocation_state::quarantined;
    poison_shadow(*found, shadow_quarantined);
    return static_cast<const allocation_record*>(found);
  }

  // Mark live stack allocations in a scope as scope_left. Returns the number
  // of records transitioned. Shadow cells receive the scope poison byte.
  count_result leave_scope(std::uint32_t scope_id) noexcept {
    return end_region(region_kind::stack, scope_id,
                      allocation_state::scope_left, shadow_scope_left);
  }

  // Mark live stack or return-slot allocations in a frame as returned.
  count_result return_frame(std::uint32_t frame_id) noexcept {
    std::size_t changed = 0;
    for (std::size_t index = 0; index < record_count_; ++index) {
      allocation_record& record = records_[index];
      if (record.state == allocation_state::live &&
          record.frame_id == frame_id &&
          (record.region == region_kind::stack ||
           record.region == region_kind::return_slot)) {
        record.state = allocation_state::frame_returned;
        poison_shadow(record, shadow_frame_returned);
        ++changed;
      }
    }
    return changed;
  }

  // Access validation in fixed order: null, alignment, bounds, temporal state
  // and generation, provenance, arena identity/epoch. Unknown provenance (-1)
  // skips only the provenance comparison.
  record_result check_access(const access_query& query) const noexcept {
    if (query.address == 0U) {
      return std::unexpected<diagnostic>{diagnostic{
          code::shadow_null_access, no_value, 0, query.size, no_value,
          "access address is null"}};
    }
    if (!detail::is_power_of_two(query.alignment) ||
        (query.address &
         (static_cast<std::uintptr_t>(query.alignment) - 1U)) != 0U) {
      return std::unexpected<diagnostic>{diagnostic{
          code::shadow_misaligned_access, no_value, query.address, query.size,
          query.alignment,
          "access address does not satisfy the requested alignment"}};
    }
    const allocation_record* record = nullptr;
    for (std::size_t index = 0; index < record_count_; ++index) {
      const allocation_record& candidate = records_[index];
      if (query.address >= candidate.base &&
          query.address < candidate.base + candidate.size) {
        record = &candidate;
        break;
      }
    }
    if (record == nullptr && query.size == 0U) {
      for (std::size_t index = 0; index < record_count_; ++index) {
        const allocation_record& candidate = records_[index];
        if (query.address == candidate.base + candidate.size) {
          record = &candidate;
          break;
        }
      }
    }
    if (record == nullptr) {
      return std::unexpected<diagnostic>{diagnostic{
          code::shadow_unmapped_access, no_value, query.address, query.size,
          no_value, "access address is not covered by a tracked record"}};
    }
    const std::size_t offset =
        static_cast<std::size_t>(query.address - record->base);
    if (query.size > record->size ||
        offset > record->size - query.size) {
      return std::unexpected<diagnostic>{diagnostic{
          code::shadow_out_of_bounds, no_value, query.address, query.size,
          record->size, "access range exceeds the allocation"}};
    }
    const std::size_t record_index =
        static_cast<std::size_t>(record - records_.data());
    switch (record->state) {
      case allocation_state::live:
        break;
      case allocation_state::freed:
        return std::unexpected<diagnostic>{diagnostic{
            code::shadow_use_after_free, record_index, query.address,
            query.size, record->size,
            "access after free without quarantine"}};
      case allocation_state::quarantined:
        return std::unexpected<diagnostic>{diagnostic{
            code::shadow_quarantine_access, record_index, query.address,
            query.size, record->size,
            "access to a quarantined allocation"}};
      case allocation_state::recycled:
        return std::unexpected<diagnostic>{diagnostic{
            code::shadow_stale_generation, record_index, query.address,
            query.size, record->generation,
            "access to a recycled allocation"}};
      case allocation_state::scope_left:
        return std::unexpected<diagnostic>{diagnostic{
            code::shadow_use_after_scope, record_index, query.address,
            query.size, record->size, "access after stack scope exit"}};
      case allocation_state::frame_returned:
        return std::unexpected<diagnostic>{diagnostic{
            code::shadow_use_after_return, record_index, query.address,
            query.size, record->size, "access after stack frame return"}};
    }
    if (query.expected_generation != 0U &&
        query.expected_generation != record->generation) {
      return std::unexpected<diagnostic>{diagnostic{
          code::shadow_stale_generation, record_index, query.address,
          query.size, record->generation,
          "access generation does not match the allocation"}};
    }
    if (query.provenance != -1 && record->provenance != -1) {
      if (query.provenance < 0 ||
          static_cast<std::size_t>(query.provenance) >= provenance_count_ ||
          !provenance_derived_from(query.provenance, record->provenance)) {
        return std::unexpected<diagnostic>{diagnostic{
            code::shadow_provenance_mismatch, record_index, query.address,
            query.size, static_cast<std::size_t>(record->provenance),
            "pointer provenance does not derive from the allocation"}};
      }
    }
    if (record->region == region_kind::arena) {
      if (query.arena_id != 0U && query.arena_id != record->arena_id) {
        return std::unexpected<diagnostic>{diagnostic{
            code::shadow_provenance_mismatch, record_index, query.address,
            query.size, record->arena_id,
            "access arena identity does not match the allocation"}};
      }
      if (query.arena_epoch != 0U &&
          query.arena_epoch != record->arena_epoch) {
        return std::unexpected<diagnostic>{diagnostic{
            code::arena_epoch_mismatch, record_index, query.address,
            query.size, record->arena_epoch,
            "access arena epoch does not match the allocation"}};
      }
    }
    return record;
  }

  // Explicit generation check for a pointer that carries a recorded
  // generation. Unknown base or mismatched generation reports
  // shadow_stale_generation.
  check_result check_generation(std::uintptr_t base,
                                std::uint64_t expected_generation) const
      noexcept {
    for (std::size_t index = 0; index < record_count_; ++index) {
      const allocation_record& record = records_[index];
      if (record.base == base) {
        if (record.state == allocation_state::recycled ||
            record.generation != expected_generation) {
          return std::unexpected<diagnostic>{diagnostic{
              code::shadow_stale_generation, index, base, no_value,
              record.generation,
              "pointer generation is stale for this base"}};
        }
        return {};
      }
    }
    return std::unexpected<diagnostic>{diagnostic{
        code::shadow_stale_generation, no_value, base, no_value, no_value,
        "pointer base has no allocation record"}};
  }

  // Shadow granule byte for an address inside the configured window.
  [[nodiscard]] std::optional<std::uint8_t> shadow_value(
      std::uintptr_t address) const noexcept {
    if (address < window_base_ || address - window_base_ >= ShadowWindowBytes) {
      return std::nullopt;
    }
    const std::size_t index = static_cast<std::size_t>(
        (address - window_base_) / detail::align_granule);
    return shadow_[index];
  }

 private:
  static constexpr bool ranges_overlap(const allocation_record& left,
                                       const allocation_record& right)
      noexcept {
    // A zero-size allocation is a point; it overlaps another record when it
    // falls inside or on the boundary of that record's occupied range so the
    // record lookup for zero-size accesses stays unambiguous.
    if (left.size == 0U || right.size == 0U) {
      return left.base <= right.base + right.size &&
             right.base <= left.base + left.size;
    }
    return left.base < right.base + right.size &&
           right.base < left.base + left.size;
  }

  static constexpr bool reusable_state(allocation_state state) noexcept {
    return state == allocation_state::freed ||
           state == allocation_state::recycled;
  }

  count_result end_region(region_kind region, std::uint32_t scope_id,
                          allocation_state new_state,
                          std::uint8_t shadow_byte) noexcept {
    std::size_t changed = 0;
    for (std::size_t index = 0; index < record_count_; ++index) {
      allocation_record& record = records_[index];
      if (record.state == allocation_state::live &&
          record.region == region && record.scope_id == scope_id) {
        record.state = new_state;
        poison_shadow(record, shadow_byte);
        ++changed;
      }
    }
    return changed;
  }

  void evict_oldest_quarantine() noexcept {
    const quarantine_entry entry = quarantine_[quarantine_head_];
    quarantine_head_ = (quarantine_head_ + 1U) % MaxQuarantine;
    --quarantine_count_;
    quarantine_used_bytes_ -= entry.size;
    for (std::size_t index = 0; index < record_count_; ++index) {
      allocation_record& record = records_[index];
      if (record.id == entry.id) {
        record.state = allocation_state::recycled;
        ++record.generation;
        poison_shadow(record, shadow_redzone);
        break;
      }
    }
  }

  void mark_live_shadow(const allocation_record& record) noexcept {
    if (record.size == 0U || record.base < window_base_) {
      return;
    }
    const std::size_t offset =
        static_cast<std::size_t>(record.base - window_base_);
    if (offset >= ShadowWindowBytes ||
        record.size > ShadowWindowBytes - offset) {
      return;
    }
    const std::size_t end_offset = offset + record.size;
    const std::size_t first = offset / detail::align_granule;
    const std::size_t last =
        (end_offset - 1U) / detail::align_granule;
    for (std::size_t index = first;
         index <= last && index < shadow_cell_count; ++index) {
      const std::size_t granule_start = index * detail::align_granule;
      const std::size_t granule_end = granule_start + detail::align_granule;
      const std::size_t begin =
          granule_start > offset ? granule_start : offset;
      const std::size_t finish =
          end_offset < granule_end ? end_offset : granule_end;
      if (finish > begin) {
        shadow_[index] = detail::granule_value(finish - begin);
      }
    }
  }

  void poison_shadow(const allocation_record& record,
                     std::uint8_t value) noexcept {
    if (record.size == 0U || record.base < window_base_) {
      return;
    }
    const std::size_t offset =
        static_cast<std::size_t>(record.base - window_base_);
    if (offset >= ShadowWindowBytes ||
        record.size > ShadowWindowBytes - offset) {
      return;
    }
    const std::size_t end_offset = offset + record.size;
    const std::size_t first = offset / detail::align_granule;
    const std::size_t last =
        (end_offset - 1U) / detail::align_granule;
    for (std::size_t index = first;
         index <= last && index < shadow_cell_count; ++index) {
      shadow_[index] = value;
    }
  }

  bool provenance_derived_from(std::int32_t node,
                               std::int32_t ancestor) const noexcept {
    if (node < 0 || ancestor < 0) {
      return true;
    }
    if (node == ancestor) {
      return true;
    }
    std::int32_t current = node;
    for (std::uint32_t step = 0; step < max_provenance_depth; ++step) {
      if (current < 0 ||
          static_cast<std::size_t>(current) >= provenance_count_) {
        return false;
      }
      current = provenance_[static_cast<std::size_t>(current)].parent;
      if (current == ancestor) {
        return true;
      }
      if (current < 0) {
        return false;
      }
    }
    return false;
  }

  std::uintptr_t window_base_ = 0;
  std::size_t quarantine_capacity_bytes_ = 0;
  std::size_t quarantine_used_bytes_ = 0;
  std::size_t quarantine_count_ = 0;
  std::size_t quarantine_head_ = 0;
  std::size_t quarantine_tail_ = 0;
  std::size_t record_count_ = 0;
  std::size_t provenance_count_ = 0;
  std::uint64_t next_id_ = 1;
  std::array<allocation_record, MaxAllocations> records_{};
  std::array<quarantine_entry, MaxQuarantine> quarantine_{};
  std::array<provenance_node, MaxProvenance> provenance_{};
  std::array<std::uint8_t, shadow_cell_count> shadow_{};
};

}  // namespace reflect::sanitize::shadow
