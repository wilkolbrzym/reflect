// Minimal deterministic runtime for the ReflectSan compiler pass prototype.
// Failure handlers are fatal and report only the stable site id and check
// class, matching the prototype report contract.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

[[noreturn]] void report(const char* check_class, std::uint32_t site_id) {
  char buffer[192];
  const int size = std::snprintf(
      buffer, sizeof(buffer),
      "{\"schema\":\"reflectsan.plugin.report.v1\","
      "\"check_class\":\"%s\",\"site_id\":%u}\n",
      check_class, static_cast<unsigned int>(site_id));
  if (size > 0) {
    const auto bytes = static_cast<std::size_t>(size);
    const std::size_t bounded =
        bytes < sizeof(buffer) ? bytes : sizeof(buffer) - 1U;
    (void)std::fwrite(buffer, 1U, bounded, stderr);
    (void)std::fflush(stderr);
  }
  std::_Exit(2);
}

}  // namespace

extern "C" [[noreturn]] void __reflectsan_division_by_zero(
    std::uint32_t site_id) {
  report("ubsan_division_by_zero", site_id);
}

extern "C" [[noreturn]] void __reflectsan_division_overflow(
    std::uint32_t site_id) {
  report("ubsan_division_overflow", site_id);
}

extern "C" [[noreturn]] void __reflectsan_signed_overflow(
    std::uint32_t site_id) {
  report("ubsan_signed_overflow", site_id);
}

extern "C" [[noreturn]] void __reflectsan_shift_exponent(
    std::uint32_t site_id) {
  report("ubsan_shift_exponent", site_id);
}
