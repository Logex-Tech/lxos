/* Ready lists, the ready bitmap, and picking the thread to run.
 *
 * Each priority has a FIFO ready list; bit p of lx_ready_map is set while
 * list p is not empty. The running thread stays at the head of its ready
 * list, so the thread to run is always the head of the lowest set bit's list.
 * A preempted thread therefore resumes before the others of its priority. */
#include "lxos/internal/kernel.h"

struct lx_thread *volatile lx_cur_thread;
struct lx_thread *volatile lx_next_thread;

bool lx_sched_running;
uint8_t lx_sched_lock_nest;

static struct lx_list lx_ready[LXOS_KERNEL_MAX_PRIORITIES];
static uint32_t lx_ready_map;

void lx_sched_init(void)
{
	if (lx_ready[0].next)
		return;
	for (unsigned p = 0; p < LXOS_KERNEL_MAX_PRIORITIES; p++)
		lx_list_init(&lx_ready[p]);
}

void lx_sched_ready_insert(struct lx_thread *t)
{
	lx_list_append(&lx_ready[t->prio], &t->node);
	lx_ready_map |= 1u << t->prio;
	t->state = LX_THREAD_READY;
#if LXOS_KERNEL_TIMESLICE_MS > 0
	t->slice_left = LX_SLICE_TICKS;
#endif
}

void lx_sched_ready_remove(struct lx_thread *t)
{
	lx_list_remove(&t->node);
	if (lx_list_empty(&lx_ready[t->prio]))
		lx_ready_map &= ~(1u << t->prio);
}

void lx_sched_resched(void)
{
	struct lx_thread *cur = lx_cur_thread;
	struct lx_thread *best;

	if (!lx_sched_running)
		return;
	if (lx_sched_lock_nest && cur->state == LX_THREAD_READY)
		best = cur;
	else
		best = LX_THREAD_OF(lx_ready[lx_bitmap_lowest(lx_ready_map)].next);
	lx_next_thread = best;
	if (best != cur && cur) /* cur is NULL only in lx_kernel_start(). */
		lx_port_pend_switch();
}

void lx_sched_set_prio(struct lx_thread *t, lx_prio_t prio)
{
	if (t->prio == prio)
		return;
	if (t->state == LX_THREAD_READY) {
		lx_sched_ready_remove(t);
		t->prio = prio;
		lx_sched_ready_insert(t);
	} else {
		t->prio = prio;
		if (t->state == LX_THREAD_BLOCKED && t->wait_obj)
			lx_wait_requeue(t);
	}
	lx_sched_resched();
}

#if LXOS_KERNEL_TIMESLICE_MS > 0
void lx_sched_slice_tick(void)
{
	struct lx_thread *cur = lx_cur_thread;

	if (!lx_sched_running || cur->state != LX_THREAD_READY || --cur->slice_left)
		return;
	cur->slice_left = LX_SLICE_TICKS;
	lx_list_remove(&cur->node);
	lx_list_append(&lx_ready[cur->prio], &cur->node);
}
#endif

void lx_sched_lock(void)
{
	lx_irq_state_t irq = lx_port_irq_lock();
	lx_sched_lock_nest++;
	lx_port_irq_unlock(irq);
}

void lx_sched_unlock(void)
{
	lx_irq_state_t irq = lx_port_irq_lock();
	if (lx_sched_lock_nest && --lx_sched_lock_nest == 0)
		lx_sched_resched();
	lx_port_irq_unlock(irq);
}
