#include "core/project.hpp"

#include <algorithm>
#include <ostream>
#include <unordered_map>

namespace svut {
namespace {
using std::size_t;
using std::string_view;
using Lines = std::vector<string_view>;

Lines lines(string_view text) {
    Lines result;
    while (!text.empty()) {
        const auto nl = text.find('\n');
        const auto length = nl == string_view::npos ? text.size() : nl + 1;
        result.push_back(text.substr(0, length));
        text.remove_prefix(length);
    }
    return result;
}

struct Block { size_t a, b, count; };
struct Range { size_t lo, hi, start, stop; };

// Match the reference's SequenceMatcher: first longest contiguous run,
// then solve the two remaining ranges. Common lines extend a match but
// cannot anchor it in large inputs. Use a worklist, not recursive calls.
std::vector<Block> matching_blocks(const Lines& a, const Lines& b) {
    std::unordered_map<string_view, std::vector<size_t>> index;
    for (size_t j = 0; j < b.size(); ++j) index[b[j]].push_back(j);
    if (b.size() >= 200) {
        for (auto& [_, positions] : index)
            if (positions.size() > b.size() / 100 + 1) positions.clear();
    }
    std::vector<Range> pending{{0, a.size(), 0, b.size()}};
    std::vector<Block> matches;
    std::vector<size_t> length(b.size() + 1), row(b.size() + 1);
    size_t epoch = 0;
    while (!pending.empty()) {
        const auto [lo, hi, start, stop] = pending.back();
        pending.pop_back();
        Block best{lo, start, 0};
        ++epoch;
        for (size_t i = lo; i < hi; ++i) {
            ++epoch;
            const auto found = index.find(a[i]);
            if (found == index.end()) continue;
            const auto& positions = found->second;
            const auto first = std::lower_bound(positions.begin(), positions.end(), start);
            auto last = std::lower_bound(first, positions.end(), stop);
            // Descending order keeps the previous row's j-1 available.
            while (last != first) {
                const auto j = *--last;
                const auto n = length[j+1] = row[j] == epoch - 1 ? length[j] + 1 : 1;
                row[j+1] = epoch;
                if (n > best.count || (n == best.count && best.a == i + 1 - n))
                    best = {i + 1 - n, j + 1 - n, n};
            }
        }
        while (best.a > lo && best.b > start && a[best.a-1] == b[best.b-1]) {
            --best.a; --best.b; ++best.count;
        }
        while (best.a + best.count < hi && best.b + best.count < stop &&
               a[best.a + best.count] == b[best.b + best.count]) ++best.count;
        if (!best.count) continue;
        matches.push_back(best);
        if (lo < best.a && start < best.b) pending.push_back({lo, best.a, start, best.b});
        if (best.a + best.count < hi && best.b + best.count < stop)
            pending.push_back({best.a + best.count, hi, best.b + best.count, stop});
    }
    std::sort(matches.begin(), matches.end(), [](auto x, auto y) { return x.a < y.a; });
    matches.push_back({a.size(), b.size(), 0});
    return matches;
}

std::string range(size_t start, size_t end) {
    const auto n = end - start;
    auto text = std::to_string(start + (n != 0));
    if (n != 1) text += "," + std::to_string(n);
    return text;
}
} // namespace

std::vector<DiffRange> diff_ranges(string_view old_text,string_view new_text){
    if(old_text==new_text)return {};
    const auto a=lines(old_text), b=lines(new_text);
    std::vector<DiffRange> changes;
    size_t i=0,j=0;
    for(const auto& block:matching_blocks(a,b)){
        if(i!=block.a||j!=block.b)changes.push_back({i,block.a,j,block.b});
        i=block.a+block.count;j=block.b+block.count;
    }
    return changes;
}
void unified_diff(std::ostream& out, string_view old_text, string_view new_text,
                  const std::string& old_name, const std::string& new_name) {
    if (old_text == new_text) return;
    const auto a = lines(old_text), b = lines(new_text);
    std::vector<Range> changes;
    size_t i = 0, j = 0;
    for (const auto& block : matching_blocks(a, b)) {
        if (i != block.a || j != block.b) changes.push_back({i, block.a, j, block.b});
        i = block.a + block.count;
        j = block.b + block.count;
    }
    out << "--- " << old_name << "\n+++ " << new_name << '\n';
    constexpr size_t context = 3;
    for (size_t first = 0; first < changes.size();) {
        auto last = first;
        while (last + 1 < changes.size() && changes[last+1].lo - changes[last].hi <= 2*context) ++last;
        const auto prefix = std::min(context, changes[first].lo);
        const auto suffix = std::min(context, a.size() - changes[last].hi);
        auto pos = changes[first].lo - prefix;
        const auto end = changes[last].hi + suffix;
        out << "@@ -" << range(pos, end) << " +" <<
            range(changes[first].start - prefix, changes[last].stop + suffix) << " @@\n";
        for (; first <= last; ++first) {
            const auto& r = changes[first];
            while (pos < r.lo) out << ' ' << a[pos++];
            while (pos < r.hi) out << '-' << a[pos++];
            for (auto line = r.start; line < r.stop; ++line) out << '+' << b[line];
        }
        while (pos < end) out << ' ' << a[pos++];
    }
}
} // namespace svut
