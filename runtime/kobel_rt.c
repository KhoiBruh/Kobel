#include "kobel_rt.h"

#ifndef _WIN32
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

kobel_alloc_fn_t kobel_alloc_hook = NULL;

uint8_t* kobel_alloc(size_t size) {
	if (kobel_alloc_hook) return kobel_alloc_hook(size);
	return (uint8_t*)malloc(size == 0 ? 1 : size);
}

kobel_str kobel_null_str(void) {
	return (kobel_str){ NULL, 0 };
}

kobel_str kobel_from_cstr(const char* s) {
	return s ? (kobel_str){ s, strlen(s) } : (kobel_str){ NULL, 0 };
}

const char* kobel_cstr(kobel_str s) {
	if (!s.data) return "";
	if (s.data[s.len] == 0) return s.data;
	char* r = (char*)kobel_alloc(s.len + 1);
	if (!r) return "";
	memcpy(r, s.data, s.len);
	r[s.len] = 0;
	return r;
}

kobel_str kobel_slice(kobel_str s, size_t start, size_t end) {
	if (!s.data) return (kobel_str){ NULL, 0 };
	if (end > s.len) end = s.len;
	if (start > end) start = end;
	return (kobel_str){ s.data + start, end - start };
}

kobel_str kobel_slice1(kobel_str s, size_t start) {
	return kobel_slice(s, start, s.len);
}

kobel_str kobel_concat(const kobel_str* parts, size_t count) {
	size_t total = 0;
	for (size_t i = 0; i < count; i++) {
		total += parts[i].len;
	}
	char* r = (char*)kobel_alloc(total + 1);
	if (!r) return KOBEL_STR("");
	size_t off = 0;
	for (size_t i = 0; i < count; i++) {
		if (parts[i].len > 0) {
			memcpy(r + off, parts[i].data, parts[i].len);
			off += parts[i].len;
		}
	}
	r[total] = 0;
	return (kobel_str){ r, total };
}

int kobel_streq(kobel_str a, kobel_str b) {
	return a.len == b.len && (a.len == 0 || memcmp(a.data, b.data, a.len) == 0);
}

int kobel_strcmp(kobel_str a, kobel_str b) {
	size_t n = a.len < b.len ? a.len : b.len;
	int c = n > 0 ? memcmp(a.data, b.data, n) : 0;
	if (c != 0) return c;
	return (a.len > b.len) - (a.len < b.len);
}

int kobel_memeq(const void* a, const void* b, size_t n) {
	return memcmp(a, b, n) == 0;
}

#ifndef _WIN32
int kobel_path_info(const char* path, int32_t* kind_out, int64_t* mtime_out, int64_t* size_out) {
	struct stat st;
	if (!path || !path[0] || stat(path, &st) != 0) {
		if (kind_out) *kind_out = 0;
		return 0;
	}
	if (kind_out) *kind_out = S_ISDIR(st.st_mode) ? 1 : (S_ISREG(st.st_mode) ? 2 : 3);
	if (mtime_out) *mtime_out = (int64_t)st.st_mtime;
	if (size_out) *size_out = (int64_t)st.st_size;
	return 1;
}

void kobel_errno_clear(void) { errno = 0; }

int32_t kobel_errno_kind(void) {
	switch (errno) {
		case 0: return 0;
#ifdef ENOENT
		case ENOENT: return 1;
#endif
#if defined(EACCES) || defined(EPERM)
#ifdef EACCES
		case EACCES: return 2;
#endif
#ifdef EPERM
		case EPERM: return 2;
#endif
#endif
#ifdef EEXIST
		case EEXIST: return 3;
#endif
#ifdef ENOTDIR
		case ENOTDIR: return 4;
#endif
#ifdef EISDIR
		case EISDIR: return 5;
#endif
#ifdef EINVAL
		case EINVAL: return 6;
#endif
#ifdef ENAMETOOLONG
		case ENAMETOOLONG: return 6;
#endif
#ifdef ENOMEM
		case ENOMEM: return 7;
#endif
		default: return 8;
	}
}

uint8_t* kobel_dir_open(const char* path) { return (uint8_t*)opendir(path); }

const char* kobel_dir_next(uint8_t* d) {
	struct dirent* e = readdir((DIR*)d);
	return e ? e->d_name : NULL;
}

void kobel_dir_close(uint8_t* d) { closedir((DIR*)d); }
#endif
