#include "rtos.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <optional>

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
    " ('queue', ('Queue_t', 'xQUEUE', 'struct QueueDefinition')), ('reg', ('QueueRegistryItem_t', 'xQueueRegistryItem', 'struct QUEUE_REGISTRY_ITEM'))):\n"
    "  t = T(ns)\n"
    "  if t is None or t.code != gdb.TYPE_CODE_STRUCT: continue\n"
    "  print('Z %s %d' % (k, t.sizeof))\n"
    "  F(k, t, '', 0, 0)\n"
    "for n in ('pxCurrentTCB', 'pxCurrentTCBs', 'pxReadyTasksLists', 'xDelayedTaskList1', 'xDelayedTaskList2', 'xSuspendedTaskList',"
    " 'xTasksWaitingTermination', 'xPendingReadyList', 'xQueueRegistry', 'xTickCount', 'xSchedulerRunning'):\n"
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
    "print('P %d' % gdb.lookup_type('void').pointer().sizeof)\n";

bool number(std::string_view s, u64* v) {
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), *v);
    return ec == std::errc() && p == s.data() + s.size();
}

std::vector<std::string_view> words(std::string_view l) {
    std::vector<std::string_view> w;
    for (size_t at = 0; at < l.size();) {
        while (at < l.size() && (l[at] == ' ' || l[at] == '\t' || l[at] == '\r')) ++at;
        const size_t e = std::min(l.find_first_of(" \t\r", at), l.size());
        if (e > at) w.push_back(l.substr(at, e - at));
        at = e;
    }
    return w;
}

}  // namespace

std::string rtos_layout_command() {
    std::string s = "python exec(\"";
    for (const char c : kScript) {
        if (c == '\n') s += "\\n";
        else if (c == '"' || c == '\\') s += '\\', s += c;
        else s += c;
    }
    return s + "\")";
}

bool RtosLayout::read(std::string_view text) {
    bool any = false;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::vector<std::string_view> w = words(text.substr(at, nl - at));
        at = nl + 1;
        u64 a = 0, b = 0;
        if (w.size() == 5 && w[0] == "T" && number(w[3], &a) && number(w[4], &b)) {
            types[std::string(w[1])][std::string(w[2])] = {a, b};
            any = true;
        } else if (w.size() == 3 && w[0] == "Z" && number(w[2], &a)) {
            type_size[std::string(w[1])] = a;
            types[std::string(w[1])];
            any = true;
        } else if (w.size() == 4 && w[0] == "S" && number(w[2], &a) && number(w[3], &b)) {
            symbols[std::string(w[1])] = {a, b};
            any = true;
        } else if (w.size() == 2 && w[0] == "P" && number(w[1], &a) && (a == 2 || a == 4 || a == 8)) {
            ptr = static_cast<u32>(a);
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

bool RtosMemory::read(u64 addr, u64 len, std::string* out) {
    out->clear();
    if (!len) return true;
    bool ok = true;
    for (u64 b = addr / kBlock * kBlock; b < addr + len; b += kBlock) {
        const auto i = blocks_.find(b);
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

}  // namespace

void freertos_walk(const RtosLayout& l, RtosMemory& m, RtosView* view) {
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
    auto add = [&](u64 list, const char* state, bool events) {
        const i64 n = events ? w.rel("tcb", "xEventListItem", "pxNext") : next;
        const i64 o = events ? w.rel("tcb", "xEventListItem", "pvOwner") : owner;
        for (const u64 tcb : w.owners(list, n, o)) {
            if (seen.contains(tcb)) continue;
            seen[tcb] = v.tasks.size();
            RtosTask t;
            t.tcb = tcb;
            t.state = state;
            v.tasks.push_back(std::move(t));
        }
    };
    // (Pending ready first: such a task's state item is still in a delayed list.)
    if (const RtosField* s = l.symbol("xPendingReadyList")) add(s->off, "ready", true);
    for (u64 i = 0; i < ready->size / list_size && i < 256; ++i) add(ready->off + i * list_size, "ready", false);
    for (const char* s : {"xDelayedTaskList1", "xDelayedTaskList2"})
        if (const RtosField* f = l.symbol(s)) add(f->off, "blocked", false);
    if (const RtosField* s = l.symbol("xSuspendedTaskList")) add(s->off, "suspended", false);
    if (const RtosField* s = l.symbol("xTasksWaitingTermination")) add(s->off, "deleted", false);
    // (The running one: pxCurrentTCB, or one for each core: an array of them, or SMP's pxCurrentTCBs.)
    const RtosField* cur = l.symbol("pxCurrentTCBs");
    if (!cur) cur = l.symbol("pxCurrentTCB");
    if (cur) {
        const u64 cores = std::max<u64>(1, std::min<u64>(cur->size / l.ptr, 16));
        for (u64 c = 0; c < cores; ++c)
            if (const std::optional<u64> tcb = w.word(cur->off + c * l.ptr, l.ptr); tcb && seen.contains(*tcb)) {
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
        t.run_time = static_cast<i64>(w.at(t.tcb, "tcb", "ulRunTimeCounter").value_or(~0ull));
        if (container) t.event_list = w.word(t.tcb + container->off, l.ptr).value_or(0);
        // (Suspended, but on an event list: blocked with no time out, as eTaskGetState says.)
        if (t.state == "suspended" && t.event_list) t.state = "blocked";
        // (Its stack, which grows down from pxEndOfStack to pxStack: free now, and least free, the 0xA5 fill left untouched.)
        if (t.stack && t.top >= t.stack && t.top - t.stack < (16u << 20)) {
            t.free_now = static_cast<i64>(t.top - t.stack);
            if (t.end > t.stack) t.size = static_cast<i64>(t.end - t.stack + l.ptr);
            u64 fill = 0;
            bool known = true;
            const u64 most = std::min<u64>(t.top - t.stack, 64u << 10);
            while (fill < most) {
                const u64 n = std::min<u64>(256 - (t.stack + fill) % 256, most - fill);
                std::string b;
                if (!m.read(t.stack + fill, n, &b)) {
                    known = false, v.complete = false;
                    break;
                }
                const size_t z = b.find_first_not_of('\xA5');
                if (z != std::string::npos) {
                    fill += z;
                    break;
                }
                fill += n;
            }
            if (known) t.least_free = static_cast<i64>(fill);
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
    const RtosField* notify = l.field("tcb", "ucNotifyState");
    for (RtosTask& t : v.tasks) {
        if (t.state != "blocked" || !t.waiting.empty()) continue;
        if (t.event_list) {
            t.waiting = "an event list at 0x" + [](u64 x) {
                char b[24];
                std::snprintf(b, sizeof b, "%llx", static_cast<unsigned long long>(x));
                return std::string(b);
            }(t.event_list);
        } else if (notify && w.word(t.tcb + notify->off, 1).value_or(0) == 1) {
            t.waiting = "a notification";
        } else {
            t.waiting = "a delay";
        }
    }
    std::ranges::stable_sort(v.tasks, [](const RtosTask& a, const RtosTask& b) { return a.prio > b.prio; });
}

std::string rtos_task_words(const RtosTask& t) {
    std::string s = t.state;
    if (t.core >= 0) s += " (core " + std::to_string(t.core) + ")";
    if (t.prio >= 0) {
        s += ", priority " + std::to_string(t.prio);
        if (t.base_prio >= 0 && t.base_prio != t.prio) s += " (inherited; its own " + std::to_string(t.base_prio) + ")";
    }
    if (!t.waiting.empty()) s += ", waiting for " + t.waiting;
    if (t.free_now >= 0) {
        s += " \xC2\xB7 stack " + std::to_string(t.free_now) + " B free";
        if (t.least_free >= 0) s += ", least " + std::to_string(t.least_free) + " B";
        if (t.size > 0) s += " of " + std::to_string(t.size) + " B";
    }
    return s;
}

std::string rtos_queue_words(const RtosQueue& q) {
    std::string s = q.kind;
    if (q.kind.ends_with("mutex")) {
        s += q.holder ? ", held by " + (q.holder_name.empty() ? std::string("a task") : q.holder_name) : q.count > 0 ? ", free" : std::string();
    } else if (q.kind.ends_with("semaphore")) {
        if (q.count >= 0) s += ", " + std::to_string(q.count) + " of " + std::to_string(q.length);
    } else if (q.count >= 0) {
        s += ", " + std::to_string(q.count) + " of " + std::to_string(q.length) + " waiting";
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

}  // namespace blit
