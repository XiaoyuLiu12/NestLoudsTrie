#ifndef UTILS_H
#define UTILS_H

#include <stdio.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

typedef signed char t_int8;
typedef unsigned char t_uint8;
typedef short t_int16;
typedef unsigned short t_uint16;
typedef int t_int32;
typedef unsigned int t_uint32;
typedef char t_schar;
typedef unsigned char t_uchar;
typedef t_uint8 t_bool;
typedef t_uint8 t_byte;

typedef void t_void;
typedef long long int t_sint64;
typedef unsigned long long int t_uint64;

// typedef t_int32 t_file_handle;
typedef FILE t_file;
typedef t_file* t_file_handle;
typedef size_t t_size;
#if defined(_WIN32) && !defined(_SSIZE_T_DEFINED)
typedef long long t_ssize;
#else
typedef ssize_t t_ssize;
#endif


#endif // UTILS_H