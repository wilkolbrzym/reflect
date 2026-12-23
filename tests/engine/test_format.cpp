#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

import reflect.engine;
import reflect.engine.format;
import reflect.engine.reflection;
import reflect.test.harness;

using reflect::engine::builder;
using reflect::engine::document;
using reflect::engine::error;
using reflect::engine::kind;
using reflect::engine::result;
using reflect::engine::value;
using reflect::engine::format::format_frontend;
using reflect::engine::format::is_format_frontend_v;
using reflect::engine::format::parse_options;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::registrar;

namespace {

namespace toy {

struct kv_tag {};
struct missing_hooks {};
struct bad_signature {};

[[maybe_unused]] std::string_view format_name(const kv_tag&) { return "kv"; }
[[maybe_unused]] std::string_view format_name(const missing_hooks&) {
  return "missing";
}
[[maybe_unused]] std::string_view format_name(const bad_signature&) {
  return "bad";
}

[[maybe_unused]] int format_parse(const bad_signature&, std::string_view,
                                  parse_options) {
  return 0;
}

std::unexpected<error> fail_at(std::size_t offset, std::string message) {
  return std::unexpected<error>{error{offset, std::move(message)}};
}

struct scalar {
  kind type = kind::null_value;
  bool boolean = false;
  std::int64_t integer = 0;
  std::string text;
};

bool is_key_char(char character) {
  return (character >= 'a' && character <= 'z') ||
         (character >= 'A' && character <= 'Z') ||
         (character >= '0' && character <= '9') || character == '_';
}

bool is_digit(char character) {
  return character >= '0' && character <= '9';
}

void append_escaped(std::string& out, std::string_view text) {
  out.push_back('"');
  for (const char character : text) {
    if (character == '"' || character == '\\') {
      out.push_back('\\');
      out.push_back(character);
    } else if (character == '\n') {
      out.append("\\n");
    } else {
      out.push_back(character);
    }
  }
  out.push_back('"');
}

void append_value(std::string& out, const value& item, bool& ok) {
  if (item.is_string()) {
    append_escaped(out, item.as_string());
  } else if (item.is_int64()) {
    out.append(std::to_string(item.as_int64()));
  } else if (item.is_bool()) {
    out.append(item.as_bool() ? "true" : "false");
  } else if (item.is_null()) {
    out.append("null");
  } else {
    ok = false;
  }
}

class kv_parser {
 public:
  kv_parser(std::string_view input, parse_options options)
      : input_(input), options_(options) {}

  result<document> run() {
    if (input_.empty()) {
      return fail_at(0, "empty document");
    }
    if (options_.max_depth < 1) {
      return fail_at(0, "depth limit exceeded");
    }
    keys_.clear();
    values_.clear();
    pos_ = 0;
    while (pos_ < input_.size()) {
      if (!parse_field()) {
        return std::unexpected<error>{std::move(error_)};
      }
      if (pos_ == input_.size()) {
        break;
      }
      if (input_[pos_] != ';') {
        return fail_at(pos_, "expected ';'");
      }
      ++pos_;
      if (pos_ == input_.size()) {
        if (!options_.allow_trailing) {
          return fail_at(pos_ - 1, "trailing separator");
        }
        break;
      }
    }
    builder out;
    std::vector<builder::object_entry> entries;
    entries.reserve(keys_.size());
    for (std::size_t index = 0; index < keys_.size(); ++index) {
      std::uint32_t node = 0;
      const scalar& item = values_[index];
      if (item.type == kind::string) {
        node = out.make_string(item.text);
      } else if (item.type == kind::integer) {
        node = out.make_int64(item.integer);
      } else if (item.type == kind::boolean) {
        node = out.make_bool(item.boolean);
      } else {
        node = out.make_null();
      }
      entries.push_back(builder::object_entry{keys_[index], node});
    }
    return out.finish(out.make_object(std::move(entries)));
  }

 private:
  bool parse_field() {
    const std::size_t key_start = pos_;
    while (pos_ < input_.size() && is_key_char(input_[pos_])) {
      ++pos_;
    }
    if (pos_ == key_start) {
      error_ = error{pos_, "expected key"};
      return false;
    }
    std::string key{input_.substr(key_start, pos_ - key_start)};
    if (pos_ >= input_.size() || input_[pos_] != '=') {
      error_ = error{pos_, "expected '='"};
      return false;
    }
    ++pos_;
    scalar parsed;
    if (!parse_scalar(parsed)) {
      return false;
    }
    keys_.push_back(std::move(key));
    values_.push_back(std::move(parsed));
    return true;
  }

  bool parse_scalar(scalar& out) {
    if (pos_ >= input_.size()) {
      error_ = error{pos_, "expected value"};
      return false;
    }
    const char first = input_[pos_];
    if (first == '"') {
      ++pos_;
      std::string decoded;
      while (pos_ < input_.size()) {
        const char character = input_[pos_++];
        if (character == '"') {
          out.type = kind::string;
          out.text = std::move(decoded);
          return true;
        }
        if (character == '\\') {
          if (pos_ >= input_.size()) {
            error_ = error{pos_, "unterminated escape"};
            return false;
          }
          const char escaped = input_[pos_++];
          if (escaped == '"' || escaped == '\\') {
            decoded.push_back(escaped);
          } else if (escaped == 'n') {
            decoded.push_back('\n');
          } else {
            error_ = error{pos_ - 1, "invalid escape"};
            return false;
          }
          continue;
        }
        decoded.push_back(character);
      }
      error_ = error{input_.size(), "unterminated string"};
      return false;
    }
    if (input_.substr(pos_, 4) == "true") {
      pos_ += 4;
      out.type = kind::boolean;
      out.boolean = true;
      return true;
    }
    if (input_.substr(pos_, 5) == "false") {
      pos_ += 5;
      out.type = kind::boolean;
      out.boolean = false;
      return true;
    }
    if (input_.substr(pos_, 4) == "null") {
      pos_ += 4;
      out.type = kind::null_value;
      return true;
    }
    if (first == '-' || is_digit(first)) {
      const std::size_t start = pos_;
      if (input_[pos_] == '-') {
        ++pos_;
      }
      const std::size_t digits_start = pos_;
      while (pos_ < input_.size() && is_digit(input_[pos_])) {
        ++pos_;
      }
      if (pos_ == digits_start) {
        error_ = error{start, "invalid integer"};
        return false;
      }
      std::int64_t parsed = 0;
      const auto conversion =
          std::from_chars(input_.data() + start, input_.data() + pos_, parsed);
      if (conversion.ec != std::errc{} || conversion.ptr != input_.data() + pos_) {
        error_ = error{start, "integer out of range"};
        return false;
      }
      out.type = kind::integer;
      out.integer = parsed;
      return true;
    }
    error_ = error{pos_, "expected value"};
    return false;
  }

  std::string_view input_;
  parse_options options_;
  std::size_t pos_ = 0;
  error error_;
  std::vector<std::string> keys_;
  std::vector<scalar> values_;
};

result<document> format_parse(const kv_tag&, std::string_view input,
                              parse_options options) {
  kv_parser parser{input, options};
  return parser.run();
}

std::string format_stringify(const kv_tag&, const document& doc) {
  const value root = doc.root();
  if (!root.is_object()) {
    return {};
  }
  std::string out;
  bool ok = true;
  for (std::size_t index = 0; index < root.size(); ++index) {
    if (index != 0) {
      out.push_back(';');
    }
    out.append(root.key_at(index));
    out.push_back('=');
    append_value(out, root[index], ok);
    if (!ok) {
      return {};
    }
  }
  return out;
}

}  // namespace toy

namespace model {

struct person {
  std::string name;
  int age = 0;
  bool active = false;
};

auto reflect_fields(const person&) {
  return std::tuple{
      reflect::engine::field{"name", &person::name},
      reflect::engine::field{"age", &person::age},
      reflect::engine::field{"active", &person::active},
  };
}

}  // namespace model

static_assert(format_frontend<toy::kv_tag>);
static_assert(is_format_frontend_v<toy::kv_tag>);
static_assert(!format_frontend<toy::missing_hooks>);
static_assert(!format_frontend<toy::bad_signature>);

// @test format.contract.concepts
[[maybe_unused]] static const registrar test_format_contract_concepts{
    "format.contract.concepts", [] {
      check(format_frontend<toy::kv_tag>, "toy format satisfies contract");
      check(!format_frontend<toy::missing_hooks>,
            "missing hooks rejected by concept");
      check(!format_frontend<toy::bad_signature>,
            "wrong hook signature rejected by concept");
      check_eq(reflect::engine::format::format_name<toy::kv_tag>(),
               std::string_view{"kv"});
    }};

// @test format.contract.parse_options_defaults
[[maybe_unused]] static const registrar test_format_contract_parse_options_defaults{
    "format.contract.parse_options_defaults", [] {
      const parse_options defaults;
      check_eq(defaults.max_depth, std::size_t{512});
      check_eq(defaults.allow_trailing, false);
      check_eq(defaults.validate_utf8, true);
      parse_options custom = defaults;
      custom.max_depth = 16;
      custom.allow_trailing = true;
      custom.validate_utf8 = false;
      check_eq(custom.max_depth, std::size_t{16});
      check_eq(custom.allow_trailing, true);
      check_eq(custom.validate_utf8, false);
    }};

// @test format.parse.object_fields
[[maybe_unused]] static const registrar test_format_parse_object_fields{
    "format.parse.object_fields", [] {
      result<document> parsed = reflect::engine::format::parse<toy::kv_tag>(
          "name=\"Ada\";age=37;active=true;score=null");
      check(parsed.has_value(), "toy document parses");
      const value root = parsed->root();
      check(root.is_object(), "root is an object");
      check_eq(root.size(), std::size_t{4});
      check_eq(root.key_at(0), std::string_view{"name"});
      check_eq(root["name"].as_string(), std::string_view{"Ada"});
      check(root["age"].is_int64(), "age is integer");
      check_eq(root["age"].as_int64(), std::int64_t{37});
      check(root["active"].is_bool(), "active is bool");
      check_eq(root["active"].as_bool(), true);
      check(root["score"].is_null(), "score is null");
      check(parsed->node_count() >= 5, "document keeps nodes");
    }};

// @test format.parse.string_escapes
[[maybe_unused]] static const registrar test_format_parse_string_escapes{
    "format.parse.string_escapes", [] {
      result<document> parsed = reflect::engine::format::parse<toy::kv_tag>(
          "name=\"A \\\"B\\\" \\\\ C;D\"");
      check(parsed.has_value(), "escaped string parses");
      check_eq(parsed->root()["name"].as_string(),
               std::string_view{"A \"B\" \\ C;D"});
    }};

// @test format.stringify.document_and_value
[[maybe_unused]] static const registrar test_format_stringify_document_and_value{
    "format.stringify.document_and_value", [] {
      result<document> parsed = reflect::engine::format::parse<toy::kv_tag>(
          "name=\"Ada\";age=37;active=true;score=null");
      check(parsed.has_value(), "parse succeeds");
      check_eq(reflect::engine::format::stringify_document<toy::kv_tag>(*parsed),
               std::string{"name=\"Ada\";age=37;active=true;score=null"});

      const model::person input{"A \"B\" \\ C;D", -7, false};
      const std::string encoded =
          reflect::engine::format::stringify<toy::kv_tag>(input);
      check_eq(encoded,
               std::string{"name=\"A \\\"B\\\" \\\\ C;D\";age=-7;active=false"});
      result<model::person> roundtrip =
          reflect::engine::format::parse_typed<toy::kv_tag, model::person>(
              encoded);
      check(roundtrip.has_value(), "encoded person parses");
      check_eq(roundtrip->name, input.name);
      check_eq(roundtrip->age, input.age);
      check_eq(roundtrip->active, input.active);
    }};

// @test format.parse.typed_roundtrip
[[maybe_unused]] static const registrar test_format_parse_typed_roundtrip{
    "format.parse.typed_roundtrip", [] {
      result<model::person> parsed =
          reflect::engine::format::parse_typed<toy::kv_tag, model::person>(
              "name=\"Grace\";age=85;active=true");
      check(parsed.has_value(), "typed parse succeeds");
      check_eq(parsed->name, std::string{"Grace"});
      check_eq(parsed->age, 85);
      check_eq(parsed->active, true);

      const std::string encoded =
          reflect::engine::format::stringify<toy::kv_tag>(*parsed);
      check_eq(encoded, std::string{"name=\"Grace\";age=85;active=true"});
    }};

// @test format.options.forwarding
[[maybe_unused]] static const registrar test_format_options_forwarding{
    "format.options.forwarding", [] {
      result<document> rejected = reflect::engine::format::parse<toy::kv_tag>(
          "age=7;");
      check(!rejected.has_value(), "trailing separator rejected by default");
      check_eq(rejected.error().offset, std::size_t{5});
      check(!rejected.error().message.empty(), "error has a message");

      parse_options trailing;
      trailing.allow_trailing = true;
      result<document> accepted = reflect::engine::format::parse<toy::kv_tag>(
          "age=7;", trailing);
      check(accepted.has_value(), "allow_trailing forwards to format");
      check_eq(accepted->root()["age"].as_int64(), std::int64_t{7});

      parse_options shallow;
      shallow.max_depth = 0;
      result<document> deep_error = reflect::engine::format::parse<toy::kv_tag>(
          "age=7", shallow);
      check(!deep_error.has_value(), "max_depth forwards to format");
      check_eq(deep_error.error().offset, std::size_t{0});

      result<model::person> typed =
          reflect::engine::format::parse_typed<toy::kv_tag, model::person>(
              "name=\"Ada\";age=37;active=true;", trailing);
      check(typed.has_value(), "parse_typed forwards options");
      check_eq(typed->name, std::string{"Ada"});
    }};

// @test format.errors.parse_offsets
[[maybe_unused]] static const registrar test_format_errors_parse_offsets{
    "format.errors.parse_offsets", [] {
      result<document> empty =
          reflect::engine::format::parse<toy::kv_tag>("");
      check(!empty.has_value(), "empty input fails");
      check_eq(empty.error().offset, std::size_t{0});

      result<document> no_equals =
          reflect::engine::format::parse<toy::kv_tag>("name");
      check(!no_equals.has_value(), "missing '=' fails");
      check_eq(no_equals.error().offset, std::size_t{4});

      result<document> no_value =
          reflect::engine::format::parse<toy::kv_tag>("name=");
      check(!no_value.has_value(), "missing value fails");
      check_eq(no_value.error().offset, std::size_t{5});

      result<document> open_quote =
          reflect::engine::format::parse<toy::kv_tag>("name=\"Ada");
      check(!open_quote.has_value(), "unterminated string fails");
      check_eq(open_quote.error().offset, std::size_t{9});

      result<document> bad_separator =
          reflect::engine::format::parse<toy::kv_tag>("age=12x");
      check(!bad_separator.has_value(), "missing separator fails");
      check_eq(bad_separator.error().offset, std::size_t{6});

      result<document> overflow = reflect::engine::format::parse<toy::kv_tag>(
          "age=999999999999999999999");
      check(!overflow.has_value(), "overflowing integer fails");
      check_eq(overflow.error().offset, std::size_t{4});
    }};

// @test format.errors.typed_conversion
[[maybe_unused]] static const registrar test_format_errors_typed_conversion{
    "format.errors.typed_conversion", [] {
      result<model::person> syntax =
          reflect::engine::format::parse_typed<toy::kv_tag, model::person>(
              "name=\"Ada\";age=oops;active=true");
      check(!syntax.has_value(), "syntax error propagates through parse_typed");
      check_eq(syntax.error().offset, std::size_t{15});

      result<model::person> wrong_type =
          reflect::engine::format::parse_typed<toy::kv_tag, model::person>(
              "name=42;age=37;active=true");
      check(!wrong_type.has_value(), "wrong field type fails conversion");
      check(wrong_type.error().message.find("name") != std::string::npos,
            "error names the field");

      result<model::person> missing =
          reflect::engine::format::parse_typed<toy::kv_tag, model::person>(
              "name=\"Ada\";age=37");
      check(!missing.has_value(), "missing field fails conversion");
      check(missing.error().message.find("active") != std::string::npos,
            "error names the missing field");
    }};

// @test format.stringify.unsupported_root
[[maybe_unused]] static const registrar test_format_stringify_unsupported_root{
    "format.stringify.unsupported_root", [] {
      const document array_doc =
          reflect::engine::to_document(std::vector<int>{1, 2});
      check_eq(
          reflect::engine::format::stringify_document<toy::kv_tag>(array_doc),
          std::string{});
      check_eq(reflect::engine::format::stringify<toy::kv_tag>(
                   std::string{"plain"}),
               std::string{});
    }};

// @test format.stringify.empty_object
[[maybe_unused]] static const registrar test_format_stringify_empty_object{
    "format.stringify.empty_object", [] {
      builder out;
      document doc = out.finish(out.make_object({}));
      check_eq(
          reflect::engine::format::stringify_document<toy::kv_tag>(doc),
          std::string{});
    }};

// @test format.errors.invalid_escape_and_integer
[[maybe_unused]] static const registrar test_format_errors_invalid_escape_and_integer{
    "format.errors.invalid_escape_and_integer", [] {
      result<document> bad_escape =
          reflect::engine::format::parse<toy::kv_tag>("name=\"a\\q\"");
      check(!bad_escape.has_value(), "unknown escape fails");
      check_eq(bad_escape.error().offset, std::size_t{8});

      result<document> minus_only =
          reflect::engine::format::parse<toy::kv_tag>("age=-");
      check(!minus_only.has_value(), "bare minus fails");
      check_eq(minus_only.error().offset, std::size_t{4});

      result<document> newline = reflect::engine::format::parse<toy::kv_tag>(
          "name=\"line\\nnext\"");
      check(newline.has_value(), "newline escape parses");
      check_eq(newline->root()["name"].as_string(),
               std::string_view{"line\nnext"});
      check_eq(
          reflect::engine::format::stringify_document<toy::kv_tag>(*newline),
          std::string{"name=\"line\\nnext\""});
    }};

// @test format.parse.field_order
[[maybe_unused]] static const registrar test_format_parse_field_order{
    "format.parse.field_order", [] {
      result<document> parsed =
          reflect::engine::format::parse<toy::kv_tag>("b=2;a=1");
      check(parsed.has_value(), "fields parse in source order");
      check_eq(parsed->root().key_at(0), std::string_view{"b"});
      check_eq(parsed->root().key_at(1), std::string_view{"a"});
      check_eq(parsed->root()["a"].as_int64(), std::int64_t{1});
      check_eq(parsed->root()["b"].as_int64(), std::int64_t{2});
    }};

}  // namespace
