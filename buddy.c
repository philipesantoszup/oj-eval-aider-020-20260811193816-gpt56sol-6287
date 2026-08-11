#include "buddy.h"

#include <stdint.h>
#include <stdlib.h>

#define PAGE_SIZE 4096U
#define MAX_RANK 16
#define NO_INDEX (-1)

enum page_state {
    PAGE_INVALID = 0,
    PAGE_INTERIOR,
    BLOCK_FREE,
    BLOCK_ALLOCATED
};

typedef struct page_info {
    int owner;
    int next;
    int previous;
    unsigned char rank;
    unsigned char state;
} page_info;

static unsigned char *pool_start;
static int page_count;
static page_info *pages;
static int free_heads[MAX_RANK + 1];
static int free_counts[MAX_RANK + 1];

static int pages_in_rank(int rank)
{
    return 1 << (rank - 1);
}

static int valid_rank(int rank)
{
    return rank >= 1 && rank <= MAX_RANK;
}

static void set_block(int start, int rank, unsigned char state)
{
    int count = pages_in_rank(rank);
    int index;

    for (index = start; index < start + count; ++index) {
        pages[index].owner = start;
        pages[index].next = NO_INDEX;
        pages[index].previous = NO_INDEX;
        pages[index].rank = 0;
        pages[index].state = PAGE_INTERIOR;
    }

    pages[start].rank = (unsigned char)rank;
    pages[start].state = state;
}

static void add_free_block(int index, int rank)
{
    int old_head = free_heads[rank];

    pages[index].previous = NO_INDEX;
    pages[index].next = old_head;

    if (old_head != NO_INDEX) {
        pages[old_head].previous = index;
    }

    free_heads[rank] = index;
    ++free_counts[rank];
}

static void remove_free_block(int index, int rank)
{
    int previous = pages[index].previous;
    int next = pages[index].next;

    if (previous == NO_INDEX) {
        free_heads[rank] = next;
    } else {
        pages[previous].next = next;
    }

    if (next != NO_INDEX) {
        pages[next].previous = previous;
    }

    pages[index].previous = NO_INDEX;
    pages[index].next = NO_INDEX;
    --free_counts[rank];
}

static int pointer_to_page(const void *pointer)
{
    uintptr_t address;
    uintptr_t base;
    uintptr_t offset;
    size_t pool_size;

    if (pages == NULL || pointer == NULL) {
        return NO_INDEX;
    }

    address = (uintptr_t)pointer;
    base = (uintptr_t)pool_start;

    if (address < base) {
        return NO_INDEX;
    }

    offset = address - base;
    pool_size = (size_t)page_count * PAGE_SIZE;

    if (offset >= pool_size || offset % PAGE_SIZE != 0U) {
        return NO_INDEX;
    }

    return (int)(offset / PAGE_SIZE);
}

int init_page(void *p, int pgcount)
{
    page_info *new_pages;
    page_info *old_pages;
    size_t pool_size;
    int index;
    int rank;

    if (p == NULL || pgcount <= 0) {
        return -EINVAL;
    }

    if ((size_t)pgcount > SIZE_MAX / sizeof(*new_pages) ||
        (size_t)pgcount > SIZE_MAX / PAGE_SIZE) {
        return -ENOSPC;
    }

    pool_size = (size_t)pgcount * PAGE_SIZE;
    if (pool_size > (size_t)(UINTPTR_MAX - (uintptr_t)p)) {
        return -EINVAL;
    }

    new_pages = (page_info *)malloc((size_t)pgcount * sizeof(*new_pages));
    if (new_pages == NULL) {
        return -ENOSPC;
    }

    old_pages = pages;
    pages = new_pages;
    pool_start = (unsigned char *)p;
    page_count = pgcount;

    for (rank = 0; rank <= MAX_RANK; ++rank) {
        free_heads[rank] = NO_INDEX;
        free_counts[rank] = 0;
    }

    for (index = 0; index < page_count; ++index) {
        pages[index].owner = NO_INDEX;
        pages[index].next = NO_INDEX;
        pages[index].previous = NO_INDEX;
        pages[index].rank = 0;
        pages[index].state = PAGE_INVALID;
    }

    index = 0;
    while (index < page_count) {
        int remaining = page_count - index;
        int block_size;

        rank = MAX_RANK;
        while (rank > 1) {
            block_size = pages_in_rank(rank);
            if (block_size <= remaining && index % block_size == 0) {
                break;
            }
            --rank;
        }

        block_size = pages_in_rank(rank);
        set_block(index, rank, BLOCK_FREE);
        add_free_block(index, rank);
        index += block_size;
    }

    free(old_pages);
    return OK;
}

void *alloc_pages(int rank)
{
    int available_rank;
    int index;

    if (!valid_rank(rank) || pages == NULL) {
        return ERR_PTR(-EINVAL);
    }

    available_rank = rank;
    while (available_rank <= MAX_RANK &&
           free_heads[available_rank] == NO_INDEX) {
        ++available_rank;
    }

    if (available_rank > MAX_RANK) {
        return ERR_PTR(-ENOSPC);
    }

    index = free_heads[available_rank];
    remove_free_block(index, available_rank);

    while (available_rank > rank) {
        int child_rank = available_rank - 1;
        int half_size = pages_in_rank(child_rank);
        int right_index = index + half_size;

        set_block(index, child_rank, BLOCK_FREE);
        set_block(right_index, child_rank, BLOCK_FREE);
        add_free_block(right_index, child_rank);
        available_rank = child_rank;
    }

    set_block(index, rank, BLOCK_ALLOCATED);
    return pool_start + (size_t)index * PAGE_SIZE;
}

int return_pages(void *p)
{
    int index = pointer_to_page(p);
    int rank;

    if (index == NO_INDEX ||
        pages[index].owner != index ||
        pages[index].state != BLOCK_ALLOCATED) {
        return -EINVAL;
    }

    rank = pages[index].rank;
    if (!valid_rank(rank)) {
        return -EINVAL;
    }

    set_block(index, rank, BLOCK_FREE);

    while (rank < MAX_RANK) {
        int block_size = pages_in_rank(rank);
        int buddy = index ^ block_size;
        int merged;

        if (buddy < 0 ||
            (long long)buddy + block_size > page_count ||
            pages[buddy].owner != buddy ||
            pages[buddy].state != BLOCK_FREE ||
            pages[buddy].rank != rank) {
            break;
        }

        remove_free_block(buddy, rank);
        merged = buddy < index ? buddy : index;
        ++rank;
        index = merged;
        set_block(index, rank, BLOCK_FREE);
    }

    add_free_block(index, rank);
    return OK;
}

int query_ranks(void *p)
{
    int index = pointer_to_page(p);
    int owner;
    int rank;

    if (index == NO_INDEX) {
        return -EINVAL;
    }

    owner = pages[index].owner;
    if (owner < 0 || owner >= page_count) {
        return -EINVAL;
    }

    if (pages[owner].state != BLOCK_FREE &&
        pages[owner].state != BLOCK_ALLOCATED) {
        return -EINVAL;
    }

    rank = pages[owner].rank;
    if (!valid_rank(rank)) {
        return -EINVAL;
    }

    return rank;
}

int query_page_counts(int rank)
{
    if (!valid_rank(rank) || pages == NULL) {
        return -EINVAL;
    }

    return free_counts[rank];
}
