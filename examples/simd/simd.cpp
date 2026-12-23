#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <print>
#include <string_view>

import reflect;

int main() {
  const std::string_view text = "  abc\"x";
  std::println("isa_names={},{},{},{},{},{}",
               reflect::simd::isa_name(reflect::simd::isa::swar),
               reflect::simd::isa_name(reflect::simd::isa::sse2),
               reflect::simd::isa_name(reflect::simd::isa::sse42),
               reflect::simd::isa_name(reflect::simd::isa::avx2),
               reflect::simd::isa_name(reflect::simd::isa::avx512),
               reflect::simd::isa_name(reflect::simd::isa::neon));
  const reflect::simd::isa best = reflect::simd::best_isa();
  const reflect::simd::isa active = reflect::simd::active_isa();
  std::println("best_supported={} active_supported={}",
               reflect::simd::is_isa_supported(best),
               reflect::simd::is_isa_supported(active));

  if (!reflect::simd::set_isa_override(best)) {
    return 1;
  }
  std::println("override_active={}", reflect::simd::active_isa() == best);
  reflect::simd::clear_isa_override();

  const std::string_view structural = " {} ";
  auto masks = reflect::simd::classify_tail(structural.data(), structural.size());
  std::uint64_t structural_bits = masks.structural;
  std::println("structural_nonzero={}",
               structural_bits != 0 ? "yes" : "no");
  std::println("whitespace={} plain_stop={}",
               reflect::simd::skip_whitespace(text, 0),
               reflect::simd::scan_plain_run(text, 2));

  std::int64_t value = 0;
  const std::string_view digits = "9223372036854775807";
  const bool parsed = reflect::simd::parse_i64_fast(
      digits.data(), digits.size(), value);
  std::println("parsed={} value={}", parsed ? "yes" : "no", value);
  return 0;
}
