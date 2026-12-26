#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import reflect;

namespace engine = reflect::engine;

namespace {

inline double now_ns() noexcept {
  return static_cast<double>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count());
}

inline std::uint64_t mix(std::uint64_t hash, std::uint64_t value) noexcept {
  hash ^= value;
  hash *= 1099511628211ULL;
  return hash;
}

inline std::uint64_t hash_bytes(std::uint64_t hash,
                                std::string_view bytes) noexcept {
  hash = mix(hash, bytes.size());
  for (const char c : bytes) {
    hash = mix(hash, static_cast<unsigned char>(c));
  }
  return hash;
}

inline std::uint64_t hash_error(std::uint64_t hash,
                                const reflect::engine::error& problem) noexcept {
  hash = mix(hash, static_cast<std::uint64_t>(problem.offset));
  hash = mix(hash, static_cast<std::uint64_t>(problem.code));
  hash = mix(hash, static_cast<std::uint64_t>(problem.line));
  hash = mix(hash, static_cast<std::uint64_t>(problem.column));
  hash = hash_bytes(hash, problem.message);
  return hash_bytes(hash, problem.path);
}

std::uint64_t validate_op(
    std::string_view payload,
    const reflect::engine::format::parse_options& options) noexcept {
  std::uint64_t hash = 1469598103934665603ULL;
  engine::result<void> result = reflect::json::validate(payload, options);
  if (result) {
    return mix(hash, payload.size()) ^ 0xA5A5A5A5ULL;
  }
  return hash_error(hash, result.error());
}

std::uint64_t validate_many_op(
    std::string_view payload,
    const reflect::json::stream::stream_options& options) noexcept {
  std::uint64_t hash = 1469598103934665603ULL;
  engine::result<std::size_t> result =
      reflect::json::validate_many(payload, options);
  if (result) {
    return mix(hash, *result) ^ 0x5A5A5A5AULL;
  }
  return hash_error(hash, result.error());
}

template <class NextFn>
std::uint64_t consume_stream(std::string_view payload,
                             reflect::json::stream::document_stream& stream,
                             NextFn&& next_doc) noexcept {
  std::uint64_t hash = 1469598103934665603ULL;
  std::size_t docs = 0;
  for (;;) {
    reflect::json::document_stream::next_type next = next_doc();
    if (!next) {
      hash = hash_error(hash, next.error());
      break;
    }
    if (!*next) {
      break;
    }
    const reflect::json::stream_document& doc = **next;
    hash = hash_bytes(hash, doc.source());
    hash = mix(hash, doc.offset());
    hash = mix(hash, doc.index());
    hash = mix(hash, static_cast<std::uint64_t>(doc.type()));
    ++docs;
  }
  hash = mix(hash, docs);
  hash = mix(hash, stream.position());
  hash = mix(hash, stream.failed() ? 1U : 0U);
  hash = hash_bytes(hash, payload);
  return hash;
}

std::uint64_t stream_op(
    std::string_view payload,
    const reflect::json::stream::stream_options& options) noexcept {
  auto stream = reflect::json::parse_many(payload, options);
  return consume_stream(payload, stream,
                        [&stream]() { return stream.next(); });
}

std::uint64_t stream_iter_op(
    std::string_view payload,
    const reflect::json::stream::stream_options& options) noexcept {
  auto stream = reflect::json::parse_many(payload, options);
  std::uint64_t hash = 1469598103934665603ULL;
  std::size_t docs = 0;
  for (auto iterator = stream.begin(); iterator != stream.end();
       ++iterator) {
    const reflect::json::stream_document& doc = *iterator;
    hash = hash_bytes(hash, doc.source());
    hash = mix(hash, doc.offset());
    hash = mix(hash, doc.index());
    hash = mix(hash, static_cast<std::uint64_t>(doc.type()));
    ++docs;
  }
  if (stream.failed()) {
    hash = hash_error(hash, *stream.error());
  }
  hash = mix(hash, docs);
  hash = mix(hash, stream.position());
  hash = mix(hash, stream.failed() ? 1U : 0U);
  hash = hash_bytes(hash, payload);
  return hash;
}

std::uint64_t scan_build_op(
    std::string_view payload,
    const reflect::engine::format::parse_options& options) noexcept {
  std::uint64_t hash = 1469598103934665603ULL;
  auto built = reflect::json::scanner::build(payload, options);
  if (!built) {
    return hash_error(hash, built.error());
  }
  hash = mix(hash, built->size());
  for (const auto& item : built->tokens()) {
    hash = mix(hash, item.begin);
    hash = mix(hash, item.end);
    hash = mix(hash, item.subtree_end);
    hash = mix(hash, item.count);
    hash = mix(hash, static_cast<std::uint64_t>(item.kind));
  }
  return hash;
}

std::uint64_t ondemand_parse_op(
    std::string_view payload,
    const reflect::engine::format::parse_options& options) noexcept {
  std::uint64_t hash = 1469598103934665603ULL;
  auto parsed = reflect::json::ondemand::document::parse(payload, options);
  if (!parsed) {
    return hash_error(hash, parsed.error());
  }
  hash = mix(hash, parsed->token_count());
  hash = mix(hash, parsed->input().size());
  hash = mix(hash, static_cast<std::uint64_t>(parsed->type()));
  return hash;
}

enum class case_kind {
  validate,
  validate_many,
  stream,
  stream_iter,
  scan_build,
  ondemand_parse,
};

struct case_def {
  std::string name;
  std::string payload;
  case_kind kind = case_kind::validate;
  reflect::engine::format::parse_options value_options;
  reflect::json::stream::stream_options stream_options;
};

std::string repeat(char c, std::size_t count) {
  return std::string(count, c);
}

std::vector<case_def> build_cases() {
  using reflect::engine::format::duplicate_keys;
  using reflect::json::stream_format;
  std::vector<case_def> cases;
  cases.reserve(40);
  const auto add = [&cases](std::string name, std::string payload,
                            case_kind kind) -> case_def& {
    case_def& item = cases.emplace_back();
    item.name = std::move(name);
    item.payload = std::move(payload);
    item.kind = kind;
    return item;
  };

  (void)add("validate.object.15", "{\"a\":1,\"b\":\"x\"}",
            case_kind::validate);
  (void)add("validate.object.96",
            "{\"id\":12345,\"name\":\"reflect-json\","
            "\"tags\":[\"fast\",\"small\",\"latency\"],\"ok\":true,"
            "\"score\":1.5}",
            case_kind::validate);
  (void)add("validate.array.11", "[1,2,3,4,5]", case_kind::validate);
  (void)add("validate.array.83",
            "[\"alpha\",\"beta\",\"gamma\",\"delta\",1,2,3,4,5,6,7,8,9,"
            "10,true,false,null]",
            case_kind::validate);
  (void)add("validate.string.14", "\"hello, world\"", case_kind::validate);
  (void)add("validate.string.102", "\"" + repeat('a', 100) + "\"",
            case_kind::validate);
  (void)add("validate.number.6", "-12345", case_kind::validate);
  (void)add("validate.number.13", "-12345.678e+9", case_kind::validate);
  (void)add("validate.literal.4", "null", case_kind::validate);
  (void)add("validate.invalid.unclosed", "{\"a\":1,\"b\":\"x\"",
            case_kind::validate);
  (void)add("validate.invalid.trailing", "{\"a\":1} x", case_kind::validate);
  (void)add("validate.invalid.number", "01", case_kind::validate);

  {
    case_def& item =
        add("validate.allow_trailing", "{\"a\":1} trailing",
            case_kind::validate);
    item.value_options.allow_trailing = true;
  }
  {
    case_def& item = add("validate.max_depth", "[[1]]", case_kind::validate);
    item.value_options.max_depth = 2;
  }
  {
    std::string invalid_utf8 = "\"";
    invalid_utf8.push_back(static_cast<char>(0xFF));
    invalid_utf8 += "\"";
    case_def& item =
        add("validate.no_utf8", std::move(invalid_utf8), case_kind::validate);
    item.value_options.validate_utf8 = false;
  }
  {
    case_def& item = add("validate.reject_dup", "{\"a\":1,\"a\":2}",
                         case_kind::validate);
    item.value_options.duplicates = duplicate_keys::reject;
  }

  (void)add("validate_many.1", "{\"a\":1,\"b\":\"x\"}",
            case_kind::validate_many);
  {
    case_def& item = add("validate_many.3.ws",
                         "{\"a\":1} {\"b\":2} [3,4]",
                         case_kind::validate_many);
    item.stream_options.format = stream_format::whitespace_delimited;
  }
  {
    case_def& item = add("validate_many.3.newline",
                         "{\"a\":1}\n{\"b\":2}\n[3,4]\n",
                         case_kind::validate_many);
    item.stream_options.format = stream_format::newline_delimited;
  }
  {
    case_def& item =
        add("validate_many.3.comma", "{\"a\":1},{\"b\":2},[3,4]",
            case_kind::validate_many);
    item.stream_options.format = stream_format::comma_delimited;
  }
  {
    case_def& item =
        add("validate_many.3.array", "[{\"a\":1},{\"b\":2},[3,4]]",
            case_kind::validate_many);
    item.stream_options.format = stream_format::comma_delimited_array;
  }
  {
    case_def& item = add("validate_many.3.sequence",
                         "\x1e{\"a\":1}\n\x1e{\"b\":2}\n\x1e[3,4]\n",
                         case_kind::validate_many);
    item.stream_options.format = stream_format::json_sequence;
  }
  {
    case_def& item = add("validate_many.invalid", "{\"a\":1}\n{\"b\":\n",
                         case_kind::validate_many);
    item.stream_options.format = stream_format::newline_delimited;
  }

  (void)add("stream.ws.1", "{\"a\":1,\"b\":\"x\"}", case_kind::stream);
  (void)add("stream.ws.3", "{\"a\":1} {\"b\":2} [3,4]",
            case_kind::stream);
  {
    case_def& item = add("stream.newline.1", "{\"a\":1,\"b\":\"x\"}\n",
                         case_kind::stream);
    item.stream_options.format = stream_format::newline_delimited;
  }
  {
    case_def& item = add("stream.newline.3",
                         "{\"a\":1}\n{\"b\":2}\n[3,4]\n",
                         case_kind::stream);
    item.stream_options.format = stream_format::newline_delimited;
  }
  {
    case_def& item = add("stream.comma.3", "{\"a\":1},{\"b\":2},[3,4]",
                         case_kind::stream);
    item.stream_options.format = stream_format::comma_delimited;
  }
  {
    case_def& item = add("stream.array.3", "[{\"a\":1},{\"b\":2},[3,4]]",
                         case_kind::stream);
    item.stream_options.format = stream_format::comma_delimited_array;
  }
  {
    case_def& item =
        add("stream.sequence.3", "\x1e{\"a\":1}\n\x1e{\"b\":2}\n\x1e[3,4]\n",
            case_kind::stream);
    item.stream_options.format = stream_format::json_sequence;
  }
  {
    case_def& item = add("stream.error.newline", "{\"a\":1}\n{\"b\":\n",
                         case_kind::stream);
    item.stream_options.format = stream_format::newline_delimited;
  }
  {
    case_def& item = add("stream_iter.newline.3",
                         "{\"a\":1}\n{\"b\":2}\n[3,4]\n",
                         case_kind::stream_iter);
    item.stream_options.format = stream_format::newline_delimited;
  }
  (void)add("stream_iter.ws.3", "{\"a\":1} {\"b\":2} [3,4]",
            case_kind::stream_iter);
  (void)add("diag.scan_build.15", "{\"a\":1,\"b\":\"x\"}",
            case_kind::scan_build);
  (void)add("diag.ondemand_parse.15", "{\"a\":1,\"b\":\"x\"}",
            case_kind::ondemand_parse);
  (void)add("diag.scan_build.96",
            "{\"id\":12345,\"name\":\"reflect-json\","
            "\"tags\":[\"fast\",\"small\",\"latency\"],\"ok\":true,"
            "\"score\":1.5}",
            case_kind::scan_build);
  (void)add("diag.ondemand_parse.96",
            "{\"id\":12345,\"name\":\"reflect-json\","
            "\"tags\":[\"fast\",\"small\",\"latency\"],\"ok\":true,"
            "\"score\":1.5}",
            case_kind::ondemand_parse);
  return cases;
}

std::uint64_t run_op(const case_def& item) noexcept {
  switch (item.kind) {
    case case_kind::validate:
      return validate_op(item.payload, item.value_options);
    case case_kind::validate_many:
      return validate_many_op(item.payload, item.stream_options);
    case case_kind::stream:
      return stream_op(item.payload, item.stream_options);
    case case_kind::stream_iter:
      return stream_iter_op(item.payload, item.stream_options);
    case case_kind::scan_build:
      return scan_build_op(item.payload, item.value_options);
    case case_kind::ondemand_parse:
      return ondemand_parse_op(item.payload, item.value_options);
  }
  return 0;
}

double percentile_sorted(const std::vector<double>& values,
                         int percentile) noexcept {
  if (values.empty()) {
    return 0.0;
  }
  const std::size_t count = values.size();
  const std::size_t p = static_cast<std::size_t>(percentile);
  const std::size_t index =
      std::min(count - 1, (count * p + 99) / 100 - (p == 0 ? 0 : 1));
  return values[index];
}

struct parsed_args {
  std::string filter;
  int batch = 64;
  int samples = 400;
  int warmup = 1024;
  bool list = false;
};

int parse_args(int argc, char** argv, parsed_args& out) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    const auto next_value = [&]() -> const char* {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "error: option %s needs a value\n", argv[i]);
        return nullptr;
      }
      return argv[++i];
    };
    if (arg == "--case") {
      const char* value = next_value();
      if (value == nullptr) {
        return 1;
      }
      out.filter = value;
    } else if (arg == "--batch") {
      const char* value = next_value();
      if (value == nullptr) {
        return 1;
      }
      out.batch = std::max(1, std::atoi(value));
    } else if (arg == "--samples") {
      const char* value = next_value();
      if (value == nullptr) {
        return 1;
      }
      out.samples = std::max(1, std::atoi(value));
    } else if (arg == "--warmup") {
      const char* value = next_value();
      if (value == nullptr) {
        return 1;
      }
      out.warmup = std::max(0, std::atoi(value));
    } else if (arg == "--list") {
      out.list = true;
    } else {
      std::fprintf(stderr, "error: unknown option %s\n", argv[i]);
      return 1;
    }
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  parsed_args args;
  const int status = parse_args(argc, argv, args);
  if (status != 0) {
    return status;
  }
  const std::vector<case_def> cases = build_cases();
  if (args.list) {
    for (const case_def& item : cases) {
      std::printf("%s\n", item.name.c_str());
    }
    return 0;
  }
  volatile std::uint64_t sink = 0;
  for (const case_def& item : cases) {
    if (!args.filter.empty() &&
        item.name.find(args.filter) == std::string::npos) {
      continue;
    }
    for (int i = 0; i < args.warmup; ++i) {
      sink = sink ^ run_op(item);
    }
    std::vector<double> samples;
    samples.reserve(static_cast<std::size_t>(args.samples));
    std::uint64_t first_sample_checksum = 0;
    bool checksum_stable = true;
    for (int sample = 0; sample < args.samples; ++sample) {
      std::uint64_t checksum = 1469598103934665603ULL;
      const double start = now_ns();
      for (int i = 0; i < args.batch; ++i) {
        checksum = mix(checksum, run_op(item));
      }
      const double elapsed = now_ns() - start;
      sink = sink ^ checksum;
      if (sample == 0) {
        first_sample_checksum = checksum;
      } else if (checksum != first_sample_checksum) {
        checksum_stable = false;
      }
      samples.push_back(elapsed / static_cast<double>(args.batch));
    }
    std::sort(samples.begin(), samples.end());
    const double median = samples[samples.size() / 2];
    const double p95 = percentile_sorted(samples, 95);
    const double p99 = percentile_sorted(samples, 99);
    std::printf(
        "{\"case\":\"%s\",\"bytes\":%zu,\"batch\":%d,\"samples\":%zu,"
        "\"median_ns\":%.3f,\"p95_ns\":%.3f,\"p99_ns\":%.3f,\"min_ns\":%.3f,"
        "\"checksum\":\"%016llx\",\"stable\":%s}\n",
        item.name.c_str(), item.payload.size(), args.batch, samples.size(),
        median, p95, p99, samples.front(),
        static_cast<unsigned long long>(first_sample_checksum),
        checksum_stable ? "true" : "false");
    std::fflush(stdout);
  }
  (void)sink;
  return 0;
}
