/* Checkpoints through VPI (blit writes this file: it is made again at each
 * run): the design's variables are found by walking its scopes, from each
 * instance that has a blit_checkpoint_cut beside it. */
#include <vpi_user.h>
#ifndef vpiVariables
#define vpiVariables 100
#endif

#include "blit_checkpoint.h"

static const char kCut[] = "blit_checkpoint_cut";

static int blit_is_real(vpiHandle h) { return vpi_get(vpiType, h) == vpiRealVar; }

static vpiHandle blit_word(const struct blit_var* v, uint32_t word) {
    vpiHandle h = (vpiHandle)v->at;
    s_vpi_value l, r;
    if (vpi_get(vpiType, h) != vpiMemory) return h;
    l.format = r.format = vpiIntVal;
    vpi_get_value(vpi_handle(vpiLeftRange, h), &l);
    vpi_get_value(vpi_handle(vpiRightRange, h), &r);
    return vpi_handle_by_index(h, (l.value.integer < r.value.integer ? l.value.integer : r.value.integer) + (PLI_INT32)word);
}

static void blit_get(const struct blit_var* v, uint32_t word, uint32_t* a, uint32_t* b) {
    const uint32_t c = blit_chunks(v);
    s_vpi_value val;
    uint32_t i;
    vpiHandle h = blit_word(v, word);
    if (blit_is_real(h)) {
        val.format = vpiRealVal;
        vpi_get_value(h, &val);
        memcpy(a, &val.value.real, 8);
        b[0] = b[1] = 0;
        return;
    }
    val.format = vpiVectorVal;
    vpi_get_value(h, &val);
    for (i = 0; i < c; ++i) a[i] = (uint32_t)val.value.vector[i].aval, b[i] = (uint32_t)val.value.vector[i].bval;
    if (v->bits % 32) a[c - 1] &= (1u << v->bits % 32) - 1, b[c - 1] &= (1u << v->bits % 32) - 1;
}

static void blit_put(const struct blit_var* v, uint32_t word, const uint32_t* a, const uint32_t* b) {
    const uint32_t c = blit_chunks(v);
    s_vpi_value val;
    uint32_t i;
    vpiHandle h = blit_word(v, word);
    if (blit_is_real(h)) {
        val.format = vpiRealVal;
        memcpy(&val.value.real, a, 8);
        vpi_put_value(h, &val, 0, vpiNoDelay);
        return;
    }
    val.format = vpiVectorVal;
    val.value.vector = (s_vpi_vecval*)blit_room(0, c * sizeof *val.value.vector);
    for (i = 0; i < c; ++i) val.value.vector[i].aval = (PLI_INT32)a[i], val.value.vector[i].bval = (PLI_INT32)b[i];
    {
        s_vpi_vecval* const w = val.value.vector;
        vpi_put_value(h, &val, 0, vpiNoDelay);
        free(w);
    }
}

/* The variables of a scope and of those in it; `skip`: how much of a name is its module's path. */
static void blit_scope(vpiHandle scope, const char* module, size_t skip, int cut) {
    static const PLI_INT32 kKinds[] = {vpiReg, vpiVariables, vpiMemory};
    size_t k;
    vpiHandle all, h;
    for (k = 0; k < sizeof kKinds / sizeof *kKinds; ++k) {
        all = vpi_iterate(kKinds[k], scope);
        while (all && (h = vpi_scan(all))) {
            const int memory = vpi_get(vpiType, h) == vpiMemory;
            vpiHandle word = h;
            const uint32_t words = memory ? (uint32_t)vpi_get(vpiSize, h) : 1;
            char* path = blit_copy(vpi_get_str(vpiFullName, h));
            struct blit_var v;
            memset(&v, 0, sizeof v);
            v.at = h;
            if (memory) word = blit_word(&v, 0);
            if (path[skip] == '$' || strstr(path + skip, ".$")) word = 0; /* (Icarus's own) */
            if (word && strlen(path) > skip) blit_add(path, module, path + skip, blit_is_real(word) ? 64 : (uint32_t)vpi_get(vpiSize, word), words, cut, h);
            free(path);
        }
    }
    all = vpi_iterate(vpiInternalScope, scope);
    while (all && (h = vpi_scan(all))) {
        const PLI_INT32 type = vpi_get(vpiType, h);
        if (type == vpiModule) {
            char *path = blit_copy(vpi_get_str(vpiFullName, h)), *def = blit_copy(vpi_get_str(vpiDefName, h));
            blit_scope(h, def, strlen(path) + 1, cut);
            free(path);
            free(def);
        } else if (type != vpiFunction) {
            blit_scope(h, module, skip, cut);
        }
    }
}

/* Each cut, and the instance it is beside. */
static void blit_cuts(vpiHandle scope) {
    vpiHandle all = vpi_iterate(vpiInternalScope, scope), h, d;
    while (all && (h = vpi_scan(all))) {
        char* path;
        if (vpi_get(vpiType, h) != vpiModule || strcmp(vpi_get_str(vpiDefName, h), kCut)) {
            blit_cuts(h);
            continue;
        }
        path = blit_copy(vpi_get_str(vpiFullName, h));
        blit_scope(h, kCut, strlen(path) + 1, 1);
        {
            char* own = strrchr(path, '.') + 1;
            memmove(own, own + sizeof kCut, strlen(own + sizeof kCut) + 1);
        }
        d = vpi_handle_by_name(path, 0);
        if (!d) blit_unusable("the simulator does not show ", path);
        {
            char* def = blit_copy(vpi_get_str(vpiDefName, d));
            blit_scope(d, def, strlen(path) + 1, 0);
            free(def);
        }
        free(path);
    }
}

static uint64_t blit_now(void) {
    s_vpi_time t;
    t.type = vpiSimTime;
    vpi_get_time(0, &t);
    return (uint64_t)t.high << 32 | t.low;
}

static void blit_call(PLI_INT32 reason, uint64_t delay, PLI_INT32 (*fn)(p_cb_data)) {
    s_cb_data c;
    s_vpi_time t;
    memset(&c, 0, sizeof c);
    memset(&t, 0, sizeof t);
    t.type = vpiSimTime, t.high = (PLI_UINT32)(delay >> 32), t.low = (PLI_UINT32)delay;
    c.reason = reason, c.cb_rtn = fn, c.time = &t;
    vpi_register_cb(&c);
}

static int passes;

static PLI_INT32 blit_settled(p_cb_data d);
static PLI_INT32 blit_due_now(p_cb_data d) {
    (void)d;
    blit_call(cbReadWriteSynch, 0, blit_settled);
    return 0;
}
static void blit_next(void) {
    const uint64_t t = blit_due(), now = blit_now();
    if (t != BLIT_NEVER) blit_call(cbAfterDelay, t > now ? t - now : 0, blit_due_now);
}
static PLI_INT32 blit_settled(p_cb_data d) {
    (void)d;
    if (!blit.from) {
        blit_save(blit_now());
        blit_next();
    } else if (blit_put_back(passes++)) {
        blit_call(cbReadWriteSynch, 0, blit_settled);
    } else {
        blit_woken();
    }
    return 0;
}

static PLI_INT32 blit_started(p_cb_data d) {
    vpiHandle all, h;
    (void)d;
    if (!blit_begin(vpi_get(vpiTimePrecision, 0))) return 0;
    all = vpi_iterate(vpiModule, 0);
    while (all && (h = vpi_scan(all))) blit_cuts(h);
    blit_listed();
    blit_next();
    return 0;
}

/* (Not at the start of the simulation itself: Icarus 12 gives the nets their
 * first values after that, and what was put is not seen past them.) */
static PLI_INT32 blit_starts(p_cb_data d) {
    (void)d;
    blit_call(cbAfterDelay, 0, blit_started);
    return 0;
}

static void blit_enter(void) { blit_call(cbStartOfSimulation, 0, blit_starts); }

void (*vlog_startup_routines[])(void) = {blit_enter, 0};
