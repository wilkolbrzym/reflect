#include "bench_common.hpp"

#include <charconv>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

import reflect;

namespace bench {
namespace {

bool parse_positive_int(std::string_view text, int& out) {
  if (text.empty()) {
    return false;
  }
  int value = 0;
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc{} || ptr != text.data() + text.size() || value <= 0) {
    return false;
  }
  out = value;
  return true;
}

bool parse_nonnegative_int(std::string_view text, int& out) {
  if (text.empty()) {
    return false;
  }
  int value = 0;
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc{} || ptr != text.data() + text.size() || value < 0) {
    return false;
  }
  out = value;
  return true;
}

bool parse_positive_size(std::string_view text, std::size_t& out) {
  if (text.empty()) {
    return false;
  }
  std::size_t value = 0;
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc{} || ptr != text.data() + text.size() || value == 0) {
    return false;
  }
  out = value;
  return true;
}

void append_record_object(std::string& payload, int index) {
  payload += "{\"id\":";
  payload += std::to_string(index);
  payload += ",\"name\":\"user";
  payload += std::to_string(index);
  payload += "\",\"active\":";
  payload += (index % 2 == 0) ? "true" : "false";
  payload += ",\"score\":";
  const int whole = index % 100;
  const int hundredths = (index * 7) % 100;
  payload += std::to_string(whole);
  payload.push_back('.');
  payload.push_back(static_cast<char>('0' + (hundredths / 10)));
  payload.push_back(static_cast<char>('0' + (hundredths % 10)));
  payload.push_back('}');
}

std::string generate_records(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 256);
  payload.push_back('[');
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    append_record_object(payload, index);
    ++index;
  }
  payload.push_back(']');
  return payload;
}

std::string generate_strings(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload.push_back('[');
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    payload += "{\"key\":\"k";
    payload += std::to_string(index);
    payload += "\",\"value\":";
    switch (index % 4) {
      case 0:
        payload +=
            "\"plain-ascii-text-without-escapes-0123456789-"
            "abcdefghijklmnopqrstuvwxyz\"";
        break;
      case 1:
        payload += "\"line one\\nline two\\tquote: \\\" slash: \\\\ end\"";
        break;
      case 2:
        payload += "\"utf8-caf\xC3\xA9-euro-\xE2\x82\xAC-cjk-\xE4\xB8\xAD\"";
        break;
      default:
        payload += "\"escaped-unicode-\\u00e9-\\u20ac-end\"";
        break;
    }
    payload += ",\"repeat\":\"short\"}";
    ++index;
  }
  payload.push_back(']');
  return payload;
}

std::string generate_numbers(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload.push_back('[');
  int index = 0;
  bool first = true;
  auto push_separator = [&payload, &first]() {
    if (!first) {
      payload.push_back(',');
    }
    first = false;
  };
  while (payload.size() < target_bytes) {
    push_separator();
    payload += std::to_string(index);
    push_separator();
    payload += std::to_string(-static_cast<long long>(index) * 7919LL);
    push_separator();
    payload += std::to_string(static_cast<long long>(index) * 1000003LL);
    push_separator();
    payload += std::to_string(index % 1000);
    payload.push_back('.');
    const int decimals = (index * 13) % 100;
    payload.push_back(static_cast<char>('0' + (decimals / 10)));
    payload.push_back(static_cast<char>('0' + (decimals % 10)));
    push_separator();
    if (index % 2 == 0) {
      payload += "1.25e+10";
    } else {
      payload += "-6.02e-23";
    }
    ++index;
  }
  payload.push_back(']');
  return payload;
}

std::string generate_nested(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload.push_back('[');
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    payload += "{\"id\":";
    payload += std::to_string(index);
    payload += ",\"tags\":[\"alpha\",\"beta\",\"gamma\"],\"meta\":{";
    payload += "\"active\":";
    payload += (index % 3 == 0) ? "true" : "false";
    payload += ",\"scores\":[1.5,2.5,3.5],\"info\":{\"level\":";
    payload += std::to_string(index % 16);
    payload += ",\"label\":\"nested-node\"}}}";
    ++index;
  }
  payload.push_back(']');
  return payload;
}

}  // namespace

std::vector<std::string> supported_isas() {
  std::vector<std::string> names;
  const std::string_view candidates[] = {
      "swar", "sse2", "sse42", "avx2", "avx512", "neon"};
  for (const std::string_view name : candidates) {
    reflect::simd::isa parsed = reflect::simd::isa::swar;
    if (reflect::simd::parse_isa_name(name, parsed) &&
        reflect::simd::is_isa_supported(parsed)) {
      names.emplace_back(name);
    }
  }
  return names;
}

std::string compiler_info() {
#if defined(__clang__)
  return "Clang " __clang_version__;
#elif defined(__GNUC__)
  return "GCC " __VERSION__;
#elif defined(_MSC_VER)
  return "MSVC " + std::to_string(_MSC_VER);
#else
  return "unknown";
#endif
}

std::string build_type() {
#ifdef REFLECT_BENCH_BUILD_TYPE
  if constexpr (sizeof(REFLECT_BENCH_BUILD_TYPE) > 1) {
    return REFLECT_BENCH_BUILD_TYPE;
  }
#endif
#if defined(NDEBUG)
  return "Release";
#else
  return "Debug";
#endif
}

std::string target_arch() {
#if defined(__x86_64__) || defined(_M_X64)
  return "x86_64";
#elif defined(__aarch64__) || defined(_M_ARM64)
  return "aarch64";
#else
  return "unknown";
#endif
}

std::string active_isa_name() {
  return std::string{reflect::simd::isa_name(reflect::simd::active_isa())};
}

std::string run_label() {
  const char* raw = std::getenv("REFLECT_BENCH_LABEL");
  return raw == nullptr ? std::string{} : std::string{raw};
}

std::vector<std::string> payload_names() {
  return {"records", "strings", "numbers", "nested"};
}

std::string generate_payload(std::string_view name, std::size_t target_bytes) {
  if (name == "records") {
    return generate_records(target_bytes);
  }
  if (name == "strings") {
    return generate_strings(target_bytes);
  }
  if (name == "numbers") {
    return generate_numbers(target_bytes);
  }
  if (name == "nested") {
    return generate_nested(target_bytes);
  }
  return {};
}

int parse_common_args(int argc, char** argv, options& opts) {
  auto take_value = [&](std::string_view arg, std::string_view name, int& index,
                        std::string_view& value) -> int {
    if (arg == name) {
      if (index + 1 >= argc) {
        return -1;
      }
      value = argv[++index];
      return 1;
    }
    if (arg.size() > name.size() && arg.substr(0, name.size()) == name &&
        arg[name.size()] == '=') {
      value = arg.substr(name.size() + 1);
      return 1;
    }
    return 0;
  };

  for (int index = 1; index < argc; ++index) {
    const std::string_view arg = argv[index];
    std::string_view value;
    int status = 0;
    if (arg == "--json") {
      opts.json = true;
    } else if (arg == "--list-isas") {
      opts.list_isas = true;
    } else if (arg == "--help" || arg == "-h") {
      std::printf(
          "options: --json --isa <name|auto> --list-isas --iterations <n> "
          "--warmup <n> --bytes <n> --payload <name> --mode <name>\n");
      return 0;
    } else if ((status = take_value(arg, "--isa", index, value)) != 0) {
      if (status < 0) {
        std::fprintf(stderr, "error: --isa requires a value\n");
        return 1;
      }
      opts.isa = std::string{value};
    } else if ((status = take_value(arg, "--iterations", index, value)) != 0) {
      if (status < 0 || !parse_positive_int(value, opts.iterations)) {
        std::fprintf(stderr, "error: --iterations requires a positive integer\n");
        return 1;
      }
    } else if ((status = take_value(arg, "--warmup", index, value)) != 0) {
      if (status < 0 || !parse_nonnegative_int(value, opts.warmup)) {
        std::fprintf(stderr, "error: --warmup requires a non-negative integer\n");
        return 1;
      }
    } else if ((status = take_value(arg, "--bytes", index, value)) != 0) {
      if (status < 0 || !parse_positive_size(value, opts.bytes)) {
        std::fprintf(stderr, "error: --bytes requires a positive integer\n");
        return 1;
      }
    } else if ((status = take_value(arg, "--payload", index, value)) != 0) {
      if (status < 0) {
        std::fprintf(stderr, "error: --payload requires a value\n");
        return 1;
      }
      opts.payload = std::string{value};
    } else if ((status = take_value(arg, "--mode", index, value)) != 0) {
      if (status < 0) {
        std::fprintf(stderr, "error: --mode requires a value\n");
        return 1;
      }
      opts.mode = std::string{value};
    } else {
      std::fprintf(stderr, "error: unknown argument '%s'\n", argv[index]);
      return 1;
    }
  }

  if (opts.list_isas) {
    for (const std::string& name : supported_isas()) {
      std::printf("%s\n", name.c_str());
    }
    return 0;
  }

  if (!opts.isa.empty() && opts.isa != "auto") {
    reflect::simd::isa parsed = reflect::simd::isa::swar;
    if (!reflect::simd::parse_isa_name(opts.isa, parsed) ||
        !reflect::simd::set_isa_override(parsed)) {
      std::fprintf(stderr, "error: ISA '%s' is not supported on this platform\n",
                   opts.isa.c_str());
      return 2;
    }
  } else {
    reflect::simd::clear_isa_override();
  }
  return -1;
}

namespace {

std::string json_escape(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (const char c : text) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\b':
        out += "\\b";
        break;
      case '\f':
        out += "\\f";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default: {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte < 0x20U) {
          static constexpr char hex[] = "0123456789abcdef";
          out += "\\u00";
          out.push_back(hex[(byte >> 4U) & 0x0FU]);
          out.push_back(hex[byte & 0x0FU]);
        } else {
          out.push_back(c);
        }
        break;
      }
    }
  }
  return out;
}

}  // namespace

void print_result(const result& value, const options& opts) {
  const unsigned long long checksum =
      static_cast<unsigned long long>(value.metrics.checksum);
  if (opts.json) {
    std::printf(
        "{\"benchmark\":\"%s\",\"label\":\"%s\",\"mode\":\"%s\",\"payload\":\"%s\","
        "\"isa\":\"%s\",\"requested_isa\":\"%s\",\"compiler\":\"%s\","
        "\"build_type\":\"%s\",\"arch\":\"%s\",\"bytes\":%zu,"
        "\"iterations\":%d,\"warmup\":%d,\"min_mib_per_s\":%.3f,"
        "\"median_mib_per_s\":%.3f,\"p95_mib_per_s\":%.3f,"
        "\"mean_mib_per_s\":%.3f,\"min_ns_per_op\":%.3f,"
        "\"median_ns_per_op\":%.3f,\"p95_ns_per_op\":%.3f,"
        "\"mean_ns_per_op\":%.3f,\"checksum\":%llu,"
        "\"checksum_stable\":%s}\n",
        json_escape(value.benchmark).c_str(), json_escape(value.label).c_str(),
        json_escape(value.mode).c_str(), json_escape(value.payload).c_str(),
        json_escape(value.isa).c_str(), json_escape(value.requested_isa).c_str(),
        json_escape(value.compiler).c_str(), json_escape(value.build_type).c_str(),
        json_escape(value.arch).c_str(), value.bytes, value.iterations,
        value.warmup, value.metrics.min_mib_per_s,
        value.metrics.median_mib_per_s, value.metrics.p95_mib_per_s,
        value.metrics.mean_mib_per_s, value.metrics.min_ns_per_op,
        value.metrics.median_ns_per_op, value.metrics.p95_ns_per_op,
        value.metrics.mean_ns_per_op, checksum,
        value.metrics.checksum_stable ? "true" : "false");
  } else {
    std::printf(
        "benchmark=%s label=%s mode=%s payload=%s isa=%s requested_isa=%s bytes=%zu "
        "iterations=%d min_mib_per_s=%.2f median_mib_per_s=%.2f "
        "p95_mib_per_s=%.2f mean_mib_per_s=%.2f min_ns_per_op=%.2f "
        "median_ns_per_op=%.2f p95_ns_per_op=%.2f mean_ns_per_op=%.2f "
        "checksum=%llu checksum_stable=%s compiler=\"%s\" arch=%s build_type=%s\n",
        value.benchmark.c_str(), value.label.c_str(), value.mode.c_str(),
        value.payload.c_str(), value.isa.c_str(), value.requested_isa.c_str(),
        value.bytes, value.iterations, value.metrics.min_mib_per_s,
        value.metrics.median_mib_per_s, value.metrics.p95_mib_per_s,
        value.metrics.mean_mib_per_s, value.metrics.min_ns_per_op,
        value.metrics.median_ns_per_op, value.metrics.p95_ns_per_op,
        value.metrics.mean_ns_per_op, checksum,
        value.metrics.checksum_stable ? "true" : "false",
        value.compiler.c_str(), value.arch.c_str(), value.build_type.c_str());
  }
  std::fflush(stdout);
}

}  // namespace bench
