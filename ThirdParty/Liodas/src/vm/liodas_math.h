#ifndef liodas_math_h
#define liodas_math_h

#include <math.h>
#include <stdint.h>

// A union to let us reinterpret a double as raw bits and back.
typedef union
{
  uint64_t bits64;
  uint32_t bits32[2];
  double num;
} LiodasDoubleBits;

#define LIODAS_DOUBLE_QNAN_POS_MIN_BITS (UINT64_C(0x7FF8000000000000))
#define LIODAS_DOUBLE_QNAN_POS_MAX_BITS (UINT64_C(0x7FFFFFFFFFFFFFFF))

#define LIODAS_DOUBLE_NAN (liodasDoubleFromBits(LIODAS_DOUBLE_QNAN_POS_MIN_BITS))

static inline double liodasDoubleFromBits(uint64_t bits)
{
  LiodasDoubleBits data;
  data.bits64 = bits;
  return data.num;
}

static inline uint64_t liodasDoubleToBits(double num)
{
  LiodasDoubleBits data;
  data.num = num;
  return data.bits64;
}

#endif
