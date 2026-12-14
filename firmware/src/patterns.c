/* OPENMPK3 — pattern slots: 4 KiB each at PATTERN_FLASH_BASE + slot * 0x1000; slot 8 is the hidden undo
 * buffer. On the AT32 variant the flash has no room for a ninth slot, so the undo buffer lives in RAM
 * (undo still works across pattern switches, it just does not survive a power cycle). */
#include "patterns.h"
#include "flash.h"
#include "layout.h"
#include <string.h>

#define PAT_BASE  PATTERN_FLASH_BASE
#define PAT_SIZE  0x1000u
#define PAT_MAGIC 0x5450504Eu   /* "NPPT": v2 header with voicing */

typedef struct {
    uint32_t magic;
    uint16_t n, length, bpm, sum;
    uint8_t  sound, root, loop_len, layer;
    uint8_t  voicing, spare[3];
} pat_hdr_t;   /* 20 bytes, followed by n loop_ev_t */

_Static_assert(sizeof(pat_hdr_t) + LOOP_MAX_EVENTS * sizeof(loop_ev_t) <= PAT_SIZE, "pattern slot too small");
_Static_assert(sizeof(loop_ev_t) % 2 == 0, "events are programmed one by one, in half-words");

#if defined(OPENMPK3_AT32F415)
#define UNDO_IN_RAM 1
static uint8_t pat_undo[PAT_SIZE] __attribute__((aligned(4)));
#else
#define UNDO_IN_RAM 0
#endif

static inline bool slot_is_ram(int slot)
{
#if UNDO_IN_RAM
    return slot == UNDO_SLOT;
#else
    (void)slot;
    return false;
#endif
}

static inline uint8_t *slot_addr(int slot)
{
#if UNDO_IN_RAM
    if (slot == UNDO_SLOT) return pat_undo;
#endif
    return (uint8_t *)(PAT_BASE + (uint32_t)slot * PAT_SIZE);
}

static const pat_hdr_t *hdr(int slot) { return (const pat_hdr_t *)slot_addr(slot); }
static uint16_t sum16(const void *p, uint32_t n) { const uint8_t *b = p; uint16_t s = 0; while (n--) s = (uint16_t)(s + *b++); return s; }

static void slot_erase(int slot)
{
    if (slot_is_ram(slot)) { memset(slot_addr(slot), 0, PAT_SIZE); return; }
    uint32_t a = (uint32_t)(uintptr_t)slot_addr(slot);
    for (uint32_t off = 0; off < PAT_SIZE; off += FLASH_PAGE) flash_erase_page(a + off);
}

static void slot_write(int slot, uint32_t off, const void *data, uint32_t len)
{
    uint8_t *d = slot_addr(slot);
    if (slot_is_ram(slot)) { memcpy(d + off, data, len); return; }
    flash_program((uint32_t)(uintptr_t)d + off, data, len);
}

bool pattern_exists(int slot)
{
    if (slot < 0 || slot >= PATTERN_SLOTS) return false;
    const pat_hdr_t *h = hdr(slot);
    return h->magic == PAT_MAGIC && h->n <= LOOP_MAX_EVENTS &&
           h->sum == sum16((const uint8_t *)h + sizeof *h, h->n * sizeof(loop_ev_t));
}

bool pattern_save(int slot, const looper_t *l, const pattern_ctx_t *ctx)
{
    if (slot < 0 || slot >= PATTERN_SLOTS) return false;
    uint8_t maxl = 0; uint16_t n = 0, sum = 0;
    for (int i = 0; i < l->n; i++) {                      /* only audible events: hidden ones are undone edits */
        if (!looper_ev_visible(&l->ev[i])) continue;
        if (l->ev[i].layer > maxl) maxl = l->ev[i].layer;
        sum = (uint16_t)(sum + sum16(&l->ev[i], sizeof(loop_ev_t))); n++;
    }
    pat_hdr_t h = { PAT_MAGIC, n, l->length, ctx->bpm, sum,
                    ctx->sound, ctx->root, ctx->loop_len, maxl, ctx->voicing, { 0, 0, 0 } };
    slot_erase(slot);
    uint32_t p = sizeof h;
    for (int i = 0; i < l->n; i++) if (looper_ev_visible(&l->ev[i])) {
        slot_write(slot, p, &l->ev[i], sizeof(loop_ev_t)); p += sizeof(loop_ev_t);
    }
    slot_write(slot, 0, &h, sizeof h);                    /* header last: a torn write reads as empty */
    return pattern_exists(slot);
}

void pattern_erase(int slot)
{
    if (slot < 0 || slot >= PATTERN_SLOTS || !pattern_exists(slot)) return;
    slot_erase(slot);
}

bool pattern_load(int slot, looper_t *l, pattern_ctx_t *ctx)
{
    if (!pattern_exists(slot)) return false;
    const pat_hdr_t *h = hdr(slot);
    looper_clear(l);
    memcpy(l->ev, (const uint8_t *)h + sizeof *h, h->n * sizeof(loop_ev_t));
    l->n = h->n;
    l->layer = h->layer;
    ctx->bpm = h->bpm; ctx->sound = h->sound; ctx->root = h->root; ctx->loop_len = h->loop_len; ctx->voicing = h->voicing;
    return true;
}

void pattern_copy(int dst, int src)
{
    if (dst < 0 || dst >= PATTERN_SLOTS || src < 0 || src >= PATTERN_SLOTS || dst == src) return;
    slot_erase(dst);
    if (!pattern_exists(src)) return;                 /* empty source -> empty destination */
    const pat_hdr_t *h = hdr(src);
    slot_write(dst, sizeof *h, (const uint8_t *)h + sizeof *h, h->n * sizeof(loop_ev_t));
    slot_write(dst, 0, h, sizeof *h);
}
