#include <cstdio>
#include <cstdlib>
#include <string>

import reflect.sanitize.runtime;

extern "C" int LLVMFuzzerInitialize(int*, char***) {
  if (std::getenv("REFLECTSAN_OPTIONS") == nullptr) {
    return 0;
  }
  const auto options = reflect::sanitize::runtime::resolve_from_environment(
      "", reflect::sanitize::runtime::option_layer{});
  if (!options.has_value()) {
    const auto& error = options.error();
    const std::string code{
        reflect::sanitize::runtime::config_error_name(error.code_id)};
    const std::string detail{error.detail};
    std::fprintf(stderr, "invalid REFLECTSAN_OPTIONS: %s: %s: %s\n",
                 code.c_str(), error.key.c_str(), detail.c_str());
    std::abort();
  }
  reflect::sanitize::runtime::reset_runtime(*options);
  return 0;
}
