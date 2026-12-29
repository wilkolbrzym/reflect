#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <sstream>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#endif

import reflect.simd;
import reflect.test.harness;

using reflect::simd::best_isa;
using reflect::simd::block_masks;
using reflect::simd::classify_block;
using reflect::simd::classify_block_reference;
using reflect::simd::classify_tail;
using reflect::simd::clear_isa_override;
using reflect::simd::isa;
using reflect::simd::isa_name;
using reflect::simd::is_isa_supported;
using reflect::simd::parse_i64_fast;
using reflect::simd::parse_isa_name;
using reflect::simd::parse_u64_digits;
using reflect::simd::escape_block_mask;
using reflect::simd::scan_escape_run;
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

std::uint64_t prefix_bits(std::size_t count) noexcept {
  if (count >= 64) {
    return ~std::uint64_t{0};
  }
  if (count == 0) {
    return 0;
  }
  return (std::uint64_t{1} << count) - 1;
}

// Independent byte-at-a-time reference. Every bit in the result corresponds
// to a byte in the first min(size, 64) bytes of data.
block_masks reference_prefix(const char* data, std::size_t size) noexcept {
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

void check_masks(const block_masks& actual, const block_masks& expected,
                 const char* context,
                 std::source_location location =
                     std::source_location::current()) {
  const auto check_one = [&](std::uint64_t got, std::uint64_t want,
                             const char* field) {
    if (got != want) {
      std::ostringstream out;
      out << context << ": " << field << " actual=0x" << std::hex << got
          << " expected=0x" << want;
      fail(out.str(), location);
    }
  };
  check_one(actual.whitespace, expected.whitespace, "whitespace");
  check_one(actual.structural, expected.structural, "structural");
  check_one(actual.quote, expected.quote, "quote");
  check_one(actual.backslash, expected.backslash, "backslash");
  check_one(actual.control, expected.control, "control");
  check_one(actual.non_ascii, expected.non_ascii, "non_ascii");
  check_one(actual.digits, expected.digits, "digits");
}

block_masks direct_classify(isa selected, const char* data) noexcept {
  switch (selected) {
    case isa::swar:
      return reflect::simd::detail::classify_block_swar(data);
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
    case isa::sse2:
      return reflect::simd::detail::classify_block_sse2(data);
    case isa::sse42:
      return reflect::simd::detail::classify_block_sse42(data);
    case isa::avx2:
      return reflect::simd::detail::classify_block_avx2(data);
    case isa::avx512:
      return reflect::simd::detail::classify_block_avx512(data);
#elif defined(__aarch64__) || defined(_M_ARM64)
    case isa::neon:
      return reflect::simd::detail::classify_block_neon(data);
#endif
    default:
      return classify_block_reference(data);
  }
}

std::string bytes_string() {
  std::string result(256, '\0');
  for (std::size_t i = 0; i < 256; ++i) {
    result[i] = static_cast<char>(static_cast<unsigned char>(i));
  }
  return result;
}

std::string repeated_block(char value) {
  return std::string(64, value);
}

std::string random_block(std::uint64_t seed) {
  std::string result(64, '\0');
  std::uint64_t state = seed;
  for (std::size_t i = 0; i < 64; ++i) {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    result[i] =
        static_cast<char>(static_cast<unsigned char>((state >> 32) & 0xFFU));
  }
  return result;
}

std::string special_mix_block() {
  std::string block;
  block.reserve(64);
  block += " \t\n\r,:[]{}";
  block.push_back('"');
  block.push_back('\\');
  block += "0123456789";
  block.push_back('\0');
  block.push_back('\x1f');
  block.push_back('\x7f');
  block.push_back('\x80');
  block.push_back('\xff');
  while (block.size() < 64) {
    block.push_back('a');
  }
  block.resize(64);
  return block;
}

std::uint64_t reference_escape_mask(const char* data,
                                    bool escape_non_ascii) noexcept {
  std::uint64_t mask = 0;
  for (std::size_t i = 0; i < 64; ++i) {
    const unsigned char byte = static_cast<unsigned char>(data[i]);
    if (byte < 0x20U || byte == '"' || byte == '\\' ||
        (escape_non_ascii && byte >= 0x80U)) {
      mask |= std::uint64_t{1} << i;
    }
  }
  return mask;
}

std::size_t reference_scan_escape(std::string_view text, std::size_t pos,
                                  bool escape_non_ascii) noexcept {
  if (pos >= text.size()) {
    return text.size();
  }
  for (std::size_t i = pos; i < text.size(); ++i) {
    const unsigned char byte = static_cast<unsigned char>(text[i]);
    if (byte < 0x20U || byte == '"' || byte == '\\' ||
        (escape_non_ascii && byte >= 0x80U)) {
      return i;
    }
  }
  return text.size();
}

struct override_scope {
  override_scope() { clear_isa_override(); }
  ~override_scope() { clear_isa_override(); }
  override_scope(const override_scope&) = delete;
  override_scope& operator=(const override_scope&) = delete;
};

class guarded_buffer {
 public:
  explicit guarded_buffer(std::string_view payload, std::size_t pre = 32,
                          std::size_t post = 32)
      : storage_(pre + payload.size() + post, static_cast<char>(0xA5)),
        pre_(pre),
        size_(payload.size()) {
    if (!payload.empty()) {
      std::memcpy(storage_.data() + pre_, payload.data(), payload.size());
    }
  }

  const char* data() const noexcept { return storage_.data() + pre_; }
  std::size_t size() const noexcept { return size_; }

  bool guards_intact() const noexcept {
    for (std::size_t i = 0; i < pre_; ++i) {
      if (static_cast<unsigned char>(storage_[i]) != 0xA5U) {
        return false;
      }
    }
    for (std::size_t i = pre_ + size_; i < storage_.size(); ++i) {
      if (static_cast<unsigned char>(storage_[i]) != 0xA5U) {
        return false;
      }
    }
    return true;
  }

 private:
  std::vector<char> storage_;
  std::size_t pre_;
  std::size_t size_;
};

#if defined(__unix__) || defined(__APPLE__)
// Places the payload at the very end of a readable page followed by a
// PROT_NONE page so any read past the payload faults.
class page_guard_buffer {
 public:
  explicit page_guard_buffer(std::string_view payload) {
    const long raw_page = ::sysconf(_SC_PAGESIZE);
    if (raw_page <= 0) {
      return;
    }
    page_size_ = static_cast<std::size_t>(raw_page);
    if (payload.size() > page_size_) {
      return;
    }
    void* mapping = ::mmap(nullptr, page_size_ * 2, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping == MAP_FAILED) {
      return;
    }
    mapping_ = mapping;
    char* base = static_cast<char*>(mapping_);
    if (::mprotect(base + page_size_, page_size_, PROT_NONE) != 0) {
      close_mapping();
      return;
    }
    data_ = base + page_size_ - payload.size();
    if (!payload.empty()) {
      std::memcpy(data_, payload.data(), payload.size());
    }
  }

  ~page_guard_buffer() { close_mapping(); }
  page_guard_buffer(const page_guard_buffer&) = delete;
  page_guard_buffer& operator=(const page_guard_buffer&) = delete;

  bool valid() const noexcept { return mapping_ != nullptr; }
  const char* data() const noexcept { return data_; }

 private:
  void close_mapping() noexcept {
    if (mapping_ != nullptr) {
      ::munmap(mapping_, page_size_ * 2);
      mapping_ = nullptr;
    }
  }

  void* mapping_ = nullptr;
  std::size_t page_size_ = 0;
  char* data_ = nullptr;
};
#endif

struct isa_alias {
  std::string_view alias;
  isa expected;
};

void check_parse_u64_case(std::string_view text, bool expected_ok,
                          std::uint64_t expected_value,
                          std::source_location location =
                              std::source_location::current()) {
  std::uint64_t value = 0x5A5A5A5A5A5A5A5AULL;
  const bool ok = parse_u64_digits(text.data(), text.size(), value);
  check_eq(ok, expected_ok, location);
  if (expected_ok) {
    check_eq(value, expected_value, location);
  } else {
    check_eq(value, 0x5A5A5A5A5A5A5A5AULL, location);
  }
}

void check_parse_i64_case(std::string_view text, bool expected_ok,
                          std::int64_t expected_value,
                          std::source_location location =
                              std::source_location::current()) {
  std::int64_t value = -0x123456789ABCDEFLL;
  const bool ok = parse_i64_fast(text.data(), text.size(), value);
  check_eq(ok, expected_ok, location);
  if (expected_ok) {
    check_eq(value, expected_value, location);
  } else {
    check_eq(value, -0x123456789ABCDEFLL, location);
  }
}

}  // namespace

// @test simd.isa.names
[[maybe_unused]] static const registrar test_simd_isa_names{
    "simd.isa.names", [] {
      check_eq(isa_name(isa::swar), std::string_view{"swar"});
      check_eq(isa_name(isa::sse2), std::string_view{"sse2"});
      check_eq(isa_name(isa::sse42), std::string_view{"sse42"});
      check_eq(isa_name(isa::avx2), std::string_view{"avx2"});
      check_eq(isa_name(isa::avx512), std::string_view{"avx512"});
      check_eq(isa_name(isa::neon), std::string_view{"neon"});
      check_eq(isa_name(static_cast<isa>(200)), std::string_view{"unknown"});

      constexpr std::array<isa_alias, 8> aliases{{
          {"swar", isa::swar},
          {"sse2", isa::sse2},
          {"sse42", isa::sse42},
          {"sse4.2", isa::sse42},
          {"avx2", isa::avx2},
          {"avx512", isa::avx512},
          {"avx512bw", isa::avx512},
          {"neon", isa::neon},
      }};
      for (const isa_alias& alias : aliases) {
        isa parsed = isa::sse2;
        check(parse_isa_name(alias.alias, parsed), "known alias parses");
        check_eq(parsed, alias.expected);
        isa roundtrip = isa::swar;
        check(parse_isa_name(isa_name(parsed), roundtrip),
              "canonical name roundtrips");
        check_eq(roundtrip, alias.expected);
      }

      constexpr std::array<std::string_view, 13> invalid{
          "",       "SWAR",  "sse",    "sse4",  "sse41", "avx", "avx512vbmi",
          "neon ",  " neon", "x86",    "0",     "ssse3", "sse4.2."};
      for (std::string_view text : invalid) {
        isa parsed = isa::avx2;
        check(!parse_isa_name(text, parsed), "unknown name rejected");
        check_eq(parsed, isa::avx2);
      }
    }};

// @test simd.dispatch.supported
[[maybe_unused]] static const registrar test_simd_dispatch_supported{
    "simd.dispatch.supported", [] {
      override_scope scope;
      const isa best = best_isa();
      check(is_isa_supported(best), "best_isa is supported");
      check(is_isa_supported(isa::swar), "swar always supported");
      check(is_isa_supported(reflect::simd::active_isa()),
            "active isa supported");
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
      check(reflect::simd::is_x86, "compiled as x86");
      check(!is_isa_supported(isa::neon), "neon unavailable on x86");
      check(best != isa::neon, "x86 best is not neon");
#if defined(__x86_64__) || defined(_M_X64)
      check(is_isa_supported(isa::sse2), "sse2 baseline on x86-64");
#endif
      if (is_isa_supported(isa::sse2)) {
        check(static_cast<int>(best) >= static_cast<int>(isa::sse2),
              "x86 best is at least sse2 when sse2 is supported");
      } else {
        check(best == isa::swar,
              "sse2-unavailable x86 falls back to swar");
      }
      if (is_isa_supported(isa::sse42)) {
        check(is_isa_supported(isa::sse2), "sse42 requires sse2");
      }
      if (is_isa_supported(isa::avx2)) {
        check(is_isa_supported(isa::sse2), "avx2 requires sse2");
      }
      if (is_isa_supported(isa::avx512)) {
        check(is_isa_supported(isa::sse2), "avx512 requires sse2");
      }
      if (best == isa::avx512) {
        check(is_isa_supported(isa::avx512), "avx512 best supported");
      }
#elif defined(__aarch64__) || defined(_M_ARM64)
      check(reflect::simd::is_arm64, "compiled as arm64");
      check(is_isa_supported(isa::neon), "neon baseline on arm64");
      check(!is_isa_supported(isa::sse2), "sse2 unavailable on arm64");
      check(!is_isa_supported(isa::avx2), "avx2 unavailable on arm64");
      check_eq(best, isa::neon);
#else
      check_eq(best, isa::swar);
#endif
    }};

// @test simd.dispatch.sse2_fallback
[[maybe_unused]] static const registrar test_simd_dispatch_sse2_fallback{
    "simd.dispatch.sse2_fallback", [] {
      override_scope scope;
      clear_isa_override();
      const bool sse2_supported = is_isa_supported(isa::sse2);
      if (!sse2_supported) {
        check(!is_isa_supported(isa::sse42), "sse42 requires sse2");
        check(!is_isa_supported(isa::avx2), "avx2 requires sse2");
        check(!is_isa_supported(isa::avx512), "avx512 requires sse2");
      }

      const std::string block = special_mix_block();
      const std::string plain = [] {
        std::string text(128, 'a');
        text[127] = '"';
        return text;
      }();
      const std::string whitespace = " \t\n\r " + std::string(120, ' ') + "x";
      const std::size_t plain_end = 127;
      const std::size_t ws_end = whitespace.find('x');

      if (sse2_supported) {
        check(set_isa_override(isa::sse2), "set supported sse2 override");
        check_eq(reflect::simd::active_isa(), isa::sse2);
        check_masks(classify_block(block.data()),
                    reference_prefix(block.data(), 64),
                    "sse2 dispatch classification");
        check_eq(scan_plain_run(plain, 0), plain_end);
        check_eq(skip_whitespace(whitespace, 0), ws_end);
      } else {
#if defined(__x86_64__) || defined(_M_X64)
        fail("sse2 capability probe failed on x86-64");
#elif defined(__i386__) || defined(_M_IX86)
        // SSE2 is optional on 32-bit x86. Without the capability, dispatch
        // must stay on SWAR and reject an SSE2 override.
        check(best_isa() == isa::swar, "missing sse2 selects swar");
        check(reflect::simd::active_isa() == isa::swar,
              "missing sse2 active isa is swar");
        check(!set_isa_override(isa::sse2), "sse2 override rejected");
        check(reflect::simd::active_isa() == isa::swar,
              "rejected override leaves swar active");
        check_masks(classify_block(block.data()),
                    reference_prefix(block.data(), 64),
                    "swar fallback classification");
        check_eq(scan_plain_run(plain, 0), plain_end);
        check_eq(skip_whitespace(whitespace, 0), ws_end);
#endif
      }
    }};

// @test simd.isa.override
[[maybe_unused]] static const registrar test_simd_isa_override{
    "simd.isa.override", [] {
      override_scope scope;
      clear_isa_override();
      const isa saved = reflect::simd::active_isa();
      check(is_isa_supported(saved), "saved active isa supported");

      isa previous = saved;
      const std::string block = special_mix_block();
      for (isa candidate : kAllIsas) {
        const bool supported = is_isa_supported(candidate);
        const bool applied = set_isa_override(candidate);
        check_eq(applied, supported);
        const isa now = reflect::simd::active_isa();
        if (supported) {
          check_eq(now, candidate);
          check_masks(classify_block(block.data()),
                      reference_prefix(block.data(), 64),
                      "override dispatch classification");
        } else {
          check_eq(now, previous);
        }
        previous = now;
      }

      check(set_isa_override(saved), "restore saved isa");
      check_eq(reflect::simd::active_isa(), saved);
      clear_isa_override();
      check_eq(reflect::simd::active_isa(), saved);

      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "switch to supported isa");
        check_eq(reflect::simd::active_isa(), candidate);
        check(set_isa_override(saved), "switch back to saved isa");
        check_eq(reflect::simd::active_isa(), saved);
      }
      clear_isa_override();
      check_eq(reflect::simd::active_isa(), saved);
    }};

// @test simd.swar.reference
[[maybe_unused]] static const registrar test_simd_swar_reference{
    "simd.swar.reference", [] {
      override_scope scope;
      check(set_isa_override(isa::swar), "set swar");

      const std::string all = bytes_string();
      const std::string mix = special_mix_block();
      std::vector<std::string> blocks;
      for (std::size_t i = 0; i < 4; ++i) {
        blocks.push_back(all.substr(i * 64, 64));
      }
      blocks.push_back(mix);
      blocks.push_back(random_block(1));
      blocks.push_back(random_block(0xDEADBEEF12345678ULL));
      for (unsigned int byte = 0; byte < 256; ++byte) {
        blocks.push_back(repeated_block(
            static_cast<char>(static_cast<unsigned char>(byte))));
      }

      std::size_t index = 0;
      for (const std::string& block : blocks) {
        const block_masks expected = reference_prefix(block.data(), 64);
        check_masks(classify_block_reference(block.data()), expected,
                    "scalar reference");
        check_masks(reflect::simd::detail::classify_block_swar(block.data()),
                    expected, "swar partition");
        check_masks(classify_block(block.data()), expected,
                    "swar dispatch");
        ++index;
      }
      check_eq(index, blocks.size());
    }};

// @test simd.classify.all_bytes
[[maybe_unused]] static const registrar test_simd_classify_all_bytes{
    "simd.classify.all_bytes", [] {
      override_scope scope;
      const std::string all = bytes_string();
      std::vector<std::string> blocks;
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
      for (std::uint64_t seed = 0; seed < 8; ++seed) {
        blocks.push_back(random_block(seed * 977ULL + 13ULL));
      }
      blocks.push_back(special_mix_block());

      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (const std::string& block : blocks) {
          const block_masks expected = reference_prefix(block.data(), 64);
          check_masks(classify_block(block.data()), expected,
                      "dispatched classification");
          check_masks(direct_classify(candidate, block.data()), expected,
                      "direct partition classification");
        }
      }
    }};

// @test simd.classify.blocks
[[maybe_unused]] static const registrar test_simd_classify_blocks{
    "simd.classify.blocks", [] {
      override_scope scope;
      std::vector<std::string> blocks;
      blocks.push_back(repeated_block(' '));
      blocks.push_back(repeated_block('\t'));
      blocks.push_back(repeated_block('\n'));
      blocks.push_back(repeated_block('\r'));
      blocks.push_back(repeated_block(','));
      blocks.push_back(repeated_block(':'));
      blocks.push_back(repeated_block('['));
      blocks.push_back(repeated_block(']'));
      blocks.push_back(repeated_block('{'));
      blocks.push_back(repeated_block('}'));
      blocks.push_back(repeated_block('"'));
      blocks.push_back(repeated_block('\\'));
      blocks.push_back(repeated_block('0'));
      blocks.push_back(repeated_block('9'));
      blocks.push_back(repeated_block('a'));
      blocks.push_back(repeated_block('\0'));
      blocks.push_back(repeated_block('\x1f'));
      blocks.push_back(repeated_block('\x20'));
      blocks.push_back(repeated_block('\x7f'));
      blocks.push_back(repeated_block('\x80'));
      blocks.push_back(repeated_block('\xff'));
      blocks.push_back(special_mix_block());
      blocks.push_back("0123456789012345678901234567890123456789"
                       "01234567890123456789ab!!");
      {
        std::string spaces(65, ' ');
        spaces += "\"\\, :[]{}\x01\x7f\x80";
        blocks.push_back(spaces.substr(0, 64));
      }

      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (const std::string& block : blocks) {
          check_eq(block.size(), std::size_t{64});
          const block_masks expected = reference_prefix(block.data(), 64);
          check_masks(classify_block(block.data()), expected,
                      "block classification");
          check_masks(direct_classify(candidate, block.data()), expected,
                      "block direct classification");
        }
      }
    }};

// @test simd.classify.positions
[[maybe_unused]] static const registrar test_simd_classify_positions{
    "simd.classify.positions", [] {
      override_scope scope;
      struct marker {
        char byte;
        std::uint64_t block_masks::*field;
      };
      constexpr std::array<marker, 7> markers{{
          {' ', &block_masks::whitespace},
          {',', &block_masks::structural},
          {'"', &block_masks::quote},
          {'\\', &block_masks::backslash},
          {'\0', &block_masks::control},
          {'\xff', &block_masks::non_ascii},
          {'7', &block_masks::digits},
      }};

      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (const marker& item : markers) {
          for (std::size_t position = 0; position < 64; ++position) {
            std::string block(64, 'a');
            block[position] = item.byte;
            const block_masks expected = reference_prefix(block.data(), 64);
            const std::uint64_t bit = std::uint64_t{1} << position;
            check_eq(expected.*(item.field), bit);
            check_masks(classify_block(block.data()), expected,
                        "single marker classification");
            check_masks(direct_classify(candidate, block.data()), expected,
                        "single marker direct classification");
          }
        }
      }
    }};

// @test simd.tail.sizes
[[maybe_unused]] static const registrar test_simd_tail_sizes{
    "simd.tail.sizes", [] {
      override_scope scope;
      std::string payload;
      for (std::size_t i = 0; i < 64; ++i) {
        static constexpr std::string_view cycle =
            "a \t\n\r,:[]{}0123\"\\\x01\x7f\x80\xff";
        payload.push_back(cycle[i % cycle.size()]);
      }

      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (std::size_t size = 0; size <= 64; ++size) {
          const std::string prefix = payload.substr(0, size);
          guarded_buffer buffer(prefix);
          const block_masks actual = classify_tail(buffer.data(), size);
          const block_masks expected =
              reference_prefix(payload.data(), size);
          check_masks(actual, expected, "tail classification");
          check(buffer.guards_intact(), "tail guard bytes intact");
          const std::uint64_t keep = prefix_bits(size);
          check_eq(actual.whitespace & ~keep, std::uint64_t{0});
          check_eq(actual.structural & ~keep, std::uint64_t{0});
          check_eq(actual.quote & ~keep, std::uint64_t{0});
          check_eq(actual.backslash & ~keep, std::uint64_t{0});
          check_eq(actual.control & ~keep, std::uint64_t{0});
          check_eq(actual.non_ascii & ~keep, std::uint64_t{0});
          check_eq(actual.digits & ~keep, std::uint64_t{0});
        }
      }
    }};

// @test simd.classify_tail.masking
[[maybe_unused]] static const registrar test_simd_classify_tail_masking{
    "simd.classify_tail.masking", [] {
      override_scope scope;
      const block_masks empty = classify_tail(nullptr, 0);
      const block_masks zero{};
      check_masks(empty, zero, "tail empty");

      const std::string full = special_mix_block();
      const std::string all = bytes_string();
      const std::string block = all.substr(64, 64);
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (std::size_t size = 0; size < 64; ++size) {
          const block_masks masks = classify_tail(full.data(), size);
          const std::uint64_t keep = prefix_bits(size);
          const std::uint64_t beyond = ~keep;
          check_eq(masks.whitespace & beyond, std::uint64_t{0});
          check_eq(masks.structural & beyond, std::uint64_t{0});
          check_eq(masks.quote & beyond, std::uint64_t{0});
          check_eq(masks.backslash & beyond, std::uint64_t{0});
          check_eq(masks.control & beyond, std::uint64_t{0});
          check_eq(masks.non_ascii & beyond, std::uint64_t{0});
          check_eq(masks.digits & beyond, std::uint64_t{0});
          check_masks(masks, reference_prefix(full.data(), size),
                      "tail bit masking");
        }
        check_masks(classify_tail(block.data(), 64),
                    reference_prefix(block.data(), 64), "tail exact 64");
        check_masks(classify_tail(block.data(), 64),
                    classify_block(block.data()), "tail equals block");
        check_masks(classify_tail(block.data(), 65),
                    classify_block(block.data()), "tail beyond 64");
      }
    }};

// @test simd.endian.byte_lane_order
[[maybe_unused]] static const registrar test_simd_endian_byte_lane_order{
    "simd.endian.byte_lane_order", [] {
      constexpr std::array<char, 8> bytes{
          static_cast<char>(0x01), static_cast<char>(0x02),
          static_cast<char>(0x03), static_cast<char>(0x04),
          static_cast<char>(0x05), static_cast<char>(0x06),
          static_cast<char>(0x07), static_cast<char>(0x08)};
      check_eq(reflect::simd::detail::load_u64_le(bytes.data()),
               std::uint64_t{0x0807060504030201ULL});
      constexpr std::array<char, 2> pair{static_cast<char>(0x34),
                                         static_cast<char>(0x12)};
      check_eq(reflect::simd::detail::load_u16_le(pair.data()),
               std::uint16_t{0x1234U});

      override_scope scope;
      check(set_isa_override(isa::swar), "set swar");
      std::string block(64, 'a');
      block[0] = '"';
      block[63] = '\\';
      check_masks(classify_block(block.data()),
                  reference_prefix(block.data(), 64),
                  "swar endian classification");
      std::string text(128, 'a');
      text[63] = static_cast<char>(0x80);
      check_eq(scan_plain_run(text, 0), std::size_t{63});
      std::string whitespace(128, ' ');
      whitespace[0] = 'x';
      whitespace[64] = 'x';
      check_eq(skip_whitespace(whitespace, 0), std::size_t{0});
      check_eq(skip_whitespace(whitespace, 1), std::size_t{64});
    }};

std::size_t cut_boundary(std::size_t length) { return length >= 64 ? 64 : 0; }

// @test simd.scan_plain.runs
[[maybe_unused]] static const registrar test_simd_scan_plain_runs{
    "simd.scan_plain.runs", [] {
      override_scope scope;
      const std::string empty;
      check_eq(scan_plain_run(empty, 0), std::size_t{0});
      check_eq(scan_plain_run(empty, 5), std::size_t{0});

      const std::string plain = "hello plain text";
      check_eq(scan_plain_run(plain, 0), plain.size());
      check_eq(scan_plain_run(plain, 3), plain.size());
      check_eq(scan_plain_run(plain, plain.size()), plain.size());
      check_eq(scan_plain_run(plain, plain.size() + 10), plain.size());

      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");

        static constexpr std::array<char, 6> specials{
            '"', '\\', '\0', '\x1f', static_cast<char>(0x80),
            static_cast<char>(0xff)};
        for (char special : specials) {
          for (std::size_t index = 0; index < 24; ++index) {
            std::string text = "abcdefghijklmnopqrstuvwx";
            text[index] = special;
            check_eq(scan_plain_run(text, 0), index);
            if (index > 0) {
              check_eq(scan_plain_run(text, 1), index);
            }
            check_eq(scan_plain_run(text, index + 1), text.size());
          }
        }

        for (std::size_t length : {63U, 64U, 65U, 127U, 128U, 129U, 200U}) {
          const std::string plain_long(length, 'a');
          check_eq(scan_plain_run(plain_long, 0), length);
          if (length > 5) {
            check_eq(scan_plain_run(plain_long, 5), length);
            check_eq(scan_plain_run(plain_long, length), length);
            check_eq(scan_plain_run(plain_long, length + 3), length);
          }
          for (std::size_t cut : {std::size_t{0}, std::size_t{1}, length - 1,
                                  length / 2}) {
            std::string text(plain_long);
            text[cut] = '"';
            check_eq(scan_plain_run(text, 0), cut);
            if (cut > 0) {
              check_eq(scan_plain_run(text, 1), cut);
              check_eq(scan_plain_run(text, cut), cut);
              check_eq(scan_plain_run(text, cut + 1), length);
            }
          }
          std::string mixed = plain_long;
          mixed[cut_boundary(length)] = '\\';
          check_eq(scan_plain_run(mixed, 0), cut_boundary(length));
        }
      }
    }};

// @test simd.scan_plain.bytes
[[maybe_unused]] static const registrar test_simd_scan_plain_bytes{
    "simd.scan_plain.bytes", [] {
      override_scope scope;
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (unsigned int byte = 0; byte < 256; ++byte) {
          const char ch = static_cast<char>(static_cast<unsigned char>(byte));
          const std::string text(1, ch);
          const bool special = byte < 0x20U || byte >= 0x80U || byte == '"' ||
                               byte == '\\';
          check_eq(scan_plain_run(text, 0), special ? std::size_t{0}
                                                    : std::size_t{1});
        }
        std::string boundary(150, 'a');
        boundary[63] = static_cast<char>(0x7f);
        check_eq(scan_plain_run(boundary, 0), std::size_t{150});
        boundary[64] = static_cast<char>(0x20);
        check_eq(scan_plain_run(boundary, 0), std::size_t{150});
      }
    }};

// @test simd.whitespace.runs
[[maybe_unused]] static const registrar test_simd_whitespace_runs{
    "simd.whitespace.runs", [] {
      override_scope scope;
      const std::string empty;
      check_eq(skip_whitespace(empty, 0), std::size_t{0});
      check_eq(skip_whitespace(empty, 7), std::size_t{0});

      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (std::size_t length : {0U, 1U, 4U, 63U, 64U, 65U, 127U, 128U,
                                   129U, 200U}) {
          std::string whitespace(length, '\0');
          for (std::size_t i = 0; i < length; ++i) {
            static constexpr std::array<char, 4> values{' ', '\t', '\n',
                                                        '\r'};
            whitespace[i] = values[i % values.size()];
          }
          check_eq(skip_whitespace(whitespace, 0), length);
          if (length > 2) {
            check_eq(skip_whitespace(whitespace, 1), length);
            check_eq(skip_whitespace(whitespace, length), length);
            check_eq(skip_whitespace(whitespace, length + 4), length);
          }
          std::string stopped = whitespace;
          stopped.push_back('x');
          check_eq(skip_whitespace(stopped, 0), length);
          check_eq(skip_whitespace(stopped, length), length);
          if (length > 0) {
            stopped[length - 1] = 'x';
            check_eq(skip_whitespace(stopped, 0), length - 1);
            if (length > 1) {
              check_eq(skip_whitespace(stopped, 1), length - 1);
            }
          }
        }
        std::string mixed = " \t\n\r   \t\n\r    ";
        const std::size_t prefix_length = mixed.size();
        mixed += "xyz";
        check_eq(prefix_length, std::size_t{14});
        check_eq(skip_whitespace(mixed, 0), prefix_length);
        check_eq(skip_whitespace(mixed, 1), prefix_length);
        check_eq(skip_whitespace(mixed, prefix_length), prefix_length);
        check_eq(skip_whitespace(mixed, prefix_length + 1),
                 prefix_length + 1);
        const std::string leading = "x    ";
        check_eq(skip_whitespace(leading, 0), std::size_t{0});
      }
    }};

// @test simd.whitespace.bytes
[[maybe_unused]] static const registrar test_simd_whitespace_bytes{
    "simd.whitespace.bytes", [] {
      override_scope scope;
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (unsigned int byte = 0; byte < 256; ++byte) {
          const char ch = static_cast<char>(static_cast<unsigned char>(byte));
          const std::string text(1, ch);
          const bool is_space =
              byte == static_cast<unsigned int>(' ') ||
              byte == static_cast<unsigned int>('\t') ||
              byte == static_cast<unsigned int>('\n') ||
              byte == static_cast<unsigned int>('\r');
          check_eq(skip_whitespace(text, 0), is_space ? std::size_t{1}
                                                      : std::size_t{0});
        }
        const std::string form_feed_and_vtab("\f\v", 2);
        check_eq(skip_whitespace(form_feed_and_vtab, 0), std::size_t{0});
      }
    }};

// @test simd.parse_u64.edges
[[maybe_unused]] static const registrar test_simd_parse_u64_edges{
    "simd.parse_u64.edges", [] {
      struct valid_case {
        std::string_view text;
        std::uint64_t expected;
      };
      constexpr std::array<valid_case, 19> valid{{
          {"0", 0ULL},
          {"9", 9ULL},
          {"00", 0ULL},
          {"0000000000000000000", 0ULL},
          {"1", 1ULL},
          {"12", 12ULL},
          {"1234567", 1234567ULL},
          {"12345678", 12345678ULL},
          {"123456789", 123456789ULL},
          {"1234567890123456", 1234567890123456ULL},
          {"99999999999999999", 99999999999999999ULL},
          {"999999999999999999", 999999999999999999ULL},
          {"9999999999999999999", 9999999999999999999ULL},
          {"0000000000000000001", 1ULL},
          {"0000000000000000009", 9ULL},
          {"1000000000000000000", 1000000000000000000ULL},
          {"1234567890123456789", 1234567890123456789ULL},
          {"9000000000000000000", 9000000000000000000ULL},
          {"1234567800000000000", 1234567800000000000ULL},
      }};
      for (const valid_case& item : valid) {
        check_parse_u64_case(item.text, true, item.expected);
      }

      std::uint64_t value = 123;
      check(!parse_u64_digits(nullptr, 0, value), "null with size zero");
      check_eq(value, std::uint64_t{123});

      for (std::size_t length = 1; length <= 19; ++length) {
        std::string digits(length, '9');
        std::uint64_t expected = 0;
        for (std::size_t i = 0; i < length; ++i) {
          expected = expected * 10U + 9U;
        }
        check_parse_u64_case(digits, true, expected);
        std::string leading_zeros(length, '0');
        leading_zeros.push_back('7');
        if (length == 18) {
          check_parse_u64_case(leading_zeros, true, 7);
        }
      }
    }};

// @test simd.parse_u64.invalid
[[maybe_unused]] static const registrar test_simd_parse_u64_invalid{
    "simd.parse_u64.invalid", [] {
      check_parse_u64_case("", false, 0);
      check_parse_u64_case("00000000000000000000", false, 0);
      check_parse_u64_case("99999999999999999999", false, 0);
      check_parse_u64_case("10000000000000000000", false, 0);
      check_parse_u64_case("18446744073709551615", false, 0);
      check_parse_u64_case("18446744073709551614", false, 0);
      check_parse_u64_case("+1", false, 0);
      check_parse_u64_case("-1", false, 0);
      check_parse_u64_case(" 1", false, 0);
      check_parse_u64_case("1 ", false, 0);
      check_parse_u64_case("1.0", false, 0);
      check_parse_u64_case("0x10", false, 0);
      check_parse_u64_case("12a4", false, 0);
      check_parse_u64_case("abc", false, 0);
      check_parse_u64_case(std::string_view{"1\0", 2}, false, 0);

      constexpr std::array<char, 11> bad_chars{
          '/', ':', 'a', 'Z', ' ', '+',
          '-', '.', '\0', static_cast<char>(0x80), static_cast<char>(0xff)};
      for (std::size_t length : {1U, 2U, 7U, 8U, 9U, 15U, 16U, 17U, 18U,
                                 19U}) {
        const std::string base(length, '1');
        for (std::size_t position = 0; position < length; ++position) {
          for (char bad : bad_chars) {
            std::string text(base);
            text[position] = bad;
            check_parse_u64_case(text, false, 0);
          }
        }
      }
    }};

// @test simd.parse_i64.edges
[[maybe_unused]] static const registrar test_simd_parse_i64_edges{
    "simd.parse_i64.edges", [] {
      struct valid_case {
        std::string_view text;
        std::int64_t expected;
      };
      constexpr std::array<valid_case, 14> valid{{
          {"0", 0},
          {"-0", 0},
          {"1", 1},
          {"-1", -1},
          {"9", 9},
          {"-9", -9},
          {"123456789012345678", 123456789012345678LL},
          {"-123456789012345678", -123456789012345678LL},
          {"9223372036854775807",
           std::numeric_limits<std::int64_t>::max()},
          {"-9223372036854775808",
           std::numeric_limits<std::int64_t>::min()},
          {"9223372036854775806", 9223372036854775806LL},
          {"-9223372036854775807", -9223372036854775807LL},
          {"0000000000000000001", 1},
          {"-0000000000000000001", -1},
      }};
      for (const valid_case& item : valid) {
        check_parse_i64_case(item.text, true, item.expected);
      }

      for (std::size_t length = 1; length <= 18; ++length) {
        const std::string digits(length, '9');
        std::int64_t expected = 0;
        for (std::size_t i = 0; i < length; ++i) {
          expected = expected * 10 + 9;
        }
        check_parse_i64_case(digits, true, expected);
        const std::string negative = "-" + digits;
        check_parse_i64_case(negative, true, -expected);
      }
      check_parse_i64_case("9999999999999999999", false, 0);
      check_parse_i64_case("-9999999999999999999", false, 0);
      check_parse_i64_case("9223372036854775808", false, 0);
      check_parse_i64_case("-9223372036854775809", false, 0);
    }};

// @test simd.parse_i64.invalid
[[maybe_unused]] static const registrar test_simd_parse_i64_invalid{
    "simd.parse_i64.invalid", [] {
      check_parse_i64_case("", false, 0);
      check_parse_i64_case("-", false, 0);
      check_parse_i64_case("--1", false, 0);
      check_parse_i64_case("-+1", false, 0);
      check_parse_i64_case("+1", false, 0);
      check_parse_i64_case("+0", false, 0);
      check_parse_i64_case(" 1", false, 0);
      check_parse_i64_case("1 ", false, 0);
      check_parse_i64_case("- 1", false, 0);
      check_parse_i64_case("1a", false, 0);
      check_parse_i64_case("a1", false, 0);
      check_parse_i64_case("0x10", false, 0);
      check_parse_i64_case("9223372036854775808", false, 0);
      check_parse_i64_case("-9223372036854775809", false, 0);
      check_parse_i64_case("92233720368547758070", false, 0);
      check_parse_i64_case("-92233720368547758080", false, 0);
      check_parse_i64_case("18446744073709551615", false, 0);
      check_parse_i64_case("-18446744073709551615", false, 0);
      check_parse_i64_case("-18446744073709551616", false, 0);
      check_parse_i64_case(std::string_view{"1\0", 2}, false, 0);
      check_parse_i64_case(std::string_view{"-\0", 2}, false, 0);

      const std::string base = "-1234567890123456789";
      for (std::size_t position = 0; position < base.size(); ++position) {
        for (char bad : {'a', ' ', '+', '.', '\0'}) {
          std::string text(base);
          text[position] = bad;
          if (position == 0 && bad == '+') {
            // A leading plus is still invalid for parse_i64_fast.
          }
          check_parse_i64_case(text, false, 0);
        }
      }
    }};

// @test simd.parse_digits.isa_parity
[[maybe_unused]] static const registrar test_simd_parse_digits_isa_parity{
    "simd.parse_digits.isa_parity", [] {
      auto reference_u64 = [](std::string_view text,
                              std::uint64_t& value) noexcept {
        if (text.empty() || text.size() > 19) {
          return false;
        }
        std::uint64_t parsed = 0;
        for (const char c : text) {
          if (c < '0' || c > '9') {
            return false;
          }
          parsed = parsed * 10U + static_cast<std::uint64_t>(c - '0');
        }
        value = parsed;
        return true;
      };
      auto reference_i64 = [](std::string_view text,
                              std::int64_t& value) noexcept {
        if (text.empty()) {
          return false;
        }
        const bool negative = text.front() == '-';
        const std::string_view digits =
            negative ? text.substr(1) : text;
        if (digits.empty() || digits.size() > 19) {
          return false;
        }
        std::uint64_t magnitude = 0;
        for (const char c : digits) {
          if (c < '0' || c > '9') {
            return false;
          }
          magnitude =
              magnitude * 10U + static_cast<std::uint64_t>(c - '0');
        }
        constexpr std::uint64_t positive_limit =
            static_cast<std::uint64_t>(
                std::numeric_limits<std::int64_t>::max());
        constexpr std::uint64_t negative_limit = positive_limit + 1U;
        if (negative) {
          if (magnitude > negative_limit) {
            return false;
          }
          value = magnitude == negative_limit
                      ? std::numeric_limits<std::int64_t>::min()
                      : -static_cast<std::int64_t>(magnitude);
          return true;
        }
        if (magnitude > positive_limit) {
          return false;
        }
        value = static_cast<std::int64_t>(magnitude);
        return true;
      };

      std::vector<std::string> inputs{
          "0", "9", "00", "0000000000000000000", "12345678",
          "123456789", "1234567890123456", "12345678901234567",
          "123456789012345678", "1234567890123456789",
          "9999999999999999999", "1000000000000000000",
          "9007199254740993", "18446744073709551615",
          "18446744073709551616", "-0", "-1", "-9",
          "-9223372036854775808", "-9223372036854775809",
          "9223372036854775807", "9223372036854775808",
          "00000000000000000000"};
      for (std::size_t length = 1; length <= 19; ++length) {
        std::string valid(length, '0');
        for (std::size_t i = 0; i < length; ++i) {
          valid[i] =
              static_cast<char>('0' + ((i * 7U + length) % 10U));
        }
        if (length > 1 && valid[0] == '0') {
          valid[0] = '1';
        }
        inputs.push_back(valid);
        std::string bad_first = valid;
        bad_first[0] = '/';
        inputs.push_back(bad_first);
        std::string bad_last = valid;
        bad_last[length - 1] = ':';
        inputs.push_back(bad_last);
      }

      override_scope scope;
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (const std::string& text : inputs) {
          std::uint64_t expected_u = 0;
          const bool expected_u_ok = reference_u64(text, expected_u);
          std::uint64_t actual_u = 0x5A5A5A5A5A5A5A5AULL;
          const bool actual_u_ok =
              parse_u64_digits(text.data(), text.size(), actual_u);
          check_eq(actual_u_ok, expected_u_ok);
          if (expected_u_ok) {
            check_eq(actual_u, expected_u);
          } else {
            check_eq(actual_u, std::uint64_t{0x5A5A5A5A5A5A5A5AULL});
          }
          std::int64_t expected_i = 0;
          const bool expected_i_ok = reference_i64(text, expected_i);
          std::int64_t actual_i = -0x123456789ABCDEFLL;
          const bool actual_i_ok =
              parse_i64_fast(text.data(), text.size(), actual_i);
          check_eq(actual_i_ok, expected_i_ok);
          if (expected_i_ok) {
            check_eq(actual_i, expected_i);
          } else {
            check_eq(actual_i, -0x123456789ABCDEFLL);
          }
        }
      }

#if defined(__unix__) || defined(__APPLE__)
      for (const char* text :
           {"1234567890123456", "12345678901234567",
            "123456789012345678", "1234567890123456789"}) {
        const std::string_view view{text};
        page_guard_buffer guarded(view);
        if (!guarded.valid()) {
          continue;
        }
        std::uint64_t value = 0;
        check(parse_u64_digits(guarded.data(), view.size(), value),
              "page-guarded digit parse");
        std::uint64_t expected = 0;
        check(reference_u64(view, expected), "reference page value");
        check_eq(value, expected);
      }
#endif
    }};

// @test simd.guards.around_buffers
[[maybe_unused]] static const registrar test_simd_guards_around_buffers{
    "simd.guards.around_buffers", [] {
      override_scope scope;
      const std::string mix = special_mix_block();
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        {
          guarded_buffer block(mix);
          check_masks(classify_block(block.data()),
                      reference_prefix(mix.data(), 64), "guarded block");
          check(block.guards_intact(), "classify_block guard bytes");
        }
        for (std::size_t size : {0U, 1U, 7U, 8U, 15U, 16U, 31U, 32U, 33U,
                                 63U, 64U}) {
          const std::string payload = mix.substr(0, size);
          guarded_buffer tail(payload, 16, 16);
          check_masks(classify_tail(tail.data(), size),
                      reference_prefix(mix.data(), size), "guarded tail");
          check(tail.guards_intact(), "classify_tail guard bytes");
        }
        for (std::size_t size : {0U, 1U, 5U, 63U, 64U, 65U, 127U, 128U,
                                 129U, 260U}) {
          std::string plain(size, 'a');
          if (size > 10) {
            plain[7] = '"';
            plain[size - 3] = '\\';
          }
          guarded_buffer plain_buffer(plain, 16, 16);
          const std::size_t expected_plain =
              size > 10 ? std::size_t{7} : size;
          check_eq(scan_plain_run(
                       std::string_view{plain_buffer.data(), plain_buffer.size()},
                       0),
                   expected_plain);
          check(plain_buffer.guards_intact(), "scan_plain_run guard bytes");

          std::string whitespace(size, ' ');
          if (size > 10) {
            whitespace[9] = 'x';
          }
          guarded_buffer ws_buffer(whitespace, 16, 16);
          const std::size_t expected_ws =
              size > 10 ? std::size_t{9} : size;
          check_eq(skip_whitespace(
                       std::string_view{ws_buffer.data(), ws_buffer.size()}, 0),
                   expected_ws);
          check(ws_buffer.guards_intact(), "skip_whitespace guard bytes");
        }
      }
    }};

// @test simd.guards.page_boundary
[[maybe_unused]] static const registrar test_simd_guards_page_boundary{
    "simd.guards.page_boundary", [] {
#if defined(__unix__) || defined(__APPLE__)
      override_scope scope;
      const std::string all = bytes_string();
      const std::string mix = special_mix_block();
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        {
          page_guard_buffer block(all.substr(0, 64));
          if (!block.valid()) {
            return;
          }
          check_masks(classify_block(block.data()),
                      reference_prefix(all.data(), 64), "page guarded block");
        }
        for (std::size_t size = 0; size <= 64; ++size) {
          const std::string payload = mix.substr(0, size);
          page_guard_buffer tail(payload);
          if (!tail.valid()) {
            return;
          }
          check_masks(classify_tail(tail.data(), size),
                      reference_prefix(payload.data(), size),
                      "page guarded tail");
          const std::string_view view{tail.data(), size};
          const std::size_t plain_expected = [&] {
            for (std::size_t i = 0; i < size; ++i) {
              const unsigned char byte =
                  static_cast<unsigned char>(payload[i]);
              if (byte < 0x20U || byte >= 0x80U || byte == '"' ||
                  byte == '\\') {
                return i;
              }
            }
            return size;
          }();
          check_eq(scan_plain_run(view, 0), plain_expected);
          std::size_t ws_expected = 0;
          while (ws_expected < size) {
            const char ch = payload[ws_expected];
            if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') {
              break;
            }
            ++ws_expected;
          }
          check_eq(skip_whitespace(view, 0), ws_expected);
        }
      }
#else
      check(true, "page guard unavailable on this platform");
#endif
    }};

// @test simd.dispatch.random_differential
[[maybe_unused]] static const registrar test_simd_dispatch_random_differential{
    "simd.dispatch.random_differential", [] {
      override_scope scope;
      std::vector<std::string> blocks;
      for (std::uint64_t seed = 0; seed < 64; ++seed) {
        blocks.push_back(random_block(seed * 0x9E3779B97F4A7C15ULL + 7ULL));
      }
      for (std::size_t tail_size = 0; tail_size <= 64; ++tail_size) {
        const std::string source = random_block(0xABCDEF0123456789ULL);
        const std::string prefix = source.substr(0, tail_size);
        const block_masks expected = reference_prefix(source.data(), tail_size);
        for (isa candidate : kAllIsas) {
          if (!is_isa_supported(candidate)) {
            continue;
          }
          check(set_isa_override(candidate), "set supported isa");
          check_masks(classify_tail(prefix.data(), tail_size), expected,
                      "random tail");
        }
      }
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (const std::string& block : blocks) {
          const block_masks expected = reference_prefix(block.data(), 64);
          check_masks(classify_block(block.data()), expected,
                      "random block");
          check_masks(direct_classify(candidate, block.data()), expected,
                      "random direct");
        }
      }
    }};

// @test simd.dispatch.resolved_entries
[[maybe_unused]] static const registrar test_simd_dispatch_resolved_entries{
    "simd.dispatch.resolved_entries", [] {
      override_scope scope;
      std::vector<std::string> blocks;
      for (std::uint64_t seed = 0; seed < 5; ++seed) {
        blocks.push_back(seed % 2 == 0 ? random_block(seed * 131ULL + 3ULL)
                                       : special_mix_block());
      }
      std::string batch;
      for (const std::string& block : blocks) {
        batch += block;
      }
      const std::string plain =
          "plain text before \"quote\" and \\ backslash and \x7f";
      std::string whitespace;
      for (int index = 0; index < 200; ++index) {
        static constexpr char cycle[] = {' ', '\t', '\n', '\r'};
        whitespace.push_back(cycle[index % 4]);
      }
      whitespace += "x";

      auto check_entries = [&](const char* context) {
        check(is_isa_supported(reflect::simd::active_isa()),
              "active isa supported");
        for (const std::string& block : blocks) {
          const block_masks expected = reference_prefix(block.data(), 64);
          check_masks(classify_block(block.data()), expected, context);
        }
        std::vector<block_masks> output(blocks.size() + 1);
        for (block_masks& item : output) {
          item = block_masks{0x1122334455667788ULL, 0, 0, 0, 0, 0, 0};
        }
        reflect::simd::classify_blocks(batch.data(), blocks.size(),
                                       output.data());
        for (std::size_t i = 0; i < blocks.size(); ++i) {
          check_masks(output[i], reference_prefix(blocks[i].data(), 64),
                      context);
        }
        check_eq(output[blocks.size()].whitespace,
                 std::uint64_t{0x1122334455667788ULL});
        check_eq(scan_plain_run(plain, 0), std::size_t{18});
        check_eq(scan_plain_run(plain, plain.size()), plain.size());
        check_eq(scan_plain_run(plain, plain.size() + 7), plain.size());
        check_eq(skip_whitespace(whitespace, 0), std::size_t{200});
        check_eq(skip_whitespace(whitespace, whitespace.size()),
                 whitespace.size());
        check_eq(skip_whitespace(whitespace, whitespace.size() + 7),
                 whitespace.size());
        check_eq(scan_plain_run(std::string_view{}, 0), std::size_t{0});
      };

      clear_isa_override();
      check_entries("default resolution");
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        check_entries("override dispatch");
        clear_isa_override();
        check_entries("cleared dispatch");
        check(set_isa_override(candidate), "reapply supported isa");
        check_entries("reapplied dispatch");
        clear_isa_override();
      }
    }};

// @test simd.avx2.long_runs
[[maybe_unused]] static const registrar test_simd_avx2_long_runs{
    "simd.avx2.long_runs", [] {
      override_scope scope;
      const auto reference_plain = [](std::string_view text,
                                      std::size_t pos) noexcept {
        while (pos < text.size()) {
          const unsigned char byte =
              static_cast<unsigned char>(text[pos]);
          if (byte < 0x20U || byte >= 0x80U || byte == '"' || byte == '\\') {
            break;
          }
          ++pos;
        }
        return pos;
      };
      const auto reference_ws = [](std::string_view text,
                                   std::size_t pos) noexcept {
        while (pos < text.size()) {
          const char ch = text[pos];
          if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') {
            break;
          }
          ++pos;
        }
        return pos;
      };
      constexpr std::array<std::size_t, 17> lengths{
          127U, 128U, 129U, 159U, 160U, 161U, 191U, 192U, 193U,
          255U, 256U, 257U, 383U, 384U, 385U, 1023U, 1024U};
      const auto boundary_positions = [](std::size_t length) {
        std::vector<std::size_t> positions;
        for (std::size_t position : {std::size_t{0}, std::size_t{1},
                                     std::size_t{31}, std::size_t{32},
                                     std::size_t{33}, std::size_t{63},
                                     std::size_t{64}, std::size_t{65},
                                     std::size_t{95}, std::size_t{96},
                                     std::size_t{97}, std::size_t{127},
                                     std::size_t{128}, std::size_t{129},
                                     length / 2, length - 65, length - 64,
                                     length - 63, length - 33, length - 32,
                                     length - 31, length - 1}) {
          if (position < length) {
            positions.push_back(position);
          }
        }
        return positions;
      };
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (std::size_t length : lengths) {
          std::string plain(length, 'a');
          for (std::size_t position : boundary_positions(length)) {
            std::string cut = plain;
            cut[position] = '"';
            guarded_buffer buffer(cut, 16, 16);
            const std::string_view view{buffer.data(), buffer.size()};
            check_eq(scan_plain_run(view, 0), reference_plain(view, 0));
            check_eq(scan_plain_run(view, 1), reference_plain(view, 1));
            check_eq(scan_plain_run(view, position),
                     reference_plain(view, position));
            check(buffer.guards_intact(), "plain long guards");
          }
          for (unsigned char special :
               {static_cast<unsigned char>('"'),
                static_cast<unsigned char>('\\'),
                static_cast<unsigned char>(0x00),
                static_cast<unsigned char>(0x1F),
                static_cast<unsigned char>(0x80),
                static_cast<unsigned char>('\t')}) {
            std::string cut = plain;
            cut[length / 2] = static_cast<char>(special);
            check_eq(scan_plain_run(cut, 0), reference_plain(cut, 0));
            cut[length - 1] = static_cast<char>(special);
            check_eq(scan_plain_run(cut, 0), reference_plain(cut, 0));
          }

          std::string whitespace(length, ' ');
          static constexpr std::array<char, 4> cycle{' ', '\t', '\n', '\r'};
          for (std::size_t index = 0; index < whitespace.size(); ++index) {
            whitespace[index] = cycle[index % cycle.size()];
          }
          guarded_buffer ws_buffer(whitespace, 16, 16);
          const std::string_view ws_view{ws_buffer.data(), ws_buffer.size()};
          check_eq(skip_whitespace(ws_view, 0), length);
          check(ws_buffer.guards_intact(), "ws long guards");
          for (std::size_t position : boundary_positions(length)) {
            std::string cut = whitespace;
            cut[position] = 'x';
            guarded_buffer cut_buffer(cut, 16, 16);
            const std::string_view cut_view{cut_buffer.data(),
                                            cut_buffer.size()};
            check_eq(skip_whitespace(cut_view, 0),
                     reference_ws(cut_view, 0));
            check_eq(skip_whitespace(cut_view, 1),
                     reference_ws(cut_view, 1));
            check(cut_buffer.guards_intact(), "ws long stop guards");
          }
        }
      }
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
      if (is_isa_supported(isa::avx2)) {
        for (std::size_t length : lengths) {
          std::string plain(length, 'a');
          plain[length / 2] = '\\';
          std::string whitespace(length, '\t');
          whitespace[length - 1] = 'y';
          check_eq(reflect::simd::detail::scan_plain_run_avx2(plain, 0),
                   reference_plain(plain, 0));
          check_eq(reflect::simd::detail::skip_whitespace_avx2(whitespace, 0),
                   reference_ws(whitespace, 0));
        }
      }
#endif
#if defined(__unix__) || defined(__APPLE__)
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (std::size_t length : {127U, 128U, 129U, 256U, 1024U}) {
          for (char stop : {'a', 'x'}) {
            std::string plain(length, 'a');
            plain[length - 1] = stop;
            page_guard_buffer guarded_plain(plain);
            if (!guarded_plain.valid()) {
              return;
            }
            check_eq(scan_plain_run(
                         std::string_view{guarded_plain.data(), length}, 0),
                     reference_plain(plain, 0));
            std::string whitespace(length, ' ');
            whitespace[length - 1] = stop;
            page_guard_buffer guarded_ws(whitespace);
            if (!guarded_ws.valid()) {
              return;
            }
            check_eq(skip_whitespace(
                         std::string_view{guarded_ws.data(), length}, 0),
                     reference_ws(whitespace, 0));
          }
        }
      }
#endif
    }};

// @test simd.avx2.batch_parity
[[maybe_unused]] static const registrar test_simd_avx2_batch_parity{
    "simd.avx2.batch_parity", [] {
      override_scope scope;
      for (std::size_t block_count : {1U, 2U, 3U, 4U, 5U, 7U, 8U, 15U,
                                      16U, 17U, 64U}) {
        std::string data;
        data.reserve(block_count * 64);
        for (std::size_t block = 0; block < block_count; ++block) {
          if (block % 3 == 0) {
            data += special_mix_block();
          } else {
            data += random_block(block * 0x9E3779B97F4A7C15ULL + 17ULL);
          }
        }
        for (isa candidate : kAllIsas) {
          if (!is_isa_supported(candidate)) {
            continue;
          }
          check(set_isa_override(candidate), "set supported isa");
          std::vector<block_masks> output(block_count + 1);
          for (block_masks& item : output) {
            item = block_masks{0x5A5A5A5A5A5A5A5AULL, 0, 0, 0, 0, 0, 0};
          }
          reflect::simd::classify_blocks(data.data(), block_count,
                                         output.data());
          for (std::size_t block = 0; block < block_count; ++block) {
            check_masks(output[block],
                        reference_prefix(data.data() + block * 64, 64),
                        "batch parity");
            check_masks(classify_block(data.data() + block * 64),
                        reference_prefix(data.data() + block * 64, 64),
                        "single parity");
          }
          check_eq(output[block_count].whitespace,
                   std::uint64_t{0x5A5A5A5A5A5A5A5AULL});
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
          if (candidate == isa::avx2) {
            std::vector<block_masks> direct(block_count);
            reflect::simd::detail::classify_blocks_avx2(
                data.data(), block_count, direct.data());
            for (std::size_t block = 0; block < block_count; ++block) {
              check_masks(direct[block], output[block], "direct batch");
            }
          }
#endif
        }
      }
#if defined(__unix__) || defined(__APPLE__)
      for (std::size_t block_count : {1U, 2U, 3U, 4U}) {
        std::string data;
        for (std::size_t block = 0; block < block_count; ++block) {
          data += random_block(block * 0x94D049BB133111EBULL + 5ULL);
        }
        page_guard_buffer guarded(data);
        if (!guarded.valid()) {
          return;
        }
        std::vector<block_masks> output(block_count);
        reflect::simd::classify_blocks(guarded.data(), block_count,
                                       output.data());
        for (std::size_t block = 0; block < block_count; ++block) {
          check_masks(output[block],
                      reference_prefix(data.data() + block * 64, 64),
                      "page guarded batch");
        }
      }
#endif
    }};

// @test simd.avx2.unrolled_boundaries
[[maybe_unused]] static const registrar test_simd_avx2_unrolled_boundaries{
    "simd.avx2.unrolled_boundaries", [] {
      override_scope scope;
      const auto reference_plain = [](std::string_view text,
                                      std::size_t pos) noexcept {
        while (pos < text.size()) {
          const unsigned char byte =
              static_cast<unsigned char>(text[pos]);
          if (byte < 0x20U || byte >= 0x80U || byte == '"' || byte == '\\') {
            break;
          }
          ++pos;
        }
        return pos;
      };
      const auto reference_ws = [](std::string_view text,
                                   std::size_t pos) noexcept {
        while (pos < text.size()) {
          const char ch = text[pos];
          if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') {
            break;
          }
          ++pos;
        }
        return pos;
      };
      constexpr std::array<std::size_t, 15> lengths{
          255U,  256U,  257U,  383U,  384U,  385U,  511U,  512U,
          513U,  767U,  768U,  769U,  1023U, 1024U, 1025U};
      constexpr std::array<std::size_t, 21> lane_positions{
          0U,   1U,   31U,  32U,  63U,  64U,  95U,  96U,   127U, 128U, 129U,
          159U, 160U, 191U, 192U, 223U, 224U, 255U, 256U, 257U, 511U};
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        static constexpr std::array<char, 4> specials{
            '"', '\\', static_cast<char>(0x1f),
            static_cast<char>(0x80)};
        for (std::size_t length : lengths) {
          const std::string plain_base(length, 'a');
          check_eq(scan_plain_run(plain_base, 0), length);
          static constexpr std::array<char, 4> ws_cycle{' ', '\t', '\n',
                                                       '\r'};
          std::string ws_base(length, ' ');
          for (std::size_t i = 0; i < length; ++i) {
            ws_base[i] = ws_cycle[i % ws_cycle.size()];
          }
          check_eq(skip_whitespace(ws_base, 0), length);
          std::vector<std::size_t> positions;
          for (std::size_t position : lane_positions) {
            if (position < length) {
              positions.push_back(position);
            }
          }
          positions.push_back(length / 2);
          positions.push_back(length - 1);
          for (std::size_t position : positions) {
            for (char special : specials) {
              std::string text = plain_base;
              text[position] = special;
              const std::string_view view = text;
              check_eq(scan_plain_run(view, 0),
                       reference_plain(view, 0));
              check_eq(scan_plain_run(view, 1),
                       reference_plain(view, 1));
              check_eq(scan_plain_run(view, position),
                       reference_plain(view, position));
            }
            std::string ws = ws_base;
            ws[position] = 'x';
            const std::string_view ws_view = ws;
            check_eq(skip_whitespace(ws_view, 0),
                     reference_ws(ws_view, 0));
            check_eq(skip_whitespace(ws_view, 1),
                     reference_ws(ws_view, 1));
            check_eq(skip_whitespace(ws_view, position),
                     reference_ws(ws_view, position));
          }
        }
        for (std::size_t length : {255U, 256U, 257U, 384U, 512U, 768U}) {
          std::string plain(length, 'a');
          plain[length - 1] = '"';
          guarded_buffer plain_guard(plain, 16, 16);
          std::string ws(length, ' ');
          ws[length - 1] = 'x';
          guarded_buffer ws_guard(ws, 16, 16);
          const std::string_view plain_view{plain_guard.data(),
                                            plain_guard.size()};
          const std::string_view ws_view{ws_guard.data(), ws_guard.size()};
          check_eq(scan_plain_run(plain_view, 0),
                   reference_plain(plain_view, 0));
          check_eq(skip_whitespace(ws_view, 0), reference_ws(ws_view, 0));
          check(plain_guard.guards_intact(), "unrolled plain guards");
          check(ws_guard.guards_intact(), "unrolled whitespace guards");
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
          if (candidate == isa::avx2) {
            check_eq(reflect::simd::detail::scan_plain_run_avx2(plain_view, 0),
                     reference_plain(plain_view, 0));
            check_eq(reflect::simd::detail::skip_whitespace_avx2(ws_view, 0),
                     reference_ws(ws_view, 0));
          }
#endif
        }
      }
    }};

// @test simd.escape_block.all_bytes
[[maybe_unused]] static const registrar test_simd_escape_block_all_bytes{
    "simd.escape_block.all_bytes", [] {
      override_scope scope;
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (unsigned int byte = 0; byte < 256U; ++byte) {
          for (std::size_t position : {0U, 1U, 15U, 16U, 31U, 32U, 47U,
                                       48U, 63U}) {
            std::string block(64, 'a');
            block[position] = static_cast<char>(static_cast<unsigned char>(byte));
            for (const bool escape_non_ascii : {false, true}) {
              check_eq(escape_block_mask(block.data(), escape_non_ascii),
                       reference_escape_mask(block.data(), escape_non_ascii));
            }
          }
        }
        std::string mixed = special_mix_block();
        for (const bool escape_non_ascii : {false, true}) {
          check_eq(escape_block_mask(mixed.data(), escape_non_ascii),
                   reference_escape_mask(mixed.data(), escape_non_ascii));
        }
        guarded_buffer guarded(std::string_view{mixed}, 32, 32);
        for (const bool escape_non_ascii : {false, true}) {
          check_eq(escape_block_mask(guarded.data(), escape_non_ascii),
                   reference_escape_mask(mixed.data(), escape_non_ascii));
        }
        check(guarded.guards_intact(), "escape_block_mask guards");
      }
    }};

// @test simd.scan_escape.runs
[[maybe_unused]] static const registrar test_simd_scan_escape_runs{
    "simd.scan_escape.runs", [] {
      override_scope scope;
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (const bool escape_non_ascii : {false, true}) {
          const std::string empty;
          check_eq(scan_escape_run(empty, 0, escape_non_ascii), std::size_t{0});
          const std::string high(300, static_cast<char>(0xC5));
          check_eq(scan_escape_run(high, 0, escape_non_ascii),
                   escape_non_ascii ? std::size_t{0} : std::size_t{300});
          static constexpr std::array<char, 5> specials{
              '"', '\\', '\x1f', static_cast<char>(0x80),
              static_cast<char>(0xff)};
          for (const std::size_t length :
               {31U, 32U, 33U, 63U, 64U, 65U, 127U, 128U, 129U, 191U, 192U,
                193U, 255U, 256U, 257U, 300U}) {
            const std::string plain(length, 'a');
            check_eq(scan_escape_run(plain, 0, escape_non_ascii), length);
            for (const char special : specials) {
              for (const std::size_t cut :
                   {std::size_t{0}, std::size_t{1}, std::size_t{15},
                    std::size_t{16}, std::size_t{31}, std::size_t{32},
                    std::size_t{33}, std::size_t{63}, std::size_t{64},
                    std::size_t{127}, std::size_t{128}, length - 1U}) {
                if (cut >= length) {
                  continue;
                }
                std::string text(length, 'a');
                text[cut] = special;
                check_eq(scan_escape_run(text, 0, escape_non_ascii),
                         reference_scan_escape(text, 0, escape_non_ascii));
                if (cut > 1U) {
                  check_eq(scan_escape_run(text, 1, escape_non_ascii),
                           reference_scan_escape(text, 1, escape_non_ascii));
                }
              }
            }
            std::string mixed(length, 'a');
            for (std::size_t index = 0; index < length; index += 67U) {
              mixed[index] = static_cast<char>(0xE2);
            }
            mixed[length / 2U] = '\\';
            check_eq(scan_escape_run(mixed, 0, escape_non_ascii),
                     reference_scan_escape(mixed, 0, escape_non_ascii));
            check_eq(scan_escape_run(mixed, length, escape_non_ascii), length);
            check_eq(scan_escape_run(mixed, length + 5U, escape_non_ascii),
                     length);
          }
        }
      }
    }};

// @test simd.parse_u64.four_digits
[[maybe_unused]] static const registrar test_simd_parse_u64_four_digits{
    "simd.parse_u64.four_digits", [] {
      for (unsigned int value = 0; value < 10000U; ++value) {
        char text[4] = {
            static_cast<char>('0' + (value / 1000U) % 10U),
            static_cast<char>('0' + (value / 100U) % 10U),
            static_cast<char>('0' + (value / 10U) % 10U),
            static_cast<char>('0' + value % 10U)};
        check_parse_u64_case(std::string_view{text, 4}, true, value);
      }
      check_parse_i64_case("1234", true, 1234);
      check_parse_i64_case("-1234", true, -1234);
      check_parse_i64_case("0000", true, 0);
      check_parse_i64_case("-9999", true, -9999);
      constexpr std::array<char, 11> bad_chars{
          '/', ':', 'a', 'Z', ' ', '+',
          '-', '.', '\0', static_cast<char>(0x80), static_cast<char>(0xff)};
      for (std::size_t position = 0; position < 4; ++position) {
        for (char bad : bad_chars) {
          char text[4] = {'1', '2', '3', '4'};
          text[position] = bad;
          check_parse_u64_case(std::string_view{text, 4}, false, 0);
        }
      }
#if defined(__unix__) || defined(__APPLE__)
      page_guard_buffer guarded(std::string_view{"1234", 4});
      if (guarded.valid()) {
        std::uint64_t value = 0;
        check(parse_u64_digits(guarded.data(), 4, value),
              "page-guarded four digit parse");
        check_eq(value, std::uint64_t{1234});
      }
#endif
    }};

// @test simd.parse_u64.four_digit_lane_order
[[maybe_unused]] static const registrar test_simd_parse_u64_four_digit_lane_order{
    "simd.parse_u64.four_digit_lane_order", [] {
      constexpr std::array<char, 4> ordered{
          static_cast<char>(0x34), static_cast<char>(0x12),
          static_cast<char>(0x78), static_cast<char>(0x56)};
      check_eq(reflect::simd::detail::load_u32_le(ordered.data()),
               std::uint32_t{0x56781234U});

      // Verify the four-digit path's lane-order conversion matches a host
      // word normalized to little endian, including the big-endian swap.
      constexpr std::array<char, 4> digits{'1', '2', '3', '4'};
      std::uint32_t host_word = 0;
      std::memcpy(&host_word, digits.data(), sizeof(host_word));
      if constexpr (std::endian::native == std::endian::big) {
        host_word = std::byteswap(host_word);
      }
      check_eq(host_word, std::uint32_t{0x34333231U});
      check_eq(reflect::simd::detail::load_u32_le(digits.data()), host_word);

      std::uint64_t reduced = 0;
      check(reflect::simd::detail::parse_u64_four_digits_word(
                0x34333231U, reduced),
            "four-digit word reduction accepts little-endian lanes");
      check_eq(reduced, std::uint64_t{1234});
      check(reflect::simd::detail::parse_u64_four_digits_word(
                0x31323334U, reduced),
            "reversed four-digit word reduces");
      check_eq(reduced, std::uint64_t{4321});
      check(!reflect::simd::detail::parse_u64_four_digits_word(
                0x2F333231U, reduced),
            "non-digit four-digit word rejected");

      // The behavioral parse tests above cannot distinguish host-order memcpy
      // from a little-endian load on little-endian hosts. Pin the four-digit
      // call site to detail::load_u32_le so a regression to host byte order is
      // rejected on every host.
      const std::filesystem::path source_path =
          std::filesystem::path{REFLECT_SOURCE_DIR} / "src/simd/simd.cppm";
      std::ifstream source{source_path};
      check(source.is_open(), "simd source readable");
      const std::string source_text{
          std::istreambuf_iterator<char>{source},
          std::istreambuf_iterator<char>{}};
      const std::size_t four_start = source_text.find("if (size == 4)");
      const std::size_t four_end =
          source_text.find("if (size == 0 || size > 19)", four_start);
      check(four_start != std::string::npos &&
                four_end != std::string::npos && four_end > four_start,
            "four-digit path located in simd source");
      if (four_start != std::string::npos &&
          four_end != std::string::npos && four_end > four_start) {
        const std::string_view four_block{
            source_text.data() + four_start, four_end - four_start};
        check(four_block.find("detail::load_u32_le(data)") !=
                  std::string_view::npos,
              "four-digit path uses little-endian word load");
        check(four_block.find("memcpy") == std::string_view::npos,
              "four-digit path does not assume host byte order");
      }

      struct four_digit_case {
        std::string_view text;
        std::uint64_t expected;
      };
      constexpr four_digit_case cases[] = {
          {"1234", 1234ULL}, {"4321", 4321ULL}, {"1020", 1020ULL},
          {"0102", 102ULL},  {"9009", 9009ULL}, {"1000", 1000ULL},
          {"0001", 1ULL},    {"9876", 9876ULL}, {"6789", 6789ULL},
          {"1112", 1112ULL}, {"2111", 2111ULL}, {"9090", 9090ULL}};
      for (const four_digit_case& item : cases) {
        check_parse_u64_case(item.text, true, item.expected);
      }
    }};

namespace {

struct utf8_reference_result {
  bool valid = true;
  std::size_t offset = 0;
};

utf8_reference_result utf8_reference(std::string_view text) {
  const auto byte_at = [&text](std::size_t position) {
    return static_cast<unsigned char>(text[position]);
  };
  const auto is_cont = [](unsigned char value) {
    return value >= 0x80U && value <= 0xBFU;
  };
  std::size_t i = 0;
  const std::size_t size = text.size();
  while (i < size) {
    const unsigned char lead = byte_at(i);
    if (lead < 0x80U) {
      ++i;
      continue;
    }
    if (lead >= 0xC2U && lead <= 0xDFU) {
      if (size - i < 2U || !is_cont(byte_at(i + 1))) {
        return {false, i};
      }
      i += 2;
      continue;
    }
    if (lead >= 0xE0U && lead <= 0xEFU) {
      if (size - i < 3U) {
        return {false, i};
      }
      const unsigned char second = byte_at(i + 1);
      const unsigned char third = byte_at(i + 2);
      if (lead == 0xE0U) {
        if (second < 0xA0U || second > 0xBFU || !is_cont(third)) {
          return {false, i};
        }
      } else if (lead == 0xEDU) {
        if (!is_cont(second) || second > 0x9FU || !is_cont(third)) {
          return {false, i};
        }
      } else if (!is_cont(second) || !is_cont(third)) {
        return {false, i};
      }
      i += 3;
      continue;
    }
    if (lead >= 0xF0U && lead <= 0xF4U) {
      if (size - i < 4U) {
        return {false, i};
      }
      const unsigned char second = byte_at(i + 1);
      if (lead == 0xF0U) {
        if (second < 0x90U || second > 0xBFU) {
          return {false, i};
        }
      } else if (lead == 0xF4U) {
        if (!is_cont(second) || second > 0x8FU) {
          return {false, i};
        }
      } else if (!is_cont(second)) {
        return {false, i};
      }
      if (!is_cont(byte_at(i + 2)) || !is_cont(byte_at(i + 3))) {
        return {false, i};
      }
      i += 4;
      continue;
    }
    return {false, i};
  }
  return {true, 0};
}

void check_utf8_case(std::string_view input, const char* label) {
  const utf8_reference_result expected = utf8_reference(input);
  const std::array<isa, 6> isas{isa::swar, isa::sse2,  isa::sse42,
                                isa::avx2, isa::avx512, isa::neon};
  for (isa selected : isas) {
    if (!is_isa_supported(selected)) {
      continue;
    }
    override_scope scope;
    if (!set_isa_override(selected)) {
      continue;
    }
    const reflect::simd::utf8_validation_result result =
        reflect::simd::validate_utf8(input);
    const bool isa_valid =
        reflect::simd::is_valid_utf8(input);
    if (result.valid != expected.valid || isa_valid != expected.valid ||
        (!expected.valid && result.offset != expected.offset)) {
      fail(std::string{label} + " isa " + std::string{isa_name(selected)} +
           " got valid=" + (result.valid ? "1" : "0") + " offset=" +
           std::to_string(result.offset) + " expected valid=" +
           (expected.valid ? "1" : "0") + " offset=" +
           std::to_string(expected.offset));
    }
  }
}

std::string utf8_bytes(std::initializer_list<unsigned char> values) {
  std::string out;
  out.reserve(values.size());
  for (const unsigned char value : values) {
    out.push_back(static_cast<char>(value));
  }
  return out;
}

}  // namespace

// @test simd.utf8.corpus
[[maybe_unused]] static const registrar test_simd_utf8_corpus{
    "simd.utf8.corpus", [] {
      check_utf8_case("", "empty");
      check_utf8_case("plain ascii", "ascii");
      check_utf8_case(utf8_bytes({0xC2, 0x80}), "two byte min");
      check_utf8_case(utf8_bytes({0xDF, 0xBF}), "two byte max");
      check_utf8_case(utf8_bytes({0xE0, 0xA0, 0x80}), "three byte min");
      check_utf8_case(utf8_bytes({0xED, 0x9F, 0xBF}), "three byte pre-surrogate");
      check_utf8_case(utf8_bytes({0xEE, 0x80, 0x80}), "three byte post-surrogate");
      check_utf8_case(utf8_bytes({0xEF, 0xBF, 0xBF}), "three byte max");
      check_utf8_case(utf8_bytes({0xF0, 0x90, 0x80, 0x80}), "four byte min");
      check_utf8_case(utf8_bytes({0xF4, 0x8F, 0xBF, 0xBF}), "four byte max");
      check_utf8_case(utf8_bytes({0xF0, 0x9F, 0x91, 0x8D}), "emoji");
      check_utf8_case(utf8_bytes({0xE2, 0x82, 0xAC}), "euro");

      const std::string invalids[] = {
          utf8_bytes({0x80}),
          utf8_bytes({0xBF}),
          utf8_bytes({0xC0}),
          utf8_bytes({0xC1}),
          utf8_bytes({0xF5}),
          utf8_bytes({0xFE}),
          utf8_bytes({0xFF}),
          utf8_bytes({0xC0, 0x80}),
          utf8_bytes({0xC1, 0xBF}),
          utf8_bytes({0xE0, 0x80, 0x80}),
          utf8_bytes({0xE0, 0x9F, 0xBF}),
          utf8_bytes({0xED, 0xA0, 0x80}),
          utf8_bytes({0xED, 0xBF, 0xBF}),
          utf8_bytes({0xF0, 0x80, 0x80, 0x80}),
          utf8_bytes({0xF0, 0x8F, 0xBF, 0xBF}),
          utf8_bytes({0xF4, 0x90, 0x80, 0x80}),
          utf8_bytes({0xFF, 0x80}),
          utf8_bytes({0xC2}),
          utf8_bytes({0xE0}),
          utf8_bytes({0xE0, 0xA0}),
          utf8_bytes({0xE1, 0x80}),
          utf8_bytes({0xF0}),
          utf8_bytes({0xF0, 0x90}),
          utf8_bytes({0xF0, 0x90, 0x80}),
          utf8_bytes({0xF4, 0x8F, 0xBF}),
          utf8_bytes({0xC2, 0x7F}),
          utf8_bytes({0xE1, 0x80, 0x7F}),
          utf8_bytes({0xF1, 0x80, 0x80, 0x7F}),
          utf8_bytes({0xE2, 0x82, 0x20}),
          utf8_bytes({0xF0, 0x90, 0x80, 0x20}),
      };
      for (const std::string& value : invalids) {
        check_utf8_case(value, "invalid class");
      }
      // Place each rejection class at every byte offset around 64-byte
      // block and batch boundaries.
      for (std::size_t prefix : {0U, 1U, 31U, 32U, 33U, 61U, 62U, 63U, 64U,
                                 65U, 127U, 128U, 129U, 2047U, 2048U}) {
        for (const std::string& value : invalids) {
          std::string input(prefix, 'a');
          input += value;
          input.append(7, 'b');
          check_utf8_case(input, "boundary invalid");
        }
        std::string valid(prefix, 'x');
        valid += utf8_bytes({0xF0, 0x9F, 0x91, 0x8D});
        valid.append(3, 'y');
        check_utf8_case(valid, "boundary valid");
      }
      std::string long_ascii(5000, 'z');
      check_utf8_case(long_ascii, "long ascii");
      std::string long_utf8;
      for (std::size_t i = 0; i < 600; ++i) {
        long_utf8 += "\xE4\xB8\x96\xE7\x95\x8C";
        long_utf8 += "abc";
      }
      check_utf8_case(long_utf8, "long utf8");
    }};

// @test simd.utf8.random_deterministic
[[maybe_unused]] static const registrar test_simd_utf8_random{
    "simd.utf8.random_deterministic", [] {
      const std::string alphabet =
          "abc\"{}[],: \x80\xBF\xC0\xC1\xC2\xDF\xE0\xED\xEF\xF0\xF4\xF5"
          "\xFF\xA0\x9F\x8F\x90";
      std::uint64_t state = 0x9E3779B97F4A7C15ULL;
      for (std::size_t case_index = 0; case_index < 300; ++case_index) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const std::size_t length = static_cast<std::size_t>((state >> 32) % 160U);
        std::string input;
        input.reserve(length);
        for (std::size_t i = 0; i < length; ++i) {
          state = state * 6364136223846793005ULL + 1442695040888963407ULL;
          const std::size_t pick =
              static_cast<std::size_t>((state >> 40) % alphabet.size());
          input.push_back(alphabet[pick]);
        }
        check_utf8_case(input, "deterministic random");
      }
    }};

// @test simd.utf8.streaming_boundaries
[[maybe_unused]] static const registrar test_simd_utf8_streaming{
    "simd.utf8.streaming_boundaries", [] {
      const std::array<isa, 4> isas{isa::swar, isa::sse2, isa::sse42,
                                    isa::avx2};
      for (isa selected : isas) {
        if (!is_isa_supported(selected)) {
          continue;
        }
        override_scope scope;
        if (!set_isa_override(selected)) {
          continue;
        }
        // Complete sequence split across the 64-byte block boundary.
        std::string split(63, 'a');
        split += "\xC3\xA9";
        split.append(70, 'b');
        reflect::simd::utf8_checker checker;
        checker.check_blocks(split.data(), 2U);
        checker.check_tail(split.data() + 128U, split.size() - 128U);
        check(checker.check_eof(), "split sequence accepted");
        // Truncated lead at the end of a full block.
        std::string truncated(63, 'a');
        truncated += "\xE2";
        truncated.append(64, 'b');
        reflect::simd::utf8_checker bad;
        bad.check_blocks(truncated.data(), 2U);
        check(!bad.check_eof(), "truncated block rejected");
        // All-ASCII between two non-ASCII regions.
        std::string combined = utf8_bytes({0xC3, 0xA9});
        combined.append(128, 'q');
        combined += utf8_bytes({0xF0, 0x9F, 0x91, 0x8D});
        combined.append(128 - combined.size() % 64U, ' ');
        reflect::simd::utf8_checker ascii_checker;
        ascii_checker.check_blocks(combined.data(), combined.size() / 64U);
        check(ascii_checker.check_eof(), "combined valid stream");
        // First byte after an all-ASCII block cannot be a continuation.
        std::string orphan(64, 'a');
        orphan += "\x80";
        orphan.append(63, 'b');
        reflect::simd::utf8_checker orphan_checker;
        orphan_checker.check_blocks(orphan.data(), 1U);
        orphan_checker.check_ascii_blocks();
        orphan_checker.check_tail(orphan.data() + 64U, 64U);
        check(!orphan_checker.check_eof(), "orphan continuation rejected");
      }
    }};

// @test simd.parse_u64.packed_16_digits
[[maybe_unused]] static const registrar test_simd_parse_u64_packed_16_digits{
    "simd.parse_u64.packed_16_digits", [] {
      const auto reference = [](std::string_view text,
                                std::uint64_t& parsed) noexcept {
        if (text.empty() || text.size() > 19U) {
          return false;
        }
        std::uint64_t value = 0;
        for (const char c : text) {
          if (c < '0' || c > '9') {
            return false;
          }
          value = value * 10U +
                  static_cast<std::uint64_t>(static_cast<unsigned char>(c) -
                                              static_cast<unsigned char>('0'));
        }
        parsed = value;
        return true;
      };

      constexpr std::string_view valid[] = {
          "0000000000000000", "0000000000000001", "0000000000009999",
          "0000000000010000", "0000000100000000", "1000000000000000",
          "1234567890123456", "9999999999999998", "9999999999999999",
          "00000000000000000", "00000000000000001", "00000000000000010",
          "01234567890123456", "12345678901234567", "99999999999999999",
          "000000000000000001", "000000000000000010", "123456789012345678",
          "999999999999999999", "0000000000000000001",
          "1000000000000000000", "1234567890123456789",
          "9223372036854775807", "9223372036854775808",
          "9999999999999999999"};
      for (const std::string_view text : valid) {
        std::uint64_t expected = 0;
        check(reference(text, expected), "reference accepts valid text");
        check_parse_u64_case(text, true, expected);
      }

      constexpr std::string_view invalid[] = {
          "", "1234567890123456x", "x1234567890123456",
          "-1234567890123456", "+1234567890123456",
          " 123456789012345", "123456789012345 ", "123456789012345.6",
          "1234567890123456\n", "18446744073709551615",
          "18446744073709551616", "99999999999999999999"};
      for (const std::string_view text : invalid) {
        check_parse_u64_case(text, false, 0);
      }

      constexpr char bad_chars[] = {
          '/', ':', ';', 'a', 'Z', ' ', '+', '-', '.', '\0',
          static_cast<char>(0x80), static_cast<char>(0xFF)};
      for (std::size_t position = 0; position < 16U; ++position) {
        for (const char bad : bad_chars) {
          std::string text = "1234567890123456";
          text[position] = bad;
          check_parse_u64_case(text, false, 0);
        }
      }

      check_parse_i64_case("0001234567890123456", true,
                           1234567890123456LL);
      check_parse_i64_case("-0001234567890123456", true,
                           -1234567890123456LL);
      check_parse_i64_case("-0000000000000000", true, 0);
      check_parse_i64_case("-0000000000000001", true, -1);
      check_parse_i64_case("-9223372036854775808", true,
                           std::numeric_limits<std::int64_t>::min());
      check_parse_i64_case("-9223372036854775809", false, 0);
      check_parse_i64_case("9223372036854775807", true,
                           std::numeric_limits<std::int64_t>::max());
      check_parse_i64_case("9223372036854775808", false, 0);
      check_parse_i64_case("-1000000000000000000", true,
                           -1000000000000000000LL);
      check_parse_i64_case("9999999999999999999", false, 0);

#if defined(__SSE2__)
      const std::string sixteen = "1234567890123456";
      std::uint64_t packed = 0xDEADBEEFULL;
      check(reflect::simd::detail::parse_u64_digits_16_sse2(
                sixteen.data(), packed),
            "packed sixteen digit parse");
      check_eq(packed, std::uint64_t{1234567890123456ULL});
      const std::string zeros16(16U, '0');
      check(reflect::simd::detail::parse_u64_digits_16_sse2(
                zeros16.data(), packed),
            "packed all-zero parse");
      check_eq(packed, std::uint64_t{0});
      const std::string nines16(16U, '9');
      check(reflect::simd::detail::parse_u64_digits_16_sse2(
                nines16.data(), packed),
            "packed all-nine parse");
      check_eq(packed, std::uint64_t{9999999999999999ULL});
      const std::string ones16(16U, '1');
      check(reflect::simd::detail::parse_u64_digits_16_sse2(
                ones16.data(), packed),
            "packed all-one parse");
      check_eq(packed, std::uint64_t{1111111111111111ULL});
      for (std::size_t position = 0; position < 16U; ++position) {
        for (const char bad : bad_chars) {
          std::string text = sixteen;
          text[position] = bad;
          std::uint64_t untouched = 0x5A5A5A5A5A5A5A5AULL;
          check(!reflect::simd::detail::parse_u64_digits_16_sse2(
                    text.data(), untouched),
                "packed rejects non-digit");
          check_eq(untouched, std::uint64_t{0x5A5A5A5A5A5A5A5AULL});
        }
      }
#if defined(__unix__) || defined(__APPLE__)
      for (const char* text :
           {"0000000000000001", "9999999999999999",
            "1234567890123456"}) {
        const std::string_view view{text};
        page_guard_buffer guarded16(view);
        if (!guarded16.valid()) {
          continue;
        }
        std::uint64_t value = 0;
        check(reflect::simd::detail::parse_u64_digits_16_sse2(
                  guarded16.data(), value),
              "page-guarded packed parse");
        std::uint64_t expected = 0;
        check(reference(view, expected), "reference page value");
        check_eq(value, expected);
      }
#endif
#endif
    }};

// @test simd.avx2.classify_boundaries
[[maybe_unused]] static const registrar test_simd_avx2_classify_boundaries{
    "simd.avx2.classify_boundaries", [] {
      override_scope scope;
      constexpr std::array<std::size_t, 16> positions{
          0U, 1U, 7U, 8U, 15U, 16U, 17U, 23U, 24U, 31U, 32U, 33U, 47U,
          48U, 49U, 63U};
      constexpr std::array<unsigned char, 16> specials{
          0x00U, 0x1AU, 0x1FU, 0x20U, static_cast<unsigned char>('\t'),
          static_cast<unsigned char>('\n'),
          static_cast<unsigned char>('\r'),
          static_cast<unsigned char>(','),
          static_cast<unsigned char>(':'),
          static_cast<unsigned char>('{'),
          static_cast<unsigned char>('}'),
          static_cast<unsigned char>('"'),
          static_cast<unsigned char>('\\'),
          static_cast<unsigned char>('0'),
          static_cast<unsigned char>('9'),
          static_cast<unsigned char>(0xFFU)};
      for (isa candidate : kAllIsas) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (const unsigned char byte : specials) {
          for (const std::size_t position : positions) {
            std::string block(64U, 'a');
            block[position] = static_cast<char>(byte);
            const block_masks expected = reference_prefix(block.data(), 64U);
            check_masks(classify_block(block.data()), expected,
                        "boundary byte classification");
            check_masks(direct_classify(candidate, block.data()), expected,
                        "boundary byte direct classification");
          }
        }
        std::string mixed = special_mix_block();
        for (const std::size_t position : positions) {
          mixed[position] = static_cast<char>(0x1AU);
          const block_masks expected = reference_prefix(mixed.data(), 64U);
          check_masks(classify_block(mixed.data()), expected,
                      "control false positive boundary");
        }
      }

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
      if (is_isa_supported(isa::avx2)) {
        check(set_isa_override(isa::avx2), "select avx2 for block batch");
        std::vector<std::string> blocks;
        for (std::uint64_t seed = 0; seed < 5U; ++seed) {
          blocks.push_back(random_block(seed * 977ULL + 31ULL));
        }
        std::string batch(blocks.size() * 64U, '\0');
        for (std::size_t index = 0; index < blocks.size(); ++index) {
          std::memcpy(batch.data() + index * 64U, blocks[index].data(), 64U);
        }
        std::vector<block_masks> output(blocks.size());
        reflect::simd::classify_blocks(batch.data(), blocks.size(),
                                       output.data());
        for (std::size_t index = 0; index < blocks.size(); ++index) {
          const block_masks expected =
              reference_prefix(blocks[index].data(), 64U);
          check_masks(output[index], expected, "avx2 block batch");
          check_masks(
              reflect::simd::detail::classify_block_avx2(
                  blocks[index].data()),
              expected, "avx2 direct block batch");
        }
        reflect::simd::classify_blocks(batch.data(), 0U, nullptr);
      }
#endif
    }};

// @test simd.avx2.whitespace_512_boundaries
[[maybe_unused]] static const registrar test_simd_avx2_whitespace_512_boundaries{
    "simd.avx2.whitespace_512_boundaries", [] {
      override_scope scope;
      const auto reference_ws = [](std::string_view text,
                                   std::size_t pos) noexcept {
        while (pos < text.size()) {
          const char ch = text[pos];
          if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') {
            break;
          }
          ++pos;
        }
        return pos;
      };
      constexpr std::array<char, 4> cycle{' ', '\t', '\n', '\r'};
      constexpr std::size_t lengths[] = {
          511U, 512U, 513U, 544U, 575U, 576U, 577U,
          767U, 768U, 769U, 1023U, 1024U, 1025U, 1535U, 1536U, 2048U};
      constexpr std::size_t stops[] = {
          0U,   1U,   31U,  32U,  33U,  255U, 256U, 257U,
          510U, 511U, 512U, 513U, 514U, 543U, 544U, 545U,
          575U, 576U, 577U, 1023U, 1024U};
      for (isa candidate : {isa::swar, isa::sse2, isa::avx2}) {
        if (!is_isa_supported(candidate)) {
          continue;
        }
        check(set_isa_override(candidate), "set supported isa");
        for (const std::size_t length : lengths) {
          std::string whitespace(length, ' ');
          for (std::size_t index = 0; index < whitespace.size(); ++index) {
            whitespace[index] = cycle[index % cycle.size()];
          }
          guarded_buffer all(whitespace, 16U, 16U);
          const std::string_view all_view{all.data(), all.size()};
          check_eq(skip_whitespace(all_view, 0U), length);
          check_eq(skip_whitespace(all_view, 1U), length);
          check_eq(skip_whitespace(all_view, length), length);
          check_eq(skip_whitespace(all_view, length + 9U), length);
          check(all.guards_intact(), "long whitespace guards");
          for (const std::size_t cut : stops) {
            if (cut >= length) {
              continue;
            }
            std::string stopped = whitespace;
            stopped[cut] = 'x';
            guarded_buffer cut_buffer(stopped, 16U, 16U);
            const std::string_view cut_view{cut_buffer.data(),
                                            cut_buffer.size()};
            check_eq(skip_whitespace(cut_view, 0U),
                     reference_ws(cut_view, 0U));
            check_eq(skip_whitespace(cut_view, 1U),
                     reference_ws(cut_view, 1U));
            check(cut_buffer.guards_intact(), "stopped whitespace guards");
          }
          std::string last_stopped = whitespace;
          last_stopped[length - 1U] = 'y';
          const std::string_view last_view{last_stopped};
          check_eq(skip_whitespace(last_view, 0U),
                   reference_ws(last_view, 0U));
        }
      }
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
      if (is_isa_supported(isa::avx2)) {
        check(set_isa_override(isa::avx2), "select avx2 whitespace");
        for (const std::size_t length : {512U, 1024U, 1536U, 2048U}) {
          std::string all(length, '\t');
          check_eq(reflect::simd::detail::skip_whitespace_avx2(all, 0U),
                   length);
          std::string stopped(length, ' ');
          stopped[length - 1U] = 'q';
          check_eq(reflect::simd::detail::skip_whitespace_avx2(stopped, 0U),
                   length - 1U);
          std::string late(length, '\r');
          if (length > 513U) {
            late[513U] = 'q';
            check_eq(reflect::simd::detail::skip_whitespace_avx2(late, 0U),
                     std::size_t{513U});
          }
        }
      }
#endif
    }};

// @test simd.sse2_avx2.equivalence
[[maybe_unused]] static const registrar test_simd_sse2_avx2_equivalence{
    "simd.sse2_avx2.equivalence", [] {
      override_scope scope;
      if (!is_isa_supported(isa::sse2) || !is_isa_supported(isa::avx2)) {
        return;
      }
      std::vector<std::string> blocks;
      blocks.push_back(special_mix_block());
      for (std::uint64_t seed = 0; seed < 12U; ++seed) {
        blocks.push_back(random_block(seed * 131ULL + 17ULL));
      }
      for (const unsigned int byte :
           {0x00U, 0x01U, 0x1AU, 0x1FU, 0x20U, 0x22U, 0x5CU, 0x7FU, 0x80U,
            0xFFU}) {
        std::string block(64U, 'a');
        for (const std::size_t position :
             {0U, 15U, 16U, 31U, 32U, 47U, 48U, 63U}) {
          block[position] =
              static_cast<char>(static_cast<unsigned char>(byte));
        }
        blocks.push_back(block);
      }
      for (const std::string& block : blocks) {
        check(set_isa_override(isa::sse2), "select sse2");
        const block_masks sse = classify_block(block.data());
        const block_masks sse_direct = direct_classify(isa::sse2, block.data());
        check(set_isa_override(isa::avx2), "select avx2");
        const block_masks avx = classify_block(block.data());
        const block_masks avx_direct = direct_classify(isa::avx2, block.data());
        const block_masks expected = reference_prefix(block.data(), 64U);
        check_masks(sse, expected, "sse2 classify equivalence");
        check_masks(sse_direct, expected, "sse2 direct equivalence");
        check_masks(avx, expected, "avx2 classify equivalence");
        check_masks(avx_direct, expected, "avx2 direct equivalence");
        check_masks(sse, avx, "classify sse2/avx2 parity");
      }

      const auto reference_ws = [](std::string_view text,
                                   std::size_t pos) noexcept {
        if (pos >= text.size()) {
          return text.size();
        }
        while (pos < text.size()) {
          const char ch = text[pos];
          if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') {
            break;
          }
          ++pos;
        }
        return pos;
      };
      constexpr std::array<char, 4> cycle{' ', '\t', '\n', '\r'};
      for (const std::size_t length :
           {0U, 1U, 7U, 8U, 31U, 32U, 33U, 63U, 64U, 65U, 127U, 128U,
            129U, 255U, 256U, 257U, 511U, 512U, 513U, 514U, 768U, 1024U,
            1025U}) {
        std::string whitespace(length, ' ');
        for (std::size_t index = 0; index < whitespace.size(); ++index) {
          whitespace[index] = cycle[index % cycle.size()];
        }
        std::string stopped = whitespace;
        if (!stopped.empty()) {
          stopped[stopped.size() / 2U] = 'x';
        }
        for (const std::string& input : {whitespace, stopped}) {
          const std::string_view view{input};
          check(set_isa_override(isa::sse2), "select sse2 whitespace");
          const std::size_t sse = skip_whitespace(view, 0U);
          check(set_isa_override(isa::avx2), "select avx2 whitespace");
          const std::size_t avx = skip_whitespace(view, 0U);
          check_eq(sse, reference_ws(view, 0U));
          check_eq(avx, sse);
          check_eq(skip_whitespace(view, 1U), reference_ws(view, 1U));
        }
      }
    }};
