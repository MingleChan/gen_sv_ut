#pragma once
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace svut::sim {
namespace fs = std::filesystem;
using std::string;
using Args = std::vector<string>;
using EnvMap = std::map<string, string>;

int run(const Args& args);

int manifest(const Args& args);
int triage(const Args& args);
int execute(const Args& command, string* tail=nullptr);
// An empty fingerprint means that reuse cannot be justified.
string fingerprint(const fs::path& cwd, const Args& command);
string fingerprint(const fs::path& cwd, const Args& command, const EnvMap& extraEnv);
// Same verified source graph, without relying on a simulator executable.
// Strict canonical SV-only source closure for formal scenario artifact proof.
string scenario_build_key(const fs::path& cwd, const Args& command);
string source_fingerprint(const fs::path& cwd, const Args& command);
// R03/D08 frozen source-binding identity; exact pre-E02 existing semantics.
// It is neither a native compile key nor proof of a cache hit.
string reproduction_fingerprint(const fs::path& cwd,const Args& command);
// Read-only U04 observation; the existing cache fingerprint is unchanged.
struct SourceMaterial {
    std::map<fs::path,string> files, lists;
    std::set<fs::path> headers;
    std::vector<string> defines;
    bool complete=false;
};
SourceMaterial source_material(const fs::path& cwd,const Args& command,const EnvMap& extraEnv={});
fs::path resolve_tool(const fs::path& cwd,const string& command,const EnvMap& extraEnv={});
string executable_id(const fs::path& path);
bool stamp_matches(const fs::path& cwd, const string& key, const string& binaryId);
bool write_stamp(const fs::path& cwd, const string& key, const string& binaryId);
int compile(const Args& command);
int regress(const Args& args);
void report(const fs::path& folder);
}
