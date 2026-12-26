#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace svut::sim {
namespace fs = std::filesystem;
using std::string;
using Args = std::vector<string>;
using EnvMap = std::map<string, string>;

int run(const Args& args);
Args filelist_line(std::string_view line);
int manifest(const Args& args);
int triage(const Args& args);
int execute(const Args& command, string* tail=nullptr);
// An empty fingerprint means that reuse cannot be justified.
string fingerprint(const fs::path& cwd, const Args& command);
string fingerprint(const fs::path& cwd, const Args& command, const EnvMap& extraEnv);
// Same verified source graph, without relying on a simulator executable.
string source_fingerprint(const fs::path& cwd, const Args& command);
string executable_id(const fs::path& path);
bool stamp_matches(const fs::path& cwd, const string& key, const string& binaryId);
bool write_stamp(const fs::path& cwd, const string& key, const string& binaryId);
int compile(const Args& command);
int regress(const Args& args);
void report(const fs::path& folder);
}
