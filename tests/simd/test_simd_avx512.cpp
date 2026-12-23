#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#endif

import reflect.simd;
import reflect.test.harness;

using reflect::simd::active_isa;
using reflect::simd::block_masks;
using reflect::simd::classify_block;
using reflect::simd::classify_tail;
using reflect::simd::clear_isa_override;
using reflect::simd::isa;
using reflect::simd::is_isa_supported;
using reflect::simd::scan_plain_run;
using reflect::simd::set_isa_override;
using reflect::simd::skip_whitespace;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::registrar;

namespace {

bool avx512_available() {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
  return is_isa_supported(isa::avx512);
#else
  return false;
#endif
}

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
std::uint64_t mix_hash(std::uint64_t seed, std::uint64_t value) noexcept {
  seed ^= value + 0x9E3779B97F4A7C15ULL + (seed << 6) + (seed >> 2);
  return seed;
}

std::uint64_t mix_masks(std::uint64_t seed, const block_masks& masks) noexcept {
  seed = mix_hash(seed, masks.whitespace);
  seed = mix_hash(seed, masks.structural);
  seed = mix_hash(seed, masks.quote);
  seed = mix_hash(seed, masks.backslash);
  seed = mix_hash(seed, masks.control);
  seed = mix_hash(seed, masks.non_ascii);
  return mix_hash(seed, masks.digits);
}

std::uint64_t prefix_bits(std::size_t count) noexcept {
  if (count >= 64) {
    return ~std::uint64_t{0};
  }
  if (count == 0) {
    return 0;
  }
  return (std::uint64_t{1} << count) - 1;
}

block_masks reference_prefix(const char* data, std::size_t size) noexcept {
  block_masks masks;
  const std::size_t limit = size < 64 ? size : 64;
  for (std::size_t index = 0; index < limit; ++index) {
    const unsigned char byte = static_cast<unsigned char>(data[index]);
    const std::uint64_t bit = std::uint64_t{1} << index;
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

bool plain_byte(unsigned char byte) noexcept {
  return byte >= 0x20U && byte < 0x80U && byte != '"' && byte != '\\';
}

bool whitespace_byte(unsigned char byte) noexcept {
  return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r';
}

std::size_t reference_scan_plain(std::string_view text,
                                 std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  while (pos < size) {
    const unsigned char byte = static_cast<unsigned char>(text[pos]);
    if (!plain_byte(byte)) {
      return pos;
    }
    ++pos;
  }
  return size;
}

std::size_t reference_skip_whitespace(std::string_view text,
                                      std::size_t pos) noexcept {
  const std::size_t size = text.size();
  if (pos >= size) {
    return size;
  }
  while (pos < size &&
         whitespace_byte(static_cast<unsigned char>(text[pos]))) {
    ++pos;
  }
  return pos;
}

std::string random_block(std::uint64_t seed) {
  std::string result(64, '\0');
  std::uint64_t state = seed;
  for (std::size_t index = 0; index < 64; ++index) {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    result[index] =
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
  block.push_back('\x1b');
  block.push_back('\x0c');
  block.push_back('\x7f');
  block.push_back('\x80');
  block.push_back('\xff');
  while (block.size() < 64) {
    block.push_back('a');
  }
  block.resize(64);
  return block;
}

std::vector<std::string> build_blocks() {
  std::vector<std::string> blocks;
  blocks.reserve(600);
  for (std::size_t offset = 0; offset < 256; ++offset) {
    std::string block(64, '\0');
    for (std::size_t index = 0; index < 64; ++index) {
      block[index] = static_cast<char>(
          static_cast<unsigned char>((offset + index) & 0xFFU));
    }
    blocks.push_back(std::move(block));
  }
  for (unsigned int byte = 0; byte < 256; ++byte) {
    blocks.push_back(
        std::string(64, static_cast<char>(static_cast<unsigned char>(byte))));
  }
  blocks.push_back(special_mix_block());
  for (std::uint64_t seed = 0; seed < 32; ++seed) {
    blocks.push_back(random_block(seed * 0x9E3779B97F4A7C15ULL + 11ULL));
  }
  return blocks;
}

std::string random_mixed_string(std::uint64_t seed, std::size_t length) {
  static constexpr std::array<unsigned char, 12> kAlphabet{
      'a', 'b', 'Z', '0', '9', '~', ' ', '\t', '"', '\\', 0x01, 0x80};
  std::string result(length, '\0');
  std::uint64_t state = seed;
  for (std::size_t index = 0; index < length; ++index) {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    const unsigned char byte = kAlphabet[(state >> 32) % kAlphabet.size()];
    result[index] = static_cast<char>(byte);
  }
  return result;
}

void fill_whitespace(std::string& text, std::uint64_t seed) {
  static constexpr std::array<char, 4> kWhitespace{' ', '\t', '\n', '\r'};
  std::uint64_t state = seed;
  for (char& character : text) {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    character = kWhitespace[(state >> 32) % kWhitespace.size()];
  }
}
#endif

struct override_scope {
  override_scope() { clear_isa_override(); }
  ~override_scope() { clear_isa_override(); }
  override_scope(const override_scope&) = delete;
  override_scope& operator=(const override_scope&) = delete;
};

#if defined(__unix__) || defined(__APPLE__)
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

}  // namespace

// @test simd.avx512.developer_gate
[[maybe_unused]] static const registrar test_simd_avx512_developer_gate{
    "simd.avx512.developer_gate", [] {
      override_scope scope;
      check(reflect::simd::best_isa() != isa::avx512,
            "avx512 is never auto-selected");
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
      const char* raw = std::getenv("REFLECT_ENABLE_AVX512");
      const bool dev_enabled =
          raw != nullptr && raw[0] == '1' && raw[1] == '\0';
      if (!dev_enabled) {
        check(!is_isa_supported(isa::avx512),
              "avx512 is gated off by default");
        check(!set_isa_override(isa::avx512),
              "avx512 override requires developer opt-in");
      } else if (avx512_available()) {
        check(is_isa_supported(isa::avx512),
              "avx512 available in developer mode");
        check(set_isa_override(isa::avx512),
              "avx512 override allowed in developer mode");
        check_eq(active_isa(), isa::avx512);
      }
      clear_isa_override();
      check(active_isa() != isa::avx512,
            "default runtime stays off avx512");
#endif
    }};

// @test simd.avx512.classify_differential
[[maybe_unused]] static const registrar test_simd_avx512_classify_differential{
    "simd.avx512.classify_differential", [] {
      if (!avx512_available()) {
        return;
      }
      override_scope scope;
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
      const std::vector<std::string> blocks = build_blocks();
      const bool has_avx2 = is_isa_supported(isa::avx2);
      check(set_isa_override(isa::avx512), "set avx512 override");
      check_eq(active_isa(), isa::avx512);
      std::uint64_t checksum_avx512 = 0x5125125125125125ULL;
      std::uint64_t checksum_avx2 = 0x5125125125125125ULL;
      for (const std::string& block : blocks) {
        const block_masks expected = reference_prefix(block.data(), 64);

        const block_masks direct =
            reflect::simd::detail::classify_block_avx512(block.data());
        check_masks(direct, expected, "direct avx512 classify");
        const block_masks dispatched = classify_block(block.data());
        check_masks(dispatched, expected, "dispatched avx512 classify");
        check_masks(dispatched, direct, "dispatched matches direct");
        checksum_avx512 = mix_masks(checksum_avx512, dispatched);

        if (has_avx2) {
          const block_masks avx2 =
              reflect::simd::detail::classify_block_avx2(block.data());
          check_masks(avx2, expected, "direct avx2 classify");
          check_masks(avx2, dispatched, "avx2 matches avx512 classify");
          checksum_avx2 = mix_masks(checksum_avx2, avx2);
        }
      }
      if (has_avx2) {
        check_eq(checksum_avx512, checksum_avx2);
        check(set_isa_override(isa::avx2), "set avx2 override");
        std::uint64_t dispatched_avx2 = 0x5125125125125125ULL;
        for (const std::string& block : blocks) {
          dispatched_avx2 =
              mix_masks(dispatched_avx2, classify_block(block.data()));
        }
        check_eq(dispatched_avx2, checksum_avx512);
      }
      check(set_isa_override(isa::avx512), "restore avx512 override");

      // Unaligned loads at several byte offsets, with guard bytes around the
      // 64-byte block.
      std::vector<std::string> unaligned_blocks{special_mix_block(),
                                                random_block(0x1234ULL)};
      for (const std::string& block : blocks) {
        if (unaligned_blocks.size() >= 12) {
          break;
        }
        if (unaligned_blocks.size() < 6) {
          unaligned_blocks.push_back(block);
        }
      }
      for (const std::string& block : unaligned_blocks) {
        for (std::size_t shift = 0; shift < 64; shift += 9) {
          std::vector<char> storage(64 + 128, static_cast<char>(0xA5));
          char* const payload = storage.data() + 32 + shift;
          std::memcpy(payload, block.data(), 64);
          const block_masks expected = reference_prefix(payload, 64);
          check_masks(classify_block(payload), expected, "unaligned classify");
          check(payload[-1] == static_cast<char>(0xA5) &&
                    payload[64] == static_cast<char>(0xA5),
                "unaligned guard bytes intact");
        }
      }
#endif
    }};

// @test simd.avx512.classify_tail_differential
[[maybe_unused]] static const registrar test_simd_avx512_classify_tail{
    "simd.avx512.classify_tail_differential", [] {
      if (!avx512_available()) {
        return;
      }
      override_scope scope;
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
      check(set_isa_override(isa::avx512), "set avx512 override");
      const bool has_avx2 = is_isa_supported(isa::avx2);
      std::string compact_pattern = "0123456789,:[]{}\"\\ \t\r\n\x01\x80";
      compact_pattern.resize(64, 'a');
      const std::array<std::string, 4> patterns{
          special_mix_block(), random_block(0x123456789ABCDEF0ULL),
          std::string(64, '\xFF'), compact_pattern};
      std::uint64_t checksum_avx512 = 0x1111111111111111ULL;
      std::uint64_t checksum_avx2 = 0x1111111111111111ULL;
      for (const std::string& pattern : patterns) {
        for (std::size_t size = 0; size <= 64; ++size) {
          const std::string payload = pattern.substr(0, size);
          const block_masks expected = reference_prefix(pattern.data(), size);
          const block_masks actual = classify_tail(payload.data(), size);
          check_masks(actual, expected, "avx512 classify_tail");
          const std::uint64_t keep = prefix_bits(size);
          check_eq(actual.whitespace & ~keep, std::uint64_t{0});
          check_eq(actual.structural & ~keep, std::uint64_t{0});
          check_eq(actual.quote & ~keep, std::uint64_t{0});
          check_eq(actual.backslash & ~keep, std::uint64_t{0});
          check_eq(actual.control & ~keep, std::uint64_t{0});
          check_eq(actual.non_ascii & ~keep, std::uint64_t{0});
          check_eq(actual.digits & ~keep, std::uint64_t{0});
          checksum_avx512 = mix_masks(checksum_avx512, actual);
          if (has_avx2) {
            check(set_isa_override(isa::avx2), "set avx2 override");
            const block_masks avx2 = classify_tail(payload.data(), size);
            check_masks(avx2, expected, "avx2 classify_tail");
            checksum_avx2 = mix_masks(checksum_avx2, avx2);
            check(set_isa_override(isa::avx512), "set avx512 override");
          }
        }
      }
      if (has_avx2) {
        check_eq(checksum_avx512, checksum_avx2);
      }
      check_masks(classify_tail(nullptr, 0), block_masks{}, "empty tail");
#endif
    }};

// @test simd.avx512.scan_plain_differential
[[maybe_unused]] static const registrar test_simd_avx512_scan_plain_differential{
    "simd.avx512.scan_plain_differential", [] {
      if (!avx512_available()) {
        return;
      }
      override_scope scope;
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
      check(set_isa_override(isa::avx512), "set avx512 override");
      const bool has_avx2 = is_isa_supported(isa::avx2);
      std::uint64_t checksum_avx512 = 0x2222222222222222ULL;
      std::uint64_t checksum_avx2 = 0x2222222222222222ULL;

      for (unsigned int byte = 0; byte < 256; ++byte) {
        for (std::size_t position :
             {std::size_t{0}, std::size_t{1}, std::size_t{63},
              std::size_t{64}, std::size_t{65}}) {
          std::string text(position + 1, 'a');
          text[position] =
              static_cast<char>(static_cast<unsigned char>(byte));
          const std::size_t expected = reference_scan_plain(text, 0);
          const std::size_t actual = scan_plain_run(text, 0);
          check_eq(actual, expected);
          checksum_avx512 = mix_hash(checksum_avx512, actual);
          if (has_avx2) {
            check(set_isa_override(isa::avx2), "set avx2 override");
            const std::size_t avx2 = scan_plain_run(text, 0);
            check_eq(avx2, expected);
            checksum_avx2 = mix_hash(checksum_avx2, avx2);
            check(set_isa_override(isa::avx512), "set avx512 override");
          }
        }
      }

      for (std::size_t length :
           {std::size_t{0}, std::size_t{1}, std::size_t{63},
            std::size_t{64}, std::size_t{65}, std::size_t{127},
            std::size_t{128}, std::size_t{129}, std::size_t{200},
            std::size_t{300}}) {
        std::string text(length, 'a');
        check_eq(scan_plain_run(text, 0), reference_scan_plain(text, 0));
        if (length > 0) {
          text[length - 1] = '\\';
          check_eq(scan_plain_run(text, 0), reference_scan_plain(text, 0));
        }
      }

      for (std::uint64_t seed = 0; seed < 32; ++seed) {
        const std::size_t length =
            static_cast<std::size_t>((seed * 37ULL) % 260ULL);
        const std::string text = random_mixed_string(seed, length);
        for (std::size_t pos :
             {std::size_t{0}, std::size_t{1}, std::size_t{63},
              std::size_t{64}, std::size_t{65}, text.size(),
              text.size() + 5}) {
          const std::size_t expected = reference_scan_plain(text, pos);
          const std::size_t actual = scan_plain_run(text, pos);
          check_eq(actual, expected);
          checksum_avx512 = mix_hash(checksum_avx512, actual);
          if (has_avx2) {
            check(set_isa_override(isa::avx2), "set avx2 override");
            const std::size_t avx2 = scan_plain_run(text, pos);
            check_eq(avx2, expected);
            checksum_avx2 = mix_hash(checksum_avx2, avx2);
            check(set_isa_override(isa::avx512), "set avx512 override");
          }
        }
      }
      if (has_avx2) {
        check_eq(checksum_avx512, checksum_avx2);
      }
      const std::string direct_text = "plain text \" with escape";
      check_eq(reflect::simd::detail::scan_plain_run_avx512(direct_text, 0),
               reference_scan_plain(direct_text, 0));
#endif
    }};

// @test simd.avx512.whitespace_differential
[[maybe_unused]] static const registrar test_simd_avx512_whitespace_differential{
    "simd.avx512.whitespace_differential", [] {
      if (!avx512_available()) {
        return;
      }
      override_scope scope;
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
      check(set_isa_override(isa::avx512), "set avx512 override");
      const bool has_avx2 = is_isa_supported(isa::avx2);
      std::uint64_t checksum_avx512 = 0x3333333333333333ULL;
      std::uint64_t checksum_avx2 = 0x3333333333333333ULL;

      for (unsigned int byte = 0; byte < 256; ++byte) {
        for (std::size_t position :
             {std::size_t{0}, std::size_t{1}, std::size_t{63},
              std::size_t{64}, std::size_t{65}}) {
          std::string text(position + 1, ' ');
          text[position] =
              static_cast<char>(static_cast<unsigned char>(byte));
          const std::size_t expected = reference_skip_whitespace(text, 0);
          const std::size_t actual = skip_whitespace(text, 0);
          check_eq(actual, expected);
          checksum_avx512 = mix_hash(checksum_avx512, actual);
          if (has_avx2) {
            check(set_isa_override(isa::avx2), "set avx2 override");
            const std::size_t avx2 = skip_whitespace(text, 0);
            check_eq(avx2, expected);
            checksum_avx2 = mix_hash(checksum_avx2, avx2);
            check(set_isa_override(isa::avx512), "set avx512 override");
          }
        }
      }

      for (std::size_t length :
           {std::size_t{0}, std::size_t{1}, std::size_t{63},
            std::size_t{64}, std::size_t{65}, std::size_t{127},
            std::size_t{128}, std::size_t{129}, std::size_t{200}}) {
        std::string text(length, '\0');
        fill_whitespace(text, length * 13ULL + 7ULL);
        for (std::size_t pos :
             {std::size_t{0}, std::size_t{1}, length, length + 2}) {
          check_eq(skip_whitespace(text, pos),
                   reference_skip_whitespace(text, pos));
        }
        if (length > 0) {
          text[length - 1] = 'x';
          check_eq(skip_whitespace(text, 0),
                   reference_skip_whitespace(text, 0));
        }
      }

      for (std::uint64_t seed = 0; seed < 32; ++seed) {
        const std::size_t length =
            static_cast<std::size_t>((seed * 53ULL + 17ULL) % 230ULL);
        std::string text(length, '\0');
        fill_whitespace(text, seed * 11ULL + 1ULL);
        if (!text.empty() && (seed % 2ULL) == 0ULL) {
          text[(seed * 29ULL) % length] = 'x';
        }
        for (std::size_t pos :
             {std::size_t{0}, std::size_t{1}, std::size_t{63},
              std::size_t{64}, std::size_t{65}, length, length + 3}) {
          const std::size_t expected = reference_skip_whitespace(text, pos);
          const std::size_t actual = skip_whitespace(text, pos);
          check_eq(actual, expected);
          checksum_avx512 = mix_hash(checksum_avx512, actual);
          if (has_avx2) {
            check(set_isa_override(isa::avx2), "set avx2 override");
            const std::size_t avx2 = skip_whitespace(text, pos);
            check_eq(avx2, expected);
            checksum_avx2 = mix_hash(checksum_avx2, avx2);
            check(set_isa_override(isa::avx512), "set avx512 override");
          }
        }
      }
      if (has_avx2) {
        check_eq(checksum_avx512, checksum_avx2);
      }
      const std::string direct_text = "\t\n\r rest";
      check_eq(reflect::simd::detail::skip_whitespace_avx512(direct_text, 0),
               reference_skip_whitespace(direct_text, 0));
#endif
    }};

// @test simd.avx512.page_guard
[[maybe_unused]] static const registrar test_simd_avx512_page_guard{
    "simd.avx512.page_guard", [] {
      if (!avx512_available()) {
        return;
      }
#if (defined(__unix__) || defined(__APPLE__)) && \
    (defined(__x86_64__) || defined(_M_X64))
      override_scope scope;
      check(set_isa_override(isa::avx512), "set avx512 override");
      static constexpr std::array<char, 12> kCycle{
          ' ', '\t', '"', '\\', ',', ':', '0', '1', '2', '3', '\x01',
          '\x80'};
      for (std::size_t size = 0; size <= 64; ++size) {
        std::string payload(size, '\0');
        for (std::size_t index = 0; index < size; ++index) {
          payload[index] = kCycle[index % kCycle.size()];
        }
        page_guard_buffer guarded(payload);
        if (!guarded.valid()) {
          return;
        }
        const std::string_view view{guarded.data(), size};
        check_masks(classify_tail(guarded.data(), size),
                    reference_prefix(payload.data(), size),
                    "page guarded classify_tail");
        check_eq(scan_plain_run(view, 0), reference_scan_plain(view, 0));
        check_eq(skip_whitespace(view, 0),
                 reference_skip_whitespace(view, 0));
      }
      const std::string block = special_mix_block();
      page_guard_buffer guarded_block(block);
      if (guarded_block.valid()) {
        check_masks(classify_block(guarded_block.data()),
                    reference_prefix(block.data(), 64),
                    "page guarded classify_block");
      }
#endif
    }};

// @test simd.avx512.checksum_matches_avx2
[[maybe_unused]] static const registrar test_simd_avx512_checksum_matches_avx2{
    "simd.avx512.checksum_matches_avx2", [] {
      if (!avx512_available()) {
        return;
      }
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || \
    defined(_M_IX86)
      override_scope scope;
      const bool has_avx2 = is_isa_supported(isa::avx2);
      const std::vector<std::string> blocks = build_blocks();
      const std::string tail_source = special_mix_block();

      auto run_checksum = [&](isa selected) -> std::uint64_t {
        check(set_isa_override(selected), "set checksum isa");
        check_eq(active_isa(), selected);
        std::uint64_t checksum = 0xC0FFEE123456789ULL;
        for (const std::string& block : blocks) {
          checksum = mix_masks(checksum, classify_block(block.data()));
          checksum = mix_hash(checksum, scan_plain_run(block, 0));
          checksum = mix_hash(checksum, skip_whitespace(block, 0));
        }
        const std::string ws_run = " \t\r\n \t\n\r plain";
        checksum = mix_hash(checksum, skip_whitespace(ws_run, 0));
        checksum = mix_hash(checksum, scan_plain_run(ws_run, 0));
        for (std::size_t length = 0; length <= 64; ++length) {
          const std::string tail = tail_source.substr(0, length);
          checksum = mix_masks(checksum, classify_tail(tail.data(), length));
        }
        return checksum;
      };

      const std::uint64_t avx512_checksum = run_checksum(isa::avx512);
      if (has_avx2) {
        const std::uint64_t avx2_checksum = run_checksum(isa::avx2);
        check_eq(avx512_checksum, avx2_checksum);
      }
      check(set_isa_override(isa::swar), "set swar override");
      const std::uint64_t swar_checksum = run_checksum(isa::swar);
      check_eq(avx512_checksum, swar_checksum);
      std::uint64_t direct_checksum = 0xC0FFEE123456789ULL;
      for (const std::string& block : blocks) {
        direct_checksum = mix_masks(
            direct_checksum,
            reflect::simd::detail::classify_block_avx512(block.data()));
      }
      check(direct_checksum != 0, "direct avx512 checksum computed");
#endif
    }};
