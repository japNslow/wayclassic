#pragma once

#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>

/* A Parcel can outlive arbitrarily many other transactions. Losing even one
 * BC_FREE_BUFFER leaves binderd's one-way queue for that object blocked.
 * Keep the active ranges sorted, reuse only holes, and associate the wire
 * id with the allocation before publishing it to another Binder thread. */
struct b_buffer {
    size_t start, size;
    uint64_t id;
    struct b_buffer *next;
};

static uint8_t *g_arena;
static size_t g_arena_sz;
static struct b_buffer *g_buffers;
static pthread_mutex_t g_arena_mu = PTHREAD_MUTEX_INITIALIZER;

static void *b_alloc(size_t size, uint64_t id) {
    if (!g_arena || !size || size > g_arena_sz || size > SIZE_MAX - 7) return NULL;
    size = (size + 7) & ~(size_t)7;
    struct b_buffer *entry = malloc(sizeof(*entry));
    if (!entry) return NULL;
    pthread_mutex_lock(&g_arena_mu);
    size_t start = 0;
    struct b_buffer **link = &g_buffers;
    while (*link && (*link)->start - start < size) {
        start = (*link)->start + (*link)->size;
        link = &(*link)->next;
    }
    if (size > g_arena_sz - start) {
        pthread_mutex_unlock(&g_arena_mu);
        free(entry);
        return NULL;
    }
    *entry = (struct b_buffer){start, size, id, *link};
    *link = entry;
    pthread_mutex_unlock(&g_arena_mu);
    return g_arena + start;
}

static uint64_t b_take_buf(uintptr_t ptr) {
    pthread_mutex_lock(&g_arena_mu);
    struct b_buffer **link = &g_buffers;
    while (*link && (uintptr_t)(g_arena + (*link)->start) != ptr)
        link = &(*link)->next;
    struct b_buffer *entry = *link;
    if (entry) *link = entry->next;
    pthread_mutex_unlock(&g_arena_mu);
    if (!entry) return 0;
    uint64_t id = entry->id;
    free(entry);
    return id;
}
