#include "celltalk.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

size_t cell_text_ready(std::string_view text, std::string_view mark) {
    for (size_t n = std::min(mark.size(), text.size()); n; --n)
        if (text.ends_with(mark.substr(0, n))) return text.size() - n;
    size_t back = 0;
    while (back < 3 && back < text.size() && is_cont(static_cast<u8>(text[text.size() - 1 - back]))) ++back;
    if (back < text.size()) {
        const u8 lead = static_cast<u8>(text[text.size() - 1 - back]);
        const size_t want = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
        if (want > back + 1) return text.size() - back - 1;
    }
    return text.size();
}

std::string cell_csv(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + "\"";
}

std::string cell_line(std::string_view s) {
    std::string out;
    for (size_t at = 0; at < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at);
        if (out.size() > 200) return out + "\xE2\x80\xA6";
        if (s[at] == '\n') out += "\xE2\x8F\x8E";  // ⏎
        else if (d.cp == 0xFFFD || d.cp < 0x20) out += "\xEF\xBF\xBD";
        else out += s.substr(at, d.len);
        at += d.len;
    }
    return out;
}

std::string CellTalk::note_of(const Noted& a) { return std::to_string(a.n) + " " + std::to_string(a.kind) + " " + std::to_string(a.id) + " " + std::to_string(a.more) + ";"; }

void CellTalk::recall(std::string_view note, std::string_view code) {
    for (const std::string_view one : str_split(note, ';')) {
        Noted a;
        const std::string s(one);
        char* end = nullptr;
        a.n = std::strtoull(s.c_str(), &end, 10), a.kind = std::strtoull(end, &end, 10), a.id = std::strtoull(end, &end, 10), a.more = std::strtoull(end, nullptr, 10);
        if (a.n) again(a, code);
    }
}

// (The first thing asked: that it says what it is.)
FramedTalk::FramedTalk(std::string token) : token_(std::move(token)) { asked_.emplace(last_, Asked{}); }

std::string FramedTalk::ask() const { return token_ + " "; }
std::string FramedTalk::done() const { return std::string(1, kCellMark) + token_ + " "; }

std::string FramedTalk::line(u64 n, const Asked& a, std::string_view body) const {
    return token_ + (a.kind == Asked::kVars ? " look " : " run ") + std::to_string(n) + " " + std::to_string(body.size()) + " " + std::to_string(a.id) + "\n" + std::string(body);
}

std::string FramedTalk::asked(Asked a, std::string_view body) {
    asked_[++last_] = a;
    noted({last_, a.kind, a.id, more()});
    return line(last_, a, body);
}

std::string FramedTalk::hello() {
    noted({1, Asked::kHello});
    return {};
}

std::string FramedTalk::run(u64 cell, std::string_view code) {
    const std::string b = body(cell, code);
    return asked({Asked::kCell, cell}, b);
}

void FramedTalk::again(const Noted& a, std::string_view code) {
    if (a.kind > Asked::kVars) return;
    asked_[a.n] = {static_cast<Asked::Kind>(a.kind), a.id};
    last_ = std::max(last_, a.n);
    if (a.kind == Asked::kCell) sent_before(a.id, code, a.more);
}

void FramedTalk::later(std::vector<Later>* cells) const {
    const std::vector<std::pair<std::string, u64>> all = bodies(*cells);
    u64 n = last_ + kLater;
    for (size_t k = 0; k < cells->size(); ++k) {
        Later& c = (*cells)[k];
        c.note = note_of({++n, Asked::kCell, c.cell, all[k].second});
        c.bytes = line(n, {Asked::kCell, c.cell}, all[k].first);
    }
}

std::vector<CellTalk::Said> FramedTalk::heard(std::string_view bytes) {
    std::vector<Said> out;
    text_ += bytes;
    const std::string opens = std::string(1, kCellMark) + token_;
    const auto is_cell = [&] { return !asked_.empty() && asked_.begin()->second.kind == Asked::kCell; };
    const auto say = [&](std::string s) {
        if (in_error_) error_ += s;
        else if (!s.empty() && is_cell()) out.push_back({Said::kText, asked_.begin()->second.id, 0, -1, std::move(s)});
    };
    for (;;) {
        // (A cell has started once something is heard of it.)
        if (is_cell() && !text_.empty() && !std::exchange(asked_.begin()->second.started, true)) out.push_back({Said::kStart, asked_.begin()->second.id, 0, -1, {}});
        const size_t at = text_.find(opens);
        const size_t shut = at == std::string::npos ? at : text_.find(kCellMark, at + 1);
        if (shut == std::string::npos) {
            if (!is_cell() && !asked_.empty()) return out;  // (all of it is waited for)
            const size_t ready = at != std::string::npos ? at : cell_text_ready(text_, opens);
            say(text_.substr(0, ready));
            text_.erase(0, ready);
            return out;
        }
        std::string said = text_.substr(0, at);
        const std::string mark = text_.substr(at + opens.size(), shut - at - opens.size());
        text_.erase(0, shut + 1);
        if (mark == "!" || mark == "+") {
            say(std::move(said));
            if (mark == "+") {  // (what it warned of: the cell's own output)
                std::string of = cell_places(std::exchange(error_, {}));
                in_error_ = false;
                say(asked_.empty() ? std::move(of) : warned(asked_.begin()->second.id, std::move(of)));
            }
            in_error_ = mark == "!";
            continue;
        }
        char* end = nullptr;
        const u64 n = std::strtoull(mark.c_str(), &end, 10);
        const int status = static_cast<int>(std::strtol(end, nullptr, 10));
        const auto it = asked_.find(n);
        if (it == asked_.end()) continue;
        const Asked a = it->second;
        if (a.kind == Asked::kCell) say(std::exchange(said, {}));
        asked_.erase(asked_.begin(), std::next(it));
        Said s;
        s.cell = a.id;
        s.error = cell_places(std::exchange(error_, {}));
        in_error_ = false;
        switch (a.kind) {
            case Asked::kHello: {
                s.kind = Said::kReady;
                const size_t nl = said.find('\n');
                s.text = said.substr(0, nl);
                if (nl != std::string::npos) s.pid = std::strtoll(said.c_str() + nl + 1, nullptr, 10);
                ended(&s);
                break;
            }
            case Asked::kCell:
                s.kind = Said::kDone;
                s.status = status;
                ended(&s);
                break;
            case Asked::kVars:
                s.kind = Said::kVariables;
                s.text = "name,type,shape,value\n";
                for (size_t from = 0, to; (to = said.find('\x1d', from)) != std::string::npos; from = to + 1) {
                    const std::vector<std::string_view> of = str_split(std::string_view(said).substr(from, to - from), '\x1f');
                    if (of.size() < 4) continue;
                    s.text += cell_csv(of[0]) + "," + cell_csv(of[1]) + "," + cell_csv(of[2]) + "," + cell_csv(cell_line(of[3])) + "\n";
                    ++s.count;
                }
                ended(&s);
                break;
        }
        out.push_back(std::move(s));
    }
}

std::string cell_places(std::string_view text) {
    static constexpr std::string_view kCell = "Cell In[";
    std::string out;
    size_t at = 0;
    const auto number = [&](size_t from) {
        size_t to = from;
        while (to < text.size() && text[to] >= '0' && text[to] <= '9') ++to;
        return to;
    };
    for (size_t f; (f = text.find(kCell, at)) != std::string_view::npos;) {
        const size_t shut = number(f + kCell.size());
        size_t end = shut;
        out += text.substr(at, shut - at);
        if (text.substr(shut).starts_with("]:")) {
            const size_t line = number(shut + 2);
            if (line > shut + 2) {
                out += "], line ";
                out += text.substr(shut + 2, line - shut - 2);
                end = line;
                const size_t column = text.substr(line).starts_with(":") ? number(line + 1) : line;
                if (column > line + 1) {
                    out += ", column ";
                    out += text.substr(line + 1, column - line - 1);
                    end = column;
                }
            }
        }
        at = end;
    }
    return out + std::string(text.substr(at));
}

}  // namespace blit
