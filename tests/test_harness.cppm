module;

#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <limits>
#include <source_location>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

export module reflect.test.harness;

export namespace reflect::test {

class failure : public std::exception {
 public:
  explicit failure(std::string message) : message_(std::move(message)) {}

  const char* what() const noexcept override { return message_.c_str(); }

 private:
  std::string message_;
};

using test_function = void (*)();

void register_test(std::string_view name, test_function function);

int run_tests(int argc, char** argv);

class registrar {
 public:
  registrar(std::string_view name, test_function function);
};

inline std::string escape_for_display(std::string_view text) {
  std::ostringstream out;
  out << '"';
  for (const char character : text) {
    const unsigned char byte = static_cast<unsigned char>(character);
    if (byte == 0x22U) {
      out << "\\\"";
    } else if (byte == 0x5CU) {
      out << "\\\\";
    } else if (byte == 0x0AU) {
      out << "\\n";
    } else if (byte == 0x0DU) {
      out << "\\r";
    } else if (byte == 0x09U) {
      out << "\\t";
    } else if (byte >= 0x20U && byte < 0x7FU) {
      out << character;
    } else {
      out << "\\x" << std::hex << std::setw(2) << std::setfill('0')
          << static_cast<unsigned int>(byte) << std::dec;
    }
  }
  out << '"';
  return out.str();
}

inline std::string quote(std::string_view text) {
  return escape_for_display(text);
}

inline std::string describe(std::nullptr_t) { return "null"; }

inline std::string describe(bool value) { return value ? "true" : "false"; }

inline std::string describe(char value) {
  return escape_for_display(std::string_view{&value, 1});
}

inline std::string describe(const char* value) {
  if (value == nullptr) {
    return "null";
  }
  return escape_for_display(value);
}

template <std::size_t N>
inline std::string describe(const char (&value)[N]) {
  return escape_for_display(std::string_view{value, N == 0 ? 0 : N - 1});
}

inline std::string describe(std::string_view value) {
  return escape_for_display(value);
}

inline std::string describe(const std::string& value) {
  return escape_for_display(value);
}

template <class T>
  requires std::integral<T> && (!std::same_as<T, bool>) &&
           (!std::same_as<T, char>)
inline std::string describe(T value) {
  return std::to_string(value);
}

template <class T>
  requires std::floating_point<T>
inline std::string describe(T value) {
  std::ostringstream out;
  out.precision(std::numeric_limits<T>::max_digits10);
  out << value;
  if (value == static_cast<T>(0)) {
    out << (std::signbit(value) ? " (-0)" : " (+0)");
  }
  return out.str();
}

template <class T>
  requires std::is_enum_v<T>
inline std::string describe(T value) {
  return std::to_string(
      static_cast<long long>(std::to_underlying(value)));
}

template <class T>
concept error_like = requires(const T& item) {
  item.offset;
  item.message;
};

template <class T>
  requires error_like<T>
inline std::string describe(const T& value) {
  std::ostringstream out;
  out << "error{offset=" << value.offset << ", message="
      << escape_for_display(std::string_view{value.message}) << "}";
  return out.str();
}

template <class T>
  requires (!error_like<T>) && (!std::integral<T>) &&
           (!std::floating_point<T>) && (!std::is_enum_v<T>)
inline std::string describe(const T&) {
  return "<value>";
}

inline std::string format_location(const std::source_location& location) {
  std::ostringstream out;
  out << location.file_name() << ":" << location.line();
  return out.str();
}

[[noreturn]] inline void fail(
    std::string message,
    std::source_location location = std::source_location::current()) {
  throw failure(format_location(location) + ": " + std::move(message));
}

inline void check(
    bool condition, std::string_view expression,
    std::source_location location = std::source_location::current()) {
  if (!condition) {
    fail("check failed: " + std::string(expression), location);
  }
}

template <class Actual, class Expected>
inline void check_eq(const Actual& actual, const Expected& expected,
                     std::source_location location =
                         std::source_location::current()) {
  if (!(actual == expected)) {
    std::ostringstream out;
    out << "expected equality\n    actual:   " << describe(actual)
        << "\n    expected: " << describe(expected);
    fail(out.str(), location);
  }
}

template <class Actual, class Expected>
inline void check_ne(const Actual& actual, const Expected& expected,
                     std::source_location location =
                         std::source_location::current()) {
  if (actual == expected) {
    std::ostringstream out;
    out << "expected inequality\n    actual:   " << describe(actual)
        << "\n    unexpected: " << describe(expected);
    fail(out.str(), location);
  }
}

template <class Actual, class Low, class High>
inline void check_between(const Actual& actual, const Low& low,
                          const High& high,
                          std::source_location location =
                              std::source_location::current()) {
  if (actual < low || actual > high) {
    std::ostringstream out;
    out << "expected value in range [" << describe(low) << ", "
        << describe(high) << "]\n    actual:   " << describe(actual);
    fail(out.str(), location);
  }
}

}  // namespace reflect::test
