/* The order of kernel calls around queued GPU jobs, against a fake kernel. */
#include <IOKit/IOKitLib.h>
static kern_return_t fake_method(mach_port_t, uint32_t, const uint64_t *, uint32_t, const void *, size_t,
                                 uint64_t *, uint32_t *, void *, size_t *);
static kern_return_t fake_scalar(mach_port_t, uint32_t, const uint64_t *, uint32_t, uint64_t *, uint32_t *);
#define IOConnectCallMethod fake_method
#define IOConnectCallScalarMethod fake_scalar
#include "mfv3d_iokit.c"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static char calls[256];            /* R render, T queued copy, t direct copy, S sync, W wait */
static uint64_t submitted, waited; /* the last job, and the last one waited for */
static kern_return_t wait_result;
static uint64_t completed, last_failed; /* what the kernel says about the whole queue */
static uint64_t fault_word;   /* PECTIN_QUEUE_FAULT */
static int busy;                     /* submissions the kernel still refuses */
static PectinQueuedCl job;          /* the last render job */

static void call(char c) { const size_t n = strlen(calls); calls[n] = c; calls[n + 1] = 0; }

static kern_return_t
fake_method(mach_port_t conn, uint32_t method, const uint64_t *in, uint32_t nin, const void *data, size_t bytes,
            uint64_t *out, uint32_t *nout, void *odata, size_t *obytes)
{
   call(method == PECTIN_SUBMIT_CL2 ? 'R' : method == PECTIN_SUBMIT_TFU2 ? 'T' : method == PECTIN_SUBMIT_TFU ? 't' : '?');
   if (busy && busy--)
      return kIOReturnBusy;
   if (method == PECTIN_SUBMIT_CL2) {
      CHECK(bytes == sizeof(job));
      memcpy(&job, data, bytes);
   }
   if (method == PECTIN_SUBMIT_TFU2) {
      const PectinQueuedTfu *r = data;
      CHECK(bytes == sizeof(*r) && r->bo_count == 2 && r->bo_handles[0] == 8 && r->bo_handles[1] == 7);
      CHECK(r->tfu.iia == 0x1000 && r->tfu.ioa == 0x2000 && !r->flags);
   }
   out[0] = method == PECTIN_SUBMIT_TFU ? 5 : ++submitted;
   return KERN_SUCCESS;
}

static kern_return_t
fake_scalar(mach_port_t conn, uint32_t method, const uint64_t *in, uint32_t nin, uint64_t *out, uint32_t *nout)
{
   call(method == PECTIN_WAIT_SEQNO ? 'W' : method == PECTIN_SYNC_BUFFER ? 'S' : method == PECTIN_QUERY_QUEUE ? 'Q' : '?');
   if (method == PECTIN_QUERY_QUEUE) {
      out[0] = completed;
      out[1] = submitted;
      out[2] = last_failed;
      if (*nout > PECTIN_QUEUE_FAULT)
         out[PECTIN_QUEUE_FAULT] = fault_word;
      return KERN_SUCCESS;
   }
   if (method != PECTIN_WAIT_SEQNO)
      return KERN_SUCCESS;
   waited = in[0];
   if (wait_result == KERN_SUCCESS && out) {
      out[0] = completed;
      out[2] = last_failed;
   }
   return wait_result;
}

static struct mf_iokit io = { .conn = 1, .has_v2 = true, .queued_compute = true, .wait_timeout_us = 1000 };

/* a render job that uses one buffer, synced by the CPU first unless it is GPU-clean */
static uint64_t render(uint32_t handle, bool clean)
{
   struct mf_submit_cl cl = { .bo_handles = { handle }, .bo_handle_count = 1, .bo_nosync_mask = clean,
                              .prefer_userspace_sync = true };
   bool post;
   calls[0] = 0;
   const uint64_t seq = mf_iokit_submit_cl_async(&io, &cl, &post);
   return seq;
}

int main(void)
{
   const struct mf_submit_tfu copy = { .iia = 0x1000, .ioa = 0x2000, .bo_handles = { 8, 7 },
                                       .bo_pre_nosync_mask = 3, .bo_post_nosync_mask = 3 };
   /* GPU work that follows GPU work */
   uint64_t seq = render(7, true);
   CHECK(seq == 1 && !strcmp(calls, "R"));
   mf_iokit_note_write(7, seq);
   calls[0] = 0;
   CHECK(mf_iokit_submit_tfu_async(&io, &copy) == 2 && !strcmp(calls, "T"));
   CHECK(render(8, true) == 3 && !strcmp(calls, "R"));

   /* the CPU syncs the copy: it waits for the job that writes it, once */
   CHECK(render(8, false) == 4 && !strcmp(calls, "WR") && waited == 2);
   CHECK(job.flags == PECTIN_JOB_SYNC_WRITTEN && job.sync_bytes[0] == UINT32_MAX && !job.sync_bytes[1]);
   CHECK(render(8, false) == 5 && !strcmp(calls, "R"));
   CHECK(render(7, false) == 6 && !strcmp(calls, "R"));   /* an earlier job has ended as well */

   /* Upload memory: the written part is synced with the job. Nothing writes it on the GPU, so there is no
    * wait before and no sync after. A target that the CPU reads is synced on both sides. */
   const struct mf_submit_cl upload = { .bo_handles = { 20, 21, 22 }, .bo_handle_count = 3, .bo_nosync_mask = 4,
                                        .bo_upload_bytes = { 100 }, .prefer_userspace_sync = true };
   bool post = false;
   calls[0] = 0;
   CHECK((seq = mf_iokit_submit_cl_async(&io, &upload, &post)) == 7 && post && !strcmp(calls, "R"));
   CHECK(job.bo_count == 3 && job.sync_bytes[0] == 100 && job.sync_bytes[1] == UINT32_MAX && !job.sync_bytes[2]);
   CHECK(mf_iokit_finish_cl(&io, &upload, seq, post) && !strcmp(calls, "RWS"));

   /* a direct copy does not go through the queue */
   mf_iokit_note_write(7, 8);
   calls[0] = 0;
   CHECK(mf_iokit_ops.submit_tfu(&io, &copy) && !strcmp(calls, "Wt") && waited == 8);

   /* a copy whose result the CPU syncs afterwards cannot be queued */
   struct mf_submit_tfu mapped = copy;
   mapped.bo_post_nosync_mask = 2;
   calls[0] = 0;
   CHECK(!mf_iokit_submit_tfu_async(&io, &mapped) && !calls[0]);

   /* a failed writer has ended, one that still runs has not */
   mf_iokit_note_write(9, 9);
   wait_result = kIOReturnIOError;
   CHECK(mf_iokit_wait_writer(&io, 9));
   wait_result = kIOReturnTimeout;
   CHECK(!mf_iokit_wait_writer(&io, 9));
   calls[0] = 0;
   CHECK(!render(9, false) && !strcmp(calls, "W"));
   wait_result = KERN_SUCCESS;
   CHECK(mf_iokit_wait_writer(&io, 9));

   /* more writers than the table holds: the dropped ones are still waited for */
   for (uint32_t i = 0; i < 100; i++)
      mf_iokit_note_write(100 + i, 100 + i);
   CHECK(mf_iokit_wait_writer(&io, 100) && waited == 135);
   CHECK(mf_iokit_wait_writer(&io, 199) && waited == 199);
   calls[0] = 0;
   CHECK(mf_iokit_wait_writer(&io, 150) && !calls[0] && !g_writes.count);

   /* a full queue: wait until half of it is done, also when all of its jobs are from other clients */
   submitted = 1000;
   completed = 900;
   busy = 1;
   CHECK(render(7, true) == 1001 && !strcmp(calls, "RQWR") && waited == 950);
   busy = 3;
   CHECK(render(7, true) == 1002 && !strcmp(calls, "RQWRQWRQWR") && waited == 951);
   busy = 1;
   wait_result = kIOReturnIOError;   /* that job failed, which is up to its own client */
   CHECK(render(7, true) == 1003 && !strcmp(calls, "RQWR"));
   wait_result = KERN_SUCCESS;
   completed = submitted;
   busy = 1;
   CHECK(render(7, true) == 1004 && !strcmp(calls, "RQR"));
   busy = 1;
   wait_result = kIOReturnTimeout;   /* a queue that does not move */
   CHECK(!render(7, true) && !strcmp(calls, "RQW") && io.last_kr == (uint32_t)kIOReturnBusy);
   wait_result = KERN_SUCCESS;
   busy = 0;

   /* one answer covers all jobs that have ended, but not the failed one and those before it */
   completed = 1100;
   last_failed = 1050;
   calls[0] = 0;
   CHECK(mf_iokit_wait_seqno(&io, 1060) && !strcmp(calls, "W"));
   CHECK(mf_iokit_wait_seqno(&io, 1051) && mf_iokit_wait_seqno(&io, 1100) && !strcmp(calls, "W"));
   /* a failed job also asks the queue why it failed */
   CHECK(!mf_iokit_wait_seqno(&io, 1050) && !strcmp(calls, "WWQ") && waited == 1050);
   CHECK(io.last_fault == PECTIN_FAULT_OTHER);   /* the queue gave no reason */
   fault_word = PECTIN_FAULT_PAGE;
   calls[0] = 0;
   CHECK(!mf_iokit_wait_seqno(&io, 1050) && !strcmp(calls, "WQ") && io.last_fault == PECTIN_FAULT_PAGE);
   fault_word = 0;
   strcpy(calls, "WWQ");
   CHECK(mf_iokit_wait_seqno(&io, 1049) && !strcmp(calls, "WWQW"));
   CHECK(mf_iokit_wait_seqno(&io, 1101) && !strcmp(calls, "WWQWW"));

   /* after a timeout the kernel may have cancelled the job, which its queue does not report as failed */
   wait_result = kIOReturnTimeout;
   CHECK(!mf_iokit_wait_seqno(&io, 1110) && !strcmp(calls, "WWQWWW"));
   wait_result = KERN_SUCCESS;
   completed = 1120;
   CHECK(mf_iokit_wait_seqno(&io, 1115) && mf_iokit_wait_seqno(&io, 1120) && !strcmp(calls, "WWQWWWW"));
   wait_result = kIOReturnAborted;
   CHECK(!mf_iokit_wait_seqno(&io, 1110) && waited == 1110);
   puts("PASS queued jobs run in order and only the CPU waits for them");
   return 0;
}
