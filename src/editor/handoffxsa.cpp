// AMD's hardware handoff (handoff.hpp): an .xsa (.hdf before 2019.2), a zip
// that Vivado's write_hw_platform makes. In it, the design as XML (a .hwh:
// each block with its parameters, its registers and its connections, and for
// each bus master the addresses it reaches), the bitstream, and for a Zynq
// the commands that set its processor system up (ps7_init.tcl). A processor
// in the logic (a MicroBlaze) is a block as any other. A processor system is
// one block whose own peripherals the file does not list, only the settings
// they were turned on with: what it has and where is a table here, a row of
// kSystems for each kind of it.
#include <algorithm>
#include <cstdlib>
#include <set>

#include "archive.hpp"
#include "handoff.hpp"
#include "xmltree.hpp"

namespace blit {

namespace {

u64 number(std::string_view s) { return std::strtoull(std::string(s).c_str(), nullptr, 0); }
// "666.666687", a clock in MHz.
u64 mhz(std::string_view s) { return static_cast<u64>(std::strtod(std::string(s).c_str(), nullptr) * 1e6 + 0.5); }

// ---------------------------------------------------------------- processor systems

struct SystemUnit {
    std::string_view name, type;
    u64 base, size;
    int irq;
    std::string_view on;     // the setting that turns it on ("" it always is there)
    std::string_view clock;  // the setting with its clock, in MHz
};
struct SystemMemory {
    std::string_view name;
    u64 base, size;
};
// The interrupts the logic sends it: the port's name, and the number at the
// controller of the first of its first eight and of its next eight (0: it
// has no more).
struct SystemIrqs {
    std::string_view port;
    int first, second;
};
struct System {
    std::string_view modtype;           // the block's kind
    std::string_view core, core_name;   // its processor's
    std::string_view clocks[2];         // the settings with the processor's clock (the first there is)
    std::vector<SystemMemory> memories;
    std::vector<SystemUnit> units;
    std::vector<SystemIrqs> irqs;
    // Its DDR, from its settings.
    void (*ddr)(const std::map<std::string, std::string>& p, std::vector<HandoffMemory>* out);
};

std::string setting(const std::map<std::string, std::string>& p, std::string_view name) {
    const auto it = p.find(std::string(name));
    return it == p.end() ? std::string() : it->second;
}

void zynq_ddr(const std::map<std::string, std::string>& p, std::vector<HandoffMemory>* out) {
    if (setting(p, "PCW_EN_DDR") == "0") return;
    const u64 base = number(setting(p, "PCW_DDR_RAM_BASEADDR")), high = number(setting(p, "PCW_DDR_RAM_HIGHADDR"));
    if (high > base) out->push_back({"ps7_ddr_0", base ? base : 0x00100000, high + 1 - (base ? base : 0x00100000), true, true});  // (its first MB is the on-chip memory's)
}

// (The first 2 GB at 0, what is over them from HIGHADDR_OFFSET on.)
void zynqmp_ddr(const std::map<std::string, std::string>& p, std::vector<HandoffMemory>* out) {
    if (setting(p, "PSU__DDRC__ENABLE") == "0") return;
    const u64 total = number(setting(p, "PSU_DDR_RAM_HIGHADDR")) + 1, low = std::max<u64>(number(setting(p, "PSU_DDR_RAM_LOWADDR_OFFSET")), 0x80000000);
    const u64 above = number(setting(p, "PSU_DDR_RAM_HIGHADDR_OFFSET"));
    if (total <= 1) return;
    // (The last MB of the low part is left to the system's own firmware, as AMD's linker scripts leave it.)
    out->push_back({"psu_ddr_0", 0, total >= low ? low - 0x100000 : total, true, true});
    if (total > low && above) out->push_back({"psu_ddr_1", above, total - low, true, true});
}

// The Zynq-7000's (UG585: the address map, table 4-6 and chapter 7's
// interrupts) and the Zynq UltraScale+'s (UG1085, tables 10-1 and 13-1), by
// the settings' names in processing_system7's and zynq_ultra_ps_e's.
const std::vector<System>& systems() {
    static const std::vector<System> rows = {
        {"processing_system7", "ps7_cortexa9", "ps7_cortexa9_0", {"PCW_ACT_APU_PERIPHERAL_FREQMHZ", "PCW_APU_PERIPHERAL_FREQMHZ"},
         {{"ps7_ram_0", 0x00000000, 0x30000}, {"ps7_ram_1", 0xFFFF0000, 0xFE00}},
         {{"ps7_uart_0", "ps7_uart", 0xE0000000, 0x1000, 59, "PCW_UART0_PERIPHERAL_ENABLE", "PCW_UART_PERIPHERAL_FREQMHZ"},
          {"ps7_uart_1", "ps7_uart", 0xE0001000, 0x1000, 82, "PCW_UART1_PERIPHERAL_ENABLE", "PCW_UART_PERIPHERAL_FREQMHZ"},
          {"ps7_usb_0", "ps7_usb", 0xE0002000, 0x1000, 53, "PCW_USB0_PERIPHERAL_ENABLE", ""},
          {"ps7_usb_1", "ps7_usb", 0xE0003000, 0x1000, 76, "PCW_USB1_PERIPHERAL_ENABLE", ""},
          {"ps7_i2c_0", "ps7_i2c", 0xE0004000, 0x1000, 57, "PCW_I2C0_PERIPHERAL_ENABLE", "PCW_I2C_PERIPHERAL_FREQMHZ"},
          {"ps7_i2c_1", "ps7_i2c", 0xE0005000, 0x1000, 80, "PCW_I2C1_PERIPHERAL_ENABLE", "PCW_I2C_PERIPHERAL_FREQMHZ"},
          {"ps7_spi_0", "ps7_spi", 0xE0006000, 0x1000, 58, "PCW_SPI0_PERIPHERAL_ENABLE", "PCW_SPI_PERIPHERAL_FREQMHZ"},
          {"ps7_spi_1", "ps7_spi", 0xE0007000, 0x1000, 81, "PCW_SPI1_PERIPHERAL_ENABLE", "PCW_SPI_PERIPHERAL_FREQMHZ"},
          {"ps7_can_0", "ps7_can", 0xE0008000, 0x1000, 60, "PCW_CAN0_PERIPHERAL_ENABLE", "PCW_CAN_PERIPHERAL_FREQMHZ"},
          {"ps7_can_1", "ps7_can", 0xE0009000, 0x1000, 83, "PCW_CAN1_PERIPHERAL_ENABLE", "PCW_CAN_PERIPHERAL_FREQMHZ"},
          {"ps7_gpio_0", "ps7_gpio", 0xE000A000, 0x1000, 52, "", ""},
          {"ps7_ethernet_0", "ps7_ethernet", 0xE000B000, 0x1000, 54, "PCW_ENET0_PERIPHERAL_ENABLE", ""},
          {"ps7_ethernet_1", "ps7_ethernet", 0xE000C000, 0x1000, 77, "PCW_ENET1_PERIPHERAL_ENABLE", ""},
          {"ps7_qspi_0", "ps7_qspi", 0xE000D000, 0x1000, 51, "PCW_QSPI_PERIPHERAL_ENABLE", "PCW_QSPI_PERIPHERAL_FREQMHZ"},
          {"ps7_sd_0", "ps7_sdio", 0xE0100000, 0x1000, 56, "PCW_SD0_PERIPHERAL_ENABLE", "PCW_SDIO_PERIPHERAL_FREQMHZ"},
          {"ps7_sd_1", "ps7_sdio", 0xE0101000, 0x1000, 79, "PCW_SD1_PERIPHERAL_ENABLE", "PCW_SDIO_PERIPHERAL_FREQMHZ"},
          {"ps7_slcr_0", "ps7_slcr", 0xF8000000, 0x1000, -1, "", ""},
          {"ps7_ttc_0", "ps7_ttc", 0xF8001000, 0x1000, 42, "PCW_TTC0_PERIPHERAL_ENABLE", ""},
          {"ps7_ttc_1", "ps7_ttc", 0xF8002000, 0x1000, 69, "PCW_TTC1_PERIPHERAL_ENABLE", ""},
          {"ps7_dev_cfg_0", "ps7_dev_cfg", 0xF8007000, 0x100, 40, "", ""},
          {"ps7_globaltimer_0", "arm_global_timer", 0xF8F00200, 0x20, 27, "", ""},
          {"ps7_scugic_0", "arm_gic", 0xF8F01000, 0x1000, -1, "", ""},
          {"ps7_scugic_cpu_0", "arm_gic_cpu", 0xF8F00100, 0x100, -1, "", ""}},
         {{"IRQ_F2P", 61, 84}},
         zynq_ddr},
        {"zynq_ultra_ps_e", "psu_cortexa53", "psu_cortexa53_0", {"PSU__CRF_APB__ACPU_CTRL__ACT_FREQMHZ", "PSU__CRF_APB__ACPU_CTRL__FREQMHZ"},
         {{"psu_ocm_ram_0", 0xFFFC0000, 0x40000}},
         {{"psu_uart_0", "psu_uart", 0xFF000000, 0x10000, 53, "PSU__UART0__PERIPHERAL__ENABLE", "PSU__CRL_APB__UART0_REF_CTRL__ACT_FREQMHZ"},
          {"psu_uart_1", "psu_uart", 0xFF010000, 0x10000, 54, "PSU__UART1__PERIPHERAL__ENABLE", "PSU__CRL_APB__UART1_REF_CTRL__ACT_FREQMHZ"},
          {"psu_i2c_0", "psu_i2c", 0xFF020000, 0x10000, 49, "PSU__I2C0__PERIPHERAL__ENABLE", "PSU__CRL_APB__I2C0_REF_CTRL__ACT_FREQMHZ"},
          {"psu_i2c_1", "psu_i2c", 0xFF030000, 0x10000, 50, "PSU__I2C1__PERIPHERAL__ENABLE", "PSU__CRL_APB__I2C1_REF_CTRL__ACT_FREQMHZ"},
          {"psu_spi_0", "psu_spi", 0xFF040000, 0x10000, 51, "PSU__SPI0__PERIPHERAL__ENABLE", "PSU__CRL_APB__SPI0_REF_CTRL__ACT_FREQMHZ"},
          {"psu_spi_1", "psu_spi", 0xFF050000, 0x10000, 52, "PSU__SPI1__PERIPHERAL__ENABLE", "PSU__CRL_APB__SPI1_REF_CTRL__ACT_FREQMHZ"},
          {"psu_can_0", "psu_can", 0xFF060000, 0x10000, 55, "PSU__CAN0__PERIPHERAL__ENABLE", "PSU__CRL_APB__CAN0_REF_CTRL__ACT_FREQMHZ"},
          {"psu_can_1", "psu_can", 0xFF070000, 0x10000, 56, "PSU__CAN1__PERIPHERAL__ENABLE", "PSU__CRL_APB__CAN1_REF_CTRL__ACT_FREQMHZ"},
          {"psu_gpio_0", "psu_gpio", 0xFF0A0000, 0x10000, 48, "", ""},
          {"psu_ethernet_0", "psu_ethernet", 0xFF0B0000, 0x10000, 89, "PSU__ENET0__PERIPHERAL__ENABLE", ""},
          {"psu_ethernet_1", "psu_ethernet", 0xFF0C0000, 0x10000, 91, "PSU__ENET1__PERIPHERAL__ENABLE", ""},
          {"psu_ethernet_2", "psu_ethernet", 0xFF0D0000, 0x10000, 93, "PSU__ENET2__PERIPHERAL__ENABLE", ""},
          {"psu_ethernet_3", "psu_ethernet", 0xFF0E0000, 0x10000, 95, "PSU__ENET3__PERIPHERAL__ENABLE", ""},
          {"psu_qspi_0", "psu_qspi", 0xFF0F0000, 0x10000, 47, "PSU__QSPI__PERIPHERAL__ENABLE", ""},
          {"psu_ttc_0", "psu_ttc", 0xFF110000, 0x10000, 68, "PSU__TTC0__PERIPHERAL__ENABLE", ""},
          {"psu_ttc_1", "psu_ttc", 0xFF120000, 0x10000, 71, "PSU__TTC1__PERIPHERAL__ENABLE", ""},
          {"psu_ttc_2", "psu_ttc", 0xFF130000, 0x10000, 74, "PSU__TTC2__PERIPHERAL__ENABLE", ""},
          {"psu_ttc_3", "psu_ttc", 0xFF140000, 0x10000, 77, "PSU__TTC3__PERIPHERAL__ENABLE", ""},
          {"psu_sd_0", "psu_sd", 0xFF160000, 0x10000, 80, "PSU__SD0__PERIPHERAL__ENABLE", ""},
          {"psu_sd_1", "psu_sd", 0xFF170000, 0x10000, 81, "PSU__SD1__PERIPHERAL__ENABLE", ""},
          {"psu_iou_scntrs", "arm_system_counter", 0xFF260000, 0x10000, -1, "", "PSU__CRL_APB__TIMESTAMP_REF_CTRL__ACT_FREQMHZ"},
          {"psu_acpu_gic", "arm_gic", 0xF9010000, 0x10000, -1, "", ""},
          {"psu_acpu_gic_cpu", "arm_gic_cpu", 0xF9020000, 0x10000, -1, "", ""}},
         {{"pl_ps_irq0", 121, 0}, {"pl_ps_irq1", 136, 0}},
         zynqmp_ddr},
    };
    return rows;
}

// ---------------------------------------------------------------- the design

struct Module {
    const XmlNode* node = nullptr;
    std::string name, type;
    std::map<std::string, std::string> params;
};

struct Design {
    std::vector<Module> modules;
    const Module* named(std::string_view n) const {
        const auto it = std::ranges::find(modules, n, &Module::name);
        return it == modules.end() ? nullptr : &*it;
    }
};

const XmlNode* port_of(const Module& m, std::string_view name) {
    if (const XmlNode* ports = m.node->kid("PORTS"))
        for (const auto& p : ports->kids)
            if (p->attr("NAME") == name) return p.get();
    return nullptr;
}

// Where an interrupt that enters a block at a port goes: through what joins
// several into one (xlconcat, ilconcat: In0 the lowest), to an interrupt
// controller or a processor system. `at`, its place among the port's bits.
void follow(const Design& d, const std::string& instance, const std::string& port, int at, int hop, std::vector<std::pair<const Module*, std::pair<std::string, int>>>* ends) {
    const Module* m = d.named(instance);
    if (!m || hop > 8) return;
    if (m->type == "xlconcat" || m->type == "ilconcat") {
        if (!port.starts_with("In") && !port.starts_with("in")) return;
        const int n = std::atoi(port.c_str() + 2);
        for (int k = 0; k < n; ++k) {
            const std::string w = setting(m->params, "IN" + std::to_string(k) + "_WIDTH");
            at += w.empty() ? 1 : std::atoi(w.c_str());
        }
        const XmlNode* out = port_of(*m, "dout");
        if (const XmlNode* to = out ? out->kid("CONNECTIONS") : nullptr)
            for (const auto& c : to->kids) follow(d, c->attr("INSTANCE"), c->attr("PORT"), at, hop + 1, ends);
        return;
    }
    ends->push_back({m, {port, at}});
}

SvdRegister register_of(const XmlNode& r, u64 base) {
    const auto props = [](const XmlNode& n) {
        std::map<std::string, std::string> p;
        for (const auto& k : n.kids)
            if (k->name == "PROPERTY") p[k->attr("NAME")] = k->attr("VALUE");
        return p;
    };
    const auto p = props(r);
    SvdRegister out;
    out.name = r.attr("NAME");
    out.description = setting(p, "DESCRIPTION");
    out.address = base + number(setting(p, "ADDRESS_OFFSET"));
    if (const u64 bits = number(setting(p, "SIZE"))) out.size = static_cast<u32>(std::min<u64>(bits, 64));
    out.access = setting(p, "ACCESS");
    if (const std::string reset = setting(p, "RESET_VALUE"); !reset.empty()) out.reset = number(reset), out.reset_mask = ~u64{0};
    out.read_clears = setting(p, "READ_ACTION") == "clear" || setting(p, "READ_ACTION") == "modify";
    if (const XmlNode* fields = r.kid("FIELDS"))
        for (const auto& f : fields->kids) {
            const auto q = props(*f);
            SvdField g;
            g.name = f->attr("NAME");
            g.description = setting(q, "DESCRIPTION");
            g.lsb = static_cast<u32>(number(setting(q, "BIT_OFFSET")));
            g.width = static_cast<u32>(std::clamp<u64>(number(setting(q, "BIT_WIDTH")), 1, 64));
            g.access = setting(q, "ACCESS");
            g.modified = setting(q, "MODIFIED_WRITE_VALUES");
            if (setting(q, "READ_ACTION") == "clear") out.read_clears = true;
            if (g.lsb < 64) out.fields.push_back(std::move(g));
        }
    return out;
}

bool is_controller(std::string_view type) { return type == "axi_intc"; }

// The clock a block's registers count by: its own setting, else what the
// clock on its bus is said to run at.
u64 clock_of(const Module& m) {
    for (const char* n : {"C_S_AXI_ACLK_FREQ_HZ", "C_S_AXI_ACLK_FREQ_HZ_d", "C_FREQ"})
        if (const u64 hz = number(setting(m.params, n))) return hz;
    if (const XmlNode* ports = m.node->kid("PORTS"))
        for (const auto& p : ports->kids) {
            const std::string kind = p->attr("SIGIS");
            if ((kind == "clk" || kind == "CLK") && p->attr("DIR") == "I")
                if (const u64 hz = number(p->attr("CLKFREQUENCY"))) return hz;
        }
    return 0;
}

// What a bus master reaches, put in a processor's memories and peripherals.
void reached(const Design& d, const Module& master, const std::vector<std::string>& controllers, HandoffCore* core) {
    const XmlNode* map = master.node->kid("MEMORYMAP");
    if (!map) return;
    for (const auto& r : map->kids) {
        const std::string name = r->attr("INSTANCE");
        const u64 base = number(r->attr("BASEVALUE")), high = number(r->attr("HIGHVALUE"));
        if (name.empty() || name == master.name || high < base) continue;
        const Module* m = d.named(name);
        const std::string kind = r->attr("MEMTYPE");
        if (kind == "MEMORY" || kind == "memory") {
            // (The same memory on the instruction bus and on the data bus, each through a controller of its own.)
            if (std::ranges::none_of(core->memories, [&](const HandoffMemory& o) { return o.base == base && o.size == high + 1 - base; }))
                core->memories.push_back({name, base, high + 1 - base, true, false});
            continue;
        }
        if (std::ranges::any_of(core->peripherals, [&](const HandoffPeripheral& o) { return o.base == base; })) continue;
        HandoffPeripheral p;
        p.name = core->peripheral(name) ? name + "_" + r->attr("ADDRESSBLOCK") : name;  // (a block with several address blocks)
        p.base = base, p.size = high + 1 - base;
        if (m) {
            p.type = m->type, p.version = m->node->attr("HWVERSION"), p.params = m->params, p.hz = clock_of(*m);
            if (const XmlNode* blocks = m->node->kid("ADDRESSBLOCKS"))
                for (const auto& b : blocks->kids)
                    if (const XmlNode* regs = b->kid("REGISTERS"); regs && (r->attr("ADDRESSBLOCK").empty() || b->attr("NAME") == r->attr("ADDRESSBLOCK")))
                        for (const auto& reg : regs->kids) p.registers.push_back(register_of(*reg, base));
            if (const XmlNode* ports = m->node->kid("PORTS"))
                for (const auto& port : ports->kids) {
                    const std::string sig = port->attr("SIGIS");
                    if ((sig != "INTERRUPT" && sig != "interrupt") || port->attr("DIR") != "O" || is_controller(m->type)) continue;
                    std::vector<std::pair<const Module*, std::pair<std::string, int>>> ends;
                    if (const XmlNode* to = port->kid("CONNECTIONS"))
                        for (const auto& c : to->kids) follow(d, c->attr("INSTANCE"), c->attr("PORT"), 0, 0, &ends);
                    for (const auto& [end, where] : ends) {
                        if (p.irq >= 0) break;
                        if (std::ranges::find(controllers, end->name) == controllers.end()) continue;
                        p.irq = where.second;
                        for (const System& s : systems())  // (a processor system's: the number its own controller has for it)
                            if (s.modtype == end->type)
                                for (const SystemIrqs& q : s.irqs)
                                    if (q.port == where.first) p.irq = where.second < 8 ? q.first + where.second : q.second ? q.second + where.second - 8 : -1;
                    }
                }
        }
        core->peripherals.push_back(std::move(p));
    }
}

std::string base_name(std::string_view path) { return std::string(path.substr(path.rfind('/') == std::string_view::npos ? 0 : path.rfind('/') + 1)); }

bool xsa_is(std::string_view head) { return head.starts_with("PK\x03\x04"); }

bool xsa_read(std::string bytes, const std::vector<std::string>&, Handoff* out, std::string* why) {
    Archive a;
    if (!archive_read(std::move(bytes), "handoff.zip", &a, why)) return false;
    // (One .hwh for each block design, and for each block that is one inside:
    // the one with a processor in it.)
    std::string last = "there is no .hwh in it: the design has no block design";
    bool found = false;
    for (const ArchiveEntry& e : a.entries) {
        if (e.dir || !e.path.ends_with(".hwh")) continue;
        std::string xml;
        Handoff h;
        if (!archive_take(a, e, &xml, &last) || !handoff_hwh(xml, &h, &last)) continue;
        if (!found || h.cores.size() > out->cores.size()) *out = std::move(h);
        found = true;
    }
    if (!found) return *why = last, false;
    for (const ArchiveEntry& e : a.entries) {
        const std::string name = base_name(e.path);
        const bool bit = name.ends_with(".bit"), setup = name == "ps7_init.tcl" || name == "psu_init.tcl";
        if (e.dir || (!bit && !setup)) continue;
        HandoffFile f{setup ? HandoffFile::kSetup : HandoffFile::kBitstream, name, {}, {}};
        if (!archive_take(a, e, &f.bytes, why)) return false;
        if (!out->file(f.kind)) out->files.push_back(std::move(f));
    }
    if (!out->file(HandoffFile::kBitstream)) out->notes.emplace_back("It was exported without its bitstream: tick \"Include bitstream\" in Vivado's Export Hardware (write_hw_platform -include_bit)");
    return true;
}

}  // namespace

bool handoff_hwh(std::string_view xml, Handoff* out, std::string* why) {
    *out = {};
    const std::unique_ptr<XmlNode> root = xml_parse(xml);
    const XmlNode* top = root ? root->kid("EDKSYSTEM") : nullptr;
    const XmlNode* list = top ? top->kid("MODULES") : nullptr;
    if (!list) return *why = "its .hwh is not one of Vivado's (no EDKSYSTEM with MODULES)", false;
    if (const XmlNode* info = top->kid("SYSTEMINFO")) {
        out->design = info->attr("NAME"), out->board = info->attr("BOARD");
        out->part = info->attr("DEVICE") + info->attr("PACKAGE") + info->attr("SPEEDGRADE");
        if (!out->part.empty() && out->part[0] >= '0' && out->part[0] <= '9') out->part = "xc" + out->part;  // ("7z020": the family's letters are left out)
    }
    if (const std::string v = top->attr("VIVADOVERSION"); !v.empty()) out->tool = "Vivado " + v;
    Design d;
    for (const auto& m : list->kids) {
        if (m->name != "MODULE") continue;
        Module x{m.get(), m->attr("INSTANCE"), m->attr("MODTYPE"), {}};
        if (const XmlNode* ps = m->kid("PARAMETERS"))
            for (const auto& p : ps->kids) x.params[p->attr("NAME")] = p->attr("VALUE");
        d.modules.push_back(std::move(x));
    }
    for (const Module& m : d.modules) {
        for (const System& s : systems()) {
            if (m.type != s.modtype) continue;
            HandoffCore c;
            c.name = s.core_name, c.type = s.core, c.params = m.params;
            for (const std::string_view k : s.clocks)
                if (!c.hz) c.hz = mhz(setting(m.params, k));
            for (const SystemMemory& r : s.memories) c.memories.push_back({std::string(r.name), r.base, r.size, true, false});
            s.ddr(m.params, &c.memories);
            for (const SystemUnit& u : s.units) {
                if (!u.on.empty() && setting(m.params, u.on) != "1") continue;
                HandoffPeripheral p;
                p.name = u.name, p.type = u.type, p.base = u.base, p.size = u.size, p.irq = u.irq;
                if (!u.clock.empty()) p.hz = mhz(setting(m.params, u.clock));
                c.peripherals.push_back(std::move(p));
            }
            reached(d, m, {m.name}, &c);
            out->cores.push_back(std::move(c));
        }
        if (m.node->attr("MODCLASS") != "PROCESSOR" || std::ranges::any_of(systems(), [&](const System& s) { return s.modtype == m.type; })) continue;
        HandoffCore c;
        c.name = m.name, c.type = m.type, c.version = m.node->attr("HWVERSION"), c.params = m.params, c.hz = clock_of(m);
        // (Its interrupts are those of the controller wired to it.)
        std::vector<std::string> controllers;
        for (const Module& o : d.modules) {
            if (!is_controller(o.type)) continue;
            bool mine = false;
            if (const XmlNode* map = m.node->kid("MEMORYMAP"))
                for (const auto& r : map->kids) mine = mine || r->attr("INSTANCE") == o.name;
            if (mine) controllers.push_back(o.name);
        }
        reached(d, m, controllers, &c);
        out->cores.push_back(std::move(c));
    }
    return true;
}

const HandoffKind kHandoffXsa = {"xsa", "AMD's .xsa (Vivado)", ".xsa .hdf", xsa_is, xsa_read};

}  // namespace blit
