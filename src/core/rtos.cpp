#include "rtos.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <optional>

#include "strutil.hpp"

namespace blit {

namespace {

// The Python gdb runs (a line of its own each): each type's fields, nested
// members' by dotted names ("xStateListItem.pvOwner"), anonymous ones' as
// their members; the kernel's variables, global or static; the size of a
// pointer. Types are asked by casting, which takes a typedef or a tag:
// "(TCB_t*)0", "(struct QueueDefinition*)0".
constexpr std::string_view kScript =
    "import gdb\n"
    "def T(ns):\n"
    "  for n in ns:\n"
    "    try:\n"
    "      return gdb.parse_and_eval('(%s*)0' % n).type.target().strip_typedefs()\n"
    "    except Exception:\n"
    "      pass\n"
    "def F(k, t, pre, base, d):\n"
    "  for f in t.fields():\n"
    "    if not hasattr(f, 'bitpos'): continue\n"
    "    o = base + f.bitpos // 8\n"
    "    ft = f.type.strip_typedefs()\n"
    "    n = pre + f.name if f.name else ''\n"
    "    if n: print('T %s %s %d %d' % (k, n, o, ft.sizeof))\n"
    "    if d < 3 and ft.code in (gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION): F(k, ft, n + '.' if n else pre, o, d + 1)\n"
    "for k, ns in (('tcb', ('TCB_t', 'tskTCB', 'struct tskTaskControlBlock')), ('list', ('List_t', 'xList', 'struct xLIST')),"
    " ('queue', ('Queue_t', 'xQUEUE', 'struct QueueDefinition')), ('reg', ('QueueRegistryItem_t', 'xQueueRegistryItem', 'struct QUEUE_REGISTRY_ITEM')),"
    " ('block', ('BlockLink_t', 'struct A_BLOCK_LINK')), ('zthread', ('struct k_thread',)), ('zkernel', ('struct z_kernel',)), ('zcpu', ('struct _cpu',)),"
    " ('zmsgq', ('struct k_msgq',)), ('zsem', ('struct k_sem',)), ('zmutex', ('struct k_mutex',)), ('zqueue', ('struct k_queue',)),"
    " ('txthread', ('TX_THREAD', 'struct TX_THREAD_STRUCT')), ('rvframe', ('RvExcFrame',)), ('xtframe', ('XtExcFrame',))):\n"
    "  t = T(ns)\n"
    "  if t is None or t.code != gdb.TYPE_CODE_STRUCT: continue\n"
    "  print('Z %s %d' % (k, t.sizeof))\n"
    "  F(k, t, '', 0, 0)\n"
    "for n in ('pxCurrentTCB', 'pxCurrentTCBs', 'pxReadyTasksLists', 'xDelayedTaskList1', 'xDelayedTaskList2', 'xSuspendedTaskList',"
    " 'xTasksWaitingTermination', 'xPendingReadyList', 'uxCurrentNumberOfTasks', 'xQueueRegistry', 'xTickCount', 'xSchedulerRunning',"
    " 'xStart', 'pxEnd', 'xEnd', 'xFreeBytesRemaining', 'xMinimumEverFreeBytesRemaining', 'xNumberOfSuccessfulAllocations',"
    " 'xNumberOfSuccessfulFrees', 'ucHeap', 'xNextFreeByte', 'xHeapCanary', '_kernel', 'curr_tick', '_tx_thread_created_ptr', '_tx_thread_created_count',"
    " '_tx_thread_current_ptr'):\n"
    "  s = None\n"
    "  try:\n"
    "    s = gdb.lookup_global_symbol(n) or gdb.lookup_static_symbol(n)\n"
    "  except Exception:\n"
    "    pass\n"
    "  if s is None or not s.is_variable: continue\n"
    "  try:\n"
    "    v = s.value()\n"
    "    print('S %s %d %d' % (n, int(v.address), v.type.sizeof))\n"
    "  except Exception:\n"
    "    pass\n"
    // (Zephyr's objects are variables of its types: each found by its type
    // (the names gdb gives for it, then only those of just that type), an
    // array's elements one by one; a FIFO or a LIFO is a k_queue inside.)
    "def O(k, ty):\n"
    "  import re\n"
    "  out = gdb.execute('info variables -q -t ' + ty, to_string=True)\n"
    "  for n, c in sorted(set(re.findall(r'(\\w+)(?:\\[(\\d+)\\])?;$', out, re.M))):\n"
    "    for s in list(gdb.lookup_static_symbols(n)) + [gdb.lookup_global_symbol(n)]:\n"
    "      if s is None or not s.is_variable: continue\n"
    "      v = s.value()\n"
    "      t = v.type.strip_typedefs()\n"
    "      e = t.target().strip_typedefs() if t.code == gdb.TYPE_CODE_ARRAY else t\n"
    "      if e.tag != ty: continue\n"
    "      for i in range(min(int(c or 1), 64)): print('O %s %d %s' % (k, int(v.address) + i * e.sizeof, n + ('[%d]' % i if c else '')))\n"
    "if gdb.lookup_global_symbol('_kernel') is not None:\n"
    "  for k, ty in (('zmsgq', 'k_msgq'), ('zsem', 'k_sem'), ('zmutex', 'k_mutex'), ('zqueue', 'k_queue'), ('zqueue', 'k_fifo'), ('zqueue', 'k_lifo')):\n"
    "    try:\n"
    "      O(k, ty)\n"
    "    except Exception:\n"
    "      pass\n"
    "print('P %d' % gdb.lookup_type('void').pointer().sizeof)\n"
    // (Which processor: its port of FreeRTOS saves a task's registers its own way.)
    "try:\n"
    "  print('A %s' % gdb.selected_frame().architecture().name())\n"
    "except Exception:\n"
    "  pass\n";

// (A port's saved registers: types of its own, no kernel's structures.)
bool is_frame(std::string_view type) { return type == "rvframe" || type == "xtframe"; }

bool number(std::string_view s, u64* v) {
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), *v);
    return ec == std::errc() && p == s.data() + s.size();
}

}  // namespace

std::string gdb_python_command(std::string_view script) {
    std::string s = "python exec(\"";
    for (const char c : script) {
        if (c == '\n') s += "\\n";
        else if (c == '"' || c == '\\') s += '\\', s += c;
        else s += c;
    }
    return s + "\")";
}

std::string rtos_layout_command() { return gdb_python_command(kScript); }

bool RtosLayout::read(std::string_view text) {
    bool any = false;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::vector<std::string_view> w = str_words(text.substr(at, nl - at));
        at = nl + 1;
        u64 a = 0, b = 0;
        if (w.size() == 5 && w[0] == "T" && number(w[3], &a) && number(w[4], &b)) {
            types[std::string(w[1])][std::string(w[2])] = {a, b};
            any |= !is_frame(w[1]);
        } else if (w.size() == 3 && w[0] == "Z" && number(w[2], &a)) {
            type_size[std::string(w[1])] = a;
            types[std::string(w[1])];
            any |= !is_frame(w[1]);
        } else if (w.size() == 4 && w[0] == "S" && number(w[2], &a) && number(w[3], &b)) {
            symbols[std::string(w[1])] = {a, b};
            any = true;
        } else if (w.size() == 4 && w[0] == "O" && number(w[2], &a)) {
            objects.push_back({std::string(w[1]), std::string(w[3]), a});
        } else if (w.size() == 2 && w[0] == "P" && number(w[1], &a) && (a == 2 || a == 4 || a == 8)) {
            ptr = static_cast<u32>(a);
        } else if (w.size() == 2 && w[0] == "A") {
            arch = w[1];
        }
    }
    return any;
}

const RtosField* RtosLayout::field(std::string_view type, std::string_view name) const {
    const auto t = types.find(type);
    if (t == types.end()) return nullptr;
    const auto f = t->second.find(name);
    return f == t->second.end() ? nullptr : &f->second;
}

const RtosField* RtosLayout::symbol(std::string_view name) const {
    const auto s = symbols.find(name);
    return s == symbols.end() ? nullptr : &s->second;
}

bool RtosLayout::counts_time() const {
    return symbol("pxReadyTasksLists") ? field("tcb", "ulRunTimeCounter") != nullptr : symbol("_kernel") && field("zthread", "base.usage.total");
}

bool rtos_in(const std::function<bool(std::string_view)>& has) {
    return has("pxReadyTasksLists") || has("_tx_thread_created_ptr") || has("_kernel");
}

bool RtosMemory::read(u64 addr, u64 len, std::string* out) {
    out->clear();
    if (!len) return true;
    bool ok = true;
    for (u64 b = addr / kBlock * kBlock; b < addr + len; b += kBlock) {
        const auto i = blocks_.find(b);
        (slow_now_ ? slow_ : used_).insert(b);
        if (i == blocks_.end()) {
            want_.insert(b), ok = false;
        } else if (i->second.size() != kBlock) {
            ok = false;
        } else if (ok) {
            const u64 from = std::max(addr, b), to = std::min(addr + len, b + kBlock);
            out->append(i->second, from - b, to - from);
        }
        if (b + kBlock < b) break;  // (the top of the address space)
    }
    if (!ok) out->clear();
    return ok;
}

bool RtosMemory::held(u64 addr, u64 len) const {
    for (u64 b = addr / kBlock * kBlock; b < addr + len; b += kBlock)
        if (!blocks_.contains(b)) return false;
    return true;
}

std::vector<std::pair<u64, u64>> RtosMemory::wanted() const {
    std::vector<std::pair<u64, u64>> out;
    for (const u64 b : want_) {
        if (!out.empty() && out.back().first + out.back().second == b && out.back().second < 4096) out.back().second += kBlock;
        else out.emplace_back(b, kBlock);
    }
    return out;
}

void RtosMemory::take(u64 addr, std::string_view bytes, u64 asked) {
    for (u64 at = 0; at < asked; at += kBlock) {
        const u64 b = addr + at;
        want_.erase(b);
        blocks_[b] = at + kBlock <= bytes.size() ? std::string(bytes.substr(at, kBlock)) : std::string();
    }
}

void RtosMemory::again(bool all) {
    std::map<u64, std::string> kept;
    if (all) used_.insert(slow_.begin(), slow_.end());
    for (const u64 b : slow_)
        if (const auto i = blocks_.find(b); i != blocks_.end() && !used_.contains(b)) kept.insert(std::move(*i));
    blocks_ = std::move(kept);
    want_ = std::move(used_);
    used_.clear(), slow_.clear();
}

namespace {

struct Walk {
    const RtosLayout& l;
    RtosMemory& m;
    RtosView& v;
    u32 ptr;

    std::optional<u64> word(u64 addr, u64 size) {
        std::string b;
        if (!size || size > 8 || !m.read(addr, size, &b)) {
            if (size && size <= 8) v.complete = false;
            return std::nullopt;
        }
        u64 x = 0;
        for (u64 i = size; i-- > 0;) x = x << 8 | static_cast<u8>(b[i]);
        return x;
    }
    std::optional<u64> at(u64 base, std::string_view type, std::string_view name) {
        const RtosField* f = l.field(type, name);
        if (!f) return std::nullopt;
        return word(base + f->off, std::min<u64>(f->size, 8));
    }
    i64 rel(std::string_view type, std::string_view item, std::string_view member) {
        const RtosField* a = l.field(type, item);
        const RtosField* b = l.field(type, std::string(item) + "." + std::string(member));
        return a && b ? static_cast<i64>(b->off - a->off) : -1;
    }
    // A string of at most `max` bytes, read a block at a time up to its NUL.
    std::string text(u64 addr, u64 max) {
        std::string out;
        for (u64 a = addr; a < addr + max;) {
            const u64 n = std::min(RtosMemory::kBlock - a % RtosMemory::kBlock, addr + max - a);
            std::string b;
            if (!m.read(a, n, &b)) {
                v.complete = false;
                return out;
            }
            if (const size_t z = b.find('\0'); z != std::string::npos) return out + b.substr(0, z);
            out += b;
            a += n;
        }
        return out;
    }

    // How many bytes from `low` up still hold a stack's fill (at most
    // `most`, and 64 KB): the least it has had free; -1 until read.
    i64 filled(u64 low, u64 most, char fill) {
        most = std::min<u64>(most, 64u << 10);
        u64 n = 0;
        m.slow(true);
        struct Fast {
            RtosMemory& m;
            ~Fast() { m.slow(false); }
        } fast{m};
        while (n < most) {
            const u64 len = std::min<u64>(256 - (low + n) % 256, most - n);
            std::string b;
            if (!m.read(low + n, len, &b)) return v.complete = false, -1;
            const size_t z = b.find_first_not_of(fill);
            if (z != std::string::npos) return static_cast<i64>(n + z);
            n += len;
        }
        return static_cast<i64>(n);
    }
    // A variable's value, -1 when the build has none (or it cannot be read).
    i64 var(std::string_view name) {
        const RtosField* s = l.symbol(name);
        return s ? static_cast<i64>(word(s->off, std::min<u64>(s->size, 8)).value_or(~0ull)) : -1;
    }

    // A list's items' owners, in order (FreeRTOS's List_t: a ring through xListEnd).
    std::vector<u64> owners(u64 list, i64 next_rel, i64 owner_rel) {
        std::vector<u64> out;
        const RtosField* n = l.field("list", "uxNumberOfItems");
        const RtosField* end = l.field("list", "xListEnd");
        const RtosField* end_next = l.field("list", "xListEnd.pxNext");
        if (!n || !end || !end_next || next_rel < 0 || owner_rel < 0) return out;
        const std::optional<u64> count = word(list + n->off, n->size);
        if (!count) return out;
        const u64 stop = list + end->off;
        std::optional<u64> p = word(list + end_next->off, ptr);
        for (u64 i = 0; p && *p != stop && *p && i < std::min<u64>(*count, 1024); ++i) {
            const std::optional<u64> o = word(*p + static_cast<u64>(owner_rel), ptr);
            if (!o) break;
            out.push_back(*o);
            p = word(*p + static_cast<u64>(next_rel), ptr);
        }
        return out;
    }
};

void freertos_heap(Walk& w, RtosHeap& h, bool list);

// Whether a task waits for a notification (taskWAITING_NOTIFICATION, 1), in
// any entry of its ucNotifyState (an array since FreeRTOS 10.4).
bool notification_awaited(Walk& w, u64 tcb) {
    const RtosField* f = w.l.field("tcb", "ucNotifyState");
    for (u64 i = 0; f && i < std::min<u64>(f->size, 32); ++i)
        if (w.word(tcb + f->off + i, 1).value_or(0) == 1) return true;
    return false;
}

}  // namespace

void freertos_walk(const RtosLayout& l, RtosMemory& m, RtosView* view, const RtosHow& how) {
    RtosView& v = *view;
    v = {};
    v.kernel = "FreeRTOS";
    const RtosField* ready = l.symbol("pxReadyTasksLists");
    const u64 list_size = l.type_size.contains("list") ? l.type_size.at("list") : 0;
    if (!ready || !l.types.contains("tcb") || !list_size) {
        v.kernel.clear();
        v.why = !ready ? "No FreeRTOS in this firmware (no pxReadyTasksLists)" : "No debug information for FreeRTOS's task and list structures (tasks.c built without -g?)";
        return;
    }
    Walk w{l, m, v, l.ptr};
    const i64 next = w.rel("tcb", "xStateListItem", "pxNext"), owner = w.rel("tcb", "xStateListItem", "pvOwner");
    std::map<u64, size_t> seen;
    const RtosField* in = l.field("tcb", "xStateListItem.pxContainer");
    if (!in) in = l.field("tcb", "xStateListItem.pvContainer");  // (before FreeRTOS 10.0)
    std::map<u64, const char*> states;  // (a list: what a task whose state item is in it is)
    auto put = [&](u64 tcb, const char* state) {
        if (seen.contains(tcb)) return;
        seen[tcb] = v.tasks.size();
        RtosTask t;
        t.tcb = tcb;
        t.state = state;
        v.tasks.push_back(std::move(t));
    };
    auto add = [&](u64 list, const char* state, bool events) {
        if (!events) states[list] = state;
        const i64 n = events ? w.rel("tcb", "xEventListItem", "pxNext") : next;
        const i64 o = events ? w.rel("tcb", "xEventListItem", "pvOwner") : owner;
        for (const u64 tcb : w.owners(list, n, o)) put(tcb, state);
    };
    // (Pending ready first: such a task's state item is still in a delayed list.)
    if (const RtosField* s = l.symbol("xPendingReadyList")) add(s->off, "ready", true);
    for (u64 i = 0; i < ready->size / list_size && i < 256; ++i) add(ready->off + i * list_size, "ready", false);
    for (const char* s : {"xDelayedTaskList1", "xDelayedTaskList2"})
        if (const RtosField* f = l.symbol(s)) add(f->off, "blocked", false);
    if (const RtosField* s = l.symbol("xSuspendedTaskList")) add(s->off, "suspended", false);
    if (const RtosField* s = l.symbol("xTasksWaitingTermination")) add(s->off, "deleted", false);
    // (The kernel may run as it is read: a task on its way from one list to
    // another is in none, though the kernel's count has it: looked at by
    // itself, while its TCB is still one. And a walk can cross into the
    // list a task has just gone to: which it is in, its own item says.)
    if (const RtosField* s = l.symbol("uxCurrentNumberOfTasks"); s && !how.known.empty()) {
        const u64 count = w.word(s->off, std::min<u64>(s->size, 8)).value_or(0);
        for (const u64 tcb : how.known)
            if (v.tasks.size() < count && !seen.contains(tcb) && w.at(tcb, "tcb", "xStateListItem.pvOwner") == tcb) put(tcb, "ready");
    }
    const RtosField* pending = l.symbol("xPendingReadyList");
    for (RtosTask& t : v.tasks) {
        const std::optional<u64> c = in ? w.word(t.tcb + in->off, l.ptr) : std::nullopt;
        const RtosField* ev = l.field("tcb", "xEventListItem.pxContainer");
        if (pending && ev && w.word(t.tcb + ev->off, l.ptr) == pending->off) t.state = "ready";
        else if (const auto s = states.find(c.value_or(0)); s != states.end()) t.state = s->second;
    }
    // (The running one: pxCurrentTCB, or one for each core: an array of them, or SMP's pxCurrentTCBs.)
    const RtosField* cur = l.symbol("pxCurrentTCBs");
    if (!cur) cur = l.symbol("pxCurrentTCB");
    if (cur) {
        const u64 cores = std::max<u64>(1, std::min<u64>(cur->size / l.ptr, 16));
        for (u64 c = 0; c < cores; ++c)
            if (const std::optional<u64> tcb = w.word(cur->off + c * l.ptr, l.ptr); v.current.push_back(tcb.value_or(0)), tcb && seen.contains(*tcb)) {
                RtosTask& t = v.tasks[seen[*tcb]];
                t.state = "running";
                if (cores > 1) t.core = static_cast<i32>(c);
            }
    }
    if (const RtosField* s = l.symbol("xTickCount")) v.tick = w.word(s->off, std::min<u64>(s->size, 8)).value_or(-1);
    if (const RtosField* s = l.symbol("xSchedulerRunning")) v.scheduler = w.word(s->off, std::min<u64>(s->size, 8)).value_or(-1);
    const RtosField* name = l.field("tcb", "pcTaskName");
    const RtosField* container = l.field("tcb", "xEventListItem.pxContainer");
    if (!container) container = l.field("tcb", "xEventListItem.pvContainer");  // (before FreeRTOS 10.0)
    for (RtosTask& t : v.tasks) {
        if (name) t.name = w.text(t.tcb + name->off, name->size);
        t.prio = static_cast<i64>(w.at(t.tcb, "tcb", "uxPriority").value_or(~0ull));
        t.base_prio = static_cast<i64>(w.at(t.tcb, "tcb", "uxBasePriority").value_or(~0ull));
        t.stack = w.at(t.tcb, "tcb", "pxStack").value_or(0);
        t.top = w.at(t.tcb, "tcb", "pxTopOfStack").value_or(0);
        t.end = w.at(t.tcb, "tcb", "pxEndOfStack").value_or(0);
        if (const RtosField* f = l.field("tcb", "ulRunTimeCounter")) {
            t.run_time = static_cast<i64>(w.word(t.tcb + f->off, f->size).value_or(~0ull));
            t.run_bits = static_cast<u32>(8 * f->size);
        }
        if (container) t.event_list = w.word(t.tcb + container->off, l.ptr).value_or(0);
        // (Suspended, but on an event list or waiting for a notification: blocked with no time out, as eTaskGetState says.)
        if (t.state == "suspended" && (t.event_list || notification_awaited(w, t.tcb))) t.state = "blocked";
        // (Its stack, which grows down from pxEndOfStack to pxStack: free now, and least free, the 0xA5 fill left untouched.)
        if (t.stack && t.top >= t.stack && t.top - t.stack < (16u << 20)) {
            // (Of one that runs, the stack pointer is the core's: the TCB
            // has the one of when it was last switched out.)
            if (t.state != "running") t.free_now = static_cast<i64>(t.top - t.stack);
            if (t.end > t.stack) t.size = static_cast<i64>(t.end - t.stack + l.ptr);
            t.least_free = w.filled(t.stack, t.top - t.stack, '\xA5');
        }
    }
    // (The queues the registry names: vQueueAddToRegistry's.)
    const RtosField* reg = l.symbol("xQueueRegistry");
    const u64 reg_size = l.type_size.contains("reg") ? l.type_size.at("reg") : 0;
    v.registry = reg && reg_size && l.types.contains("queue");
    if (v.registry) {
        for (u64 i = 0; i < reg->size / reg_size && i < 256; ++i) {
            const u64 item = reg->off + i * reg_size;
            const std::optional<u64> qn = w.at(item, "reg", "pcQueueName"), h = w.at(item, "reg", "xHandle");
            if (!qn || !h || !*h) continue;
            RtosQueue q;
            q.addr = *h;
            q.name = *qn ? w.text(*qn, 32) : std::string();
            q.count = static_cast<i64>(w.at(q.addr, "queue", "uxMessagesWaiting").value_or(~0ull));
            q.length = static_cast<i64>(w.at(q.addr, "queue", "uxLength").value_or(~0ull));
            q.item = static_cast<i64>(w.at(q.addr, "queue", "uxItemSize").value_or(~0ull));
            const std::optional<u64> head = w.at(q.addr, "queue", "pcHead");
            const std::optional<u64> type = w.at(q.addr, "queue", "ucQueueType");
            static const char* kKinds[] = {"queue", "mutex", "counting semaphore", "binary semaphore", "recursive mutex"};
            if (type && *type < 5) q.kind = kKinds[*type];
            else if (head && !*head) q.kind = "mutex";
            else if (q.item == 0) q.kind = q.length == 1 ? "binary semaphore" : "counting semaphore";
            else q.kind = "queue";
            if (q.kind.ends_with("mutex")) {
                std::optional<u64> holder = w.at(q.addr, "queue", "u.xSemaphore.xMutexHolder");
                if (!l.field("queue", "u.xSemaphore.xMutexHolder")) holder = w.at(q.addr, "queue", "pcTail");  // (before 10.0: pxMutexHolder is pcTail)
                q.holder = holder.value_or(0);
            }
            if (const RtosField* f = l.field("queue", "xTasksWaitingToSend")) q.send_list = q.addr + f->off;
            if (const RtosField* f = l.field("queue", "xTasksWaitingToReceive")) q.receive_list = q.addr + f->off;
            v.queues.push_back(std::move(q));
        }
    }
    // (Who waits on what; who holds which mutex.)
    for (RtosQueue& q : v.queues) {
        if (q.holder && seen.contains(q.holder)) q.holder_name = v.tasks[seen[q.holder]].name;
        for (RtosTask& t : v.tasks) {
            if (!t.event_list || (t.event_list != q.send_list && t.event_list != q.receive_list)) continue;
            const bool send = t.event_list == q.send_list;
            (send ? q.senders : q.receivers).push_back(t.name);
            const std::string what = q.name.empty() ? "a " + q.kind : q.name;
            t.waiting = q.kind == "queue" ? (send ? "sending to " : "receiving from ") + what : send ? "giving " + what : "taking " + what;
        }
    }
    for (RtosTask& t : v.tasks) {
        if (t.state != "blocked" || !t.waiting.empty()) continue;
        if (t.event_list) {
            t.waiting = "an event list at 0x" + [](u64 x) {
                char b[24];
                std::snprintf(b, sizeof b, "%llx", static_cast<unsigned long long>(x));
                return std::string(b);
            }(t.event_list);
        } else if (notification_awaited(w, t.tcb)) {
            t.waiting = "a notification";
        } else {
            t.waiting = "a delay";
        }
    }
    std::ranges::stable_sort(v.tasks, [](const RtosTask& a, const RtosTask& b) { return a.prio > b.prio; });
    freertos_heap(w, v.heap, !how.live);
}

void rtos_walk(const RtosLayout& l, RtosMemory& m, RtosView* view, const RtosHow& how) {
    if (!l.symbol("pxReadyTasksLists")) {
        if (l.symbol("_kernel") && l.types.contains("zthread")) return zephyr_walk(l, m, view, how);
        if (l.symbol("_tx_thread_created_ptr")) return threadx_walk(l, m, view);
    }
    freertos_walk(l, m, view, how);
    if (!view->why.empty() && !l.symbol("pxReadyTasksLists"))
        view->why = l.symbol("_kernel") ? "Zephyr's thread structure is not in the debug information (built without -g?)"
                                        : "No FreeRTOS, Zephyr or ThreadX in this firmware (no pxReadyTasksLists, _kernel or _tx_thread_created_ptr)";
}

// FreeRTOS's heap: which heap_N.c the build has, by the variables each
// keeps (heap_4: ucHeap and pxEnd; heap_5: pxEnd and no ucHeap, its
// regions given at run time; heap_2: xEnd, a block of its own; heap_1:
// xNextFreeByte), and what that one keeps. The free list is
// BlockLink_t's (pxNextFreeBlock, then xBlockSize, whose top bit heap_4
// and 5 set on a block given out), each pointer XORed with xHeapCanary
// where configENABLE_HEAP_PROTECTOR is on (FreeRTOS 11).
namespace {

void freertos_heap(Walk& w, RtosHeap& h, bool list) {
    const RtosLayout& l = w.l;
    h = {};
    const RtosField* start = l.symbol("xStart");
    const bool has_end_ptr = l.symbol("pxEnd"), has_end = l.symbol("xEnd");
    const RtosField* heap = l.symbol("ucHeap");
    if (start && (has_end_ptr || has_end)) {
        h.scheme = has_end ? "heap_2" : heap ? "heap_4" : "heap_5";
    } else if (l.symbol("xNextFreeByte")) {
        h.scheme = "heap_1";
    } else {
        h.note = "No heap_1, 2, 4 or 5 in this build: heap_3 (the C library's malloc, whose use is its own to say), the SDK's own (ESP-IDF's, which \"Show the board's heap as a map\" reads), or none";
        return;
    }
    if (heap) h.total = static_cast<i64>(heap->size);
    if (h.scheme == "heap_1") {
        const i64 next = w.var("xNextFreeByte");
        if (next >= 0 && h.total >= 0) h.free = std::max<i64>(0, h.total - next);
        h.note = "heap_1 never frees: what is left is all it will ever have";
        return;
    }
    h.free = w.var("xFreeBytesRemaining");
    h.least_free = w.var("xMinimumEverFreeBytesRemaining");
    h.allocs = w.var("xNumberOfSuccessfulAllocations");
    h.frees = w.var("xNumberOfSuccessfulFrees");
    if (h.scheme == "heap_2") h.note = "heap_2 keeps no least-ever free, and does not join freed blocks";
    if (h.scheme == "heap_5") h.note = "heap_5's regions are given at run time (vPortDefineHeapRegions): its size is not known";
    // (heap_4 and heap_5 are set up by the first pvPortMalloc: until then pxEnd is NULL, and their counts are 0.)
    if (!has_end && h.allocs == 0 && w.word(l.symbol("pxEnd")->off, w.ptr) == 0) {
        h.free = h.least_free = h.allocs = h.frees = -1;
        h.listed = false;
        h.note = "nothing allocated yet: the first pvPortMalloc sets it up";
        return;
    }
    h.listed = list;
    if (!list) return;
    const RtosField* nf = l.field("block", "pxNextFreeBlock");
    const RtosField* sz = l.field("block", "xBlockSize");
    const u64 next_off = nf ? nf->off : 0, size_off = sz ? sz->off : w.ptr, size_len = sz ? std::min<u64>(sz->size, 8) : w.ptr;
    const u64 canary = l.symbol("xHeapCanary") ? static_cast<u64>(w.var("xHeapCanary")) : 0;
    // (The list ends at pxEnd, or heap_2's xEnd; its last block's next is NULL past that.)
    u64 stop = 0;
    if (has_end) stop = l.symbol("xEnd")->off;
    else if (const std::optional<u64> e = w.word(l.symbol("pxEnd")->off, w.ptr)) stop = *e;
    else return;
    const u64 used_bit = size_len ? 1ull << (8 * size_len - 1) : 0;
    std::optional<u64> p = w.word(start->off + next_off, w.ptr);
    for (int i = 0; p; ++i) {
        const u64 at = *p ^ canary;
        if (!at || at == stop) break;
        if (i >= 4096) {
            h.cut = true;
            break;
        }
        const std::optional<u64> size = w.word(at + size_off, size_len);
        if (!size) break;
        if (*size & used_bit || !*size || (h.total > 0 && *size > static_cast<u64>(h.total))) {  // (not a free block: the list is not as it should be)
            h.cut = true;
            break;
        }
        h.blocks.emplace_back(at, *size);
        p = w.word(at + next_off, w.ptr);
    }
}

}  // namespace

// Zephyr's threads: _kernel.threads, each thread's next_thread after it
// (kept with CONFIG_THREAD_MONITOR), the one running _kernel.cpus[N].current.
// A thread's state is its base.thread_state's bits (kernel_structs.h:
// _THREAD_PENDING 2, _THREAD_SLEEPING 4 (_THREAD_PRESTART before 3.7),
// _THREAD_DEAD 8, _THREAD_SUSPENDED 16), its stack stack_info's (start,
// size; it grows down, filled with 0xAA under CONFIG_INIT_STACKS), its
// stack pointer the saved one (callee_saved.psp on Arm, .sp elsewhere). The
// objects it waits on are the layout's (RtosObject): base.pended_on is the
// wait queue in one of them.
namespace {

void zephyr_objects(Walk& w, bool live) {
    const RtosLayout& l = w.l;
    RtosView& v = w.v;
    for (const RtosObject& o : l.objects) {
        const std::string_view k = o.kind;
        RtosQueue q;
        q.addr = o.addr, q.name = o.name;
        auto num = [&](std::string_view field) { return static_cast<i64>(w.at(o.addr, k, field).value_or(~0ull)); };
        if (k == "zmsgq") {
            q.kind = "queue", q.count = num("used_msgs"), q.length = num("max_msgs"), q.item = num("msg_size");
        } else if (k == "zsem") {
            q.count = num("count"), q.length = num("limit");
            if (q.length == 0xFFFFFFFF) q.length = -1;  // (K_SEM_MAX_LIMIT: none)
            q.kind = q.length == 1 ? "binary semaphore" : "counting semaphore";
        } else if (k == "zmutex") {
            q.kind = "mutex", q.holder = w.at(o.addr, k, "owner").value_or(0), q.count = q.holder ? 0 : 1;
        } else if (k == "zqueue") {
            // (A list, each item's first word the next one's address, flags in its low bits.)
            q.kind = "queue", q.count = 0;
            std::optional<u64> p = w.at(o.addr, k, "data_q.head");
            for (; p && *p && q.count < 256; ++q.count) {
                // (It runs: an item just taken off may hold anything by now, and is not followed to what is no memory.)
                if (live && std::max(*p, o.addr) - std::min(*p, o.addr) > (16u << 20)) {
                    q.count = -1;
                    break;
                }
                p = w.word(*p, l.ptr);
                if (p) *p &= ~static_cast<u64>(l.ptr - 1);
            }
        } else {
            continue;
        }
        const RtosField* f = l.field(k, "wait_q");
        for (RtosTask& t : v.tasks) {
            if (q.holder == t.tcb) q.holder_name = t.name;
            if (!f || t.event_list != o.addr + f->off) continue;
            // (A message queue has one wait queue for both ends: they wait to send when it is full.)
            const bool send = k == "zmsgq" && q.length > 0 && q.count == q.length;
            (send ? q.senders : q.receivers).push_back(t.name);
            t.waiting = (q.kind == "queue" ? send ? "sending to " : "receiving from " : "taking ") + q.name;
        }
        v.queues.push_back(std::move(q));
    }
}

}  // namespace

void zephyr_walk(const RtosLayout& l, RtosMemory& m, RtosView* view, const RtosHow& how) {
    RtosView& v = *view;
    v = {};
    v.kernel = "Zephyr";
    Walk w{l, m, v, l.ptr};
    const u64 kernel = l.symbol("_kernel")->off;
    const RtosField* threads = l.field("zkernel", "threads");
    const RtosField* next = l.field("zthread", "next_thread");
    if (!threads || !next) {
        v.kernel.clear();
        v.why = "Zephyr keeps no list of its threads in this build: CONFIG_THREAD_MONITOR=y (or CONFIG_DEBUG_THREAD_INFO=y) keeps one";
        return;
    }
    std::set<u64> current;
    if (const RtosField* s = l.symbol("curr_tick")) v.tick = static_cast<i64>(w.word(s->off, std::min<u64>(s->size, 8)).value_or(~0ull));
    if (const RtosField* cpus = l.field("zkernel", "cpus"); cpus && l.type_size.contains("zcpu") && l.field("zcpu", "current")) {
        const u64 one = l.type_size.at("zcpu");
        for (u64 c = 0; one && c < std::min<u64>(cpus->size / one, 16); ++c)
            if (const std::optional<u64> t = w.word(kernel + cpus->off + c * one + l.field("zcpu", "current")->off, l.ptr); v.current.push_back(t.value_or(0)), t && *t) current.insert(*t);
    } else if (const RtosField* cur = l.field("zkernel", "current")) {  // (before Zephyr 1.14)
        if (const std::optional<u64> t = w.word(kernel + cur->off, l.ptr); v.current.push_back(t.value_or(0)), t && *t) current.insert(*t);
    }
    std::set<u64> seen;
    std::optional<u64> p = w.word(kernel + threads->off, l.ptr);
    const RtosField* name = l.field("zthread", "name");
    const RtosField* sp = l.field("zthread", "callee_saved.psp");
    if (!sp) sp = l.field("zthread", "callee_saved.sp");
    for (int i = 0; p && *p && i < 256 && !seen.contains(*p); ++i) {
        const u64 th = *p;
        seen.insert(th);
        RtosTask t;
        t.tcb = th;
        if (name) t.name = w.text(th + name->off, name->size);
        if (t.name.empty()) t.name = hex_u64(th);
        if (const std::optional<u64> pr = w.at(th, "zthread", "base.prio")) {
            const RtosField* f = l.field("zthread", "base.prio");
            const u64 bits = 8 * std::min<u64>(f->size, 8);
            t.prio = bits < 64 && (*pr >> (bits - 1) & 1) ? static_cast<i64>(*pr) - (static_cast<i64>(1) << bits) : static_cast<i64>(*pr);
            t.signed_prio = true;
        }
        const u64 state = w.at(th, "zthread", "base.thread_state").value_or(0);
        if (state & 1) {  // (a dummy thread: a stand-in while switching, no thread of its own)
            p = w.word(th + next->off, l.ptr);
            continue;
        }
        if (current.contains(th)) t.state = "running";
        else if (state & 8) t.state = "dead";
        else if (state & 16) t.state = "suspended";
        else if (state & 2) {
            t.state = "blocked";
            const std::optional<u64> on = w.at(th, "zthread", "base.pended_on");
            t.event_list = on.value_or(0);
            t.waiting = on && *on ? "a wait queue at " + hex_u64(*on) : std::string("a wait queue");
        } else if (state & 4) {
            t.state = "blocked", t.waiting = "a delay (or not started)";
        } else {
            t.state = "ready";
        }
        if (const RtosField* f = l.field("zthread", "base.usage.total")) {  // (CONFIG_SCHED_THREAD_USAGE)
            t.run_time = static_cast<i64>(w.word(th + f->off, std::min<u64>(f->size, 8)).value_or(~0ull));
            t.run_bits = static_cast<u32>(8 * f->size);
        }
        const u64 low = w.at(th, "zthread", "stack_info.start").value_or(0), size = w.at(th, "zthread", "stack_info.size").value_or(0);
        if (low && size && size < (16u << 20)) {
            t.stack = low, t.end = low + size, t.size = static_cast<i64>(size);
            const u64 now = sp ? w.word(th + sp->off, std::min<u64>(sp->size, 8)).value_or(0) : 0;
            if (now >= low && now <= low + size && t.state != "running") t.free_now = static_cast<i64>(now - low);
            t.least_free = w.filled(low, size, '\xAA');
            if (t.least_free == 0) t.least_free = -1;  // (no 0xAA at all: built without CONFIG_INIT_STACKS, most likely)
        }
        v.tasks.push_back(std::move(t));
        p = w.word(th + next->off, l.ptr);
    }
    // (Zephyr's priorities: the lower, the more urgent; cooperative ones below 0.)
    std::ranges::stable_sort(v.tasks, [](const RtosTask& a, const RtosTask& b) { return a.prio < b.prio; });
    v.registry = !l.objects.empty();
    zephyr_objects(w, how.live);
}

// ThreadX's threads: the ring from _tx_thread_created_ptr through each
// TX_THREAD's tx_thread_created_next, _tx_thread_created_count of them;
// the one running _tx_thread_current_ptr. A suspended thread's
// tx_thread_suspend_control_block is the object it waits on, every one of
// which starts with its id, then its name. Stacks grow down from
// tx_thread_stack_end, filled with 0xEF (TX_STACK_FILL).
void threadx_walk(const RtosLayout& l, RtosMemory& m, RtosView* view) {
    RtosView& v = *view;
    v = {};
    v.kernel = "ThreadX";
    Walk w{l, m, v, l.ptr};
    if (!l.types.contains("txthread")) {
        v.kernel.clear();
        v.why = "No debug information for ThreadX's TX_THREAD (tx_thread_create.c built without -g?)";
        return;
    }
    const std::optional<u64> head = w.word(l.symbol("_tx_thread_created_ptr")->off, l.ptr);
    const i64 count = w.var("_tx_thread_created_count");
    const i64 cur = w.var("_tx_thread_current_ptr");
    v.current = {static_cast<u64>(std::max<i64>(cur, 0))};
    const RtosField* next = l.field("txthread", "tx_thread_created_next");
    if (!head || !next) return;
    static const char* kWaits[] = {nullptr, nullptr, nullptr, nullptr, "a delay", "queue", "semaphore", "event flags", "block pool", "byte pool", "an I/O driver", "a file", "TCP/IP", "mutex", "a priority change"};
    std::set<u64> seen;
    std::optional<u64> p = head;
    for (i64 i = 0; p && *p && i < std::min<i64>(count < 0 ? 256 : count, 256) && !seen.contains(*p); ++i) {
        const u64 th = *p;
        seen.insert(th);
        RtosTask t;
        t.tcb = th;
        if (const std::optional<u64> n = w.at(th, "txthread", "tx_thread_name"); n && *n) t.name = w.text(*n, 32);
        if (t.name.empty()) t.name = hex_u64(th);
        t.prio = static_cast<i64>(w.at(th, "txthread", "tx_thread_priority").value_or(~0ull));
        t.signed_prio = t.prio >= 0;
        const u64 state = w.at(th, "txthread", "tx_thread_state").value_or(0);
        if (cur >= 0 && static_cast<u64>(cur) == th) t.state = "running";
        else if (state == 0) t.state = "ready";
        else if (state == 1) t.state = "completed";
        else if (state == 2) t.state = "terminated";
        else if (state == 3) t.state = "suspended";
        else if (state < 15) {
            t.state = "blocked";
            const std::string_view what = kWaits[state];
            const u64 on = w.at(th, "txthread", "tx_thread_suspend_control_block").value_or(0);
            t.event_list = on;
            if (what.starts_with("a ")) {
                t.waiting = what;
            } else {
                // (The object's name, after its id: a ULONG, padded to a pointer.)
                const std::optional<u64> n = on ? w.word(on + l.ptr, l.ptr) : std::nullopt;
                const std::string named = n && *n ? w.text(*n, 32) : std::string();
                t.waiting = std::string(what) + (named.empty() ? on ? " at " + hex_u64(on) : std::string() : " " + named);
            }
        } else {
            t.state = "state " + std::to_string(state);
        }
        const u64 low = w.at(th, "txthread", "tx_thread_stack_start").value_or(0), high = w.at(th, "txthread", "tx_thread_stack_end").value_or(0);
        if (low && high > low && high - low < (16u << 20)) {
            t.stack = low, t.end = high;
            t.size = static_cast<i64>(w.at(th, "txthread", "tx_thread_stack_size").value_or(high - low + 1));
            const u64 now = w.at(th, "txthread", "tx_thread_stack_ptr").value_or(0);
            if (now >= low && now <= high && t.state != "running") t.free_now = static_cast<i64>(now - low);
            t.least_free = w.filled(low, high - low, '\xEF');
        }
        v.tasks.push_back(std::move(t));
        p = w.word(th + next->off, l.ptr);
        if (p && *p == *head) break;
    }
    std::ranges::stable_sort(v.tasks, [](const RtosTask& a, const RtosTask& b) { return a.prio < b.prio; });
}

// ---------------------------------------------------------------- while it runs

void RtosShares::saw(const std::vector<u64>& current, u64 ns) {
    if (!current.empty()) seen_.emplace_back(ns, current);
    while (!seen_.empty() && seen_.front().first + kSampled < ns) seen_.pop_front();
}

void RtosShares::take(RtosView* view, u64 ns) {
    RtosView& v = *view;
    auto is_idle = [](const RtosTask& t) { return t.name.starts_with("IDLE") || t.name.starts_with("idle"); };
    saw(v.current, ns);
    Counts now{ns, v.tick, {}};
    bool counted = false;
    for (const RtosTask& t : v.tasks)
        if (t.run_time >= 0) now.run[t.tcb] = static_cast<u64>(t.run_time), counted = counted || t.run_time > 0;
    if (counted) {
        if (!counted_.empty() && v.tick < counted_.back().tick) counted_.clear();  // (the board was reset: they begin again)
        counted_.push_back(std::move(now));
        while (counted_.size() > 2 && counted_[1].ns + kCounted <= ns) counted_.pop_front();
        const Counts& was = counted_.front();
        if (was.ns + 200'000'000 > ns || (v.tick >= 0 && was.tick == v.tick)) return;
        double total = 0;
        for (RtosTask& t : v.tasks) {
            const auto before = was.run.find(t.tcb);
            if (t.run_time < 0) continue;
            u64 gained = static_cast<u64>(t.run_time) - (before == was.run.end() ? 0 : before->second);
            if (t.run_bits < 64) gained &= (1ull << t.run_bits) - 1;
            t.share = static_cast<double>(gained);
            total += t.share;
        }
        double idle = 0;
        bool has_idle = false;
        const auto running = static_cast<double>(std::ranges::count(v.tasks, std::string_view("running"), &RtosTask::state));
        for (RtosTask& t : v.tasks) {
            // (Counted as a task is switched out: none was, so whichever runs has run all along.)
            if (t.share >= 0) t.share = total > 0 ? 100 * t.share / total : t.state == "running" ? 100 / running : 0;
            if (is_idle(t)) has_idle = true, idle += std::max(t.share, 0.0);
        }
        if (has_idle) v.busy = 100 - idle;
        v.share_from = "counted by the kernel";
        return;
    }
    if (seen_.size() < 10) return;
    std::map<u64, u64> times;
    u64 all = 0;
    for (const auto& [at, tasks] : seen_)
        for (const u64 tcb : tasks) ++times[tcb], ++all;
    double idle = 100 * static_cast<double>(times[0]) / static_cast<double>(all);
    bool has_idle = times[0] > 0;
    for (RtosTask& t : v.tasks) {
        t.share = 100 * static_cast<double>(times[t.tcb]) / static_cast<double>(all);
        if (is_idle(t)) has_idle = true, idle += t.share;
    }
    if (has_idle) v.busy = 100 - idle;
    v.share_from = "sampled " + std::to_string(seen_.size()) + " times";
}

bool rtos_memory_pass(RtosMemory& memory, const RtosRead& read, int rounds, const std::function<void()>& walk, std::string* why) {
    bool any = false;
    int failed = 0;
    std::string first_why;
    for (int round = 0; round < rounds; ++round) {
        const std::vector<std::pair<u64, u64>> want = memory.wanted();
        memory.clear_wanted();
        for (const auto& [addr, len] : want) {
            std::string bytes, w;
            if (read(addr, static_cast<u32>(len), &bytes, &w)) {
                memory.take(addr, bytes, len), any = true;
                continue;
            }
            if (first_why.empty()) first_why = w;
            if (!any && ++failed == 3) return *why = first_why, false;  // (nothing can be read, each try as long as the link waits)
            for (u64 b = addr; b < addr + len; b += RtosMemory::kBlock) {  // (a block of it may be past the memory's end)
                if (len > RtosMemory::kBlock && any && read(b, RtosMemory::kBlock, &bytes, &w)) memory.take(b, bytes, RtosMemory::kBlock);
                else memory.take(b, {}, RtosMemory::kBlock);
            }
        }
        walk();
        if (memory.wanted().empty()) break;
    }
    if (!any) *why = first_why;
    return any;
}

bool RtosLive::pass(const Read& read, u64 ns, RtosView* view, std::string* why) {
    memory_.again(passes_++ % 8 == 0);  // (the stacks' fill looked through again every so often: it only ever shrinks)
    if (!rtos_memory_pass(memory_, read, 64, [&] { rtos_walk(layout_, memory_, view, {known_, true}); }, why)) return false;
    known_.clear();
    for (const RtosTask& t : view->tasks) known_.push_back(t.tcb);
    shares_.take(view, ns);
    return true;
}

void RtosLive::look(const Read& read, u64 ns) {
    std::vector<u64> where;
    if (const RtosField* c = layout_.symbol("pxCurrentTCBs") ? layout_.symbol("pxCurrentTCBs") : layout_.symbol("pxCurrentTCB")) {
        for (u64 i = 0; i < std::max<u64>(1, std::min<u64>(c->size / layout_.ptr, 16)); ++i) where.push_back(c->off + i * layout_.ptr);
    } else if (const RtosField* tx = layout_.symbol("_tx_thread_current_ptr")) {
        where.push_back(tx->off);
    } else if (const RtosField* k = layout_.symbol("_kernel")) {
        const RtosField *cpus = layout_.field("zkernel", "cpus"), *cur = layout_.field("zcpu", "current");
        const auto one = layout_.type_size.find("zcpu");
        if (cpus && cur && one != layout_.type_size.end() && one->second)
            for (u64 i = 0; i < std::min<u64>(cpus->size / one->second, 16); ++i) where.push_back(k->off + cpus->off + i * one->second + cur->off);
    }
    std::vector<u64> tasks;
    for (const u64 a : where) {
        std::string b, why;
        if (!read(a, layout_.ptr, &b, &why) || b.size() != layout_.ptr) return;
        u64 x = 0;
        for (size_t i = b.size(); i-- > 0;) x = x << 8 | static_cast<u8>(b[i]);
        tasks.push_back(x);
    }
    shares_.saw(tasks, ns);
}

bool cortex_m_saved(std::string_view b, u64 top, std::vector<std::pair<std::string, u64>>* regs) {
    auto word = [&](size_t i) {
        u32 v = 0;
        for (size_t k = 4; k-- > 0;) v = v << 8 | static_cast<u8>(b[i * 4 + k]);
        return static_cast<u64>(v);
    };
    const size_t words = b.size() / 4;
    // (EXC_RETURN, as PendSV saved it on the ports that save it: 0xFFFFFFxx
    // to thread mode on the process stack. ARM_CM4F/CM7: after r4-r11
    // (word 8); ARMv8-M: PSPLIM then it (word 1), after the secure context
    // with TrustZone (word 2).)
    auto exc = [&](size_t i) { return i < words && (word(i) & 0xFFFFFF00u) == 0xFFFFFF00u && (word(i) & 0xC) == 0xC; };
    size_t r4 = 0, hw = 0;
    u64 ret = 0;
    if (exc(8)) {
        ret = word(8), r4 = 0, hw = 9;
    } else if (exc(1)) {
        ret = word(1), r4 = 2, hw = 10;
    } else if (exc(2)) {
        ret = word(2), r4 = 3, hw = 11;
    } else {
        r4 = 0, hw = 8;  // (ARM_CM3, CM0: r4-r11, then the core's frame)
    }
    const bool fpu = ret && !(ret & 0x10);  // (the FPU's s16-s31 saved too, and the core's frame the long one)
    if (fpu) hw += 16;
    if (hw + 8 > words) return false;
    const u64 pc = word(hw + 6), xpsr = word(hw + 7);
    if (!(xpsr & (1u << 24)) || pc & 1) return false;  // (Thumb's bit, set in every Cortex-M's xPSR; a pc is even)
    regs->clear();
    for (size_t i = 0; i < 8; ++i) regs->emplace_back("r" + std::to_string(4 + i), word(r4 + i));
    static constexpr const char* kFrame[] = {"r0", "r1", "r2", "r3", "r12", "lr", "pc"};
    for (size_t i = 0; i < 7; ++i) regs->emplace_back(kFrame[i], word(hw + i));
    // (The stack before the switch: past the frame, and the word the core
    // skipped to align it, xPSR's bit 9.)
    const u64 sp = top + (hw + 8) * 4 + (fpu ? 72 : 0) + ((xpsr >> 9) & 1 ? 4 : 0);
    regs->emplace_back("sp", sp);
    return true;
}

namespace {

// FreeRTOS's own RISC-V port (portContext.h): mepc, x1, x5 to x31, the
// critical nesting, mstatus, a word of the core's each (31 of them; before
// 10.5 no nesting: 30; RV32E, whose registers end at x15: 15). A chip's own
// registers (portasmADDITIONAL_CONTEXT_SIZE: six on a Pulp) lie under the
// block, and mepc is then still the first word. ESP-IDF's (rvruntime-frames.h):
// mepc, ra, sp, gp, tp, then t0 to t6 as its RvExcFrame has them, 32 words
// taken off the stack.
bool riscv_saved(const RtosLayout& l, std::string_view b, u64 top, std::vector<std::pair<std::string, u64>>* regs) {
    const size_t size = l.ptr;
    auto at = [&](size_t off) {
        u64 v = 0;
        for (size_t k = size; k-- > 0;) v = v << 8 | static_cast<u8>(b[off + k]);
        return v;
    };
    auto word = [&](size_t i) { return at(i * size); };
    const size_t words = b.size() / size;
    static constexpr const char* kRegs[] = {"ra", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7",
                                            "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};
    if (words < 15 || !word(0) || word(0) & 1) return false;
    const u64 pc = word(0);
    if (l.types.contains("rvframe")) {
        regs->clear();
        for (const char* r : kRegs) {
            const RtosField* f = l.field("rvframe", r);
            if (!f || f->off + size > b.size()) return false;
            regs->emplace_back(r, at(f->off));
        }
        regs->emplace_back("pc", pc);
        regs->emplace_back("sp", top + 32 * size);
        return true;
    }
    auto machine = [&](size_t i) { return (word(i) & 0x1800) == 0x1800; };  // (mstatus: it was in machine mode, as every task is)
    auto take = [&](size_t from, size_t count, size_t block) {
        regs->clear();
        for (size_t i = 0; i < count; ++i) regs->emplace_back(kRegs[i], word(from + 1 + i));
        regs->emplace_back("pc", pc);
        regs->emplace_back("sp", top + (from + block) * size);
        return true;
    };
    for (const size_t own : {0u, 6u}) {
        if (own + 31 <= words && word(own + 29) < 0x100 && machine(own + 30)) return take(own, 28, 31);
        if (own + 30 <= words && machine(own + 29)) return take(own, 28, 30);
    }
    return size == 4 && word(13) < 0x100 && machine(14) && take(0, 12, 15);
}

// ESP-IDF's Xtensa port (xtensa_context.h): switched out by an interrupt,
// its exit's address (never 0), pc, ps, a0, a1; by its own yield, 0 and the
// return address into its caller (its two top bits the window's), where the
// frame is the yield's own. The rest of the registers went to the stack by
// windows: each frame's caller has its a0 and a1 in the 16 bytes under it.
bool xtensa_saved(const RtosLayout& l, std::string_view b, u64 top, std::vector<std::pair<std::string, u64>>* regs) {
    auto at = [&](const char* name, u64 off) {
        if (const RtosField* f = l.field("xtframe", name)) off = f->off;
        u64 v = 0;
        for (size_t k = 4; k-- > 0;) v = v << 8 | (off + k < b.size() ? static_cast<u8>(b[off + k]) : 0u);
        return v;
    };
    if (b.size() < 32 || !at("pc", 4)) return false;
    if (at("exit", 0)) *regs = {{"pc", at("pc", 4)}, {"a0", at("a0", 12)}, {"a1", at("a1", 16)}};
    else *regs = {{"pc", 0}, {"a0", at("pc", 4)}, {"a1", top}};
    return true;
}

enum class Port : u8 { kNone, kCortexM, kRiscv, kXtensa };
Port port_of(const RtosLayout& l) {
    return l.arch.starts_with("arm") ? Port::kCortexM : l.arch.starts_with("riscv") ? Port::kRiscv : l.arch.starts_with("xtensa") ? Port::kXtensa : Port::kNone;
}

}  // namespace

u32 rtos_saved_bytes(const RtosLayout& l) { return port_of(l) == Port::kRiscv ? 37 * l.ptr : 160; }

bool rtos_saved(const RtosLayout& l, std::string_view bytes, u64 top, std::vector<std::pair<std::string, u64>>* regs) {
    switch (port_of(l)) {
    case Port::kCortexM: return cortex_m_saved(bytes, top, regs);
    case Port::kRiscv: return riscv_saved(l, bytes, top, regs);
    case Port::kXtensa: return xtensa_saved(l, bytes, top, regs);
    case Port::kNone: break;
    }
    return false;
}

std::string rtos_where_why(const RtosLayout& l, std::string_view kernel) {
    if (kernel != "FreeRTOS") return "The threads' places in the code are not shown: those are read for FreeRTOS's tasks alone";
    if (port_of(l) != Port::kNone) return {};
    return "The tasks' places in the code are not shown: what FreeRTOS saves of a task is known for Cortex-M, RISC-V and ESP-IDF's Xtensa, " +
           (l.arch.empty() ? std::string("and gdb did not say which processor this is") : "not for " + l.arch);
}

std::string rtos_where_command(const RtosLayout& l, const std::vector<std::pair<u64, std::vector<std::pair<std::string, u64>>>>& tasks) {
    std::string list;
    for (const auto& [tcb, regs] : tasks) {
        list += "(" + std::to_string(tcb) + ",[";
        for (const auto& [n, v] : regs) list += "('" + n + "'," + std::to_string(v) + "),";
        list += "]),";
    }
    // (A frame's line: tabs between its parts, as a C++ function's name and a file's path have spaces.)
    const std::string line =
        "import gdb\n"
        "def P(tcb, d, f, s):\n"
        "  print('W %d %d\\t%s\\t%s:%d' % (tcb, d, f.name, s.symtab.filename if s.symtab else '?\?', s.line))\n";
    // (An Xtensa's windowed registers are not set one by one: its frames are
    // followed through the stack, their addresses alone named by gdb.)
    if (port_of(l) == Port::kXtensa)
        return gdb_python_command(line +
                                  "def R(a): return int.from_bytes(bytes(gdb.selected_inferior().read_memory(a, 4)), 'little')\n"
                                  "def N(pc):\n"
                                  "  b = gdb.block_for_pc(pc)\n"
                                  "  while b is not None and b.function is None: b = b.superblock\n"
                                  "  return b.function if b is not None else None\n"
                                  "for tcb, rs in [" + list + "]:\n"
                                  "  pc, a0, sp = [v for n, v in rs]\n"
                                  "  d = 0\n"
                                  "  try:\n"
                                  "    while d < 8:\n"
                                  "      if pc:\n"
                                  "        f = N(pc)\n"
                                  "        if f is None: break\n"
                                  "        P(tcb, d, f, gdb.find_pc_line(pc))\n"
                                  "        d += 1\n"
                                  "      if not a0: break\n"
                                  "      pc = (a0 & 0x3fffffff | 0x40000000) - 3\n"
                                  "      try:\n"
                                  "        a0, sp = R(sp - 16), R(sp - 12)\n"
                                  "      except Exception:\n"
                                  "        a0 = 0\n"
                                  "  except Exception:\n"
                                  "    pass\n");
    return gdb_python_command(line +
                              "for tcb, rs in [" + list + "]:\n"
                              "  old = [(n, int(gdb.parse_and_eval('$' + n))) for n, v in rs]\n"
                              "  try:\n"
                              "    for n, v in rs: gdb.execute('set $%s = %d' % (n, v), to_string=True)\n"
                              "    f = gdb.newest_frame()\n"
                              "    d = 0\n"
                              "    while f is not None and d < 8 and f.function() is not None:\n"
                              // (Where a task's function would return to, were it to: nothing called it.
                              // gdb names the function before it, a return address being looked up a byte back.)
                              "      if d and gdb.execute('info symbol %d' % (f.pc() & ~1), to_string=True).startswith('prvTaskExitError in '): break\n"
                              "      P(tcb, d, f.function(), f.find_sal())\n"
                              "      f = f.older()\n"
                              "      d += 1\n"
                              "  except Exception:\n"
                              "    pass\n"
                              "  finally:\n"
                              "    for n, v in old: gdb.execute('set $%s = %d' % (n, v), to_string=True)\n"
                              "    gdb.execute('maintenance flush register-cache', to_string=True)\n");
}

std::map<u64, std::string> rtos_where_read(std::string_view out) {
    std::map<u64, std::string> at;
    for (size_t i = 0; i < out.size();) {
        const size_t nl = std::min(out.find('\n', i), out.size());
        const std::string_view l = str_trim(out.substr(i, nl - i), "\r");
        i = nl + 1;
        const size_t name = l.find('\t'), place = name == std::string_view::npos ? name : l.find('\t', name + 1);
        if (place == std::string_view::npos) continue;
        const std::vector<std::string_view> w = str_words(l.substr(0, name));
        u64 tcb = 0, depth = 0;
        if (w.size() != 3 || w[0] != "W" || !number(w[1], &tcb) || !number(w[2], &depth)) continue;
        const std::string_view file = l.substr(place + 1);
        const size_t colon = file.rfind(':');
        std::string_view base = file.substr(0, colon);
        if (const size_t slash = base.rfind('/'); slash != std::string_view::npos) base = base.substr(slash + 1);
        std::string frame(l.substr(name + 1, place - name - 1));
        if (base != "??" && colon != std::string_view::npos && file.substr(colon + 1) != "0") frame += " (" + std::string(base) + ":" + std::string(file.substr(colon + 1)) + ")";
        std::string& line = at[tcb];
        if (depth < 4) line += (line.empty() ? "" : " \xE2\x86\x90 ") + frame;  // (its first frames: where, and what called it)
    }
    return at;
}

std::string rtos_task_words(const RtosTask& t) {
    std::string s = t.state;
    if (t.core >= 0) s += " (core " + std::to_string(t.core) + ")";
    if (t.prio >= 0 || t.signed_prio) {
        s += ", priority " + std::to_string(t.prio);
        if (t.base_prio >= 0 && t.base_prio != t.prio) s += " (inherited; its own " + std::to_string(t.base_prio) + ")";
    }
    if (!t.waiting.empty()) s += ", waiting for " + t.waiting;
    if (t.free_now >= 0) {
        s += " \xC2\xB7 stack " + std::to_string(t.free_now) + " B free";
        if (t.least_free >= 0) s += ", least " + std::to_string(t.least_free) + " B";
        if (t.size > 0) s += " of " + std::to_string(t.size) + " B";
    } else if (t.least_free >= 0) {  // (running: its stack pointer is the core's, not the saved one)
        s += " \xC2\xB7 stack least " + std::to_string(t.least_free) + " B free";
        if (t.size > 0) s += " of " + std::to_string(t.size) + " B";
    }
    if (!t.at.empty()) s += " \xC2\xB7 in " + t.at;
    return s;
}

std::string rtos_queue_words(const RtosQueue& q) {
    std::string s = q.kind;
    if (q.kind.ends_with("mutex")) {
        s += q.holder ? ", held by " + (q.holder_name.empty() ? std::string("a task") : q.holder_name) : q.count > 0 ? ", free" : std::string();
    } else if (q.kind.ends_with("semaphore")) {
        if (q.count >= 0) s += ", " + std::to_string(q.count) + (q.length >= 0 ? " of " + std::to_string(q.length) : std::string());
    } else if (q.count >= 0) {
        s += ", " + std::to_string(q.count) + (q.length >= 0 ? " of " + std::to_string(q.length) : std::string()) + " waiting";
        if (q.item >= 0) s += " (" + std::to_string(q.item) + " B each)";
    }
    auto names = [](const std::vector<std::string>& n) {
        std::string out;
        for (size_t i = 0; i < n.size(); ++i) out += (i ? ", " : "") + n[i];
        return out;
    };
    if (!q.receivers.empty()) s += " \xC2\xB7 " + std::string(q.kind == "queue" ? "receiving: " : "taking: ") + names(q.receivers);
    if (!q.senders.empty()) s += " \xC2\xB7 " + std::string(q.kind == "queue" ? "sending: " : "giving: ") + names(q.senders);
    return s;
}

std::vector<std::string> rtos_heap_lines(const RtosHeap& h) {
    std::vector<std::string> out;
    if (h.scheme.empty()) {
        if (!h.note.empty()) out.push_back(h.note);
        return out;
    }
    std::string s = h.scheme + ":";
    if (h.free >= 0) s += " " + std::to_string(h.free) + " B free";
    if (h.total >= 0) s += (h.free >= 0 ? " of " : " ") + std::to_string(h.total) + " B";
    if (h.least_free >= 0) s += ", least ever " + std::to_string(h.least_free) + " B";
    if (h.allocs >= 0) s += " \xC2\xB7 " + std::to_string(h.allocs) + (h.allocs == 1 ? " allocation, " : " allocations, ") + std::to_string(std::max<i64>(h.frees, 0)) + (h.frees == 1 ? " free" : " frees");
    out.push_back(s);
    if (h.scheme != "heap_1" && h.listed) {
        u64 largest = 0, sum = 0;
        for (const auto& [a, n] : h.blocks) largest = std::max(largest, n), sum += n;
        s = std::to_string(h.blocks.size()) + (h.blocks.size() == 1 ? " free block" : " free blocks");
        if (!h.blocks.empty()) s += ", largest " + std::to_string(largest) + " B, " + std::to_string(sum) + " B in all";
        if (h.cut) s += " (the list goes on past what was walked)";
        out.push_back(s);
        for (size_t i = 0; i < h.blocks.size() && i < 64; ++i) out.push_back("  " + hex_u64(h.blocks[i].first) + "  " + std::to_string(h.blocks[i].second) + " B");
        if (h.blocks.size() > 64) out.push_back("  \xE2\x80\xA6 " + std::to_string(h.blocks.size() - 64) + " more");
    }
    if (!h.note.empty()) out.push_back(h.note);
    return out;
}

}  // namespace blit
