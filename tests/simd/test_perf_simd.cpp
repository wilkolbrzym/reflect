#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <source_location>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

import reflect.simd;
import reflect.test.harness;

using reflect::simd::active_isa;
using reflect::simd::block_masks;
using reflect::simd::classify_block;
using reflect::simd::classify_block_reference;
using reflect::simd::classify_blocks;
using reflect::simd::classify_tail;
using reflect::simd::clear_isa_override;
using reflect::simd::isa;
using reflect::simd::is_isa_supported;
using reflect::simd::parse_i64_fast;
using reflect::simd::parse_u64_digits;
using reflect::simd::scan_plain_run;
using reflect::simd::set_isa_override;
using reflect::simd::skip_whitespace;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::registrar;

namespace {

constexpr std::array<isa, 6> kAllIsas{isa::swar, isa::sse2,  isa::sse42,
                                       isa::avx2, isa::avx512, isa::neon};

std::uint64_t bit_prefix(std::size_t count) noexcept {
  if (count >= 64) {
    return ~std::uint64_t{0};
  }
  if (count == 0) {
    return 0;
  }
  return (std::uint64_t{1} << count) - 1;
}

block_masks reference_masks(const char* data, std::size_t size) noexcept {
  block_masks masks;
  const std::size_t limit = size < 64 ? size : 64;
  for (std::size_t i = 0; i < limit; ++i) {
    const unsigned char byte = static_cast<unsigned char>(data[i]);
    const std::uint64_t bit = std::uint64_t{1} << i;
    if (byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r') {
      masks.whitespace |= bit;
    }
    if (byte == ',' || byte == ':' || byte == '[' || byte == ']' ||
        byte == '{' || byte == '}') {
      masks.structural |= bit;
    }
    if (byte == '"') {
      masks.quote |= bit;
    }
    if (byte == '\\') {
      masks.backslash |= bit;
    }
    if (byte < 0x20U) {
      masks.control |= bit;
    }
    if (byte >= 0x80U) {
      masks.non_ascii |= bit;
    }
    if (byte >= '0' && byte <= '9') {
      masks.digits |= bit;
    }
  }
  return masks;
}

template <class Actual, class Expected>
void expect_eq(const Actual& actual, const Expected& expected,
               const char* context = "expect",
               std::source_location location =
                   std::source_location::current()) {
  if (!(actual == expected)) {
    fail(std::string{context} + ": values differ", location);
  }
}

void check_masks(const block_masks& actual, const block_masks& expected,
                 const char* context,
                 std::source_location location =
                     std::source_location::current()) {
  const auto field = [&](std::uint64_t got, std::uint64_t want,
                         const char* name) {
    if (got != want) {
      std::ostringstream out;
      out << context << ": " << name << " actual=0x" << std::hex << got
          << " expected=0x" << want;
      fail(out.str(), location);
    }
  };
  field(actual.whitespace, expected.whitespace, "whitespace");
  field(actual.structural, expected.structural, "structural");
  field(actual.quote, expected.quote, "quote");
  field(actual.backslash, expected.backslash, "backslash");
  field(actual.control, expected.control, "control");
  field(actual.non_ascii, expected.non_ascii, "non_ascii");
  field(actual.digits, expected.digits, "digits");
}

bool plain_byte(unsigned char byte) noexcept {
  return byte >= 0x20U && byte < 0x80U && byte != '"' && byte != '\\';
}

bool whitespace_byte(unsigned char byte) noexcept {
  return byte == 0x20U || byte == 0x09U || byte == 0x0AU || byte == 0x0DU;
}

std::size_t reference_plain(std::string_view text, std::size_t pos) noexcept {
  while (pos < text.size()) {
    const unsigned char byte = static_cast<unsigned char>(text[pos]);
    if (!plain_byte(byte)) {
      return pos;
    }
    ++pos;
  }
  return text.size();
}

std::size_t reference_whitespace(std::string_view text,
                                 std::size_t pos) noexcept {
  while (pos < text.size()) {
    const unsigned char byte = static_cast<unsigned char>(text[pos]);
    if (!whitespace_byte(byte)) {
      return pos;
    }
    ++pos;
  }
  return text.size();
}

bool reference_u64(const char* data, std::size_t size,
                   std::uint64_t& out) noexcept {
  if (size == 0 || size > 19) {
    return false;
  }
  std::uint64_t value = 0;
  for (std::size_t i = 0; i < size; ++i) {
    const unsigned char byte = static_cast<unsigned char>(data[i]);
    if (byte < '0' || byte > '9') {
      return false;
    }
    value = value * 10U + static_cast<std::uint64_t>(byte - '0');
  }
  out = value;
  return true;
}

bool reference_i64(const char* data, std::size_t size,
                   std::int64_t& out) noexcept {
  if (size == 0) {
    return false;
  }
  bool negative = false;
  std::size_t index = 0;
  if (data[0] == '-') {
    negative = true;
    index = 1;
    if (index == size) {
      return false;
    }
  }
  std::uint64_t magnitude = 0;
  if (!reference_u64(data + index, size - index, magnitude)) {
    return false;
  }
  constexpr std::uint64_t kPositive = static_cast<std::uint64_t>(
      std::numeric_limits<std::int64_t>::max());
  constexpr std::uint64_t kNegative = kPositive + 1U;
  if (negative) {
    if (magnitude > kNegative) {
      return false;
    }
    out = magnitude == kNegative
              ? std::numeric_limits<std::int64_t>::min()
              : -static_cast<std::int64_t>(magnitude);
    return true;
  }
  if (magnitude > kPositive) {
    return false;
  }
  out = static_cast<std::int64_t>(magnitude);
  return true;
}

struct generator {
  std::uint64_t state;

  explicit generator(std::uint64_t seed) noexcept : state(seed) {}

  std::uint64_t next() noexcept {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return state;
  }

  std::uint8_t byte() noexcept {
    return static_cast<std::uint8_t>((next() >> 32) & 0xFFU);
  }
};

std::string random_block(std::uint64_t seed) {
  generator rng(seed);
  std::string block(64, '\0');
  for (char& ch : block) {
    ch = static_cast<char>(rng.byte());
  }
  return block;
}

std::string special_block(std::uint64_t seed) {
  static constexpr std::string_view alphabet =
      " \t\n\r,:[]{}0123456789\"\\abcDEF\x00\x01\x1f\x7f\x80\xff";
  generator rng(seed);
  std::string block(64, 'a');
  for (char& ch : block) {
    if ((rng.next() & 3U) != 0U) {
      ch = alphabet[static_cast<std::size_t>(rng.next() % alphabet.size())];
    }
  }
  return block;
}

std::string mixed_text(std::uint64_t seed, std::size_t size) {
  static constexpr std::string_view alphabet =
      "abcXYZ019 \t\n\r\",\\:\x7f\x80\xff";
  generator rng(seed);
  std::string text(size, 'a');
  for (char& ch : text) {
    if ((rng.next() & 3U) != 0U) {
      ch = alphabet[static_cast<std::size_t>(rng.next() % alphabet.size())];
    }
  }
  return text;
}

class override_scope {
 public:
  override_scope() { clear_isa_override(); }
  ~override_scope() { clear_isa_override(); }
  override_scope(const override_scope&) = delete;
  override_scope& operator=(const override_scope&) = delete;
};

struct guarded_bytes {
  explicit guarded_bytes(std::string_view payload) {
    storage_.assign(payload.size() + 64, static_cast<char>(0xA5));
    if (!payload.empty()) {
      std::memcpy(storage_.data() + 32, payload.data(), payload.size());
    }
  }

  const char* data() const noexcept { return storage_.data() + 32; }

  bool guards_intact() const noexcept {
    for (std::size_t i = 0; i < 32; ++i) {
      if (static_cast<unsigned char>(storage_[i]) != 0xA5U) {
        return false;
      }
    }
    for (std::size_t i = storage_.size() - 32; i < storage_.size(); ++i) {
      if (static_cast<unsigned char>(storage_[i]) != 0xA5U) {
        return false;
      }
    }
    return true;
  }

 private:
  std::vector<char> storage_;
};

}  // namespace

// @test perf_simd.classify.differential
[[maybe_unused]] static const registrar test_perf_simd_classify_differential{
    "perf_simd.classify.differential", [] {
      override_scope scope;
      std::vector<std::string> blocks;
      blocks.push_back(special_block(1));
      blocks.push_back(special_block(0x9E3779B97F4A7C15ULL));
      for (std::uint64_t seed = 0; seed < 128; ++seed) {
        blocks.push_back(random_block(seed * 0xD1B54A32D192ED03ULL + 17ULL));
      }
      for (unsigned int byte = 0; byte < 256; ++byte) {
        blocks.emplace_back(64, static_cast<char>(byte));
      }
      std::string all;
      all.resize(256);
      for (std::size_t i = 0; i < 256; ++i) {
        all[i] = static_cast<char>(static_cast<unsigned char>(i));
      }
      for (std::size_t i = 0; i < 4; ++i) {
        blocks.push_back(all.substr(i * 64, 64));
      }
      std::string reversed = all;
      for (std::size_t i = 0; i < 128; ++i) {
        std::swap(reversed[i], reversed[255 - i]);
      }
      for (std::size_t i = 0; i < 4; ++i) {
        blocks.push_back(reversed.substr(i * 64, 64));
      }

      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "force supported isa");
        for (const std::string& block : blocks) {
          const block_masks expected = reference_masks(block.data(), 64);
          check_masks(classify_block(block.data()), expected, "classify");
          check_masks(classify_block_reference(block.data()), expected,
                      "scalar reference");
        }
      }

      constexpr std::array<char, 8> markers{'"',  '\\', '\0',  '\t', ' ',
                                            ',',  '0',  static_cast<char>(0x80)};
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "force supported isa");
        for (char marker : markers) {
          for (std::size_t position = 0; position < 64; ++position) {
            std::string block(64, 'x');
            block[position] = marker;
            check_masks(classify_block(block.data()),
                        reference_masks(block.data(), 64),
                        "single byte position");
          }
        }
      }
    }};

// @test perf_simd.tail.differential
[[maybe_unused]] static const registrar test_perf_simd_tail_differential{
    "perf_simd.tail.differential", [] {
      override_scope scope;
      const std::string patterns[3] = {special_block(7),
                                       random_block(0xC0FFEE123456789ULL),
                                       special_block(0xABCDEF)};
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "force supported isa");
        for (const std::string& pattern : patterns) {
          for (std::size_t size = 0; size <= 64; ++size) {
            guarded_bytes buffer(std::string_view{pattern.data(), size});
            const block_masks actual = classify_tail(buffer.data(), size);
            const block_masks expected = reference_masks(pattern.data(), size);
            check_masks(actual, expected, "tail differential");
            check(buffer.guards_intact(), "tail guards intact");
            const std::uint64_t keep = bit_prefix(size);
            expect_eq(actual.whitespace & ~keep, std::uint64_t{0});
            expect_eq(actual.structural & ~keep, std::uint64_t{0});
            expect_eq(actual.quote & ~keep, std::uint64_t{0});
            expect_eq(actual.backslash & ~keep, std::uint64_t{0});
            expect_eq(actual.control & ~keep, std::uint64_t{0});
            expect_eq(actual.non_ascii & ~keep, std::uint64_t{0});
            expect_eq(actual.digits & ~keep, std::uint64_t{0});
          }
        }
      }
      check_masks(classify_tail(nullptr, 0), block_masks{}, "empty tail");
    }};

// @test perf_simd.batch.differential
[[maybe_unused]] static const registrar test_perf_simd_batch_differential{
    "perf_simd.batch.differential", [] {
      override_scope scope;
      std::string data;
      for (std::uint64_t seed = 0; seed < 32; ++seed) {
        data += seed % 2 == 0 ? random_block(seed * 31ULL + 5ULL)
                              : special_block(seed * 57ULL + 11ULL);
      }
      const std::size_t blocks = data.size() / 64;
      std::vector<block_masks> output(blocks + 2);
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "force supported isa");
        for (block_masks& item : output) {
          item = block_masks{0x1111111111111111ULL, 0, 0, 0, 0, 0, 0};
        }
        classify_blocks(data.data(), blocks, output.data());
        for (std::size_t i = 0; i < blocks; ++i) {
          check_masks(output[i],
                      reference_masks(data.data() + i * 64, 64), "batch");
          check_masks(classify_block(data.data() + i * 64),
                      reference_masks(data.data() + i * 64, 64),
                      "batch matches single");
        }
        expect_eq(output[blocks].whitespace, std::uint64_t{0x1111111111111111ULL});
        expect_eq(output[blocks + 1].whitespace,
                 std::uint64_t{0x1111111111111111ULL});

        block_masks untouched{0x2222222222222222ULL, 0, 0, 0, 0, 0, 0};
        classify_blocks(data.data(), 0, &untouched);
        expect_eq(untouched.whitespace, std::uint64_t{0x2222222222222222ULL});
        classify_blocks(data.data(), 0, nullptr);
        classify_blocks(nullptr, 0, nullptr);
      }
    }};

// @test perf_simd.plain_whitespace.differential
[[maybe_unused]] static const registrar test_perf_simd_plain_whitespace{
    "perf_simd.plain_whitespace.differential", [] {
      override_scope scope;
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "force supported isa");
        for (unsigned int byte = 0; byte < 256; ++byte) {
          const std::string text(1, static_cast<char>(byte));
          expect_eq(scan_plain_run(text, 0),
                   reference_plain(text, 0), "plain single byte");
          expect_eq(skip_whitespace(text, 0),
                   reference_whitespace(text, 0), "whitespace single byte");
          expect_eq(scan_plain_run(text, 1), std::size_t{1});
          expect_eq(skip_whitespace(text, 1), std::size_t{1});
        }
        expect_eq(scan_plain_run(std::string_view{}, 0), std::size_t{0});
        expect_eq(skip_whitespace(std::string_view{}, 0), std::size_t{0});

        constexpr std::array<unsigned char, 6> specials{
            '"', '\\', 0x00U, 0x1FU, 0x7FU, 0x80U};
        for (std::size_t length : {63U, 64U, 65U, 127U, 128U, 129U, 191U}) {
          for (std::size_t position = 0; position <= length; ++position) {
            if (position % 7 != 0 && position + 2 < length) {
              continue;
            }
            for (unsigned char special : specials) {
              std::string text(length, 'a');
              if (position < length) {
                text[position] = static_cast<char>(special);
              }
              expect_eq(scan_plain_run(text, 0),
                       reference_plain(text, 0), "plain long");
              if (position > 0) {
                expect_eq(scan_plain_run(text, position),
                         reference_plain(text, position), "plain offset");
                expect_eq(scan_plain_run(text, position + 1),
                         reference_plain(text, position + 1),
                         "plain after stop");
              }
            }
          }
        }

        for (std::uint64_t seed = 0; seed < 96; ++seed) {
          const std::size_t length = static_cast<std::size_t>(seed % 197);
          const std::string text = mixed_text(seed * 13ULL + 3ULL, length);
          for (std::size_t pos : {std::size_t{0}, std::size_t{1},
                                  length / 3, length}) {
            expect_eq(scan_plain_run(text, pos),
                     reference_plain(text, pos), "plain random");
            expect_eq(skip_whitespace(text, pos),
                     reference_whitespace(text, pos), "whitespace random");
          }
          expect_eq(scan_plain_run(text, length + 5), length);
          expect_eq(skip_whitespace(text, length + 5), length);
        }

        for (std::uint64_t seed = 0; seed < 32; ++seed) {
          std::string whitespace_text(static_cast<std::size_t>(seed % 150),
                                      ' ');
          static constexpr std::array<char, 4> ws{' ', '\t', '\n', '\r'};
          for (std::size_t i = 0; i < whitespace_text.size(); ++i) {
            whitespace_text[i] = ws[(i + seed) % 4];
          }
          if (seed % 2 == 0 && !whitespace_text.empty()) {
            whitespace_text[seed % whitespace_text.size()] = 'x';
          }
          expect_eq(skip_whitespace(whitespace_text, 0),
                   reference_whitespace(whitespace_text, 0),
                   "whitespace run");
          expect_eq(scan_plain_run(whitespace_text, 0),
                   reference_plain(whitespace_text, 0),
                   "plain over whitespace");
        }
      }
    }};

// @test perf_simd.digits.differential
[[maybe_unused]] static const registrar test_perf_simd_digits_differential{
    "perf_simd.digits.differential", [] {
      generator rng(0x123456789ABCDEFULL);
      for (std::size_t length = 1; length <= 19; ++length) {
        const std::string nines(length, '9');
        const std::string zeros(length, '0');
        std::string leading = zeros;
        leading.push_back('7');
        const std::array<const std::string*, 3> inputs{&nines, &zeros,
                                                        &leading};
        for (const std::string* text : inputs) {
          std::uint64_t value = 0x5A5A5A5A5A5A5A5AULL;
          std::uint64_t expected = 0;
          const bool expected_ok =
              reference_u64(text->data(), text->size(), expected);
          const bool ok = parse_u64_digits(text->data(), text->size(), value);
          expect_eq(ok, expected_ok, "u64 edge ok");
          if (expected_ok) {
            expect_eq(value, expected, "u64 edge value");
          } else {
            expect_eq(value, std::uint64_t{0x5A5A5A5A5A5A5A5AULL},
                     "u64 failure preserves output");
          }
        }
      }
      for (std::uint64_t seed = 0; seed < 400; ++seed) {
        const std::size_t length = static_cast<std::size_t>(seed % 21);
        std::string text(length, '0');
        for (char& ch : text) {
          ch = static_cast<char>('0' + (rng.next() % 10U));
        }
        if (length > 0 && seed % 5 == 0) {
          const std::size_t pos = static_cast<std::size_t>(rng.next() % length);
          static constexpr std::array<char, 8> bad{
              'a', ' ', '+', '-', '.', '\0', ':', static_cast<char>(0x80)};
          text[pos] = bad[static_cast<std::size_t>(rng.next() % bad.size())];
        }
        std::uint64_t value = 0xDEADBEEFULL;
        std::uint64_t expected = 0;
        const bool expected_ok =
            reference_u64(text.data(), text.size(), expected);
        const bool ok = parse_u64_digits(text.data(), text.size(), value);
        expect_eq(ok, expected_ok, "u64 random ok");
        if (expected_ok) {
          expect_eq(value, expected, "u64 random value");
        } else {
          expect_eq(value, std::uint64_t{0xDEADBEEFULL},
                   "u64 random failure preserves output");
        }
      }

      struct case_i64 {
        std::string_view text;
        bool expected_ok;
        std::int64_t expected;
      };
      constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
      constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();
      const std::array<case_i64, 16> i64_cases{{
          {"0", true, 0},
          {"-0", true, 0},
          {"9223372036854775807", true, kMax},
          {"-9223372036854775808", true, kMin},
          {"9223372036854775808", false, 0},
          {"-9223372036854775809", false, 0},
          {"18446744073709551615", false, 0},
          {"-18446744073709551616", false, 0},
          {"", false, 0},
          {"-", false, 0},
          {"+1", false, 0},
          {"--1", false, 0},
          {" 1", false, 0},
          {"1 ", false, 0},
          {"0000000000000000001", true, 1},
          {"-0000000000000000001", true, -1},
      }};
      for (const case_i64& item : i64_cases) {
        const std::int64_t sentinel = -0x123456789ABCDEFLL;
        std::int64_t actual = sentinel;
        std::int64_t expected = 0;
        const bool expected_ok =
            reference_i64(item.text.data(), item.text.size(), expected);
        expect_eq(expected_ok, item.expected_ok, "i64 reference consistency");
        if (expected_ok) {
          expect_eq(expected, item.expected, "i64 reference value");
        }
        const bool ok =
            parse_i64_fast(item.text.data(), item.text.size(), actual);
        expect_eq(ok, item.expected_ok, "i64 case ok");
        if (expected_ok) {
          expect_eq(actual, item.expected, "i64 case value");
        } else {
          expect_eq(actual, sentinel, "i64 failure preserves output");
        }
      }
      for (std::uint64_t seed = 0; seed < 300; ++seed) {
        const bool negative = (rng.next() & 1U) != 0U;
        const std::uint64_t magnitude = rng.next() % 1000000000000000000ULL;
        const std::string digits = std::to_string(magnitude);
        const std::string text =
            negative ? "-" + digits : digits;
        std::int64_t actual = 0x7777;
        std::int64_t expected = 0;
        const bool expected_ok =
            reference_i64(text.data(), text.size(), expected);
        const bool ok = parse_i64_fast(text.data(), text.size(), actual);
        expect_eq(ok, expected_ok, "i64 random ok");
        if (expected_ok) {
          expect_eq(actual, expected, "i64 random value");
        }
      }
      for (std::size_t length = 1; length <= 20; ++length) {
        std::string text(length, '9');
        if (length == 20) {
          text = "-9223372036854775808";
        }
        std::int64_t actual = 0;
        std::int64_t expected = 0;
        const bool expected_ok =
            reference_i64(text.data(), text.size(), expected);
        expect_eq(parse_i64_fast(text.data(), text.size(), actual),
                 expected_ok, "i64 length ok");
        if (expected_ok) {
          expect_eq(actual, expected, "i64 length value");
        }
      }
    }};

// @test perf_simd.override.invalidation
[[maybe_unused]] static const registrar test_perf_simd_override_invalidation{
    "perf_simd.override.invalidation", [] {
      override_scope scope;
      clear_isa_override();
      const isa fallback = active_isa();
      check(is_isa_supported(fallback), "fallback supported");
      std::string block = special_block(0x55AAULL);
      isa previous = active_isa();
      for (isa candidate : kAllIsas) {
        const bool supported = is_isa_supported(candidate);
        expect_eq(set_isa_override(candidate), supported, "override result");
        if (supported) {
          expect_eq(active_isa(), candidate, "active after override");
          check_masks(classify_block(block.data()),
                      reference_masks(block.data(), 64),
                      "override classify");
          expect_eq(scan_plain_run(block, 0), reference_plain(block, 0),
                   "override plain");
          expect_eq(skip_whitespace(block, 0),
                   reference_whitespace(block, 0), "override whitespace");
          previous = candidate;
        } else {
          expect_eq(active_isa(), previous, "unsupported leaves active isa");
        }
      }
      check(set_isa_override(fallback), "restore fallback");
      expect_eq(active_isa(), fallback, "active restored");
      clear_isa_override();
      expect_eq(active_isa(), fallback, "clear restores default");
      expect_eq(set_isa_override(static_cast<isa>(200)), false,
               "invalid override rejected");
      expect_eq(active_isa(), fallback, "invalid override leaves state");
      for (int round = 0; round < 4; ++round) {
        for (isa candidate : kAllIsas) {
          if (!is_isa_supported(candidate)) {
            continue;
          }
          check(set_isa_override(candidate), "switch supported");
          expect_eq(active_isa(), candidate, "switch observed immediately");
          check(set_isa_override(fallback), "switch back");
          expect_eq(active_isa(), fallback, "switch back observed");
        }
        clear_isa_override();
        expect_eq(active_isa(), fallback, "clear observed immediately");
      }
    }};

// @test perf_simd.concurrent.override
[[maybe_unused]] static const registrar test_perf_simd_concurrent_override{
    "perf_simd.concurrent.override", [] {
      override_scope scope;
      std::vector<std::string> blocks;
      for (std::uint64_t seed = 0; seed < 16; ++seed) {
        blocks.push_back(seed % 2 == 0 ? random_block(seed * 97ULL + 1ULL)
                                       : special_block(seed * 89ULL + 3ULL));
      }
      std::vector<std::string> texts;
      for (std::uint64_t seed = 0; seed < 16; ++seed) {
        texts.push_back(mixed_text(seed * 71ULL + 9ULL,
                                   static_cast<std::size_t>(seed * 11 % 180)));
      }
      std::vector<block_masks> expected;
      for (const std::string& block : blocks) {
        expected.push_back(reference_masks(block.data(), 64));
      }
      std::vector<std::size_t> expected_plain;
      std::vector<std::size_t> expected_ws;
      for (const std::string& text : texts) {
        expected_plain.push_back(reference_plain(text, 0));
        expected_ws.push_back(reference_whitespace(text, 0));
      }

      std::atomic<int> failures{0};
      std::vector<std::thread> readers;
      for (int id = 0; id < 4; ++id) {
        readers.emplace_back([&, id] {
          generator rng(static_cast<unsigned long long>(id) * 1234567ULL + 3ULL);
          for (int iteration = 0; iteration < 8000; ++iteration) {
            const std::size_t block_index =
                static_cast<std::size_t>(rng.next() % blocks.size());
            const block_masks actual =
                classify_block(blocks[block_index].data());
            if (actual.whitespace != expected[block_index].whitespace ||
                actual.structural != expected[block_index].structural ||
                actual.quote != expected[block_index].quote ||
                actual.backslash != expected[block_index].backslash ||
                actual.control != expected[block_index].control ||
                actual.non_ascii != expected[block_index].non_ascii ||
                actual.digits != expected[block_index].digits) {
              failures.fetch_add(1, std::memory_order_relaxed);
              break;
            }
            const std::size_t text_index =
                static_cast<std::size_t>(rng.next() % texts.size());
            if (scan_plain_run(texts[text_index], 0) !=
                    expected_plain[text_index] ||
                skip_whitespace(texts[text_index], 0) !=
                    expected_ws[text_index]) {
              failures.fetch_add(1, std::memory_order_relaxed);
              break;
            }
            const isa observed = active_isa();
            if (!is_isa_supported(observed)) {
              failures.fetch_add(1, std::memory_order_relaxed);
              break;
            }
          }
        });
      }

      std::vector<isa> supported;
      for (isa candidate : kAllIsas) {
        if (is_isa_supported(candidate)) {
          supported.push_back(candidate);
        }
      }
      for (int round = 0; round < 300; ++round) {
        for (isa candidate : supported) {
          if (!set_isa_override(candidate)) {
            failures.fetch_add(1, std::memory_order_relaxed);
          }
          std::this_thread::yield();
        }
        clear_isa_override();
        std::this_thread::yield();
      }
      for (std::thread& reader : readers) {
        reader.join();
      }
      expect_eq(failures.load(std::memory_order_relaxed), 0,
               "concurrent readers saw consistent results");
      clear_isa_override();
    }};
