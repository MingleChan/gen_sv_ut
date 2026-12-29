#pragma once
#include "core/project_ir.hpp"
#include <optional>
namespace svut::ir::output_beats {
// Array order is the runtime F06 out_beat_idx; time is deliberately *not* an
// identity component. configuration.lat is the sole timing authority.
Json derive(const Json& doc,const Json& instruction);
void reflect(Json& doc);
void validate(const Json& doc,std::string_view source);
// A transient editor projection, never a second persisted timing authority.
Json editable(const Json& doc);
// Only the selected ordinal changes. Existing separators remain intact.
std::string replace_latency(std::string_view current,std::size_t ordinal,int target);
}
