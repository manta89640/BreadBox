// Run the real producer and worker against a recording renderer. No SDK or ROM.
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static _Thread_local unsigned copies;
static void *count_copy(void *dst, const void *src, size_t bytes)
{
  copies++;
  return memcpy(dst, src, bytes);
}
#undef memcpy
#define memcpy count_copy
#include "../../core/plugins/gpulib/gpu_async.c"
#undef memcpy

struct psx_gpu gpu;
uint16_t *psx3d_vram2;
int psx3d_stereo_enabled, pcsxr_sthread_core_count = 3;
int (*pica_thread_call)(void (*)(void *), void *);
void pica_thread_fence(void *data) { abort(); }
// Only the packets generated here, lengths excluding the opcode word.
const unsigned char cmd_lengths[256] = {
  [0x20] = 3, [0x24] = 6, [0x48] = 3, [0x68] = 1, [0x80] = 3, [0xa0] = 2
};
struct sthread { pthread_t id; void (*entry)(void *); };
struct slock { pthread_mutex_t mutex; };
struct scond { pthread_cond_t cond; };
static unsigned wakes;

static void *worker(void *p)
{
  ((sthread_t *)p)->entry(NULL);
  return NULL;
}
sthread_t *pcsxr_sthread_create(void (*entry)(void *), enum pcsxr_thread_type type)
{
  assert(type == PCSXRT_GPU);
  sthread_t *t = malloc(sizeof(*t));
  t->entry = entry;
  assert(!pthread_create(&t->id, NULL, worker, t));
  return t;
}
bool sthread_isself(sthread_t *t) { return pthread_equal(t->id, pthread_self()); }
void sthread_join(sthread_t *t) { assert(!pthread_join(t->id, NULL)); free(t); }
slock_t *slock_new(void)
{
  slock_t *s = malloc(sizeof(*s));
  assert(!pthread_mutex_init(&s->mutex, NULL));
  return s;
}
void slock_lock(slock_t *s) { assert(!pthread_mutex_lock(&s->mutex)); }
void slock_unlock(slock_t *s) { assert(!pthread_mutex_unlock(&s->mutex)); }
void slock_free(slock_t *s) { assert(!pthread_mutex_destroy(&s->mutex)); free(s); }
scond_t *scond_new(void)
{
  scond_t *c = malloc(sizeof(*c));
  assert(!pthread_cond_init(&c->cond, NULL));
  return c;
}
void scond_wait(scond_t *c, slock_t *s) { assert(!pthread_cond_wait(&c->cond, &s->mutex)); }
void scond_signal(scond_t *c)
{
  if (c == gpu.async->cond_use) wakes++;
  assert(!pthread_cond_signal(&c->cond));
}
void scond_free(scond_t *c) { assert(!pthread_cond_destroy(&c->cond)); free(c); }

static uint32_t received[AGPU_BUF_LEN * 8];
static unsigned used, flushed, depths, callbacks;
int renderer_do_cmd_list(uint32_t *list, int n, uint32_t *regs, int *sum, int *last, int *cmd)
{
  int i = 0;
  while (i < n) {
    *cmd = list[i] >> 24;
    if (*cmd == FAKECMD_BREAK) break;
    if (!*cmd) { assert(!list[i]); i++; continue; } // ring padding
    int len = 1 + cmd_lengths[*cmd];
    if (*cmd == 0x48)
      while (i + len <= n && list[i + len - 1] != 0x50005000) len++;
    assert(i + len <= n && used + len <= sizeof(received) / sizeof(*received));
    memcpy(received + used, list + i, len * 4);
    used += len;
    i += len;
  }
  return i;
}
void renderer_flush_queues(void) { flushed = used; }
void renderer_sync_ecmds(uint32_t *regs) { assert(sthread_isself(gpu.async->thread)); }
void psx3d_depth_cmd(const uint32_t *p, uint32_t cmd) { assert(*p >> 24 == cmd); depths++; }
void SysPrintf(const char *fmt, ...) {}
void renderer_notify_screen_change(const struct psx_gpu_screen *s) { abort(); }
void renderer_set_interlace(int a, int b) { abort(); }
void renderer_update_caches(int x, int y, int w, int h, int s) { abort(); }
int vout_update(struct psx_gpu *g, int x, int y) { abort(); }
int do_vram_copy(uint16_t *v, const uint32_t *r, const uint32_t *p) { abort(); }
void cpy_mask(uint16_t *d, const uint16_t *s, int n, uint32_t r) { abort(); }

static void check_flush(void *data)
{
  assert(sthread_isself(gpu.async->thread));
  assert(!gpu_async_call(check_flush, data)); // recursive call stays on owner
  assert(used == *(unsigned *)data && flushed == used);
  callbacks++;
}

static void submit(const uint32_t *p, int n, int expected, int last_cmd)
{
  int sum = 0, last = 0, cmd = -1, dirty = 0;
  assert(gpu_async_do_cmd_list(&gpu, p, n, &sum, &last, &cmd, &dirty) == expected);
  assert(cmd == last_cmd);
}

static void check_packets(void)
{
  const uint32_t mixed[] = {
    0, 0xe3000100, 0xe3000100, 0x68000001, 1, 0,
    0x24000000, 1, 2, 3, 0x01230000, 5, 6,
    0x48000000, 1, 2, 3, 0x50005000, 0x80000000, 1, 2, 3
  };
  int sum = 0, last = 0, cmd = -1, dirty = 0;
  psx3d_stereo_enabled = 1;
  assert(gpu_async_do_cmd_list(&gpu, mixed, 22, &sum, &last, &cmd, &dirty) == 18);
  assert(cmd == 0x80 && dirty && sum == 8 + 113 + 8 && last == 8);
  assert(depths == 8 && gpu.ex_regs[1] == 0x123 && gpu.ex_regs[3] == mixed[1]);
  psx3d_stereo_enabled = 0;
  assert(pica_thread_call(pica_thread_fence, NULL));
  assert(used == 15 && flushed == used && received[0] == mixed[1]);
  assert(!memcmp(received + 1, mixed + 3, 8));
  assert(!memcmp(received + 3, mixed + 6, 12 * 4));
  unsigned before = wakes;
  for (int i = 0; i < 100; i++) assert(pica_thread_call(pica_thread_fence, NULL));
  assert(before == wakes);
  submit(mixed + 3, 5, 3, -1); // incomplete polygon after a skipped word
  submit(mixed + 13, 4, 0, -1); // unterminated polyline
  submit((uint32_t[]){0xe1000021, 0xa0000000, 1, 2}, 4, 1, 0xa0);
  unsigned expected = 18;
  assert(pica_thread_call(check_flush, &expected));
  assert(received[15] == mixed[3] && received[16] == 1 && received[17] == 0xe1000021);
}

static void check_wrap(void)
{
  uint32_t list[1024];
  for (unsigned i = 0; i < 1024; i += 4) {
    list[i] = 0x20000000 | i;
    list[i+1] = i+1; list[i+2] = i+2; list[i+3] = i+3;
  }
  copies = 0;
  submit(list, 1024, 1024, 0x20);
  assert(copies == 1); // 256 packets, one producer copy
  unsigned expected = 18 + 1024;
  assert(pica_thread_call(check_flush, &expected));
  assert(!memcmp(received + 18, list, sizeof(list)));
  // Start two words before both physical wrap and 32-bit counter rollover.
  slock_lock(gpu.async->lock);
  assert(gpu.async->idle);
  WRPOS(gpu.async->pos_used, UINT32_MAX - 1);
  WRPOS(gpu.async->pos_added, UINT32_MAX - 1);
  slock_unlock(gpu.async->lock);
  unsigned start = expected;
  for (unsigned i = 0; i < 200; i++) {
    list[1] = i;
    submit(list, 1024, 1024, 0x20);
    expected += 1024;
    if (i % 53 == 0) assert(pica_thread_call(check_flush, &expected));
  }
  assert(pica_thread_call(check_flush, &expected));
  for (unsigned i = 0; i < 200; i++) {
    list[1] = i;
    assert(!memcmp(received + start + i * 1024, list, sizeof(list)));
  }
}

int main(void)
{
  alarm(20);
  for (int pass = 0; pass < 8; pass++) {
    memset(&gpu, 0, sizeof(gpu));
    used = flushed = depths = callbacks = wakes = 0;
    gpu_async_enable(&gpu, 1);
    assert(pica_thread_call);
    check_packets();
    check_wrap();
    assert(callbacks == 7);
    gpu_async_stop(&gpu);
    assert(!pica_thread_call && !gpu.async && !gpu_async_call(NULL, NULL));
  }
  puts("GPU queue: packet ordering, cycles, wraps, fences and owner calls passed");
  return 0;
}
