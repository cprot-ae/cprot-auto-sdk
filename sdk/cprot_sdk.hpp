#pragma once

#if defined(_MSC_VER)
  #define CPROT_NOINLINE __declspec(noinline)
  #include <intrin.h>
  #define CPROT_BARRIER() _ReadWriteBarrier()
#elif defined(__GNUC__) || defined(__clang__)
  #define CPROT_NOINLINE __attribute__((noinline))
  #define CPROT_BARRIER() __asm__ volatile("" ::: "memory")
#else
  #define CPROT_NOINLINE
  #define CPROT_BARRIER() do {} while (0)
#endif

#define CPROT_PROTECT_BEGIN() CPROT_BARRIER()
#define CPROT_PROTECT_END() CPROT_BARRIER()
#define CPROT_VM_BEGIN() CPROT_PROTECT_BEGIN()
#define CPROT_VM_END() CPROT_PROTECT_END()
#define CPROT_STR(str) (str)
