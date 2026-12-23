#include "rtlmodel.hpp"

#include <algorithm>
#include <utility>

namespace blit {

RtlExpr rtl_make(RtlExpr::Op op, std::vector<RtlExpr> kids) {
    RtlExpr e;
    e.op = op;
    if (!kids.empty()) e.line = kids[0].line, e.col = kids[0].col;
    e.kids = std::move(kids);
    return e;
}

RtlExpr rtl_equal(RtlExpr a, RtlExpr b, bool same) {
    if (a.op == RtlExpr::Op::kConst && b.op == RtlExpr::Op::kSignal) std::swap(a, b);
    if (a.op == RtlExpr::Op::kSignal && b.op == RtlExpr::Op::kConst && b.bit && !a.wide) {
        if (b.one == same) return a;
        std::vector<RtlExpr> kids;
        kids.push_back(std::move(a));
        RtlExpr e = rtl_make(RtlExpr::Op::kNot, std::move(kids));
        e.mark = "!";
        return e;
    }
    std::vector<RtlExpr> kids;
    kids.push_back(std::move(a)), kids.push_back(std::move(b));
    RtlExpr e = rtl_make(RtlExpr::Op::kOther, std::move(kids));
    e.mark = same ? "==" : "!=";
    return e;
}

bool rtl_reads_signal(const RtlExpr& e) { return e.op == RtlExpr::Op::kSignal || std::ranges::any_of(e.kids, rtl_reads_signal); }

void rtl_join_ifs(std::vector<RtlStmt>* body) {
    for (RtlStmt& s : *body) {
        for (RtlArm& a : s.arms) rtl_join_ifs(&a.body);
        if (s.kind != RtlStmt::Kind::kIf || s.arms.empty() || !s.arms.back().when.empty()) continue;
        std::vector<RtlStmt>& last = s.arms.back().body;
        if (last.size() != 1 || last[0].kind != RtlStmt::Kind::kIf) continue;
        std::vector<RtlArm> inner = std::move(last[0].arms);
        s.arms.pop_back();
        for (RtlArm& a : inner) s.arms.push_back(std::move(a));
    }
}

}  // namespace blit
