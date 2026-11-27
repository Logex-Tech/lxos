/* Message queue tests on the host port.
 *
 * One static thread (main_thread, priority 10) runs the cases in order and
 * creates helper threads. Time is simulated (see lx_host.h), so every run
 * sees the same interleaving. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lx_host.h"
#include "lxos/internal/kernel.h"

static int failures;

#define CHECK(cond)                                                                   \
	do {                                                                          \
		if (!(cond)) {                                                        \
			printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
			failures++;                                                   \
		}                                                                     \
	} while (0)

#define MAIN_PRIO 10

/* Messages are 3 bytes so slot offsets are not a power of two. */
#define MSG 3
#define CAP 3

static struct lx_queue q;
static uint8_t qbuf[LX_QUEUE_BUF_SIZE(MSG, CAP)];

static void reset_queue(void)
{
	CHECK(lx_queue_init(&q, qbuf, MSG, CAP) == LX_OK);
}

static void msg_of(uint8_t *m, uint8_t v)
{
	m[0] = v;
	m[1] = (uint8_t)(v + 100);
	m[2] = (uint8_t)~v;
}

static bool msg_is(const uint8_t *m, uint8_t v)
{
	uint8_t want[MSG];

	msg_of(want, v);
	return memcmp(m, want, MSG) == 0;
}

static lx_err_t send_v(uint8_t v, lx_tick_t timeout)
{
	uint8_t m[MSG];

	msg_of(m, v);
	return lx_queue_send(&q, m, timeout);
}

/* Receives with LX_NO_WAIT; returns the first byte or -1 when empty. */
static int recv_now(void)
{
	uint8_t m[MSG];

	if (lx_queue_recv(&q, m, LX_NO_WAIT) != LX_OK)
		return -1;
	CHECK(msg_is(m, m[0]));
	return m[0];
}

/* Events the threads record, compared as a string. */
static char log_buf[64];
static unsigned log_len;

static void log_c(char c)
{
	if (log_len < sizeof log_buf - 1)
		log_buf[log_len++] = c;
	log_buf[log_len] = 0;
}

static void log_reset(void)
{
	log_len = 0;
	log_buf[0] = 0;
}

#define NHELP 4
static struct lx_thread helpers[NHELP];
static unsigned char helper_stacks[NHELP][1024] __attribute__((aligned(LX_PORT_STACK_ALIGN)));
static lx_err_t results[NHELP];
static uint8_t got[NHELP][MSG];

static void spawn(unsigned i, lx_thread_entry_t fn, lx_prio_t prio)
{
	CHECK(lx_thread_create(&helpers[i], "helper", fn, (void *)(uintptr_t)i, helper_stacks[i],
			       sizeof helper_stacks[i], prio) == LX_OK);
}

static void case_init(void)
{
	static struct lx_queue big;

	CHECK(lx_queue_init(&q, NULL, MSG, CAP) == LX_ERR_INVAL);
	CHECK(lx_queue_init(&q, qbuf, 0, CAP) == LX_ERR_INVAL);
	CHECK(lx_queue_init(&q, qbuf, MSG, 0) == LX_ERR_INVAL);
	CHECK(lx_queue_init(&big, qbuf, (size_t)UINT16_MAX + 1, 1) == LX_ERR_INVAL);
	CHECK(lx_queue_init(&big, qbuf, 1, (size_t)UINT16_MAX + 1) == LX_ERR_INVAL);
	reset_queue();
	CHECK(lx_queue_count(&q) == 0);
}

/* FIFO order and contents while head wraps around the ring several times. */
static void case_fifo_wrap(void)
{
	uint8_t next_send = 1, next_recv = 1;

	reset_queue();
	CHECK(recv_now() == -1);
	for (int round = 0; round < 5; round++) {
		/* Fill to capacity, then drain two, so head moves by two per round. */
		while (lx_queue_count(&q) < CAP)
			CHECK(send_v(next_send++, LX_NO_WAIT) == LX_OK);
		CHECK(send_v(99, LX_NO_WAIT) == LX_ERR_AGAIN);
		CHECK(lx_queue_count(&q) == CAP);
		for (int i = 0; i < 2; i++)
			CHECK(recv_now() == next_recv++);
	}
	while (lx_queue_count(&q))
		CHECK(recv_now() == next_recv++);
	CHECK(next_recv == next_send);
	CHECK(recv_now() == -1);
}

static void receiver(void *arg)
{
	unsigned i = (unsigned)(uintptr_t)arg;

	results[i] = lx_queue_recv(&q, got[i], LX_WAIT_FOREVER);
	log_c((char)('a' + i));
}

/* A send to a queue with waiting receivers goes to the best waiter, even
 * when the sender could take the message back at once. */
static void case_recv_handoff(void)
{
	reset_queue();
	log_reset();
	spawn(0, receiver, MAIN_PRIO + 2);
	spawn(1, receiver, MAIN_PRIO + 1);
	lx_thread_sleep(1); /* Both block on the empty queue. */
	CHECK(log_len == 0);

	/* Both are lower priority than main, so neither runs yet. */
	CHECK(send_v(7, LX_NO_WAIT) == LX_OK);
	CHECK(send_v(8, LX_NO_WAIT) == LX_OK);
	CHECK(lx_queue_count(&q) == 0);
	CHECK(recv_now() == -1); /* The messages belong to the waiters. */
	lx_thread_sleep(1);
	CHECK(strcmp(log_buf, "ba") == 0);
	CHECK(results[0] == LX_OK && results[1] == LX_OK);
	CHECK(msg_is(got[1], 7) && msg_is(got[0], 8)); /* Higher priority first. */
	CHECK(lx_list_empty(&q.recv_waiters));
}

static void sender(void *arg)
{
	unsigned i = (unsigned)(uintptr_t)arg;

	results[i] = send_v((uint8_t)(10 + i), LX_WAIT_FOREVER);
	log_c((char)('a' + i));
}

/* Senders blocked on a full queue enter it by priority as slots free, and a
 * freed slot goes to them, not to a later sender. */
static void case_send_block(void)
{
	reset_queue();
	log_reset();
	for (uint8_t v = 1; v <= CAP; v++)
		CHECK(send_v(v, LX_NO_WAIT) == LX_OK);
	spawn(0, sender, MAIN_PRIO + 3);
	spawn(1, sender, MAIN_PRIO + 1);
	spawn(2, sender, MAIN_PRIO + 2);
	lx_thread_sleep(1);
	CHECK(log_len == 0 && lx_queue_count(&q) == CAP);

	CHECK(recv_now() == 1);
	CHECK(lx_queue_count(&q) == CAP); /* Sender 1 refilled the slot. */
	CHECK(send_v(99, LX_NO_WAIT) == LX_ERR_AGAIN);
	CHECK(recv_now() == 2);
	lx_thread_sleep(1); /* The two woken senders run and log. */
	CHECK(strcmp(log_buf, "bc") == 0);
	CHECK(results[1] == LX_OK && results[2] == LX_OK);

	static const int order[] = {3, 11, 12, 10};
	for (unsigned i = 0; i < 4; i++)
		CHECK(recv_now() == order[i]);
	lx_thread_sleep(1);
	CHECK(strcmp(log_buf, "bca") == 0 && results[0] == LX_OK);
	CHECK(lx_queue_count(&q) == 0 && lx_list_empty(&q.send_waiters));
}

/* Timeouts leave no waiter behind, and a timed-out sender's message never
 * enters the queue. */
static void case_timeout(void)
{
	uint8_t m[MSG];
	lx_tick_t start;

	reset_queue();
	start = lx_tick_get();
	CHECK(lx_queue_recv(&q, m, 5) == LX_ERR_TIMEOUT);
	CHECK(lx_tick_get() - start == 5);
	CHECK(lx_list_empty(&q.recv_waiters));

	for (uint8_t v = 1; v <= CAP; v++)
		CHECK(send_v(v, LX_NO_WAIT) == LX_OK);
	start = lx_tick_get();
	CHECK(send_v(50, 4) == LX_ERR_TIMEOUT);
	CHECK(lx_tick_get() - start == 4);
	CHECK(lx_list_empty(&q.send_waiters));
	for (int v = 1; v <= CAP; v++)
		CHECK(recv_now() == v);
	CHECK(recv_now() == -1);
}

static void timed_receiver(void *arg)
{
	unsigned i = (unsigned)(uintptr_t)arg;

	memset(got[i], 0, MSG);
	results[i] = lx_queue_recv(&q, got[i], 3);
	log_c((char)('a' + i));
}

static void case_timeout_then_send(void)
{
	reset_queue();
	log_reset();
	spawn(1, timed_receiver, MAIN_PRIO - 1); /* Higher: runs and blocks now. */
	lx_thread_sleep(10);
	CHECK(strcmp(log_buf, "b") == 0);
	CHECK(results[1] == LX_ERR_TIMEOUT);
	CHECK(send_v(5, LX_NO_WAIT) == LX_OK);
	CHECK(lx_queue_count(&q) == 1); /* Buffered, not handed to the gone waiter. */
	CHECK(got[1][0] == 0);
	CHECK(recv_now() == 5);
}

/* ISR calls never block and hand over to blocked threads like thread calls. */
static int isr_step;
static lx_err_t isr_err[4];
static uint8_t isr_msg[MSG];

static void isr_body(void)
{
	uint8_t m[MSG];

	switch (isr_step) {
	case 0: /* Empty queue with a waiting receiver. */
		isr_err[0] = lx_isr_queue_recv(&q, isr_msg);
		msg_of(m, 33);
		isr_err[1] = lx_isr_queue_send(&q, m);
		CHECK(lx_next_thread != lx_cur_thread); /* Pended, not taken in the ISR. */
		log_c('i');
		break;
	case 1: /* Full queue with a waiting sender. */
		msg_of(m, 77);
		isr_err[0] = lx_isr_queue_send(&q, m);
		isr_err[1] = lx_isr_queue_recv(&q, isr_msg);
		log_c('i');
		break;
	case 2: /* Thread calls that would block fail in an ISR. */
		isr_err[0] = lx_queue_recv(&q, isr_msg, LX_WAIT_FOREVER);
		break;
	case 3:
		msg_of(m, 1);
		isr_err[0] = lx_queue_send(&q, m, LX_WAIT_FOREVER);
		break;
	}
}

static void case_isr(void)
{
	reset_queue();
	log_reset();
	spawn(0, receiver, MAIN_PRIO - 1);
	isr_step = 0;
	lx_host_irq(isr_body);
	CHECK(isr_err[0] == LX_ERR_AGAIN && isr_err[1] == LX_OK);
	CHECK(strcmp(log_buf, "ia") == 0);
	CHECK(results[0] == LX_OK && msg_is(got[0], 33));
	CHECK(lx_queue_count(&q) == 0);

	log_reset();
	for (uint8_t v = 1; v <= CAP; v++)
		CHECK(send_v(v, LX_NO_WAIT) == LX_OK);
	spawn(1, sender, MAIN_PRIO - 1);
	isr_step = 1;
	lx_host_irq(isr_body);
	CHECK(isr_err[0] == LX_ERR_AGAIN && isr_err[1] == LX_OK && msg_is(isr_msg, 1));
	CHECK(strcmp(log_buf, "ib") == 0 && results[1] == LX_OK);
	static const int order[] = {2, 3, 11};
	for (unsigned i = 0; i < 3; i++)
		CHECK(recv_now() == order[i]);

	CHECK(lx_queue_count(&q) == 0);
	isr_step = 2;
	lx_host_irq(isr_body);
	CHECK(isr_err[0] == LX_ERR_ISR);
	for (uint8_t v = 1; v <= CAP; v++)
		CHECK(send_v(v, LX_NO_WAIT) == LX_OK);
	isr_step = 3;
	lx_host_irq(isr_body);
	CHECK(isr_err[0] == LX_ERR_ISR && lx_queue_count(&q) == CAP);
	CHECK(lx_list_empty(&q.recv_waiters) && lx_list_empty(&q.send_waiters));
}

/* A blocked sender deleted before a slot frees leaves the queue consistent. */
static void case_delete_waiter(void)
{
	reset_queue();
	for (uint8_t v = 1; v <= CAP; v++)
		CHECK(send_v(v, LX_NO_WAIT) == LX_OK);
	spawn(0, sender, MAIN_PRIO - 1);
	CHECK(helpers[0].state == LX_THREAD_BLOCKED);
	CHECK(lx_thread_delete(&helpers[0]) == LX_OK);
	CHECK(lx_list_empty(&q.send_waiters));
	for (int v = 1; v <= CAP; v++)
		CHECK(recv_now() == v);
	CHECK(recv_now() == -1);
}

static void main_thread(void *arg)
{
	(void)arg;
	case_init();
	case_fifo_wrap();
	case_recv_handoff();
	case_send_block();
	case_timeout();
	case_timeout_then_send();
	case_isr();
	case_delete_waiter();
	printf("test_queue: %d failure(s)\n", failures);
	exit(failures != 0);
}

static struct lx_thread main_tcb;
static unsigned char main_stack[1024] __attribute__((aligned(LX_PORT_STACK_ALIGN)));

const struct lx_thread_desc lx_static_threads[] = {
	{"main", main_thread, NULL, main_stack, sizeof main_stack, &main_tcb, MAIN_PRIO},
};
const unsigned lx_static_thread_count = 1;

int main(void)
{
	uint8_t m[MSG] = {0};

	/* Before lx_kernel_start() there is no thread to block: sending to a full
	 * or receiving from an empty queue fails instead of touching the (NULL)
	 * current thread. */
	reset_queue();
	CHECK(lx_queue_recv(&q, m, LX_NO_WAIT) == LX_ERR_AGAIN);
	CHECK(lx_queue_recv(&q, m, 5) == LX_ERR_STATE);
	for (unsigned i = 0; i < CAP; i++)
		CHECK(lx_queue_send(&q, m, LX_NO_WAIT) == LX_OK);
	CHECK(lx_queue_send(&q, m, LX_NO_WAIT) == LX_ERR_AGAIN);
	CHECK(lx_queue_send(&q, m, 5) == LX_ERR_STATE);
	lx_kernel_start();
}
