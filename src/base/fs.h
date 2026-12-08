// LLM maintained
// fs: file read/write and path helpers.
#pragma once
#include "base/str.h"

// read a whole file, result is null-terminated, returns false on failure
bool fs_read_file(arena_t* a, str_t path, str_t* out);
bool fs_write_file(str_t path, const void* data, size_t size);
// directory part of a path without trailing separator, "" when none
str_t fs_dirname(str_t path);
// join dir and rel with '/', returns rel when dir is empty or rel is absolute
str_t fs_join(arena_t* a, str_t dir, str_t rel);
