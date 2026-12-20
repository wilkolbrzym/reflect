module;

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>

export module reflect.json.serializer;

import reflect.engine;

namespace reflect::json::detail {

inline constexpr char hex_digits[] = "0123456789abcdef";

inline void append_escaped(std::string& out, std::string_view text) {
  out.push_back('"');
  for (const char character : text) {
    const unsigned char byte = static_cast<unsigned char>(character);
    switch (byte) {
      case 0x22U:
        out += "\\\"";
        break;
      case 0x5CU:
        out += "\\\\";
        break;
      case 0x08U:
        out += "\\b";
        break;
      case 0x0CU:
        out += "\\f";
        break;
      case 0x0AU:
        out += "\\n";
        break;
      case 0x0DU:
        out += "\\r";
        break;
      case 0x09U:
        out += "\\t";
        break;
      default:
        if (byte < 0x20U) {
          out += "\\u00";
          out.push_back(hex_digits[static_cast<std::size_t>((byte >> 4U) & 0x0FU)]);
          out.push_back(hex_digits[static_cast<std::size_t>(byte & 0x0FU)]);
        } else {
          out.push_back(character);
        }
        break;
    }
  }
  out.push_back('"');
}

inline void append_int64(std::string& out, std::int64_t number) {
  char buffer[32];
  const auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer), number);
  if (ec == std::errc{}) {
    out.append(buffer, static_cast<std::size_t>(ptr - buffer));
  } else {
    out += "null";
  }
}

inline void append_double(std::string& out, double number) {
  if (!std::isfinite(number)) {
    out += "null";
    return;
  }
  char buffer[64];
  const auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer), number);
  if (ec == std::errc{}) {
    out.append(buffer, static_cast<std::size_t>(ptr - buffer));
  } else {
    out += "null";
  }
}

class writer {
 public:
  explicit writer(std::string& out) noexcept : out_(out) {}

  void write(const engine::value& current) {
    switch (current.type()) {
      case engine::kind::null_value:
        out_ += "null";
        return;
      case engine::kind::boolean:
        out_ += current.as_bool() ? "true" : "false";
        return;
      case engine::kind::integer:
        append_int64(out_, current.as_int64());
        return;
      case engine::kind::floating:
        append_double(out_, current.as_double());
        return;
      case engine::kind::string:
        append_escaped(out_, current.as_string());
        return;
      case engine::kind::array: {
        out_.push_back('[');
        const std::size_t count = current.size();
        for (std::size_t index = 0; index < count; ++index) {
          if (index != 0U) {
            out_.push_back(',');
          }
          write(current[index]);
        }
        out_.push_back(']');
        return;
      }
      case engine::kind::object: {
        out_.push_back('{');
        const std::size_t count = current.size();
        for (std::size_t index = 0; index < count; ++index) {
          if (index != 0U) {
            out_.push_back(',');
          }
          append_escaped(out_, current.key_at(index));
          out_.push_back(':');
          write(current[index]);
        }
        out_.push_back('}');
        return;
      }
      default:
        out_ += "null";
        return;
    }
  }

 private:
  std::string& out_;
};

}  // namespace reflect::json::detail

export namespace reflect::json {

std::string stringify(const engine::document& doc) {
  std::string out;
  out.reserve(doc.node_count() * std::size_t{8} + std::size_t{16});
  detail::writer serializer{out};
  serializer.write(doc.root());
  return out;
}

std::string stringify(const engine::value& root) {
  std::string out;
  out.reserve(std::size_t{32});
  detail::writer serializer{out};
  serializer.write(root);
  return out;
}

}  // namespace reflect::json
