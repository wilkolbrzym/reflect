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

extern "C" int union_width_div(int a) {
  union {
    long long wide;
    int narrow;
  } value;
  value.wide = 1LL << 32;
  if (value.wide != 0) {
    return a / value.narrow;
  }
  return 0;
}

extern "C" int union_narrow_guard_div(int a) {
  union {
    unsigned int narrow;
    long long wide;
  } value;
  value.wide = 1LL << 32;
  if (value.narrow != 0) {
    return a / value.wide;
  }
  return 0;
}

extern "C" int union_pointer_type_div(int a) {
  union {
    const void* pointer;
    long long value;
  } storage;
  storage.pointer = &storage;
  if (storage.pointer != nullptr) {
    return a / storage.value;
  }
  return 0;
}

extern "C" int divide_by_minus_one(int a) {
  volatile int minus_one = -1;
  return a / minus_one;
}

extern "C" int signed_add_unknown(int a, int b) { return a + b; }

extern "C" int signed_mul_unknown(int a, int b) { return a * b; }

extern "C" int signed_neg_unknown(int a) { return -a; }

extern "C" int signed_add_masked(int a, int b) {
  return (a & 0xff) + (b & 0xff);
}

extern "C" int signed_mul_masked(int a, int b) {
  return (a & 0xff) * (b & 0xff);
}

extern "C" int signed_add_guarded(int a, int b) {
  if (a < 0 || a > 100 || b < 0 || b > 100) {
    return 0;
  }
  return a + b;
}

extern "C" int signed_neg_guarded(int a) {
  if (a < -100 || a > 100) {
    return 0;
  }
  return -a;
}

extern "C" int shift_unknown(int a, int b) { return a << b; }

extern "C" int shift_right_unknown(int a, int b) { return a >> b; }

extern "C" int shift_volatile(int a, volatile int* exponent) {
  return a << *exponent;
}

extern "C" int shift_const(int a) { return a << 3; }

extern "C" int shift_right_const(int a) { return a >> 3; }

extern "C" unsigned shift_unsigned_const(unsigned a) { return a >> 3; }

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wshift-count-overflow"
extern "C" int shift_const_bad(int a) { return a << 32; }
#pragma clang diagnostic pop

extern "C" int shift_masked(int a, int b) { return a << (b & 31); }

extern "C" int shift_guarded(int a, int b) {
  if (b < 0 || b >= 32) {
    return 0;
  }
  return a << b;
}

extern "C" unsigned shift_unsigned_guarded(unsigned a, unsigned b) {
  if (b >= 32) {
    return 0;
  }
  return a << b;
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
  if (argc > 1 && std::strcmp(argv[1], "add_overflow") == 0) {
    volatile int maximum = INT_MAX;
    volatile int one = 1;
    return signed_add_unknown(maximum, one);
  }
  if (argc > 1 && std::strcmp(argv[1], "shift_exponent") == 0) {
    volatile int count = 32;
    return shift_unknown(1, count);
  }
  if (argc > 1 && std::strcmp(argv[1], "shift_const_bad") == 0) {
    return shift_const_bad(1);
  }
  volatile int two = 2;
  volatile int three = 3;
  volatile int hundred = 100;
  volatile int ten = 10;
  volatile int twenty = 20;
  volatile int count = 3;
  const unsigned sum =
      static_cast<unsigned>(divide_unknown(100, two)) +
      static_cast<unsigned>(divide_rem_unknown(101, two)) +
      static_cast<unsigned>(divide_const(100)) +
      static_cast<unsigned>(divide_one(100)) +
      static_cast<unsigned>(divide_volatile(100, &two)) +
      static_cast<unsigned>(guarded_divide(100, two)) +
      static_cast<unsigned>(assumed_divide(100, two)) +
      static_cast<unsigned>(divide_by_minus_one(100)) +
      static_cast<unsigned>(signed_add_unknown(100, two)) +
      static_cast<unsigned>(signed_mul_unknown(hundred, two)) +
      static_cast<unsigned>(signed_neg_unknown(hundred)) +
      static_cast<unsigned>(signed_add_masked(hundred, two)) +
      static_cast<unsigned>(signed_mul_masked(ten, twenty)) +
      static_cast<unsigned>(signed_add_guarded(ten, twenty)) +
      static_cast<unsigned>(signed_neg_guarded(ten)) +
      static_cast<unsigned>(shift_unknown(1, count)) +
      static_cast<unsigned>(shift_right_unknown(64, two)) +
      static_cast<unsigned>(shift_volatile(1, &count)) +
      static_cast<unsigned>(shift_const(1)) +
      static_cast<unsigned>(shift_right_const(64)) +
      static_cast<unsigned>(shift_unsigned_const(64U)) +
      static_cast<unsigned>(shift_masked(1, count)) +
      static_cast<unsigned>(shift_guarded(1, count)) +
      static_cast<unsigned>(shift_unsigned_guarded(1, count));
  return sum == 855U ? 0 : 1;
}
