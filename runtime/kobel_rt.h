#ifndef KOBEL_RT_H
#define KOBEL_RT_H

#ifdef _WIN32
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#endif

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	const char* data;
	size_t len;
} kobel_str;

typedef struct {
	void* fn;
	void* env;
} kobel_closure;

typedef struct {
	const char* file;
	size_t line;
	size_t col;
	const char* fn;
} kobel_loc;

typedef struct {
	uint32_t code;
	const char* name;
	const char* desc;
} kobel_fault_meta;

typedef struct {
	bool is_ok;
	uint32_t code;
	kobel_loc origin;
	kobel_loc fail_at;
} __kobel_main_result;

typedef uint8_t* (*kobel_alloc_fn_t)(size_t size);

extern kobel_alloc_fn_t kobel_alloc_hook;

uint8_t* kobel_alloc(size_t size);
kobel_str kobel_null_str(void);
kobel_str kobel_from_cstr(const char* s);
const char* kobel_cstr(kobel_str s);
kobel_str kobel_slice(kobel_str s, size_t start, size_t end);
kobel_str kobel_slice1(kobel_str s, size_t start);
kobel_str kobel_concat(const kobel_str* parts, size_t count);
int kobel_streq(kobel_str a, kobel_str b);
int kobel_strcmp(kobel_str a, kobel_str b);
int kobel_memeq(const void* a, const void* b, size_t n);

#ifndef _WIN32
int kobel_path_info(const char* path, int32_t* kind_out, int64_t* mtime_out, int64_t* size_out);
void kobel_errno_clear(void);
int32_t kobel_errno_kind(void);
uint8_t* kobel_dir_open(const char* path);
const char* kobel_dir_next(uint8_t* d);
void kobel_dir_close(uint8_t* d);
#endif

#define KOBEL_STR(s) ((kobel_str){ (s), sizeof(s) - 1 })

#endif
