#pragma once
#include "third_party/json.hpp"
#include <filesystem>
#include <string>
#include <vector>
namespace svut::ai_privacy {
using J=nlohmann::json;
// Private create-only preview; exact outbound bytes returned to reviewer.
J plan(const std::filesystem::path& project,const std::filesystem::path& policy,
       const std::filesystem::path& request,const std::filesystem::path& new_session);
// The approved digest is single-use; never automatically execute/retry.
J send(const std::filesystem::path& session,std::string_view approval,std::string_view ephemeral_bearer={});
J cancel(const std::filesystem::path& session);
J verify(const std::filesystem::path& session);
int cli(const std::vector<std::string>& args);
}
