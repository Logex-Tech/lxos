/* Message queues: fixed-size messages in a caller-provided ring buffer.
 *
 * Messages are handed over directly to blocked threads, so a waiter never
 * loses its turn to a thread that arrives later:
 *   - A receiver blocks only while the queue is empty. A sender that finds a
 *     receiver waiting copies its message straight into the receiver's
 *     buffer (wait_data) and wakes it.
 *   - A sender blocks only while the queue is full. A receiver that takes a
 *     message from a full queue moves the first blocked sender's message
 *     (wait_data) into the freed slot and wakes that sender.
 * Copies run with the irq lock held, so keep messages small. */
#include <string.h>

#include "lxos/internal/kernel.h"

#if LXOS_COMPONENT_QUEUE

static void *lx_queue_slot(struct lx_queue *q, unsigned i)
{
	if (i >= q->capacity)
		i -= q->capacity;
	return q->buf + (size_t)i * q->msg_size;
}

/* Appends msg; the caller checked there is room. */
static void lx_queue_put(struct lx_queue *q, const void *msg)
{
	memcpy(lx_queue_slot(q, (unsigned)q->head + q->count), msg, q->msg_size);
	q->count++;
}

lx_err_t lx_queue_init(struct lx_queue *q, void *buf, size_t msg_size, size_t capacity)
{
	if (!q || !buf || msg_size == 0 || msg_size > UINT16_MAX || capacity == 0 ||
	    capacity > UINT16_MAX)
		return LX_ERR_INVAL;
	lx_list_init(&q->send_waiters);
	lx_list_init(&q->recv_waiters);
	q->buf = buf;
	q->msg_size = (uint16_t)msg_size;
	q->capacity = (uint16_t)capacity;
	q->head = 0;
	q->count = 0;
	return LX_OK;
}

/* Delivers msg without blocking: to a waiting receiver, else into the buffer.
 * Returns LX_ERR_AGAIN when the queue is full. */
static lx_err_t lx_queue_try_send(struct lx_queue *q, const void *msg)
{
	struct lx_thread *t = lx_wait_first(&q->recv_waiters);

	if (t) { /* Waiting receivers mean the queue is empty. */
		memcpy((void *)t->wait_data, msg, q->msg_size);
		lx_wait_wake(t, LX_OK);
	} else if (q->count < q->capacity) {
		lx_queue_put(q, msg);
	} else {
		return LX_ERR_AGAIN;
	}
	return LX_OK;
}

/* Takes the oldest message without blocking and refills the freed slot from
 * the first waiting sender. Returns LX_ERR_AGAIN when the queue is empty. */
static lx_err_t lx_queue_try_recv(struct lx_queue *q, void *msg)
{
	struct lx_thread *t;

	if (q->count == 0)
		return LX_ERR_AGAIN; /* Senders wait only on a full queue. */
	memcpy(msg, lx_queue_slot(q, q->head), q->msg_size);
	q->head = (uint16_t)(q->head + 1 == q->capacity ? 0 : q->head + 1);
	q->count--;
	t = lx_wait_first(&q->send_waiters);
	if (t) {
		lx_queue_put(q, (const void *)t->wait_data);
		lx_wait_wake(t, LX_OK);
	}
	return LX_OK;
}

/* Blocks the caller on wq with msg as its wait_data. In an ISR lx_cur_thread
 * is the interrupted thread, which may itself be blocked with its wait_data in
 * use, and before lx_kernel_start() it is NULL; lx_wait_block() then fails
 * without blocking, so wait_data is left alone. */
static lx_err_t lx_queue_block(struct lx_list *wq, const void *msg, lx_tick_t timeout,
			       lx_irq_state_t irq)
{
	if (!lx_port_in_isr() && lx_cur_thread)
		lx_cur_thread->wait_data = (uintptr_t)msg;
	return lx_wait_block(wq, timeout, irq);
}

lx_err_t lx_queue_send(struct lx_queue *q, const void *msg, lx_tick_t timeout)
{
	lx_irq_state_t irq = lx_port_irq_lock();

	if (lx_queue_try_send(q, msg) == LX_OK) {
		lx_port_irq_unlock(irq);
		return LX_OK;
	}
	return lx_queue_block(&q->send_waiters, msg, timeout, irq);
}

lx_err_t lx_queue_recv(struct lx_queue *q, void *msg, lx_tick_t timeout)
{
	lx_irq_state_t irq = lx_port_irq_lock();

	if (lx_queue_try_recv(q, msg) == LX_OK) {
		lx_port_irq_unlock(irq);
		return LX_OK;
	}
	return lx_queue_block(&q->recv_waiters, msg, timeout, irq);
}

lx_err_t lx_isr_queue_send(struct lx_queue *q, const void *msg)
{
	lx_irq_state_t irq = lx_port_irq_lock();
	lx_err_t err = lx_queue_try_send(q, msg);

	lx_port_irq_unlock(irq);
	return err;
}

lx_err_t lx_isr_queue_recv(struct lx_queue *q, void *msg)
{
	lx_irq_state_t irq = lx_port_irq_lock();
	lx_err_t err = lx_queue_try_recv(q, msg);

	lx_port_irq_unlock(irq);
	return err;
}

size_t lx_queue_count(const struct lx_queue *q)
{
	return q->count;
}

#endif
