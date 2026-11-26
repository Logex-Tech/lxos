/* Message queues of fixed-size messages, copied in and out of a caller buffer. */
#ifndef LXOS_QUEUE_H
#define LXOS_QUEUE_H

#include "lxos/types.h"

#if LXOS_COMPONENT_QUEUE

struct lx_queue {
	struct lx_list send_waiters;
	struct lx_list recv_waiters;
	uint8_t *buf;
	uint16_t msg_size;
	uint16_t capacity; /* Messages the buffer holds. */
	uint16_t head;     /* Index of the oldest message. */
	uint16_t count;
};

/* Bytes of buffer a queue of capacity messages of msg_size bytes needs. */
#define LX_QUEUE_BUF_SIZE(msg_size, capacity) ((size_t)(msg_size) * (size_t)(capacity))

lx_err_t lx_queue_init(struct lx_queue *q, void *buf, size_t msg_size, size_t capacity);

/* Copy msg_size bytes in or out. Block while the queue is full or empty. */
lx_err_t lx_queue_send(struct lx_queue *q, const void *msg, lx_tick_t timeout);
lx_err_t lx_queue_recv(struct lx_queue *q, void *msg, lx_tick_t timeout);

/* Never block; return LX_ERR_AGAIN when the queue is full or empty. */
lx_err_t lx_isr_queue_send(struct lx_queue *q, const void *msg);
lx_err_t lx_isr_queue_recv(struct lx_queue *q, void *msg);

size_t lx_queue_count(const struct lx_queue *q);

#endif
#endif
