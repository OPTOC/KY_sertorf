/* ring_buffer.c */

#include "ring_buffer.h"
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"


static bool rb_lock(RingBuffer *rb) {
    return (xSemaphoreTake(rb->lock, portMAX_DELAY) == pdTRUE);
}

static void rb_unlock(RingBuffer *rb) {
    xSemaphoreGive(rb->lock);
}

bool rb_init(RingBuffer *rb, size_t capacity, size_t elem_size) {
    rb->buffer = malloc(capacity * elem_size);
    if (!rb->buffer) return false;
    rb->max   = capacity;
    rb->sz    = elem_size;
    rb->head  = 0;
    rb->tail  = 0;
    rb->full  = false;
    // 初始化互斥锁
    rb->lock = xSemaphoreCreateMutex();
    if (!rb->lock) {
        free(rb->buffer);
        rb->buffer = NULL;
        return false;
    }
    return true;
}

void rb_free(RingBuffer *rb) {
    if (rb->lock) {
        vSemaphoreDelete(rb->lock);
        rb->lock = NULL;
    }
    free(rb->buffer);
    rb->buffer = NULL;
}

void rb_reset(RingBuffer *rb) {
    if (!rb_lock(rb)) {
        return;
    }
    rb->head = rb->tail = 0;
    rb->full = false;
    rb_unlock(rb);
}

bool rb_empty(const RingBuffer *rb) {
    bool empty = false;
    if (rb_lock((RingBuffer *)rb)) {
        empty = (!rb->full && (rb->head == rb->tail));
        rb_unlock((RingBuffer *)rb);
    }
    return empty;
}

bool rb_full(const RingBuffer *rb) {
    bool full = false;
    if (rb_lock((RingBuffer *)rb)) {
        full = rb->full;
        rb_unlock((RingBuffer *)rb);
    }
    return full;
}

bool rb_put(RingBuffer *rb, const void *data) {
    if (!rb_lock(rb)) {
        return false;
    }
    if (rb->full) {
        rb_unlock(rb);
        return false;
    }
    memcpy((char*)rb->buffer + (rb->head * rb->sz), data, rb->sz);
    rb->head = (rb->head + 1) % rb->max;
    rb->full = (rb->head == rb->tail);
    rb_unlock(rb);
    return true;
}

bool rb_get(RingBuffer *rb, void *data) {
    if (!rb_lock(rb)) {
        return false;
    }
    if (!rb->full && (rb->head == rb->tail)) {
        rb_unlock(rb);
        return false;
    }
    memcpy(data, (char*)rb->buffer + (rb->tail * rb->sz), rb->sz);
    rb->full = false;
    rb->tail = (rb->tail + 1) % rb->max;
    rb_unlock(rb);
    return true;
}

size_t rb_size(const RingBuffer *rb) {
    size_t size = 0;
    if (rb_lock((RingBuffer *)rb)) {
        if (rb->full) {
            size = rb->max;
        } else if (rb->head >= rb->tail) {
            size = rb->head - rb->tail;
        } else {
            size = rb->max + rb->head - rb->tail;
        }
        rb_unlock((RingBuffer *)rb);
    }
    return size;
}

size_t rb_get_bulk(RingBuffer *rb, void *data, size_t len) {
    if (!rb_lock(rb)) {
        return 0;
    }
    if (!rb->full && (rb->head == rb->tail)) {
        rb_unlock(rb);
        return 0;
    }
    size_t curr_size;
    if (rb->full) {
        curr_size = rb->max;
    } else if (rb->head >= rb->tail) {
        curr_size = rb->head - rb->tail;
    } else {
        curr_size = rb->max + rb->head - rb->tail;
    }
    size_t to_read = len < curr_size ? len : curr_size;

    // 第一次拷贝：从 tail 到缓冲区末尾
    size_t cnt1 = rb->max - rb->tail;
    if (cnt1 > to_read) cnt1 = to_read;
    memcpy(data,
        (char*)rb->buffer + rb->tail * rb->sz,
        cnt1 * rb->sz);

    // 第二次拷贝：如果需要，从缓冲区开头继续读取
    size_t cnt2 = to_read - cnt1;
    if (cnt2 > 0) {
        memcpy((char*)data + cnt1 * rb->sz,
            rb->buffer,
            cnt2 * rb->sz);
    }

    rb->tail = (rb->tail + to_read) % rb->max;
    rb->full = false;
    rb_unlock(rb);
    return to_read;
}

size_t rb_put_bulk(RingBuffer *rb, const void *data, size_t len) {
    if (!rb_lock(rb)) {
        return 0;
    }
    if (rb->full) {
        rb_unlock(rb);
        return 0;
    }
    size_t curr_size;
    if (rb->head >= rb->tail) {
        curr_size = rb->head - rb->tail;
    } else {
        curr_size = rb->max + rb->head - rb->tail;
    }
    size_t avail = rb->max - curr_size;
    size_t to_write = len < avail ? len : avail;
    if (to_write == 0) {
        rb_unlock(rb);
        return 0;
    }

    // 第一次拷贝：从 head 开始直到缓冲区末尾
    size_t cnt1 = rb->max - rb->head;
    if (cnt1 > to_write) {
        cnt1 = to_write;
    }
    memcpy((char*)rb->buffer + rb->head * rb->sz,
        data,
        cnt1 * rb->sz);

    // 第二次拷贝：如果还要写入，则回绕到缓冲区开头
    size_t cnt2 = to_write - cnt1;
    if (cnt2 > 0) {
        memcpy(rb->buffer,
            (const char*)data + cnt1 * rb->sz,
            cnt2 * rb->sz);
    }

    // 更新 head 索引
    rb->head = (rb->head + to_write) % rb->max;
    // 如果写满，则置 full
    if (to_write == avail) {
        rb->full = true;
    }
    rb_unlock(rb);
    return to_write;
}
