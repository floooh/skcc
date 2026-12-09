// LLM maintained
// fs: file read/write and path helpers.
#pragma once

// read a whole file, text is null-terminated, !ok on failure
_skcc_input_read_t fs_read_file(_skcc_arena_t* a, _skcc_str_t path);
bool fs_write_file(_skcc_str_t path, const void* data, size_t size);
