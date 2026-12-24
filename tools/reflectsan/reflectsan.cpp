#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

import reflect.tool.reflectsan;

int main(int argc, char** argv) {
  std::vector<std::string> storage;
  storage.reserve(argc > 0 ? static_cast<std::size_t>(argc - 1) : 0U);
  for (int index = 1; index < argc; ++index) {
    storage.emplace_back(argv[index]);
  }
  std::vector<std::string_view> args;
  args.reserve(storage.size());
  for (const std::string& argument : storage) {
    args.push_back(argument);
  }
  std::string piped;
  if (args.size() == 2U && args[0] == "inspect" && args[1] == "-") {
    piped.assign(std::istreambuf_iterator<char>{std::cin},
                 std::istreambuf_iterator<char>{});
  }
  std::string out;
  std::string err;
  const int status = reflect::sanitize::tool::run_cli(args, piped, out, err);
  if (!out.empty()) {
    std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
  }
  if (!err.empty()) {
    std::cerr.write(err.data(), static_cast<std::streamsize>(err.size()));
  }
  return status;
}
