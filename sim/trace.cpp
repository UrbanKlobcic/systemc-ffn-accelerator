#include "trace.hpp"
#include <algorithm>
#include <iomanip>
#include <ostream>

namespace {
void write_label(std::ostream& out, const std::string& label) {
    if (label.find_first_of(",\"\r\n") == std::string::npos) {
        out << label;
    } else {
        out << std::quoted(label, '"', '"');
    }
}
} // namespace

void CycleTrace::write_csv(std::ostream& out) const {
    // Overlapping operations finish in a different order than they start.
    auto sorted = intervals_;
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        return a.start_cycle < b.start_cycle;
    });
    out << "start_cycle,end_cycle,resource,action,id,first_feature,feature_count,"
           "first_row,row_count,bytes,byte_address\n";
    for (const auto& row : sorted) {
        out << row.start_cycle << ',' << row.end_cycle << ',';
        write_label(out, row.resource);
        out << ',';
        write_label(out, row.action);
        out << ',' << row.id;
        for (auto field : {row.tile.first_feature, row.tile.feature_count, row.tile.first_row,
                           row.tile.row_count, row.bytes, row.byte_address}) {
            out << ',';
            if (field) out << *field;
        }
        out << '\n';
    }
}
