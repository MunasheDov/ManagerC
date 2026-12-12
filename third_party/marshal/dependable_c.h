

#ifndef DEPENDABLE_C_HEADER
#define DEPENDABLE_C_HEADER

/* restrict */
#if __STDC_VERSION__ >= 199901L
#define RESTRICT restrict
#elif defined(_MSC_BUILD) || defined(__clang__) || defined(__GNUC__)
#define RESTRICT __restrict
#else
#define RESTRICT 
#endif

/* inline */
#if __STDC_VERSION__ >= 202301L
#define INLINE [[inline]]
#elif __STDC_VERSION__ >= 199901L
#define INLINE inline
#elif defined(__clang__) || defined(__GNUC__)
#define INLINE __inline__
#elif defined(_MSC_BUILD)
#define INLINE __inline
#elif 
#define INLINE
#endif

/* unreachable */
#if __STDC_VERSION__ >= 202301L
#define UNREACHABLE unreachable
#elif defined(_MSC_BUILD)
#define UNREACHABLE __assume(0)
#elif defined(__clang__) || defined(__GNUC__)
#define UNREACHABLE __builtin_unreachable
#else
#define UNREACHABLE
#endif

/* Expect */
#if defined(__clang__) || defined(__GNUC__)
#define EXPECT(expr) __builtin_expect(!!(expr), 1)
#else 
#define EXPECT(expr)
#endif

/* OffsetOf */
#if defined(__clang__) || defined(__GNUC__) || defined _CRT_USE_BUILTIN_OFFSETOF
#define OFFSETOF(structure, member) __builtin_offsetof(structure, member)
#else
#define OFFSETOF(structure, member) ((size_t)&(((structure*)(void *)0)->member))
#endif

/* Fallthrough */
#if __STDC_VERSION__ >= 202301L
#define FALLTHROUGH [[fallthrough]]
#elif (defined(__GNUC__) && __GNUC__ >= 7) || \
    (defined(__clang__) && __clang_major__ >= 10)
#define FALLTHROUGH  __attribute__((fallthrough))
#else
#define FALLTHROUGH
#endif

/* flexible array member */

#if __STDC_VERSION__ >= 199901L
#define FLEXIBLE_ARRAY_MEMBER 
#define FLEXIBLE_ARRAY_MEMBER_SUBTRACT 0
#elif defined(__clang__) || defined(__GNUC__)
#define FLEXIBLE_ARRAY_MEMBER 0
#define FLEXIBLE_ARRAY_MEMBER_SUBTRACT 0
#else 
#define FLEXIBLE_ARRAY_MEMBER 1
#define FLEXIBLE_ARRAY_MEMBER_SUBTRACT 1
#endif
 
#ifndef NO_DEPENDABLE_C_TYPES
#if __STDC_VERSION__ >= 199901L
#include <stdint.h>
typedef int8_t int8;
typedef int16_t int16;
typedef int32_t int32;
typedef int64_t int64;
typedef uint8_t uint8;
typedef uint16_t uint16;
typedef uint32_t uint32;
typedef uint64_t uint64;
#elif defined(_MSC_BUILD)
typedef signed char int8;
typedef signed short int16;
typedef signed long int32;
typedef signed _int64 int64;
typedef unsigned char uint8;
typedef unsigned short uint16;
typedef unsigned long uint32;
typedef unsigned _int64 uint64;
#else
typedef signed char int8;
typedef signed short int16;
typedef signed long int32;
typedef signed long long int64;
typedef unsigned char uint8;
typedef unsigned short uint16;
typedef unsigned long uint32;
typedef unsigned long long uint64;
#endif
#endif
#endif

#if defined(_MSC_VER)
#define _CRT_SECURE_NO_WARNINGS /* enable old sprintf functions. Beware! */
#endif 
#if defined(__clang__)
#pragma clang diagnostic error "-Wshift-count-overflow"
#pragma clang diagnostic ignored "-Wunused-variable"
#endif 
/*
__ARM_ACLE 
_Noreturn
__attribute__ ((deprecated));
__attribute__ ((noreturn))
*/