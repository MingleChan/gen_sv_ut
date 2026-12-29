#include "core/workbench/detail.hpp"
#include "core/workbench/graph.hpp"
#include "core/project_ir.hpp"

namespace svut::wb {
J document(const string& raw) {
    vector<Names> keys;
    auto j=J::parse(raw,[&](int depth, J::parse_event_t event, J& v) {
        using Event=J::parse_event_t;
        if (depth>128) fail("Excessive JSON nesting");
        if (event==Event::object_start) keys.emplace_back();
        if (event==Event::object_end) keys.pop_back();
        if (event==Event::key && !keys.back().insert(v.get<string>()).second) fail("Duplicate JSON key");
        return true;
    });
    if (!j.is_object()) fail("Expected a JSON object");
    return j;
}

int schema(const J& cfg) {
    auto version=cfg.find("sync_version");
    if (version==cfg.end()) return 0;
    if (!version->is_number_integer() || *version<0 || *version>0x7fffffff)
        fail("Invalid workbench schema version");
    return version->get<int>();
}
void legacy_schema(const J& cfg) {
    if (schema(cfg)>4 || cfg.contains("layout"))
        fail("Unsupported newer workbench schema; legacy writes are disabled");
}
} // namespace svut::wb

namespace svut {
void require_legacy_workbench_schema(ProjectTree& tree) {
    if(tree.bytes(ir::filename))
        throw std::runtime_error("Canonical project IR exists; legacy regeneration is disabled. Review the IR instead.");
    if (auto raw=tree.text(wb::config)) wb::legacy_schema(wb::document(*raw));
}
} // namespace svut
