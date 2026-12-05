/* The SKMEM001 guest memory dumps of Alt+F8 captures, for the headless tests; read, never written. */
#ifndef SK_TESTS_NAV_DUMP_H
#define SK_TESTS_NAV_DUMP_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "navigation.h"

typedef struct {
    uint32_t va;
    uint8_t* bytes;
} dump_page_t;

typedef struct {
    dump_page_t* pages;
    int count;
    uint8_t scratch[NAV_CELLS_MAX * NAV_CELL_BYTES + 16];
} dump_t;

static int page_order(const void* a, const void* b) {
    const uint32_t x = ((const dump_page_t*)a)->va, y = ((const dump_page_t*)b)->va;
    return x < y ? -1 : x > y;
}

static int dump_load(dump_t* d, const char* path) {
    FILE* f = fopen(path, "rb");
    char magic[8];
    memset(d, 0, sizeof *d);
    if (!f) return 0;
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "SKMEM001", 8)) {
        fclose(f);
        return 0;
    }
    for (;;) {
        uint32_t head[2];
        uint8_t* page;
        if (fread(head, 4, 2, f) != 2 || head[1] != 4096) break;
        page = (uint8_t*)malloc(4096);
        if (!page || fread(page, 1, 4096, f) != 4096) {
            free(page);
            break;
        }
        d->pages = (dump_page_t*)realloc(d->pages, sizeof *d->pages * (size_t)(d->count + 1));
        d->pages[d->count].va = head[0];
        d->pages[d->count++].bytes = page;
    }
    fclose(f);
    qsort(d->pages, (size_t)d->count, sizeof *d->pages, page_order);
    return d->count > 0;
}

static void dump_free(dump_t* d) {
    for (int i = 0; i < d->count; i++) free(d->pages[i].bytes);
    free(d->pages);
}

static const uint8_t* dump_page(const dump_t* d, uint32_t base) {
    int lo = 0, hi = d->count - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (d->pages[mid].va == base) return d->pages[mid].bytes;
        if (d->pages[mid].va < base) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

/* Pages missing from a dump were all zero. */
static const uint8_t* dump_map(void* user, uint32_t va, uint32_t size) {
    dump_t* d = (dump_t*)user;
    if (va < 0x1000 || size > sizeof d->scratch || (uint64_t)va + size > 0x04000000u) return NULL;
    for (uint32_t i = 0; i < size;) {
        const uint32_t at = va + i, offset = at & 0xFFFu, chunk = 4096u - offset < size - i ? 4096u - offset : size - i;
        const uint8_t* page = dump_page(d, at - offset);
        if (page) memcpy(d->scratch + i, page + offset, chunk);
        else memset(d->scratch + i, 0, chunk);
        i += chunk;
    }
    return d->scratch;
}

#endif
