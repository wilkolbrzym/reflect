#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <string_view>

import reflect.json.dom;

namespace {

bool counting_allocations = false;
int allocation_count = 0;

class allocation_counter {
 public:
  allocation_counter() noexcept {
    allocation_count = 0;
    counting_allocations = true;
  }
  ~allocation_counter() { counting_allocations = false; }
  allocation_counter(const allocation_counter&) = delete;
  allocation_counter& operator=(const allocation_counter&) = delete;
};

}  // namespace

void* operator new(std::size_t size) {
  if (counting_allocations) {
    ++allocation_count;
  }
  void* const pointer = std::malloc(size == 0U ? 1U : size);
  if (pointer == nullptr) {
    throw std::bad_alloc{};
  }
  return pointer;
}

void* operator new[](std::size_t size) { return ::operator new(size); }

void operator delete(void* pointer) noexcept { std::free(pointer); }

void operator delete(void* pointer, std::size_t) noexcept {
  std::free(pointer);
}

void operator delete[](void* pointer) noexcept { std::free(pointer); }

void operator delete[](void* pointer, std::size_t) noexcept {
  std::free(pointer);
}

namespace {

int require(bool condition, const char* message) {
  if (!condition) {
    std::fputs(message, stderr);
    std::fputc('\n', stderr);
    return 1;
  }
  return 0;
}

int check_padded(const std::string& source,
                 const reflect::json::dom::padded_string& value,
                 const char* label) {
  if (require(value.size() == source.size(), label) != 0 ||
      require(value.view() == std::string_view{source}, label) != 0) {
    return 1;
  }
  for (std::size_t index = 0;
       index < reflect::json::dom::padded_string::padding_bytes;
       ++index) {
    if (require(value.padding()[index] == '\0',
                "padding is not zero-filled") != 0) {
      return 1;
    }
  }
  return 0;
}

int check_one_buffer(const std::string& source) {
  int allocations = 0;
  {
    allocation_counter counter;
    const reflect::json::dom::padded_string copied =
        reflect::json::dom::padded_string::copy(source);
    allocations = allocation_count;
    counting_allocations = false;
    if (require(allocations == 1, "copy did not allocate one buffer") != 0 ||
        check_padded(source, copied, "copied content differs") != 0) {
      return 1;
    }
  }
  {
    allocation_counter counter;
    const reflect::json::dom::padded_string constructed{
        std::string_view{source}};
    allocations = allocation_count;
    counting_allocations = false;
    if (require(allocations == 1,
                "constructor did not allocate one buffer") != 0 ||
        check_padded(source, constructed, "constructed content differs") !=
            0) {
      return 1;
    }
  }
  return 0;
}

}  // namespace

int main() {
  for (const std::size_t size : {std::size_t{7}, std::size_t{100},
                                 std::size_t{1000}}) {
    std::string source(size, 'x');
    if (check_one_buffer(source) != 0) {
      return 1;
    }
  }
  allocation_count = 0;
  {
    allocation_counter counter;
    const reflect::json::dom::padded_string empty{
        std::string_view{}};
    const int allocations = allocation_count;
    counting_allocations = false;
    if (require(allocations == 0, "empty constructor allocated") != 0 ||
        require(empty.empty(), "explicit empty input is not empty") != 0 ||
        check_padded(std::string{}, empty, "empty content differs") != 0) {
      return 1;
    }
  }
  return 0;
}
