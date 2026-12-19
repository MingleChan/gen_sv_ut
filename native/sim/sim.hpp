#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace svut::sim {
namespace fs = std::filesystem;
using std::string;
using Args = std::vector<string>;

int run(const Args& args);
int execute(const Args& command, string* tail=nullptr);
// An empty fingerprint means that reuse cannot be justified.
string fingerprint(const fs::path& cwd, const Args& command);
string executable_id(const fs::path& path);
int compile(const Args& command);
int regress(const Args& args);
void report(const fs::path& folder);
}
