#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

import reflect;

namespace json = reflect::json;

namespace {

std::string_view as_view(const std::uint8_t* data, std::size_t size) noexcept {
  return {reinterpret_cast<const char*>(data), size};
}

template <class Result>
void check_error(std::string_view input, const Result& result) {
  if (!result) {
    (void)reflect::engine::format_error(input, result.error());
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const std::string_view input = as_view(data, size);
  const auto parsed = json::parse(input);
  check_error(input, parsed);
  if (parsed) {
    const std::string compact = json::stringify(*parsed);
    check_error(compact, json::parse(compact));
    json::write_options fancy_options;
    fancy_options.pretty = true;
    fancy_options.indent = 2;
    fancy_options.sort_keys = true;
    fancy_options.escape_non_ascii = true;
    fancy_options.trailing_newline = true;
    const std::string fancy = json::stringify(*parsed, fancy_options);
    check_error(fancy, json::parse(fancy));
  }
  const auto scanned = json::scanner::scan_only(input);
  check_error(input, scanned);
  if (scanned) {
    (void)scanned->size();
    if (!scanned->empty()) {
      (void)scanned->at(0);
    }
  }
  check_error(input, json::validate(input));
  (void)json::is_valid(input);
  const auto minified = json::clean::minify(input);
  check_error(input, minified);
  if (minified) {
    check_error(*minified, json::parse(*minified));
  }
  const auto pretty = json::clean::pretty(input);
  check_error(input, pretty);
  if (pretty) {
    check_error(*pretty, json::parse(*pretty));
  }
  const auto canonical = json::clean::canonical(input);
  check_error(input, canonical);
  if (canonical) {
    check_error(*canonical, json::parse(*canonical));
    const auto again = json::clean::canonical(*canonical);
    if (!again || *again != *canonical) {
      __builtin_trap();
    }
  }
  const auto pruned = json::clean::prune(input);
  check_error(input, pruned);
  if (pruned) {
    check_error(*pruned, json::parse(*pruned));
  }
  const auto merged = json::clean::merge(input, input);
  check_error(input, merged);
  if (merged) {
    check_error(*merged, json::parse(*merged));
  }
  const auto digest = json::clean::fingerprint(input);
  check_error(input, digest);
  const auto shaped = json::clean::shape(input);
  check_error(input, shaped);
  if (shaped) {
    check_error(*shaped, json::parse(*shaped));
  }
  return 0;
}
