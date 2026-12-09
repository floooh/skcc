// LLM maintained
#include <stdio.h>

bool fs_read_file(_skcc_arena_t* a, _skcc_str_t path, _skcc_str_t* out) {
    _skcc_arena_t tmp;
    _skcc_arena_init(&tmp, 4096);
    FILE* fp = fopen(_skcc_str_cstr(&tmp, path), "rb");
    _skcc_arena_free(&tmp);
    if (!fp) {
        return false;
    }
    bool ok = false;
    if (0 == fseek(fp, 0, SEEK_END)) {
        long size = ftell(fp);
        if ((size >= 0) && (size < (1L << 30)) && (0 == fseek(fp, 0, SEEK_SET))) {
            char* buf = (char*)_skcc_arena_alloc(a, (size_t)size + 1);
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

bool fs_write_file(_skcc_str_t path, const void* data, size_t size) {
    _skcc_arena_t tmp;
    _skcc_arena_init(&tmp, 4096);
    FILE* fp = fopen(_skcc_str_cstr(&tmp, path), "wb");
    _skcc_arena_free(&tmp);
    if (!fp) {
        return false;
    }
    bool ok = (size == 0) || (fwrite(data, 1, size, fp) == size);
    ok = (0 == fclose(fp)) && ok;
    return ok;
}
