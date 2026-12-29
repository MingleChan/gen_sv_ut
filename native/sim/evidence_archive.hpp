#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
namespace svut::evidence_bundle {
inline constexpr std::uint64_t archive_limit=128ull*1024*1024;
inline constexpr std::size_t entry_limit=10000;
using Images=std::map<std::string,std::string>;
// Cross-platform archive names: no absolute/drive/UNC, traversal, alternate
// data stream, reserved device, control or ambiguous case-insensitive alias.
bool safe_name(std::string_view);
bool path_linklike(const std::filesystem::path&);
enum class PathState { Regular, Missing, Unsafe };
PathState beneath_status(const std::filesystem::path&,std::string_view);
std::filesystem::path regular_beneath(const std::filesystem::path&,std::string_view);
std::string bounded_read(const std::filesystem::path&,std::size_t max);
void write_zip(const std::filesystem::path& output,const Images&);
}
