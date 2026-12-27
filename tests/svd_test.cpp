// A chip's peripherals from its CMSIS-SVD file (svd.hpp): registers whose
// read changes them that the file leaves unmarked (a UART's DR, an ADC's)
// not read unasked; a file whose dim is too large to be real refused with
// a reason, not expanded until memory runs out; derivedFrom followed down
// a chain, and into another peripheral ("TIM1.CR1").
#include <cstdio>
#include <string>

#include "svd.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string clears(const Svd& s, const char* p) {
    std::string out;
    const SvdPeripheral* per = s.peripheral(p);
    if (!per) return "no " + std::string(p);
    for (const SvdRegister& r : per->registers) out += r.name + (r.read_clears ? "!" : "") + " ";
    return out;
}

static const char* kHead = "<?xml version=\"1.0\"?><device><name>X</name><peripherals>";
static const char* kTail = "</peripherals></device>";

int main() {
    {
        // (ST's SVDs: no readAction on USART2's DR, SPI1's DR, ADC1's DR.)
        const std::string xml = std::string(kHead) +
                                "<peripheral><name>USART2</name><groupName>USART</groupName><baseAddress>0x40004400</baseAddress><registers>"
                                "<register><name>SR</name><addressOffset>0x0</addressOffset></register>"
                                "<register><name>DR</name><addressOffset>0x4</addressOffset></register>"
                                "<register><name>BRR</name><addressOffset>0x8</addressOffset></register></registers></peripheral>"
                                "<peripheral derivedFrom=\"USART2\"><name>UART4</name><baseAddress>0x40004C00</baseAddress></peripheral>"
                                "<peripheral><name>ADC1</name><groupName>ADC</groupName><baseAddress>0x40012000</baseAddress><registers>"
                                "<register><name>SR</name><addressOffset>0x0</addressOffset></register>"
                                "<register><name>DR</name><addressOffset>0x4C</addressOffset></register></registers></peripheral>"
                                "<peripheral><name>CRC</name><baseAddress>0x40023000</baseAddress><registers>"
                                "<register><name>DR</name><addressOffset>0x0</addressOffset></register></registers></peripheral>"
                                "<peripheral><name>TIM2</name><baseAddress>0x40000000</baseAddress><registers>"
                                "<register><name>CNT</name><addressOffset>0x24</addressOffset></register></registers></peripheral>"
                                "<peripheral><name>USB_DEVICE</name><baseAddress>0x60038000</baseAddress><registers><register><name>EP1</name><addressOffset>0x0</addressOffset></register>"
                                "<register><name>EP1_CONF</name><addressOffset>0x4</addressOffset></register></registers></peripheral>"
                                "<peripheral><name>I2C0</name><baseAddress>0x60013000</baseAddress><registers><register><name>FIFO_ST</name><addressOffset>0x14</addressOffset></register>"
                                "<register><name>DATA</name><addressOffset>0x1C</addressOffset></register></registers></peripheral>"
                                "<peripheral><name>RMT</name><baseAddress>0x60016000</baseAddress><registers>"
                                "<register><dim>2</dim><dimIncrement>0x4</dimIncrement><name>TX_CH%sDATA</name><addressOffset>0x0</addressOffset></register></registers></peripheral>" +
                                kTail;
        Svd s;
        std::string why;
        check("read", svd_read(xml, &s, &why) ? "ok" : why, "ok");
        check("a UART's DR: not read unasked", clears(s, "USART2"), "SR DR! BRR ");
        const SvdRegister& dr = s.peripherals[0].registers[1];
        SvdField field;
        field.name = "DR", field.width = 9;
        check("a field of it: not written alone, which would read it", dr.name + (svd_writable(dr, &field, &why) ? " yes" : " " + why), "DR reading DR changes it, so not a field of it alone: F2 on the register writes it whole");
        check("all of it: written", svd_writable(dr, nullptr, &why) ? "yes" : why, "yes");
        check("(and one derived from it)", clears(s, "UART4"), "SR DR! BRR ");
        check("an ADC's DR", clears(s, "ADC1"), "SR DR! ");
        check("an ESP32's: what its USB, I2C and RMT hold", clears(s, "USB_DEVICE") + "| " + clears(s, "I2C0") + "| " + clears(s, "RMT"), "EP1! EP1_CONF | FIFO_ST DATA! | TX_CH0DATA! TX_CH1DATA! ");
        check("the CRC's DR is read", clears(s, "CRC"), "DR ");
        svd_mark_reads_change(&s, {"tim2.cnt"});
        check("the board's own (svd.no_read)", clears(s, "TIM2"), "CNT! ");
    }
    {
        Svd s;
        std::string why;
        const std::string xml = std::string(kHead) +
                                "<peripheral><name>P</name><baseAddress>0</baseAddress><registers><register><name>R%s</name><dim>4000000000</dim><dimIncrement>4</dimIncrement>"
                                "<addressOffset>0</addressOffset></register></registers></peripheral>" +
                                kTail;
        check("a dim too large: refused, with why", svd_read(xml, &s, &why) ? "read" : why, "not a usable SVD: R%s's dim (4000000000) is more than 4096");
        const std::string nested = std::string(kHead) +
                                   "<peripheral><name>P</name><baseAddress>0</baseAddress><registers><cluster><name>C%s</name><dim>4096</dim><dimIncrement>0x1000</dimIncrement><addressOffset>0</addressOffset>"
                                   "<cluster><name>D%s</name><dim>4096</dim><dimIncrement>0x10</dimIncrement><addressOffset>0</addressOffset>"
                                   "<register><name>R</name><addressOffset>0</addressOffset></register></cluster></cluster></registers></peripheral>" +
                                   kTail;
        Svd n;
        check("clusters' dims multiplied: refused", svd_read(nested, &n, &why) ? "read" : why, "not a usable SVD: it has more than 131072 clusters");
        const std::string empty = std::string(kHead) +
                                  "<peripheral><name>P</name><baseAddress>0</baseAddress><registers><cluster><name>C%s</name><dim>4096</dim><dimIncrement>0x1000</dimIncrement><addressOffset>0</addressOffset>"
                                  "<cluster><name>D%s</name><dim>4096</dim><dimIncrement>0x10</dimIncrement><addressOffset>0</addressOffset></cluster></cluster></registers></peripheral>" +
                                  kTail;
        Svd e;
        check("and with no register in them", svd_read(empty, &e, &why) ? "read" : why, "not a usable SVD: it has more than 131072 clusters");
    }
    {
        // (NXP's and Microchip's files chain derivedFrom.)
        const std::string xml = std::string(kHead) +
                                "<peripheral><name>TIM1</name><description>Timer</description><baseAddress>0x40010000</baseAddress><registers>"
                                "<register><name>CR1</name><description>control</description><addressOffset>0x0</addressOffset><resetValue>0x5</resetValue></register>"
                                "<register derivedFrom=\"CR1\"><name>CR2</name><addressOffset>0x4</addressOffset></register>"
                                "<register derivedFrom=\"CR2\"><name>CR3</name><addressOffset>0x8</addressOffset></register></registers></peripheral>"
                                "<peripheral derivedFrom=\"TIM1\"><name>TIM8</name><baseAddress>0x40010400</baseAddress></peripheral>"
                                "<peripheral derivedFrom=\"TIM8\"><name>TIM20</name><baseAddress>0x40015000</baseAddress></peripheral>"
                                "<peripheral><name>LPTIM</name><baseAddress>0x40007C00</baseAddress><registers>"
                                "<register derivedFrom=\"TIM1.CR1\"><name>CTL</name><addressOffset>0x10</addressOffset></register></registers></peripheral>" +
                                kTail;
        Svd s;
        std::string why;
        check("read (chained)", svd_read(xml, &s, &why) ? "ok" : why, "ok");
        const SvdPeripheral* t20 = s.peripheral("TIM20");
        check("a peripheral derived from a derived one: its registers", t20 ? std::to_string(t20->registers.size()) + " " + t20->description : "none", "3 Timer");
        const SvdRegister* cr3 = s.reg("TIM1", "CR3");
        check("a register derived from a derived one", cr3 ? cr3->description + " " + std::to_string(cr3->reset) : "none", "control 5");
        const SvdRegister* ctl = s.reg("LPTIM", "CTL");
        check("derived from another peripheral's (TIM1.CR1)", ctl ? ctl->description + " " + std::to_string(ctl->address) : "none", "control " + std::to_string(0x40007C10));
    }
    {
        // Reset values: the register's own, else its cluster's, its peripheral's or the device's.
        const std::string kFields = "<fields><field><name>MODE</name><bitRange>[1:0]</bitRange><enumeratedValues><enumeratedValue><name>Input</name><value>0</value></enumeratedValue>"
                                    "<enumeratedValue><name>Analog</name><value>3</value></enumeratedValue></enumeratedValues></field><field><name>EN</name><bitRange>[9:9]</bitRange></field></fields>";
        std::string head = kHead;
        head.insert(head.find("<peripherals>"), "<resetValue>0x20</resetValue><resetMask>0xffffffff</resetMask>");
        const std::string xml = head +
                                "<peripheral><name>A</name><baseAddress>0</baseAddress><registers>"
                                "<register><name>OWN</name><addressOffset>0</addressOffset><resetValue>0x3</resetValue>" + kFields + "</register>"
                                "<register><name>DEVICE</name><addressOffset>4</addressOffset></register>"
                                "<register><name>PART</name><addressOffset>8</addressOffset><resetValue>0x3</resetValue><resetMask>0xff</resetMask>" + kFields + "</register>"
                                "<cluster><name>C</name><addressOffset>16</addressOffset><resetValue>0x7</resetValue><register><name>R</name><addressOffset>0</addressOffset></register></cluster>"
                                "</registers></peripheral>"
                                "<peripheral><name>B</name><baseAddress>0x100</baseAddress><resetValue>0x44</resetValue><registers><register><name>R</name><addressOffset>0</addressOffset><size>8</size></register></registers></peripheral>" +
                                kTail;
        Svd s;
        std::string why;
        check("read (reset values)", svd_read(xml, &s, &why) ? "ok" : why, "ok");
        const auto number = [](u64 v, u32 bits) { return std::to_string(v) + "/" + std::to_string(bits); };
        const auto words = [&](const char* p, const char* r) { const SvdRegister* at = s.reg(p, r); return at ? svd_reset_words(*at, number) : std::string("none"); };
        check("its own reset value", words("A", "OWN"), "(reset 3/32)");
        check("the device's", words("A", "DEVICE"), "(reset 32/32)");
        check("only some bits said", words("A", "PART"), "(reset 3/32, of the bits 255/32)");
        check("the cluster's", words("A", "C.R"), "(reset 7/32)");
        check("the peripheral's", words("B", "R"), "(reset 68/8)");
        // (The fields from the highest: EN, then MODE.)
        const auto field = [&](const char* r, size_t f, u64 now) { const SvdRegister* at = s.reg("A", r); return at ? svd_reset_words(*at, at->fields.at(f), now, number) : std::string("none"); };
        check("a field that differs from its reset value", field("OWN", 1, 0), "(reset 3/2 Analog)");
        check("a field at its reset value", field("OWN", 1, 3), "");
        check("a field whose reset value is not said", field("PART", 0, 1), "");
        Svd n;
        const std::string none = std::string(kHead) + "<peripheral><name>P</name><baseAddress>0</baseAddress><registers><register><name>R</name><addressOffset>0</addressOffset></register></registers></peripheral>" + kTail;
        check("no reset value said anywhere", svd_read(none, &n, &why) && n.reg("P", "R") ? svd_reset_words(*n.reg("P", "R"), number) : why, "");
    }
    {  // A register's value in the 32-bit words read for it.
        const auto value = [](std::vector<i64> words, u64 at, u32 size) { return std::to_string(svd_words_value(words, at, size)); };
        check("a word", value({0x12345678}, 0x100, 32), std::to_string(0x12345678));
        check("a byte and a half of one", value({0x12345678}, 0x101, 8) + " " + value({0x12345678}, 0x102, 16), std::to_string(0x56) + " " + std::to_string(0x1234));
        check("64 bits", std::to_string(svd_words(64)) + " " + value({0x9ABCDEF0, 0x12345678}, 0x100, 64), "2 " + std::to_string(0x123456789ABCDEF0));
        check("not read, or only half of it", value({}, 0, 32) + value({-1}, 0, 32) + value({5}, 0, 64) + value({5, -1}, 0, 64), "-1-1-1-1");
    }
    {  // (Letters to the last char there is: the range ends.)
        const std::string xml = std::string(kHead) + "<peripheral><name>P</name><baseAddress>0</baseAddress><registers><register><dim>2</dim><dimIncrement>4</dimIncrement><dimIndex>A-\x7f</dimIndex><name>R%s</name><addressOffset>0</addressOffset></register></registers></peripheral>" + kTail;
        Svd s;
        std::string why;
        check("a letter range to the last char", svd_read(xml, &s, &why) ? "ok" : why, "ok");
        check("its first two", std::string(s.reg("P", "RA") ? "RA " : "") + (s.reg("P", "RB") ? "RB" : ""), "RA RB");
    }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("svd: all passed\n");
    return failed ? 1 : 0;
}
