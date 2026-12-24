/* mfv3d_iokit.c - libmfv3d backend over IOAccelV3DUserClient (see mfv3d_iokit.h). */
#include "mfv3d_iokit.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <IOKit/IOKitLib.h>
#include <mach/mach.h>

#include "drm-uapi/v3d_drm.h"


static bool iokit_probe(struct mf_iokit *k, FILE *log);

bool
mf_iokit_open(struct mf_iokit *k, FILE *log)
{
   memset(k, 0, sizeof(*k));
   io_service_t svc = IOServiceGetMatchingService(kIOMainPortDefault,
                                                  IOServiceMatching("PectinV3DAccelerator"));
   if (!svc)
      svc = IOServiceGetMatchingService(kIOMainPortDefault,
                                        IOServiceNameMatching("PectinV3DAccelerator"));
   if (!svc) {
      if (log)
         fprintf(log, "iokit: PectinV3DAccelerator service unavailable\n");
      return false;
   }
   io_connect_t conn = 0;
   kern_return_t kr = IOServiceOpen(svc, mach_task_self(), 0, &conn);
   if (kr != KERN_SUCCESS) {
      if (log)
         fprintf(log, "iokit: IOServiceOpen failed: 0x%x\n", kr);
      IOObjectRelease(svc);
      return false;
   }
   k->service = svc;
   k->conn = conn;
   return iokit_probe(k, log);
}

bool
mf_iokit_attach(struct mf_iokit *k, uint32_t conn, FILE *log)
{
   memset(k, 0, sizeof(*k));
   k->conn = conn;
   k->borrowed = true;
   return iokit_probe(k, log);
}

static bool
iokit_probe(struct mf_iokit *k, FILE *log)
{
   const io_connect_t conn = k->conn;
   kern_return_t kr;
   size_t sz = sizeof(k->info);
   kr = IOConnectCallStructMethod(conn, PECTIN_GPU_INFO, NULL, 0, &k->info, &sz);
   if (kr != KERN_SUCCESS || sz < offsetof(PectinGpuInfo, ver)) {
      if (log)
         fprintf(log, "iokit: GET_INFO failed: 0x%x (size %zu)\n", kr, sz);
      mf_iokit_close(k);
      return false;
   }
   /* uAPI v2 probe: v1 kernels answer kIOReturnUnsupported for selector 15.
    * Enabled by default when present (the kernel uses IOLockSleep/Wakeup);
    * set MFV3D_UAPI=1 in the environment to force synchronous v1. */
   uint64_t qs[PECTIN_QUEUE_WORDS];
   uint32_t nq = PECTIN_QUEUE_WORDS;
   const char *force = getenv("MFV3D_UAPI");
   k->has_v2 = (!force || force[0] != '1') &&
               IOConnectCallScalarMethod(conn, PECTIN_QUERY_QUEUE, NULL, 0, qs, &nq) == KERN_SUCCESS;
   k->queued_compute = k->has_v2 && nq > PECTIN_QUEUE_PAIRED;
   k->wait_timeout_us = 2000000;
   if (log)
      fprintf(log, "iokit: kernel uAPI %s\n", k->has_v2 ? "v2 (async queue, seqnos, kernel cache sync)" : "v1 (synchronous)");
   return true;
}

/* Buffers written by queued jobs, oldest first. 'done': every job up to it has finished. 'unsure': the
 * newest job known to have failed or timed out, so only the kernel can tell how the jobs up to it ended.
 * 'dropped': the newest job whose entry had to make room, so any buffer may depend on it. */
static struct {
   pthread_mutex_t lock;
   struct { uint32_t handle; uint64_t seqno; } job[64];
   uint32_t count;
   uint64_t done, unsure, dropped;
} g_writes = { .lock = PTHREAD_MUTEX_INITIALIZER };

static void
writes_remove_locked(uint32_t i)
{
   memmove(&g_writes.job[i], &g_writes.job[i + 1], (--g_writes.count - i) * sizeof(g_writes.job[0]));
}

static void
writes_finished(uint64_t seqno, uint64_t failed)
{
   pthread_mutex_lock(&g_writes.lock);
   if (failed > g_writes.unsure)
      g_writes.unsure = failed;
   if (seqno > g_writes.done)
      g_writes.done = seqno;
   for (uint32_t i = g_writes.count; i--;)
      if (g_writes.job[i].seqno <= g_writes.done)
         writes_remove_locked(i);
   pthread_mutex_unlock(&g_writes.lock);
}

void
mf_iokit_note_write(uint32_t handle, uint64_t seqno)
{
   pthread_mutex_lock(&g_writes.lock);
   for (uint32_t i = g_writes.count; i--;)
      if (g_writes.job[i].handle == handle)
         writes_remove_locked(i);
   if (g_writes.count == sizeof(g_writes.job) / sizeof(g_writes.job[0])) {
      if (g_writes.job[0].seqno > g_writes.dropped)
         g_writes.dropped = g_writes.job[0].seqno;
      writes_remove_locked(0);
   }
   g_writes.job[g_writes.count].handle = handle;
   g_writes.job[g_writes.count++].seqno = seqno;
   pthread_mutex_unlock(&g_writes.lock);
}

/* Why seqno failed on the GPU. The kernel keeps the reason of the latest failure; an error reply
 * carries no outputs, so ask the queue. */
static uint32_t
job_fault(struct mf_iokit *k, uint64_t seqno)
{
   uint64_t state[PECTIN_QUEUE_WORDS] = { 0 };
   uint32_t n = PECTIN_QUEUE_WORDS;
   if (IOConnectCallScalarMethod(k->conn, PECTIN_QUERY_QUEUE, NULL, 0, state, &n) != KERN_SUCCESS ||
       n <= PECTIN_QUEUE_FAULT || state[2] != seqno || !state[PECTIN_QUEUE_FAULT])
      return PECTIN_FAULT_OTHER;
   return (uint32_t)state[PECTIN_QUEUE_FAULT];
}

/* v2: wait for a seqno; true if it retired and did not fail on the GPU. Jobs end in order and each answer
 * says how far the queue has come, so most waits need no call. */
static bool
v2_wait(struct mf_iokit *k, uint64_t seqno)
{
   pthread_mutex_lock(&g_writes.lock);
   const bool succeeded = seqno > g_writes.unsure && seqno <= g_writes.done;
   pthread_mutex_unlock(&g_writes.lock);
   if (succeeded)
      return true;
   uint64_t in[3] = { seqno, k->wait_timeout_us, PECTIN_WAIT_RELEASE }, out[5] = { 0 };
   uint32_t no = 5;
   const uint64_t t0 = mf_perf_now_ns();
   kern_return_t kr = IOConnectCallScalarMethod(k->conn, PECTIN_WAIT_SEQNO, in, k->queued_compute ? 3 : 2, out, &no);
   mf_perf_record_kcall(MF_PERF_K_WAIT, mf_perf_now_ns() - t0, 0);
   if (kr != KERN_SUCCESS) {
      k->last_kr = kr;
      k->last_fault = kr == kIOReturnIOError ? job_fault(k, seqno) : PECTIN_FAULT_OTHER;
      writes_finished(0, seqno);
      return false;
   }
   writes_finished(out[0] > seqno ? out[0] : seqno, out[2]);
   if (out[2] == seqno) {   /* last_failed */
      k->last_kr = 0xe00002ca; /* kIOReturnIOError, as v1 reports a GPU failure */
      k->last_fault = job_fault(k, seqno);
      return false;
   }
   return true;
}

bool
mf_iokit_wait_writer(struct mf_iokit *k, uint32_t handle)
{
   uint64_t seqno = 0;
   pthread_mutex_lock(&g_writes.lock);
   if (g_writes.dropped > g_writes.done)
      seqno = g_writes.dropped;
   for (uint32_t i = 0; i < g_writes.count; i++)
      if (g_writes.job[i].handle == handle && g_writes.job[i].seqno > seqno)
         seqno = g_writes.job[i].seqno;
   pthread_mutex_unlock(&g_writes.lock);
   /* a job that failed has ended too, and its own renderer reports the failure */
   return !seqno || v2_wait(k, seqno) || k->last_kr != (uint32_t)kIOReturnTimeout;
}

void
mf_iokit_close(struct mf_iokit *k)
{
   if (k->conn && !k->borrowed)
      IOServiceClose(k->conn);
   if (k->service)
      IOObjectRelease(k->service);
   k->conn = k->service = 0;
}

bool
mf_iokit_cache_sync(struct mf_iokit *k, const struct mf_bo *bo)
{
   const uint64_t t0 = mf_perf_now_ns();
   uint64_t h = bo->handle;
   kern_return_t kr = IOConnectCallScalarMethod(k->conn, PECTIN_SYNC_BUFFER, &h, 1, NULL, NULL);
   mf_perf_record_sync(mf_perf_now_ns() - t0, (bo->size && bo->size != ~0u) ? (uint64_t)bo->size : 0, 0, 1, 0);
   if (kr != KERN_SUCCESS)
      k->last_kr = kr;
   return kr == KERN_SUCCESS;
}

static bool
io_bo_alloc_ex(void *ctx, uint32_t size, const char *name, bool need_map, struct mf_bo *out)
{
   struct mf_iokit *k = ctx;
   (void)name;
   uint64_t in = size, o[3] = { 0 };
   uint32_t oc = 3;
   kern_return_t kr = IOConnectCallScalarMethod(k->conn, PECTIN_CREATE_BUFFER, &in, 1, o, &oc);
   if (kr != KERN_SUCCESS || oc < 3 || !o[0] || o[1] > 0xffffffffull) {
      k->last_kr = kr;
      return false;
   }
   out->handle = (uint32_t)o[0];
   out->offset = (uint32_t)o[1];
   /* Our size, not the kernel's rounded one: everything we encode (e.g. QMS)
    * stays inside what we asked for. */
   out->size = size;
   if (need_map) {
      mach_vm_address_t addr = 0;
      mach_vm_size_t msize = 0;
      /* The cache mode MUST be passed here: IOUserClient::mapClientMemory64
       * replaces the cache bits chosen by clientMemoryForType (the kext picks
       * kIOMapCopybackCache) with the caller's. Without it the BO is mapped as
       * Device/uncached memory and memset/memcpy (DC ZVA, unaligned or SIMD
       * stores) take alignment faults - the first Pi run died in __bzero here.
       * The stand-in maps its BOs the same way (metal/renderer/resources.h). */
      kr = IOConnectMapMemory64(k->conn, (uint32_t)o[0], mach_task_self(), &addr, &msize,
                                kIOMapAnywhere | kIOMapCopybackCache);
      if (kr != KERN_SUCCESS || !addr || msize < size) {
         k->last_kr = kr;
         uint64_t h = o[0];
         IOConnectCallScalarMethod(k->conn, PECTIN_RELEASE_BUFFER, &h, 1, NULL, NULL);
         return false;
      }
      out->map = (void *)(uintptr_t)addr;
      out->no_sync = false;
      memset(out->map, 0, size);
   } else {
      /* GPU-only buffers are zeroed and cleaned at allocation and never mapped by the CPU. */
      out->map = NULL;
      out->no_sync = true;
   }
   k->live_bos++;
   return true;
}

static bool
io_bo_alloc(void *ctx, uint32_t size, const char *name, struct mf_bo *out)
{
   return io_bo_alloc_ex(ctx, size, name, true, out);
}

static bool
io_bo_sync(void *ctx, const struct mf_bo *bo)
{
   return mf_iokit_cache_sync((struct mf_iokit *)ctx, bo);
}

static void
io_bo_free(void *ctx, struct mf_bo *bo)
{
   struct mf_iokit *k = ctx;
   if (bo->map)
      IOConnectUnmapMemory64(k->conn, bo->handle, mach_task_self(), (mach_vm_address_t)(uintptr_t)bo->map);
   uint64_t h = bo->handle;
   IOConnectCallScalarMethod(k->conn, PECTIN_RELEASE_BUFFER, &h, 1, NULL, NULL);
   bo->map = NULL;
   k->live_bos--;
}

/* CPU caches: BOs are mapped cacheable (the kernel picks kIOMapCopybackCache).
 * Before a job: clean+invalidate every BO the job references, so the GPU sees
 * CPU writes and no dirty line can later overwrite GPU output. After: the same
 * again, so CPU reads see GPU writes (lines are clean, so clean is a no-op). */
static bool
sync_handles(struct mf_iokit *k, const uint32_t *handles, uint32_t n, uint64_t nosync_mask)
{
   bool ok = true;
   uint64_t sync_ns = 0;
   uint32_t calls = 0, skipped = 0;
   for (uint32_t i = 0; i < n; i++) {
      if (!handles[i])
         continue;
      if (mf_skip_pre_sync(nosync_mask, i)) {
         skipped++;
         continue;
      }
      const uint64_t t0 = mf_perf_now_ns();
      uint64_t h = handles[i];
      kern_return_t kr = IOConnectCallScalarMethod(k->conn, PECTIN_SYNC_BUFFER, &h, 1, NULL, NULL);
      sync_ns += mf_perf_now_ns() - t0;
      calls++;
      if (kr != KERN_SUCCESS) {
         k->last_kr = kr;
         ok = false;
      }
   }
   if (calls || skipped)
      mf_perf_record_sync(sync_ns, 0, 0, calls, skipped);
   return ok;
}

/* Waits until half of the queued jobs are done, so that the GPU still has work when the next one arrives. They can
 * all belong to other clients, whose failures do not matter here. False: the queue does not move. */
static bool
wait_queue(struct mf_iokit *k)
{
   uint64_t state[PECTIN_QUEUE_WORDS] = { 0 };   /* [0] completed, [1] submitted */
   uint32_t n = PECTIN_QUEUE_WORDS;
   if (IOConnectCallScalarMethod(k->conn, PECTIN_QUERY_QUEUE, NULL, 0, state, &n) != KERN_SUCCESS)
      return false;
   if (state[1] <= state[0])
      return true;
   const uint64_t in[2] = { state[0] + (state[1] - state[0] + 1) / 2, k->wait_timeout_us };
   const uint64_t t0 = mf_perf_now_ns();
   const kern_return_t kr = IOConnectCallScalarMethod(k->conn, PECTIN_WAIT_SEQNO, in, 2, NULL, NULL);
   mf_perf_record_kcall(MF_PERF_K_WAIT, mf_perf_now_ns() - t0, 0);
   return kr != kIOReturnTimeout && kr != kIOReturnBadArgument;
}

/* Waits while the queue is full. A job that is not submitted is missing from the picture. */
static uint64_t
submit_queued(struct mf_iokit *k, uint32_t method, const void *request, size_t bytes, enum mf_perf_kcall kind)
{
   const uint64_t start = mf_perf_now_ns();
   for (;;) {
      uint64_t seq = 0;
      uint32_t oc = 1;
      const uint64_t t0 = mf_perf_now_ns();
      const kern_return_t kr = IOConnectCallMethod(k->conn, method, NULL, 0, request, bytes, &seq, &oc, NULL, NULL);
      mf_perf_record_kcall(kind, mf_perf_now_ns() - t0, 0);
      if (kr == KERN_SUCCESS && seq)
         return seq;
      if (kr == kIOReturnBusy) {
         mf_perf_record_kcall(MF_PERF_K_BUSY, 0, 0);
         if (mf_perf_now_ns() - start < (uint64_t)k->wait_timeout_us * 1000u && wait_queue(k))
            continue;
      }
      k->last_kr = kr;
      return 0;
   }
}

static PectinTfuJob
tfu_request(const struct mf_submit_tfu *s)
{
   return (PectinTfuJob){
      .icfg = s->icfg, .iia = s->iia, .iis = s->iis, .ica = s->ica, .iua = s->iua,
      .ioa = s->ioa, .ios = s->ios, .ioc = s->v71_ioc,
      .coef = { s->coef[0], s->coef[1], s->coef[2], s->coef[3] },
   };
}

/* before a job: what the kernel syncs with the submission, a buffer that a queued job writes after that job */
static bool
job_sync_bytes(struct mf_iokit *k, const struct mf_submit_cl *s, uint32_t *bytes)
{
   uint32_t synced = 0, skipped = 0;
   for (uint32_t i = 0; i < s->bo_handle_count; i++) {
      if (!s->bo_handles[i] || mf_skip_pre_sync(s->bo_nosync_mask, i)) {
         skipped++;
         continue;
      }
      if (!s->bo_upload_bytes[i] && !mf_iokit_wait_writer(k, s->bo_handles[i]))
         return false;
      bytes[i] = s->bo_upload_bytes[i] ? s->bo_upload_bytes[i] : UINT32_MAX;
      synced++;
   }
   mf_perf_record_sync(0, 0, 0, synced, skipped);
   return true;
}

/* before a copy: the CPU's sync of a buffer comes after the queued job that writes it */
static bool
pre_sync_handles(struct mf_iokit *k, const uint32_t *handles, uint32_t n, uint64_t nosync_mask)
{
   for (uint32_t i = 0; i < n; i++)
      if (handles[i] && !mf_skip_pre_sync(nosync_mask, i) && !mf_iokit_wait_writer(k, handles[i]))
         return false;
   return sync_handles(k, handles, n, nosync_mask);
}

uint64_t
mf_iokit_submit_cl_async(struct mf_iokit *k, const struct mf_submit_cl *s, bool *out_need_post_sync)
{
   if (out_need_post_sync)
      *out_need_post_sync = false;
   if (!k->has_v2 || s->bo_handle_count > PECTIN_JOB_BUFFERS)
      return 0;
   PectinQueuedCl r2;
   memset(&r2, 0, sizeof(r2));
   r2.cl = (PectinClJob){ .bcl_start = s->bcl_start, .bcl_end = s->bcl_end,
                              .rcl_start = s->rcl_start, .rcl_end = s->rcl_end,
                              .qma = s->qma, .qms = s->qms, .qts = s->qts };
   if (s->prefer_userspace_sync) {
      /* Only the non-nosync BOs are synced (not pre-synced large textures like big_cache). The
       * kernel still gets the full bo_handles[] list to pin every BO during execution. */
      if (!job_sync_bytes(k, s, r2.sync_bytes))
         return 0;
      r2.flags = PECTIN_JOB_SYNC_WRITTEN;
      if (out_need_post_sync)
         *out_need_post_sync = true;
   } else {
      r2.flags = PECTIN_JOB_CACHE_SYNC;
   }
   r2.bo_count = s->bo_handle_count;
   memcpy(r2.bo_handles, s->bo_handles, s->bo_handle_count * sizeof(uint32_t));
   return submit_queued(k, PECTIN_SUBMIT_CL2, &r2, sizeof(r2), MF_PERF_K_CL_SUBMIT);
}

uint64_t
mf_iokit_submit_tfu_async(struct mf_iokit *k, const struct mf_submit_tfu *s)
{
   if (!k->has_v2 || !mf_skip_pre_sync(s->bo_post_nosync_mask, 0) ||
       !pre_sync_handles(k, s->bo_handles, 4, s->bo_pre_nosync_mask))
      return 0;
   PectinQueuedTfu r = { .tfu = tfu_request(s) };
   for (uint32_t i = 0; i < 4; i++)
      if (s->bo_handles[i])
         r.bo_handles[r.bo_count++] = s->bo_handles[i];
   const uint64_t seq = submit_queued(k, PECTIN_SUBMIT_TFU2, &r, sizeof(r), MF_PERF_K_TFU);
   if (seq)
      mf_iokit_note_write(s->bo_handles[0], seq);
   return seq;
}

bool
mf_iokit_wait_seqno(struct mf_iokit *k, uint64_t seqno)
{
   return v2_wait(k, seqno);
}

bool
mf_iokit_finish_cl(struct mf_iokit *k, const struct mf_submit_cl *s, uint64_t seqno, bool post)
{
   if (!mf_iokit_wait_seqno(k, seqno)) return false;
   if (!post) return true;
   uint64_t nosync = s->bo_nosync_mask;   /* the GPU does not write upload memory */
   for (uint32_t i = 0; i < s->bo_handle_count; i++)
      if (s->bo_upload_bytes[i]) nosync |= 1ull << i;
   return sync_handles(k, s->bo_handles, s->bo_handle_count, nosync);
}

static bool
io_submit_cl(void *ctx, const struct mf_submit_cl *s)
{
   struct mf_iokit *k = ctx;
   if (k->has_v2 && s->bo_handle_count <= PECTIN_JOB_BUFFERS) {
      struct timespec t0, t1;
      clock_gettime(CLOCK_MONOTONIC, &t0);
      bool need_post = false;
      uint64_t seq = mf_iokit_submit_cl_async(k, s, &need_post);
      if (!seq)
         return false;
      bool ok = mf_iokit_finish_cl(k, s, seq, need_post);
      clock_gettime(CLOCK_MONOTONIC, &t1);
      k->last_job_us = (uint64_t)(t1.tv_sec - t0.tv_sec) * 1000000u + (t1.tv_nsec - t0.tv_nsec) / 1000;
      mf_perf_record_kcall(MF_PERF_K_CL_SYNC, k->last_job_us * 1000u, 0);
      return ok;
   }
   if (!sync_handles(k, s->bo_handles, s->bo_handle_count, s->bo_nosync_mask))
      return false;
   PectinClJob req = {
      .bcl_start = s->bcl_start, .bcl_end = s->bcl_end,
      .rcl_start = s->rcl_start, .rcl_end = s->rcl_end,
      .qma = s->qma, .qms = s->qms, .qts = s->qts,
   };
   uint64_t us = 0;
   uint32_t oc = 1;
   const uint64_t t0 = mf_perf_now_ns();
   kern_return_t kr = IOConnectCallMethod(k->conn, PECTIN_SUBMIT_CL, NULL, 0, &req, sizeof(req),
                                          &us, &oc, NULL, NULL);
   mf_perf_record_kcall(MF_PERF_K_CL_SYNC, mf_perf_now_ns() - t0, kr == KERN_SUCCESS ? us : 0);
   k->last_job_us = us;
   if (kr != KERN_SUCCESS) {
      k->last_kr = kr;
      return false;
   }
   return sync_handles(k, s->bo_handles, s->bo_handle_count, s->bo_nosync_mask);
}

static bool
io_submit_tfu(void *ctx, const struct mf_submit_tfu *s)
{
   struct mf_iokit *k = ctx;
   for (uint32_t i = 0; i < 4; i++)
      if (s->bo_handles[i] && !mf_iokit_wait_writer(k, s->bo_handles[i]))
         return false;
   if (!sync_handles(k, s->bo_handles, 4, s->bo_pre_nosync_mask))
      return false;
   PectinTfuJob req = tfu_request(s);
   uint64_t us = 0;
   uint32_t oc = 1;
   const uint64_t t0 = mf_perf_now_ns();
   kern_return_t kr = IOConnectCallMethod(k->conn, PECTIN_SUBMIT_TFU, NULL, 0, &req, sizeof(req),
                                          &us, &oc, NULL, NULL);
   mf_perf_record_kcall(MF_PERF_K_TFU, mf_perf_now_ns() - t0, kr == KERN_SUCCESS ? us : 0);
   k->last_job_us = us;
   if (kr != KERN_SUCCESS) {
      k->last_kr = kr;
      return false;
   }
   return sync_handles(k, s->bo_handles, 4, s->bo_post_nosync_mask);
}

static bool
io_submit_csd(void *ctx, const struct mf_submit_csd *s)
{
   struct mf_iokit *k = ctx;
   if (!sync_handles(k, s->bo_handles, s->bo_handle_count, s->bo_pre_nosync_mask))
      return false;
   PectinCsdJob req;
   memcpy(req.cfg, s->cfg, sizeof(req.cfg));
   req.cfg7 = s->cfg7;
   uint64_t us = 0;
   uint32_t oc = 1;
   const uint64_t t0 = mf_perf_now_ns();
   kern_return_t kr;
   if (k->render_pending && k->queued_compute) {
      // The CSD scratch arena is reused between slices. The first slice can
      // run beside an independent render, then must retire before reuse.
      PectinQueuedCsd q = { .csd = req, .bo_count = s->bo_handle_count };
      if (!q.bo_count || q.bo_count > PECTIN_JOB_BUFFERS) return false;
      memcpy(q.bo_handles, s->bo_handles, q.bo_count * sizeof(q.bo_handles[0]));
      uint64_t seq = 0;
      kr = IOConnectCallMethod(k->conn, PECTIN_SUBMIT_CSD2, NULL, 0, &q, sizeof(q), &seq, &oc, NULL, NULL);
      if (kr == KERN_SUCCESS) {
         if (!seq || !mf_iokit_wait_seqno(k, seq)) return false;
         us = (mf_perf_now_ns() - t0) / 1000;
      }
   } else {
      kr = IOConnectCallMethod(k->conn, PECTIN_SUBMIT_CSD, NULL, 0, &req, sizeof(req),
                               &us, &oc, NULL, NULL);
   }
   mf_perf_record_kcall(MF_PERF_K_CSD, mf_perf_now_ns() - t0, kr == KERN_SUCCESS ? us : 0);
   k->last_job_us = us;
   if (kr != KERN_SUCCESS) {
      k->last_kr = kr;
      return false;
   }
   return sync_handles(k, s->bo_handles, s->bo_handle_count, s->bo_post_nosync_mask);
}

static bool
io_wait_idle(void *ctx)
{
   (void)ctx;   /* submits are synchronous */
   return true;
}

static bool
io_get_param(void *ctx, uint32_t param, uint64_t *value)
{
   struct mf_iokit *k = ctx;
   switch (param) {
   case DRM_V3D_PARAM_V3D_UIFCFG:       return false;
   case DRM_V3D_PARAM_V3D_HUB_IDENT1:   *value = k->info.hub_ident1;  return true;
   case DRM_V3D_PARAM_V3D_HUB_IDENT2:   *value = k->info.hub_ident2;  return true;
   case DRM_V3D_PARAM_V3D_HUB_IDENT3:   *value = k->info.hub_ident3;  return true;
   case DRM_V3D_PARAM_V3D_CORE0_IDENT0: *value = k->info.core_ident0; return true;
   case DRM_V3D_PARAM_V3D_CORE0_IDENT1: *value = k->info.core_ident1; return true;
   case DRM_V3D_PARAM_V3D_CORE0_IDENT2: *value = k->info.core_ident2; return true;
   case DRM_V3D_PARAM_SUPPORTS_TFU:
   case DRM_V3D_PARAM_SUPPORTS_CSD:
   case DRM_V3D_PARAM_SUPPORTS_CACHE_FLUSH:
      *value = 1;
      return true;
   default:
      return false;
   }
}

const struct mf_backend_ops mf_iokit_ops = {
   .bo_alloc = io_bo_alloc,
   .bo_alloc_ex = io_bo_alloc_ex,
   .bo_free = io_bo_free,
   .bo_sync = io_bo_sync,
   .submit_cl = io_submit_cl,
   .submit_tfu = io_submit_tfu,
   .submit_csd = io_submit_csd,
   .wait_idle = io_wait_idle,
   .get_param = io_get_param,
};
