#include <cstddef>
#include <cstdint>
#include <limits>

import reflect.sanitize;
import reflect.test.harness;

using reflect::sanitize::code;
using reflect::sanitize::diagnostic;
using reflect::sanitize::no_value;
using reflect::sanitize::render_report_json_fixed;
using reflect::sanitize::report_builder;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::registrar;

// @test sanitize.report.huge_limit_and_null_buffers
[[maybe_unused]] static const registrar test_sanitize_report_limits{
    "sanitize.report.huge_limit_and_null_buffers", [] {
      constexpr std::size_t huge = std::numeric_limits<std::size_t>::max();
      report_builder report{huge};
      check_eq(report.limit(), huge);
      report.add(1, diagnostic{code::tape_empty, no_value, no_value, no_value,
                               no_value, "tape is empty"});
      check_eq(report.entries().size(), std::size_t{1});
      check_eq(report.entries()[0].sequence, std::uint64_t{0});
      const auto counted = render_report_json_fixed(report, nullptr, 64U,
                                                    "full", 4U);
      check(!counted.complete, "null buffer with capacity is incomplete");
      check(counted.size > 0U, "null buffer reports rendered size");
    }};
