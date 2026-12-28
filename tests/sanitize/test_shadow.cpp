#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

import reflect.sanitize.core;
import reflect.sanitize.shadow;
import reflect.test.harness;

using reflect::sanitize::core::code;
using reflect::sanitize::shadow::access_query;
using reflect::sanitize::shadow::allocation_record;
using reflect::sanitize::shadow::allocation_state;
using reflect::sanitize::shadow::check_result;
using reflect::sanitize::shadow::provenance_kind;
using reflect::sanitize::shadow::provenance_result;
using reflect::sanitize::shadow::record_result;
using reflect::sanitize::shadow::region_kind;
using reflect::sanitize::shadow::shadow_runtime;
using reflect::sanitize::shadow::shadow_redzone;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::registrar;

namespace {

void expect_record_code(const record_result& result, code expected,
                        std::string_view what) {
  if (result.has_value()) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  if (result.error().code_id != expected) {
    fail(std::string{what} + " returned wrong code");
  }
}

void expect_check_code(const check_result& result, code expected,
                       std::string_view what) {
  if (result.has_value()) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  if (result.error().code_id != expected) {
    fail(std::string{what} + " returned wrong code");
  }
}

void expect_provenance_code(const provenance_result& result, code expected,
                            std::string_view what) {
  if (result.has_value()) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  if (result.error().code_id != expected) {
    fail(std::string{what} + " returned wrong code");
  }
}

std::uintptr_t address(std::uintptr_t offset) { return 0x1000U + offset; }

}  // namespace

// @test sanitize.shadow.live_bounds_alignment_and_shadow_bytes
[[maybe_unused]] static const registrar test_shadow_live{
    "sanitize.shadow.live_bounds_alignment_and_shadow_bytes", [] {
      shadow_runtime<8, 8, 16, 256> runtime(64, 0x1000);
      const auto first = runtime.allocate(
          address(0), 16, region_kind::heap, 7, 100);
      check(first.has_value(), "live allocation succeeds");
      check_eq(first.value()->id, std::uint64_t{1});
      check_eq(first.value()->generation, std::uint64_t{1});
      check(first.value()->state == allocation_state::live, "live state");
      check_eq(runtime.record_count(), std::size_t{1});

      const auto second = runtime.allocate(
          address(0x10), 4, region_kind::heap, 7, 101);
      check(second.has_value(), "second allocation succeeds");
      check_eq(second.value()->id, std::uint64_t{2});

      check_eq(runtime.shadow_value(address(0)).value(),
               std::uint8_t{0});
      check_eq(runtime.shadow_value(address(8)).value(),
               std::uint8_t{0});
      check_eq(runtime.shadow_value(address(0x10)).value(),
               std::uint8_t{4});
      check_eq(runtime.shadow_value(address(0x18)).value(), shadow_redzone);
      check(!runtime.shadow_value(0x2000).has_value(),
            "outside shadow window has no cell");

      access_query query{};
      query.address = address(0);
      query.size = 16;
      query.alignment = 8;
      const auto full = runtime.check_access(query);
      check(full.has_value(), "full access valid");
      check_eq(full.value()->id, std::uint64_t{1});

      query.address = address(0x10);
      query.size = 4;
      check(runtime.check_access(query).has_value(), "second access valid");

      query.address = address(0x0F);
      query.size = 1;
      query.alignment = 1;
      check(runtime.check_access(query).has_value(), "last byte valid");
      query.size = 2;
      expect_record_code(runtime.check_access(query), code::shadow_out_of_bounds,
                         "access past allocation end");

      query.address = address(0x13);
      query.size = 2;
      expect_record_code(runtime.check_access(query), code::shadow_out_of_bounds,
                         "access past second allocation");

      query.address = address(0);
      query.size = 1;
      query.alignment = 3;
      expect_record_code(runtime.check_access(query),
                         code::shadow_misaligned_access,
                         "non power of two alignment");
      query.alignment = 16;
      query.address = address(8);
      expect_record_code(runtime.check_access(query),
                         code::shadow_misaligned_access,
                         "misaligned address");

      query = access_query{};
      expect_record_code(runtime.check_access(query), code::shadow_null_access,
                         "null access");
      query.address = 0x5000;
      query.alignment = 1;
      expect_record_code(runtime.check_access(query),
                         code::shadow_unmapped_access,
                         "unmapped access");

      check(!runtime.allocate(0, 8, region_kind::heap, 1, 1).has_value(),
            "null allocation rejected");
      const auto unaligned =
          runtime.allocate(0x1001, 8, region_kind::heap, 1, 1);
      expect_record_code(unaligned, code::shadow_misaligned_access,
                         "unaligned allocation");
      expect_record_code(runtime.allocate(address(0), 8, region_kind::heap, 1, 1),
                         code::shadow_overlapping_allocation,
                         "overlapping allocation");
      const auto outside = runtime.allocate(0x2000, 8, region_kind::heap, 1, 1);
      expect_record_code(outside, code::runtime_shadow_window_overflow,
                         "allocation outside shadow window");
      const auto zero_size =
          runtime.allocate(address(0x20), 0, region_kind::heap, 1, 1);
      check(zero_size.has_value(), "zero-size allocation allowed");
      check_eq(zero_size.value()->size, std::size_t{0});
      check_eq(std::string{reflect::sanitize::shadow::region_name(
                   region_kind::return_slot)},
               std::string{"return_slot"});
    }};

// @test sanitize.shadow.free_quarantine_and_recycle
[[maybe_unused]] static const registrar test_shadow_free{
    "sanitize.shadow.free_quarantine_and_recycle", [] {
      shadow_runtime<8, 2, 16, 512> runtime(16, 0x1000);
      const auto a =
          runtime.allocate(address(0), 8, region_kind::heap, 3, 10);
      const auto b =
          runtime.allocate(address(0x10), 8, region_kind::heap, 4, 11);
      const auto c =
          runtime.allocate(address(0x20), 4, region_kind::heap, 5, 12);
      check(a.has_value() && b.has_value() && c.has_value(),
            "three allocations succeed");

      expect_record_code(runtime.free_block(0, 3, 20), code::shadow_null_access,
                         "null free");
      expect_record_code(runtime.free_block(address(4), 3, 20),
                         code::shadow_invalid_free, "interior free");
      expect_record_code(runtime.free_block(address(0), 9, 20),
                         code::shadow_mismatched_free, "tag mismatch");
      expect_record_code(runtime.free_block(0x5000, 3, 20),
                         code::shadow_invalid_free, "unknown base free");

      const auto freed_a = runtime.free_block(address(0), 3, 20);
      check(freed_a.has_value(), "first free succeeds");
      check(freed_a.value()->state == allocation_state::quarantined,
            "freed allocation quarantined");
      check_eq(runtime.quarantine_bytes(), std::size_t{8});
      check_eq(runtime.quarantine_count(), std::size_t{1});
      check_eq(runtime.shadow_value(address(0)).value(), std::uint8_t{0xF4});
      access_query query{};
      query.address = address(0);
      query.size = 1;
      expect_record_code(runtime.check_access(query),
                         code::shadow_quarantine_access,
                         "quarantine access");
      expect_record_code(runtime.free_block(address(0), 3, 20),
                         code::shadow_double_free, "double free");

      check(runtime.free_block(address(0x10), 4, 21).has_value(),
            "second free succeeds");
      check_eq(runtime.quarantine_bytes(), std::size_t{16});
      check_eq(runtime.quarantine_count(), std::size_t{2});

      const auto freed_c = runtime.free_block(address(0x20), 5, 22);
      check(freed_c.has_value(), "third free triggers eviction");
      check_eq(runtime.quarantine_bytes(), std::size_t{12});
      check_eq(runtime.quarantine_count(), std::size_t{2});
      const allocation_record* recycled = runtime.record_by_id(1);
      check(recycled != nullptr, "recycled record retained");
      check(recycled->state == allocation_state::recycled,
            "oldest record recycled");
      check_eq(recycled->generation, std::uint64_t{2});
      check_eq(runtime.shadow_value(address(0)).value(), shadow_redzone);
      expect_record_code(runtime.check_access(query),
                         code::shadow_stale_generation,
                         "recycled access is stale");
      expect_check_code(runtime.check_generation(address(0), 1),
                        code::shadow_stale_generation,
                        "stale generation check");
      const auto fresh = runtime.check_generation(address(0), 2);
      check(!fresh.has_value(), "recycled record keeps generation mismatch");
      expect_check_code(runtime.check_generation(0x5000, 1),
                        code::shadow_stale_generation,
                        "unknown base generation check");

      const auto large =
          runtime.allocate(address(0x30), 32, region_kind::heap, 6, 13);
      check(large.has_value(), "large allocation succeeds");
      const auto freed_large = runtime.free_block(address(0x30), 6, 23);
      check(freed_large.has_value(), "large free succeeds");
      check(freed_large.value()->state == allocation_state::recycled,
            "oversized allocation bypasses quarantine");
      check_eq(freed_large.value()->generation, std::uint64_t{2});
      check_eq(runtime.quarantine_bytes(), std::size_t{12});

      const auto stack = runtime.allocate(address(0x80), 8,
                                          region_kind::stack, 1, 14, -1, 5,
                                          9);
      check(stack.has_value(), "stack allocation succeeds");
      expect_record_code(runtime.free_block(address(0x80), 1, 24),
                         code::shadow_invalid_free, "free of stack allocation");
      const auto left = runtime.leave_scope(5);
      check(left.has_value(), "leave scope succeeds");
      check_eq(left.value(), std::size_t{1});
      check_eq(runtime.shadow_value(address(0x80)).value(), std::uint8_t{0xF2});
      query.address = address(0x80);
      query.size = 1;
      expect_record_code(runtime.check_access(query),
                         code::shadow_use_after_scope,
                         "access after scope exit");

      const auto stack_frame = runtime.allocate(address(0x90), 8,
                                                region_kind::stack, 1, 15, -1,
                                                6, 11);
      check(stack_frame.has_value(), "frame allocation succeeds");
      const auto returned = runtime.return_frame(11);
      check(returned.has_value(), "return frame succeeds");
      check_eq(returned.value(), std::size_t{1});
      check_eq(runtime.shadow_value(address(0x90)).value(), std::uint8_t{0xF3});
      query.address = address(0x90);
      expect_record_code(runtime.check_access(query),
                         code::shadow_use_after_return,
                         "access after frame return");
    }};

// @test sanitize.shadow.quarantine_disabled_and_table_overflow
[[maybe_unused]] static const registrar test_shadow_edges{
    "sanitize.shadow.quarantine_disabled_and_table_overflow", [] {
      shadow_runtime<4, 4, 8, 256> disabled(0, 0x2000);
      const auto live =
          disabled.allocate(0x2010, 8, region_kind::heap, 2, 1);
      check(live.has_value(), "disabled quarantine allocation");
      const auto freed = disabled.free_block(0x2010, 2, 2);
      check(freed.has_value(), "disabled quarantine free");
      check(freed.value()->state == allocation_state::freed,
            "disabled quarantine leaves freed state");
      check_eq(disabled.shadow_value(0x2010).value(), shadow_redzone);
      access_query query{};
      query.address = 0x2010;
      query.size = 1;
      expect_record_code(disabled.check_access(query),
                         code::shadow_use_after_free,
                         "use after free without quarantine");
      expect_record_code(disabled.free_block(0x2010, 2, 2),
                         code::shadow_double_free, "double free without quarantine");

      shadow_runtime<1, 1, 4, 128> tiny(4, 0x3000);
      const auto one =
          tiny.allocate(0x3010, 8, region_kind::heap, 1, 10);
      check(one.has_value(), "tiny first allocation");
      check(tiny.free_block(0x3010, 1, 20).has_value(), "tiny oversized free");
      const auto reused =
          tiny.allocate(0x3010, 8, region_kind::heap, 1, 12);
      check(reused.has_value(), "recycled slot reuse");
      check_eq(reused.value()->id, std::uint64_t{2});
      check_eq(reused.value()->generation, std::uint64_t{3});
      check_eq(tiny.record_count(), std::size_t{1});
      access_query reused_query{};
      reused_query.address = 0x3010;
      reused_query.size = 8;
      const auto valid = tiny.check_access(reused_query);
      check(valid.has_value(), "reused slot live access");
      check_eq(valid.value()->id, std::uint64_t{2});
      expect_check_code(tiny.check_generation(0x3010, 2),
                        code::shadow_stale_generation,
                        "reused slot old generation");
      check(tiny.check_generation(0x3010, 3).has_value(),
            "reused slot new generation");

      shadow_runtime<1, 1, 4, 128> full(16, 0x3000);
      check(full.allocate(0x3010, 8, region_kind::heap, 1, 10).has_value(),
            "full table allocation");
      check(full.free_block(0x3010, 1, 20).has_value(),
            "full table quarantined free");
      expect_record_code(
          full.allocate(0x3020, 8, region_kind::heap, 1, 11),
          code::runtime_allocation_table_overflow, "table overflow");
    }};

// @test sanitize.shadow.reuse_freed_and_recycled_addresses
[[maybe_unused]] static const registrar test_shadow_address_reuse{
    "sanitize.shadow.reuse_freed_and_recycled_addresses", [] {
      shadow_runtime<8, 4, 16, 256> oversized(64, 0x1000);
      const auto oversized_alloc =
          oversized.allocate(0x1010, 128, region_kind::heap, 1, 1);
      check(oversized_alloc.has_value(), "oversized allocation");
      check_eq(oversized_alloc.value()->id, std::uint64_t{1});
      check_eq(oversized_alloc.value()->generation, std::uint64_t{1});
      const auto oversized_free = oversized.free_block(0x1010, 1, 2);
      check(oversized_free.has_value(), "oversized free");
      check(oversized_free.value()->state == allocation_state::recycled,
            "oversized free recycled");
      check_eq(oversized_free.value()->generation, std::uint64_t{2});
      check_eq(oversized.shadow_value(0x1010).value(), shadow_redzone);
      const auto oversized_reuse =
          oversized.allocate(0x1010, 8, region_kind::heap, 1, 3);
      check(oversized_reuse.has_value(), "oversized address reuse");
      check_eq(oversized_reuse.value()->id, std::uint64_t{2});
      check_eq(oversized_reuse.value()->generation, std::uint64_t{3});
      check(oversized_reuse.value()->state == allocation_state::live,
            "oversized reuse live");
      check_eq(oversized.record_count(), std::size_t{1});
      check_eq(oversized.shadow_value(0x1010).value(), std::uint8_t{0});
      check_eq(oversized.shadow_value(0x1018).value(), shadow_redzone);
      access_query query{};
      query.address = 0x1010;
      query.size = 8;
      query.alignment = 8;
      const auto oversized_access = oversized.check_access(query);
      check(oversized_access.has_value(), "oversized reuse access");
      check_eq(oversized_access.value()->id, std::uint64_t{2});
      expect_check_code(oversized.check_generation(0x1010, 2),
                        code::shadow_stale_generation,
                        "oversized previous generation stale");
      check(oversized.check_generation(0x1010, 3).has_value(),
            "oversized reused generation valid");

      shadow_runtime<8, 4, 16, 256> disabled(0, 0x2000);
      const auto disabled_alloc =
          disabled.allocate(0x2010, 16, region_kind::heap, 2, 10);
      check(disabled_alloc.has_value(), "quarantine disabled allocation");
      const auto disabled_free = disabled.free_block(0x2010, 2, 11);
      check(disabled_free.has_value(), "quarantine disabled free");
      check(disabled_free.value()->state == allocation_state::freed,
            "disabled free leaves freed state");
      check_eq(disabled_free.value()->generation, std::uint64_t{1});
      check_eq(disabled.shadow_value(0x2010).value(), shadow_redzone);
      access_query disabled_query{};
      disabled_query.address = 0x2010;
      disabled_query.size = 1;
      expect_record_code(disabled.check_access(disabled_query),
                         code::shadow_use_after_free,
                         "disabled freed access before reuse");
      const auto disabled_reuse =
          disabled.allocate(0x2010, 16, region_kind::heap, 2, 12);
      check(disabled_reuse.has_value(), "quarantine disabled address reuse");
      check_eq(disabled_reuse.value()->id, std::uint64_t{2});
      check_eq(disabled_reuse.value()->generation, std::uint64_t{2});
      check(disabled_reuse.value()->state == allocation_state::live,
            "disabled reuse live");
      check_eq(disabled.record_count(), std::size_t{1});
      check_eq(disabled.shadow_value(0x2010).value(), std::uint8_t{0});
      check_eq(disabled.shadow_value(0x2018).value(), std::uint8_t{0});
      disabled_query.size = 8;
      disabled_query.alignment = 8;
      const auto disabled_access = disabled.check_access(disabled_query);
      check(disabled_access.has_value(), "disabled reuse access");
      check_eq(disabled_access.value()->id, std::uint64_t{2});
      expect_check_code(disabled.check_generation(0x2010, 1),
                        code::shadow_stale_generation,
                        "disabled previous generation stale");
      check(disabled.check_generation(0x2010, 2).has_value(),
            "disabled reused generation valid");

      shadow_runtime<8, 2, 16, 256> evicted(16, 0x3000);
      check(evicted.allocate(0x3010, 8, region_kind::heap, 1, 20).has_value(),
            "eviction allocation a");
      check(evicted.allocate(0x3020, 8, region_kind::heap, 1, 21).has_value(),
            "eviction allocation b");
      check(evicted.allocate(0x3030, 8, region_kind::heap, 1, 22).has_value(),
            "eviction allocation c");
      check(evicted.free_block(0x3010, 1, 30).has_value(), "eviction free a");
      check(evicted.free_block(0x3020, 1, 31).has_value(), "eviction free b");
      check(evicted.free_block(0x3030, 1, 32).has_value(), "eviction free c");
      const allocation_record* evicted_a = evicted.record_by_id(1);
      check(evicted_a != nullptr, "evicted record retained");
      check(evicted_a->state == allocation_state::recycled,
            "eviction recycled oldest");
      check_eq(evicted_a->generation, std::uint64_t{2});
      check(evicted.record_by_id(2)->state == allocation_state::quarantined,
            "eviction retained second");
      check(evicted.record_by_id(3)->state == allocation_state::quarantined,
            "eviction retained third");
      check_eq(evicted.shadow_value(0x3010).value(), shadow_redzone);
      const auto evicted_reuse =
          evicted.allocate(0x3010, 8, region_kind::heap, 1, 33);
      check(evicted_reuse.has_value(), "evicted address reuse");
      check_eq(evicted_reuse.value()->id, std::uint64_t{4});
      check_eq(evicted_reuse.value()->generation, std::uint64_t{3});
      check(evicted_reuse.value()->state == allocation_state::live,
            "eviction reuse live");
      check_eq(evicted.record_count(), std::size_t{3});
      check_eq(evicted.shadow_value(0x3010).value(), std::uint8_t{0});
      access_query evicted_query{};
      evicted_query.address = 0x3010;
      evicted_query.size = 8;
      evicted_query.alignment = 8;
      const auto evicted_access = evicted.check_access(evicted_query);
      check(evicted_access.has_value(), "eviction reuse access");
      check_eq(evicted_access.value()->id, std::uint64_t{4});
      expect_check_code(evicted.check_generation(0x3010, 2),
                        code::shadow_stale_generation,
                        "evicted previous generation stale");
      check(evicted.check_generation(0x3010, 3).has_value(),
            "evicted reused generation valid");

      shadow_runtime<8, 4, 16, 256> quarantined(64, 0x6000);
      check(quarantined.allocate(0x6010, 8, region_kind::heap, 1, 40)
                .has_value(),
            "quarantined allocation");
      check(quarantined.free_block(0x6010, 1, 41).has_value(),
            "quarantined free");
      expect_record_code(
          quarantined.allocate(0x6010, 8, region_kind::heap, 1, 42),
          code::shadow_overlapping_allocation,
          "quarantined record reserves range");

      shadow_runtime<8, 4, 16, 256> reserved(64, 0x4000);
      check(reserved.allocate(0x4010, 8, region_kind::stack, 1, 50, -1, 5, 9)
                .has_value(),
            "scope allocation");
      check(reserved
                .allocate(0x4020, 8, region_kind::return_slot, 1, 51, -1, 0,
                          10)
                .has_value(),
            "frame allocation");
      check(reserved.leave_scope(5).has_value(), "leave reserved scope");
      check(reserved.return_frame(10).has_value(), "return reserved frame");
      expect_record_code(
          reserved.allocate(0x4010, 8, region_kind::heap, 1, 52),
          code::shadow_overlapping_allocation,
          "scope-left record reserves range");
      expect_record_code(
          reserved.allocate(0x4020, 8, region_kind::heap, 1, 53),
          code::shadow_overlapping_allocation,
          "frame-returned record reserves range");

      shadow_runtime<2, 2, 4, 256> full(0, 0x5000);
      check(full.allocate(0x5010, 8, region_kind::heap, 1, 60).has_value(),
            "full table allocation a");
      check(full.allocate(0x5020, 8, region_kind::heap, 1, 61).has_value(),
            "full table allocation b");
      check(full.free_block(0x5010, 1, 62).has_value(),
            "full table disabled free");
      const auto full_reuse =
          full.allocate(0x5030, 8, region_kind::heap, 1, 63);
      check(full_reuse.has_value(), "full table reuses freed slot");
      check_eq(full_reuse.value()->id, std::uint64_t{3});
      check_eq(full_reuse.value()->generation, std::uint64_t{2});
      check_eq(full.record_count(), std::size_t{2});
      expect_record_code(
          full.allocate(0x5040, 8, region_kind::heap, 1, 64),
          code::runtime_allocation_table_overflow,
          "full occupied table overflow");
    }};

// @test sanitize.shadow.provenance_arena_and_epoch
[[maybe_unused]] static const registrar test_shadow_provenance{
    "sanitize.shadow.provenance_arena_and_epoch", [] {
      shadow_runtime<8, 4, 32, 256> runtime(64, 0x1000);
      const auto alloc_prov =
          runtime.append_provenance(provenance_kind::alloc, 100);
      check(alloc_prov.has_value(), "root provenance");
      check_eq(alloc_prov.value(), std::int32_t{0});
      const auto copy_prov = runtime.append_provenance(
          provenance_kind::copy, 101, alloc_prov.value());
      check(copy_prov.has_value(), "child provenance");
      check_eq(copy_prov.value(), std::int32_t{1});
      const auto other_prov =
          runtime.append_provenance(provenance_kind::alloc, 200);
      check(other_prov.has_value(), "other root provenance");
      check_eq(runtime.provenance_count(), std::size_t{3});
      check_eq(std::string{reflect::sanitize::shadow::provenance_kind_name(
                   provenance_kind::epoch)},
               std::string{"epoch"});
      check_eq(runtime.provenance_nodes()[1].depth, std::uint32_t{1});

      expect_provenance_code(
          runtime.append_provenance(provenance_kind::copy, 1, 99),
          code::shadow_provenance_mismatch, "invalid parent");
      std::int32_t previous = alloc_prov.value();
      for (std::uint32_t depth = 1; depth < 16; ++depth) {
        const auto next =
            runtime.append_provenance(provenance_kind::copy, depth, previous);
        check(next.has_value(), "chain append");
        previous = next.value();
      }
      expect_provenance_code(
          runtime.append_provenance(provenance_kind::copy, 30, previous),
          code::shadow_provenance_mismatch, "chain depth limit");

      const auto allocation = runtime.allocate(
          address(0), 16, region_kind::heap, 1, 10, alloc_prov.value());
      check(allocation.has_value(), "allocation with provenance");
      access_query query{};
      query.address = address(0);
      query.size = 8;
      query.provenance = copy_prov.value();
      check(runtime.check_access(query).has_value(),
            "derived provenance access");
      query.provenance = -1;
      check(runtime.check_access(query).has_value(), "unknown provenance skips");
      query.provenance = other_prov.value();
      expect_record_code(runtime.check_access(query),
                         code::shadow_provenance_mismatch,
                         "concrete provenance mismatch");
      query.provenance = 500;
      expect_record_code(runtime.check_access(query),
                         code::shadow_provenance_mismatch,
                         "out of range provenance");
      query.provenance = -1;
      query.expected_generation = 9;
      expect_record_code(runtime.check_access(query),
                         code::shadow_stale_generation,
                         "access generation mismatch");

      const auto arena = runtime.allocate(
          address(0x20), 8, region_kind::arena, 2, 11, alloc_prov.value(), 0,
          0, 3, 7);
      check(arena.has_value(), "arena allocation");
      query = access_query{};
      query.address = address(0x20);
      query.size = 8;
      query.arena_id = 3;
      query.arena_epoch = 7;
      check(runtime.check_access(query).has_value(), "arena access valid");
      query.arena_id = 4;
      expect_record_code(runtime.check_access(query),
                         code::shadow_provenance_mismatch,
                         "arena identity mismatch");
      query.arena_id = 3;
      query.arena_epoch = 8;
      expect_record_code(runtime.check_access(query),
                         code::arena_epoch_mismatch,
                         "arena epoch mismatch");

      expect_record_code(
          runtime.allocate(address(0x40), 8, region_kind::heap, 1, 12, 77),
          code::shadow_provenance_mismatch,
          "allocation invalid provenance");

      shadow_runtime<4, 2, 2, 128> small_prov(16, 0x1000);
      check(small_prov.append_provenance(provenance_kind::alloc, 1).has_value(),
            "small first provenance");
      check(small_prov.append_provenance(provenance_kind::alloc, 2).has_value(),
            "small second provenance");
      expect_provenance_code(
          small_prov.append_provenance(provenance_kind::alloc, 3),
          code::runtime_provenance_overflow, "provenance overflow");
    }};

// @test sanitize.shadow.boundaries_scope_and_quarantine_order
[[maybe_unused]] static const registrar test_shadow_boundaries{
    "sanitize.shadow.boundaries_scope_and_quarantine_order", [] {
      shadow_runtime<16, 4, 8, 256> runtime(32, 0x4000);
      const auto first =
          runtime.allocate(0x4000, 16, region_kind::heap, 1, 10);
      const auto second =
          runtime.allocate(0x4010, 8, region_kind::heap, 2, 11);
      check(first.has_value() && second.has_value(),
            "adjacent allocations succeed");
      check_eq(runtime.shadow_value(0x4000).value(), std::uint8_t{0});
      check_eq(runtime.shadow_value(0x4008).value(), std::uint8_t{0});
      check_eq(runtime.shadow_value(0x4010).value(), std::uint8_t{0});
      expect_record_code(
          runtime.allocate(0x4008, 8, region_kind::heap, 1, 12),
          code::shadow_overlapping_allocation, "overlap with first");
      expect_record_code(
          runtime.allocate(0x4008, 0, region_kind::heap, 1, 12),
          code::shadow_overlapping_allocation,
          "zero-size point inside an allocation");
      expect_record_code(
          runtime.allocate(0x4018, 0, region_kind::heap, 1, 12),
          code::shadow_overlapping_allocation,
          "zero-size point at an allocation end");

      access_query query{};
      query.address = 0x400F;
      query.size = 1;
      check(runtime.check_access(query).has_value(), "first last byte");
      query.size = 2;
      expect_record_code(runtime.check_access(query),
                         code::shadow_out_of_bounds,
                         "first range crosses into second allocation");

      query.address = 0x4010;
      query.size = 0;
      check(runtime.check_access(query).has_value(), "zero-size at second");
      query.address = 0x4018;
      query.size = 0;
      check(runtime.check_access(query).has_value(),
            "zero-size at allocation end");
      query.address = 0x4019;
      query.size = 0;
      expect_record_code(runtime.check_access(query),
                         code::shadow_unmapped_access,
                         "zero-size outside allocation");

      const auto empty =
          runtime.allocate(0x4020, 0, region_kind::heap, 3, 13);
      check(empty.has_value(), "zero-size allocation");
      query.address = 0x4020;
      query.size = 1;
      expect_record_code(runtime.check_access(query),
                         code::shadow_unmapped_access,
                         "byte access to zero-size allocation");
      query.size = 0;
      check(runtime.check_access(query).has_value(),
            "zero-size access to zero-size allocation");

      const auto partial =
          runtime.allocate(0x4040, 5, region_kind::heap, 4, 14);
      check(partial.has_value(), "partial granule allocation");
      check_eq(runtime.shadow_value(0x4040).value(), std::uint8_t{5});
      const auto nine =
          runtime.allocate(0x4048, 9, region_kind::heap, 5, 15);
      check(nine.has_value(), "nine byte allocation");
      check_eq(runtime.shadow_value(0x4048).value(), std::uint8_t{0});
      check_eq(runtime.shadow_value(0x4050).value(), std::uint8_t{1});

      const auto stack_one =
          runtime.allocate(0x4060, 8, region_kind::stack, 1, 16, -1, 3, 7);
      const auto stack_two =
          runtime.allocate(0x4068, 8, region_kind::stack, 1, 17, -1, 3, 8);
      check(stack_one.has_value() && stack_two.has_value(),
            "stack allocations");
      const auto left = runtime.leave_scope(3);
      check(left.has_value(), "leave scope with two records");
      check_eq(left.value(), std::size_t{2});
      query.address = 0x4060;
      query.size = 1;
      expect_record_code(runtime.check_access(query),
                         code::shadow_use_after_scope,
                         "first stack record after scope exit");
      query.address = 0x4068;
      expect_record_code(runtime.check_access(query),
                         code::shadow_use_after_scope,
                         "second stack record after scope exit");
      const auto left_again = runtime.leave_scope(3);
      check(left_again.has_value(), "repeated leave scope");
      check_eq(left_again.value(), std::size_t{0});

      const auto mixed_stack =
          runtime.allocate(0x4070, 8, region_kind::stack, 1, 18, -1, 4, 9);
      const auto mixed_heap =
          runtime.allocate(0x4078, 8, region_kind::heap, 1, 19, -1, 4, 9);
      check(mixed_stack.has_value() && mixed_heap.has_value(),
            "mixed scope allocations");
      const auto mixed_left = runtime.leave_scope(4);
      check(mixed_left.has_value(), "leave mixed scope");
      check_eq(mixed_left.value(), std::size_t{1});
      query.address = 0x4078;
      query.size = 1;
      check(runtime.check_access(query).has_value(),
            "heap allocation unaffected by scope exit");

      const auto slot =
          runtime.allocate(0x4080, 8, region_kind::return_slot, 1, 20, -1, 0,
                           9);
      const auto frame_stack =
          runtime.allocate(0x4088, 8, region_kind::stack, 1, 21, -1, 0, 9);
      check(slot.has_value() && frame_stack.has_value(),
            "frame allocations");
      const auto returned = runtime.return_frame(9);
      check(returned.has_value(), "return frame with two records");
      check_eq(returned.value(), std::size_t{2});
      query.address = 0x4080;
      query.size = 1;
      expect_record_code(runtime.check_access(query),
                         code::shadow_use_after_return,
                         "return slot after frame return");
      query.address = 0x4088;
      expect_record_code(runtime.check_access(query),
                         code::shadow_use_after_return,
                         "stack after frame return");
      const auto returned_again = runtime.return_frame(9);
      check(returned_again.has_value(), "repeated return frame");
      check_eq(returned_again.value(), std::size_t{0});
      const auto unknown_frame = runtime.return_frame(99);
      check(unknown_frame.has_value(), "unknown frame");
      check_eq(unknown_frame.value(), std::size_t{0});

      shadow_runtime<4, 4, 8, 512> ordered(20, 0x5000);
      const auto a =
          ordered.allocate(0x5000, 8, region_kind::heap, 1, 30);
      const auto b =
          ordered.allocate(0x5008, 8, region_kind::heap, 1, 31);
      const auto c =
          ordered.allocate(0x5010, 4, region_kind::heap, 1, 32);
      const auto d =
          ordered.allocate(0x5018, 8, region_kind::heap, 1, 33);
      check(a.has_value() && b.has_value() && c.has_value() && d.has_value(),
            "ordered allocations");
      check(ordered.free_block(0x5000, 1, 40).has_value(), "ordered free a");
      check(ordered.free_block(0x5008, 1, 41).has_value(), "ordered free b");
      check(ordered.free_block(0x5010, 1, 42).has_value(), "ordered free c");
      check_eq(ordered.quarantine_bytes(), std::size_t{20});
      check_eq(ordered.quarantine_count(), std::size_t{3});
      check(ordered.free_block(0x5018, 1, 43).has_value(), "ordered free d");
      check_eq(ordered.quarantine_bytes(), std::size_t{20});
      check_eq(ordered.quarantine_count(), std::size_t{3});
      const allocation_record* recycled = ordered.record_by_id(1);
      check(recycled != nullptr, "fifo recycled record exists");
      check(recycled->state == allocation_state::recycled,
            "fifo evicted oldest allocation");
      check_eq(recycled->generation, std::uint64_t{2});
      check(ordered.record_by_id(2)->state == allocation_state::quarantined,
            "second allocation still quarantined");
      check(ordered.record_by_id(3)->state == allocation_state::quarantined,
            "third allocation still quarantined");
      check(ordered.record_by_id(4)->state == allocation_state::quarantined,
            "fourth allocation quarantined");
      expect_record_code(ordered.free_block(0x5000, 1, 44),
                         code::shadow_invalid_free,
                         "free of recycled allocation");
      const auto e =
          ordered.allocate(0x5020, 4, region_kind::heap, 1, 34);
      check(e.has_value(), "slot reuse after ordered eviction");
      check_eq(e.value()->id, std::uint64_t{5});
      check_eq(e.value()->generation, std::uint64_t{3});

      shadow_runtime<8, 2, 8, 256> entry_cap(1000, 0x5000);
      check(entry_cap.allocate(0x5000, 8, region_kind::heap, 1, 1).has_value(),
            "entry cap a");
      check(entry_cap.allocate(0x5008, 8, region_kind::heap, 1, 2).has_value(),
            "entry cap b");
      check(entry_cap.free_block(0x5000, 1, 3).has_value(), "entry cap free a");
      check(entry_cap.free_block(0x5008, 1, 4).has_value(), "entry cap free b");
      check(entry_cap.allocate(0x5010, 8, region_kind::heap, 1, 5).has_value(),
            "entry cap c");
      check(entry_cap.free_block(0x5010, 1, 6).has_value(), "entry cap free c");
      check_eq(entry_cap.quarantine_count(), std::size_t{2});
      check_eq(entry_cap.quarantine_bytes(), std::size_t{16});
      check(entry_cap.record_by_id(1)->state == allocation_state::recycled,
            "entry cap evicted oldest");
      check(entry_cap.record_by_id(2)->state == allocation_state::quarantined,
            "entry cap retained second");
      check(entry_cap.record_by_id(3)->state == allocation_state::quarantined,
            "entry cap retained third");
    }};

// @test sanitize.shadow.regions_provenance_unknown_and_codes
[[maybe_unused]] static const registrar test_shadow_regions_codes{
    "sanitize.shadow.regions_provenance_unknown_and_codes", [] {
      shadow_runtime<8, 4, 8, 256> runtime(64, 0x6000);
      const auto unknown =
          runtime.allocate(0x6000, 8, region_kind::heap, 1, 10);
      check(unknown.has_value(), "unknown provenance allocation");
      check_eq(unknown.value()->provenance, std::int32_t{-1});
      const auto concrete =
          runtime.append_provenance(provenance_kind::alloc, 20);
      check(concrete.has_value(), "concrete provenance node");
      access_query query{};
      query.address = 0x6000;
      query.size = 8;
      query.provenance = concrete.value();
      check(runtime.check_access(query).has_value(),
            "named pointer against unknown allocation skips provenance");

      const auto known = runtime.allocate(
          0x6010, 8, region_kind::heap, 1, 11, concrete.value());
      check(known.has_value(), "known provenance allocation");
      query.address = 0x6010;
      query.provenance = -1;
      check(runtime.check_access(query).has_value(),
            "unknown pointer against known allocation skips provenance");
      query.provenance = concrete.value();
      check(runtime.check_access(query).has_value(),
            "matching provenance access");

      const auto global =
          runtime.allocate(0x6020, 8, region_kind::global, 1, 12);
      const auto slot =
          runtime.allocate(0x6028, 8, region_kind::return_slot, 1, 13);
      check(global.has_value() && slot.has_value(), "global and slot regions");
      expect_record_code(runtime.free_block(0x6020, 1, 30),
                         code::shadow_invalid_free, "global free rejected");
      expect_record_code(runtime.free_block(0x6028, 1, 31),
                         code::shadow_invalid_free, "return slot free rejected");

      const auto arena =
          runtime.allocate(0x6030, 8, region_kind::arena, 2, 14, -1, 0, 0, 5,
                           9);
      check(arena.has_value(), "arena allocation");
      expect_record_code(runtime.free_block(0x6030, 3, 32),
                         code::shadow_mismatched_free, "arena tag mismatch");
      const auto freed_arena = runtime.free_block(0x6030, 2, 33);
      check(freed_arena.has_value(), "arena free succeeds");
      check(freed_arena.value()->state == allocation_state::quarantined,
            "arena free enters quarantine");
      query = access_query{};
      query.address = 0x6030;
      query.size = 8;
      query.arena_id = 5;
      query.arena_epoch = 9;
      expect_record_code(runtime.check_access(query),
                         code::shadow_quarantine_access,
                         "quarantined arena access precedes arena checks");

      expect_provenance_code(
          runtime.append_provenance(provenance_kind::copy, 1, -2),
          code::shadow_provenance_mismatch, "negative provenance parent");
      check_eq(runtime.provenance_count(), std::size_t{1});
      const auto copy = runtime.append_provenance(
          provenance_kind::copy, 21, concrete.value());
      check(copy.has_value(), "copy provenance child");
      check_eq(runtime.provenance_nodes()[1].kind, provenance_kind::copy);
      check_eq(runtime.provenance_nodes()[1].parent, concrete.value());
      check_eq(runtime.provenance_nodes()[1].site_id, std::uint32_t{21});

      check_eq(std::string{reflect::sanitize::shadow::allocation_state_name(
                   allocation_state::scope_left)},
               std::string{"scope_left"});
      check_eq(std::string{reflect::sanitize::shadow::allocation_state_name(
                   allocation_state::frame_returned)},
               std::string{"frame_returned"});
      check_eq(std::string{reflect::sanitize::shadow::allocation_state_name(
                   allocation_state::quarantined)},
               std::string{"quarantined"});
      check_eq(std::string{reflect::sanitize::shadow::region_name(
                   region_kind::arena)},
               std::string{"arena"});
      check_eq(std::string{reflect::sanitize::core::code_name(
                   code::shadow_null_access)},
               std::string{"shadow_null_access"});
      check_eq(std::string{reflect::sanitize::core::code_name(
                   code::shadow_provenance_mismatch)},
               std::string{"shadow_provenance_mismatch"});
      check_eq(std::string{reflect::sanitize::core::code_name(
                   code::shadow_use_after_free)},
               std::string{"shadow_use_after_free"});
      check_eq(std::string{reflect::sanitize::core::code_name(
                   code::shadow_stale_generation)},
               std::string{"shadow_stale_generation"});
      check_eq(std::string{reflect::sanitize::core::code_name(
                   code::runtime_allocation_table_overflow)},
               std::string{"runtime_allocation_table_overflow"});
      check(reflect::sanitize::core::category_of(code::shadow_null_access) ==
                reflect::sanitize::core::category::address,
            "shadow address category");
      check(reflect::sanitize::core::category_of(code::shadow_use_after_free) ==
                reflect::sanitize::core::category::temporal,
            "shadow temporal category");
      check(reflect::sanitize::core::category_of(
                code::runtime_provenance_overflow) ==
                reflect::sanitize::core::category::config,
            "shadow runtime category");
      check_eq(static_cast<unsigned int>(code::shadow_null_access),
               static_cast<unsigned int>(2000));
      check_eq(static_cast<unsigned int>(code::shadow_use_after_free),
               static_cast<unsigned int>(3000));
    }};
