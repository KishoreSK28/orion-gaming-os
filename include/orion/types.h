#ifndef ORION_TYPES_H
#define ORION_TYPES_H

/* Basic integer types for freestanding kernel code */

typedef unsigned char   uint8_t;
typedef unsigned short  uint16_t;
typedef unsigned int    uint32_t;
typedef unsigned long   uint64_t;

typedef signed char     int8_t;
typedef signed short    int16_t;
typedef signed int      int32_t;
typedef signed long     int64_t;

typedef uint64_t        size_t;
typedef int64_t         ssize_t;
typedef uint64_t        uintptr_t;

#define NULL            ((void *)0)
/* Use _Bool (C99) rather than 'bool' which is a keyword in C23 */
typedef _Bool           bool;
#define true            ((bool)1)
#define false           ((bool)0)

#endif /* ORION_TYPES_H */