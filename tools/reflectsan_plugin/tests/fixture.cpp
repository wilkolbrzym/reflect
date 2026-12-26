#include <climits>
#include <cstring>

extern "C" int divide_unknown(int a, int b) { return a / b; }

extern "C" int divide_rem_unknown(int a, int b) { return a % b; }

extern "C" int divide_const(int a) { return a / 2; }

extern "C" int divide_one(int a) { return a / 1; }

extern "C" int divide_volatile(int a, volatile int* divisor) {
  return a / *divisor;
}

extern "C" int guarded_divide(int a, int b) {
  if (b == 0) {
    return 0;
  }
  return a / b;
}

extern "C" int assumed_divide(int a, int b) {
  __builtin_assume(b != 0);
  return a / b;
}

extern "C" int divide_by_minus_one(int a) {
  volatile int minus_one = -1;
  return a / minus_one;
}

int main(int argc, char** argv) {
  if (argc > 1 && std::strcmp(argv[1], "divzero") == 0) {
    volatile int zero = 0;
    return divide_volatile(7, &zero);
  }
  if (argc > 1 && std::strcmp(argv[1], "overflow") == 0) {
    volatile int dividend = INT_MIN;
    volatile int divisor = -1;
    return divide_unknown(dividend, divisor);
  }
  if (argc > 1 && std::strcmp(argv[1], "guard_divzero") == 0) {
    volatile int divisor = 0;
    return guarded_divide(7, divisor);
  }
  volatile int two = 2;
  const int sum = divide_unknown(100, two) +
                  divide_rem_unknown(101, two) +
                  divide_const(100) + divide_one(100) +
                  divide_volatile(100, &two) +
                  guarded_divide(100, two) +
                  assumed_divide(100, two) +
                  divide_by_minus_one(100);
  return sum == 251 ? 0 : 1;
}
