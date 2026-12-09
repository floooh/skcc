// LLM maintained
// fs: file read/write and path helpers.
#pragma once

// read a whole file, result is null-terminated, returns false on failure
bool fs_read_file(_skcc_arena_t* a, _skcc_str_t path, _skcc_str_t* out);
bool fs_write_file(_skcc_str_t path, const void* data, size_t size);
