/* The command stream: order, data, full ring, sleeping, waiting and several recording threads. */
#include "stream.h"

#include <mach/mach.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
enum { NUMBER = 1, BLOB, SLOW, NESTED, ASK, THREADS = 4, EACH = 40000 };

static uint64_t ran, sum;             /* only the stream's thread writes these */
static uint32_t last[THREADS + 1];
static int state;                     /* under the state lock */
static uint32_t asked, next_kind;
static bool answer;

static bool
run(const struct mf_stream_op *op)
{
   CHECK(mf_stream_here());
   if (op->kind == ASK) {
      /* done as soon as it is told, something follows, or someone waits */
      const struct mf_stream_op *next = mf_stream_next(op);
      asked++;
      if (!next && !mf_stream_awaited() && !__atomic_load_n(&answer, __ATOMIC_ACQUIRE))
         return false;
      next_kind = next ? next->kind : 0;
   }
   mf_stream_lock();                  /* no effect here */
   state++;
   if (op->kind == NUMBER) {
      uint32_t v[2];
      memcpy(v, op->data, sizeof(v));
      CHECK(v[1] == last[v[0]] + 1);
      last[v[0]] = v[1];
   } else if (op->kind == BLOB) {
      const size_t n = (size_t)op->object;
      CHECK(op->bytes >= sizeof(*op) + n && ((uintptr_t)op->data & 15) == 0);
      for (size_t i = 0; i < n; i++)
         CHECK(op->data[i] == (uint8_t)(n * 7 + i));
      sum += n;
   } else if (op->kind == SLOW) {
      usleep(20000);
   } else if (op->kind == NESTED) {
      mf_stream_drain();              /* must not wait for itself */
   }
   __atomic_fetch_add(&ran, 1, __ATOMIC_RELAXED);
   state--;
   mf_stream_unlock();
   return true;
}

static void
number(uint32_t who, uint32_t value)
{
   uint32_t *v = mf_stream_begin(NUMBER, NULL, 2 * sizeof(*v));
   CHECK(v);
   v[0] = who;
   v[1] = value;
   mf_stream_end(!(value % 3));
}

static void *
record(void *who)
{
   for (uint32_t i = 1; i <= EACH; i++) {
      number((uint32_t)(uintptr_t)who, i);
      if (!(i % 5000)) {
         mf_stream_lock();
         CHECK(state == 0);
         mf_stream_unlock();
      }
      if (!(i % 9000))
         usleep(2000);                /* the stream's thread falls asleep in between */
   }
   return NULL;
}

static void *
look(void *arg)
{
   mf_stream_lock();
   mf_stream_unlock();
   return NULL;
}

static integer_t
priority(thread_t t, policy_t *policy)
{
   thread_basic_info_data_t basic;
   policy_rr_info_data_t rr = {0};
   mach_msg_type_number_t n = THREAD_BASIC_INFO_COUNT, m = POLICY_RR_INFO_COUNT;
   CHECK(!thread_info(t, THREAD_BASIC_INFO, (thread_info_t)&basic, &n));
   *policy = basic.policy;
   thread_info(t, THREAD_SCHED_RR_INFO, (thread_info_t)&rr, &m);
   return rr.base_priority;
}

/* the stream's thread, by its name */
static thread_t
stream_thread(void)
{
   thread_act_array_t list;
   mach_msg_type_number_t n = 0;
   CHECK(!task_threads(mach_task_self(), &list, &n));
   for (mach_msg_type_number_t i = 0; i < n; i++) {
      char name[64] = "";
      pthread_t p = pthread_from_mach_thread_np(list[i]);
      if (p && !pthread_getname_np(p, name, sizeof(name)) && !strcmp(name, "pectin.graphics.stream"))
         return list[i];
   }
   return MACH_PORT_NULL;
}

int
main(void)
{
   /* the stream runs at the fixed priority of the thread that starts it */
   thread_extended_policy_data_t fixed = { .timeshare = 0 };
   thread_precedence_policy_data_t by = { .importance = 12 };
   CHECK(!thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_EXTENDED_POLICY, (thread_policy_t)&fixed,
                            THREAD_EXTENDED_POLICY_COUNT));
   CHECK(!thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_PRECEDENCE_POLICY, (thread_policy_t)&by,
                            THREAD_PRECEDENCE_POLICY_COUNT));
   CHECK(mf_stream_start(run) && mf_stream_start(run));
   CHECK(!mf_stream_here());
   mf_stream_drain();
   number(0, 1);
   mf_stream_drain();
   last[0] = 0;
   ran = 0;
   policy_t mine, its;
   const integer_t p = priority(pthread_mach_thread_np(pthread_self()), &mine), q = priority(stream_thread(), &its);
   if (mine == POLICY_RR)
      CHECK(its == POLICY_RR && p == q);

   /* a thread that wants the state lock but does not get to run must not stop the stream */
   CHECK(mf_stream_begin(SLOW, NULL, 0));
   mf_stream_end(true);
   usleep(5000);
   pthread_t looker;
   CHECK(!pthread_create(&looker, NULL, look, NULL));
   usleep(5000);
   CHECK(!thread_suspend(pthread_mach_thread_np(looker)));
   usleep(30000);
   number(0, 1);
   mf_stream_drain();
   CHECK(!thread_resume(pthread_mach_thread_np(looker)));
   pthread_join(looker, NULL);
   last[0] = 0;
   ran = 0;

   /* an operation that nobody is woken for runs when someone waits */
   usleep(5000);
   number(0, 1);
   mf_stream_drain();
   CHECK(ran == 1 && last[0] == 1);

   /* recording does not wait for the work, waiting does */
   CHECK(mf_stream_begin(SLOW, NULL, 0));
   mf_stream_end(true);
   const uint64_t slow = mf_stream_position();
   number(0, 2);
   CHECK(__atomic_load_n(&ran, __ATOMIC_RELAXED) < 3);
   mf_stream_wait(slow);
   CHECK(__atomic_load_n(&ran, __ATOMIC_RELAXED) >= 2);
   CHECK(mf_stream_begin(NESTED, NULL, 0));
   mf_stream_end(true);
   mf_stream_drain();
   CHECK(ran == 4);

   /* an operation that waits: for an answer, for what follows, for a thread that needs it */
   CHECK(mf_stream_begin(ASK, NULL, 0));
   mf_stream_end(true);
   usleep(20000);
   CHECK(__atomic_load_n(&ran, __ATOMIC_RELAXED) == 4);
   mf_stream_lock();                  /* the state is free in the meantime */
   mf_stream_unlock();
   __atomic_store_n(&answer, true, __ATOMIC_RELEASE);
   while (__atomic_load_n(&ran, __ATOMIC_RELAXED) == 4)
      usleep(100);
   mf_stream_drain();
   CHECK(ran == 5 && asked > 1);
   answer = false;
   CHECK(mf_stream_begin(ASK, NULL, 0));
   mf_stream_end(true);
   usleep(2000);
   number(0, 3);
   while (__atomic_load_n(&ran, __ATOMIC_RELAXED) < 7)
      usleep(100);
   mf_stream_drain();
   CHECK(ran == 7 && next_kind == NUMBER);
   CHECK(mf_stream_begin(ASK, NULL, 0));
   mf_stream_end(true);
   mf_stream_drain();
   CHECK(ran == 8 && next_kind == 0);

   /* sizes that wrap around the end of the ring and fill it */
   uint64_t expect = 0;
   CHECK(!mf_stream_begin(BLOB, NULL, 64u << 20));
   for (uint32_t i = 0; i < 3000; i++) {
      const size_t n = i % 11 ? (i * 37) % 3000 : 200000 + i;
      uint8_t *p = mf_stream_begin(BLOB, (void *)n, n);
      CHECK(p);
      for (size_t k = 0; k < n; k++)
         p[k] = (uint8_t)(n * 7 + k);
      mf_stream_end(i % 2);
      expect += n;
   }
   mf_stream_drain();
   CHECK(sum == expect);

   pthread_t t[THREADS];
   for (uintptr_t i = 0; i < THREADS; i++)
      CHECK(!pthread_create(&t[i], NULL, record, (void *)(i + 1)));
   for (int i = 0; i < THREADS; i++)
      pthread_join(t[i], NULL);
   mf_stream_drain();
   for (int i = 1; i <= THREADS; i++)
      CHECK(last[i] == EACH);
   CHECK(ran == 8 + 3000 + THREADS * EACH);
   printf("PASS command stream: order, data, full ring, sleeping, waiting, %d threads\n", THREADS);
   return 0;
}
