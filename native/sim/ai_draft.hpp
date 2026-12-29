#pragma once
#include <string>
#include <vector>
namespace svut::ai_draft {
// Local deterministic authoring aid. No network, model code or DUT oracle.
int cli(const std::vector<std::string>& args);
}
