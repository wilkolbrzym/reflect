#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <system_error>
#include <string_view>
#include <type_traits>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::builder;
using reflect::engine::document;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::registrar;

namespace {

template <class T>
std::string reference_decimal(T value) {
  char buffer[64];
  const char* end = nullptr;
  if constexpr (std::is_same_v<T, float>) {
    end = reflect::json::detail::write_float_decimal(buffer, value);
  } else {
    end = reflect::json::detail::write_double_decimal(buffer, value);
  }
  return std::string(buffer, static_cast<std::size_t>(end - buffer));
}

template <class T>
std::string reference_to_chars(T value) {
  char buffer[64];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  if (result.ec != std::errc{}) {
    fail("reference std::to_chars failed");
  }
  return std::string(buffer, static_cast<std::size_t>(result.ptr - buffer));
}

template <class T>
std::string expected_scalar(T value) {
  if (!std::isfinite(value)) {
    return "null";
  }
  if constexpr (std::is_same_v<T, double>) {
    return reference_to_chars(value);
  } else {
    return reference_decimal(value);
  }
}

template <class T>
void check_direct_scalar(T value, std::string_view expected) {
  check_eq(reflect::json::stringify(value), std::string{expected});
  std::string reused = "stale-prefix";
  reflect::json::stringify_to(reused, value);
  check_eq(reused, std::string{expected});
  const auto fallible = reflect::json::try_stringify(value);
  check(fallible.has_value(), "try_stringify succeeds for scalar");
  if (fallible) {
    check_eq(*fallible, std::string{expected});
  }
}

template <class T>
std::string expected_vector(const std::vector<T>& values) {
  std::string out = "[";
  bool first = true;
  for (const T value : values) {
    if (!first) {
      out.push_back(',');
    }
    first = false;
    out += expected_scalar(value);
  }
  out.push_back(']');
  return out;
}

std::uint64_t next_splitmix64(std::uint64_t& state) {
  state += 0x9E3779B97F4A7C15ULL;
  std::uint64_t value = state;
  value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
  value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
  return value ^ (value >> 31U);
}

}  // namespace

// @test serializer.float_path.direct_scalar_golden_bytes
[[maybe_unused]] static const registrar
    test_serializer_float_path_direct_scalar_golden_bytes{
        "serializer.float_path.direct_scalar_golden_bytes", [] {
          check_direct_scalar(0.0, "0");
          check_direct_scalar(-0.0, "-0");
          check_direct_scalar(1.0, "1");
          check_direct_scalar(-2.0, "-2");
          check_direct_scalar(0.1, "0.1");
          check_direct_scalar(1.5, "1.5");
          check_direct_scalar(12.25, "12.25");
          check_direct_scalar(12.5, "12.5");
          check_direct_scalar(0.005, "0.005");
          check_direct_scalar(0.01, "0.01");
          check_direct_scalar(0.0001, "1e-04");
          check_direct_scalar(99999.0, "99999");
          check_direct_scalar(-99999.0, "-99999");
          check_direct_scalar(99999.5, "99999.5");
          check_direct_scalar(100000.0, "1e+05");
          check_direct_scalar(-100000.0, "-1e+05");
          check_direct_scalar(5e-324, "5e-324");
          check_direct_scalar(
              std::numeric_limits<double>::infinity(), "null");
          check_direct_scalar(
              -std::numeric_limits<double>::infinity(), "null");
          check_direct_scalar(
              std::numeric_limits<double>::quiet_NaN(), "null");

          check_direct_scalar(0.0F, "0");
          check_direct_scalar(-0.0F, "-0");
          check_direct_scalar(1.5F, "1.5");
          check_direct_scalar(-0.25F, "-0.25");
          check_direct_scalar(0.1F, "0.1");
          check_direct_scalar(12.25F, "12.25");
          check_direct_scalar(99999.0F, "99999");
          check_direct_scalar(99999.5F, "99999.5");
          check_direct_scalar(100000.0F, "1e+05");
          check_direct_scalar(-100000.0F, "-1e+05");
          check_direct_scalar(0.0001F, "1e-04");
          check_direct_scalar(0.00012F, "0.00012");
          check_direct_scalar(16777216.0F, "16777216");
          check_direct_scalar(
              std::numeric_limits<float>::infinity(), "null");
          check_direct_scalar(
              -std::numeric_limits<float>::infinity(), "null");
          check_direct_scalar(
              std::numeric_limits<float>::quiet_NaN(), "null");
        }};

// @test serializer.float_path.deterministic_corpus_exactness
[[maybe_unused]] static const registrar
    test_serializer_float_path_deterministic_corpus{
        "serializer.float_path.deterministic_corpus_exactness", [] {
          std::uint64_t state = 0x123456789ABCDEF0ULL;
          for (std::size_t index = 0; index < 1024U; ++index) {
            const std::uint64_t bits = next_splitmix64(state);
            double value = 0.0;
            std::memcpy(&value, &bits, sizeof(value));
            const std::string expected = expected_scalar(value);
            check_direct_scalar(value, expected);
            if (std::isfinite(value)) {
              double parsed = 0.0;
              const auto result = std::from_chars(
                  expected.data(), expected.data() + expected.size(), parsed);
              check(result.ec == std::errc{}, "double text parses back");
              check(result.ptr == expected.data() + expected.size(),
                    "double text consumes the full input");
              check(std::memcmp(&value, &parsed, sizeof(value)) == 0,
                    "double text round-trips bitwise");
            }
          }
          for (std::size_t index = 0; index < 1024U; ++index) {
            const std::uint32_t bits =
                static_cast<std::uint32_t>(next_splitmix64(state));
            float value = 0.0F;
            std::memcpy(&value, &bits, sizeof(value));
            const std::string expected = expected_scalar(value);
            check_direct_scalar(value, expected);
            if (std::isfinite(value)) {
              float parsed = 0.0F;
              const auto result = std::from_chars(
                  expected.data(), expected.data() + expected.size(), parsed);
              check(result.ec == std::errc{}, "float text parses back");
              check(result.ptr == expected.data() + expected.size(),
                    "float text consumes the full input");
              check(std::memcmp(&value, &parsed, sizeof(value)) == 0,
                    "float text round-trips bitwise");
            }
          }
        }};

// @test serializer.float_path.vector_buffer_staging_equivalence
[[maybe_unused]] static const registrar
    test_serializer_float_path_vector_buffer_staging{
        "serializer.float_path.vector_buffer_staging_equivalence", [] {
          std::uint64_t state = 0x0F1E2D3C4B5A6978ULL;
          std::vector<double> doubles;
          doubles.reserve(4096U);
          const double double_edges[] = {
              0.0,       -0.0,      1.25,     -12.5,     99999.5,
              100000.0,  1e20,      5e-324,   0.005,    -0.0001,
              1.0 / 3.0, 1234567.0};
          for (const double value : double_edges) {
            doubles.push_back(value);
          }
          while (doubles.size() < 4096U) {
            const std::uint64_t bits = next_splitmix64(state);
            double value = 0.0;
            std::memcpy(&value, &bits, sizeof(value));
            doubles.push_back(value);
          }
          const std::string expected_doubles = expected_vector(doubles);
          check_eq(reflect::json::stringify(doubles), expected_doubles);
          std::string reused = "stale";
          reflect::json::stringify_to(reused, doubles);
          check_eq(reused, expected_doubles);

          std::vector<float> floats;
          floats.reserve(4096U);
          const float float_edges[] = {
              0.0F,     -0.0F,      1.25F,    -12.5F,   99999.5F,
              100000.0F, 1e20F,    1e-45F,   0.005F,  -0.0001F,
              0.1F,     16777216.0F};
          for (const float value : float_edges) {
            floats.push_back(value);
          }
          while (floats.size() < 4096U) {
            const std::uint32_t bits =
                static_cast<std::uint32_t>(next_splitmix64(state));
            float value = 0.0F;
            std::memcpy(&value, &bits, sizeof(value));
            floats.push_back(value);
          }
          const std::string expected_floats = expected_vector(floats);
          check_eq(reflect::json::stringify(floats), expected_floats);
          reused = "stale";
          reflect::json::stringify_to(reused, floats);
          check_eq(reused, expected_floats);
        }};

// @test serializer.float_path.buffered_scalar_forms
[[maybe_unused]] static const registrar
    test_serializer_float_path_buffered_scalar_forms{
        "serializer.float_path.buffered_scalar_forms", [] {
          check_eq(reflect::json::stringify(1.5L), std::string{"1.5"});
          check_eq(reflect::json::stringify(-0.0L), std::string{"-0"});
          check_eq(reflect::json::stringify(
                       std::numeric_limits<long double>::infinity()),
                   std::string{"null"});
          check_eq(reflect::json::stringify(
                       std::numeric_limits<long double>::quiet_NaN()),
                   std::string{"null"});

          const std::optional<double> present{1.25};
          const std::optional<double> absent;
          check_eq(reflect::json::stringify(present), std::string{"1.25"});
          check_eq(reflect::json::stringify(absent), std::string{"null"});
          std::string reused = "stale";
          reflect::json::stringify_to(reused, present);
          check_eq(reused, std::string{"1.25"});

          const std::array<double, 3> fixed{1.25, -0.0, 100000.0};
          check_eq(reflect::json::stringify(fixed),
                   std::string{"[1.25,-0,1e+05]"});

          builder b;
          const document zero_doc = b.finish(b.make_double(-0.0));
          check_eq(reflect::json::stringify(zero_doc), std::string{"-0"});
          check_eq(reflect::json::stringify(zero_doc.root()),
                   std::string{"-0"});
          builder nan_builder;
          const document nan_doc = nan_builder.finish(
              nan_builder.make_double(std::numeric_limits<double>::quiet_NaN()));
          check_eq(reflect::json::stringify(nan_doc), std::string{"null"});
        }};
