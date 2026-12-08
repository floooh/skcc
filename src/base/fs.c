// LLM maintained
#include "base/fs.h"
#include <stdio.h>

bool fs_read_file(arena_t* a, str_t path, str_t* out) {
    arena_t tmp;
    arena_init(&tmp, 4096);
    FILE* fp = fopen(str_cstr(&tmp, path), "rb");
    arena_free(&tmp);
    if (!fp) {
        return false;
    }
    bool ok = false;
    if (0 == fseek(fp, 0, SEEK_END)) {
        long size = ftell(fp);
        if ((size >= 0) && (size < (1L << 30)) && (0 == fseek(fp, 0, SEEK_SET))) {
            char* buf = (char*)arena_alloc(a, (size_t)size + 1);
            if (fread(buf, 1, (size_t)size, fp) == (size_t)size) {
                buf[size] = 0;
                out->ptr = buf;
                out->len = (int)size;
                ok = true;
            }
        }
    }
    fclose(fp);
    return ok;
}

bool fs_write_file(str_t path, const void* data, size_t size) {
    arena_t tmp;
    arena_init(&tmp, 4096);
    FILE* fp = fopen(str_cstr(&tmp, path), "wb");
    arena_free(&tmp);
    if (!fp) {
        return false;
    }
    bool ok = (size == 0) || (fwrite(data, 1, size, fp) == size);
    ok = (0 == fclose(fp)) && ok;
    return ok;
}

static bool is_sep(char c) {
    return (c == '/') || (c == '\\');
}

str_t fs_dirname(str_t path) {
    for (int i = path.len - 1; i >= 0; i--) {
        if (is_sep(path.ptr[i])) {
            return str_sub(path, 0, (i == 0) ? 1 : i);
        }
    }
    return str_sub(path, 0, 0);
}

static bool is_absolute(str_t p) {
    if ((p.len > 0) && is_sep(p.ptr[0])) {
        return true;
    }
    // windows drive letter
    return (p.len > 2) && (p.ptr[1] == ':') && is_sep(p.ptr[2]);
}

str_t fs_join(arena_t* a, str_t dir, str_t rel) {
    if ((dir.len == 0) || is_absolute(rel)) {
        return str_dup(a, rel);
    }
    if (is_sep(dir.ptr[dir.len - 1])) {
        return str_fmt(a, "%.*s%.*s", STR_ARG(dir), STR_ARG(rel));
    }
    return str_fmt(a, "%.*s/%.*s", STR_ARG(dir), STR_ARG(rel));
}
