#include "core/project.hpp"
#include "third_party/picosha2.h"
#include <array>
#include <fstream>

#if !defined(SVUT_PORTABLE_SHA) && defined(__x86_64__) && defined(__GNUC__) && !defined(_MSC_VER)
#include <cpuid.h>
#include "third_party/sha256-x86.h"
#define SVUT_X86_SHA
#endif

namespace svut {
namespace {
using picosha2::byte_t;
using picosha2::word_t;

void portable(word_t* state, const byte_t* data, word_t bytes) {
    for (word_t i = 0; i < bytes; i += 64)
        picosha2::detail::hash256_block(state, data + i, data + i + 64);
}

auto compressor() -> decltype(&portable) {
#ifdef SVUT_X86_SHA
    unsigned a, b, c, d;
    if (__builtin_cpu_supports("ssse3") && __builtin_cpu_supports("sse4.1") &&
        __get_cpuid_count(7, 0, &a, &b, &c, &d) && (b & bit_SHA))
        return sha256_process_x86;
#endif
    return portable;
}

// Only the last chunk may have a partial block.
void append(picosha2::hash256_one_by_one& hash, std::string_view bytes) {
    static const auto compress = compressor();
    while (bytes.size() >= 64) {
        const auto blocks = std::min<std::size_t>(bytes.size() / 64, 1u << 24);
        const auto count = static_cast<word_t>(blocks * 64);
        hash.process_blocks(reinterpret_cast<const byte_t*>(bytes.data()), count, compress);
        bytes.remove_prefix(count);
    }
    if (!bytes.empty()) hash.process(bytes.begin(), bytes.end());
}
} // namespace

std::string sha256(std::string_view bytes) {
    picosha2::hash256_one_by_one hash;
    append(hash, bytes);
    hash.finish();
    return picosha2::get_hash_hex_string(hash);
}

std::string sha256_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("Cannot read file for digest");
    picosha2::hash256_one_by_one hash;
    std::array<char, 64 * 1024> buffer;
    for (;;) {
        stream.read(buffer.data(), buffer.size());
        append(hash, {buffer.data(), static_cast<std::size_t>(stream.gcount())});
        if (stream.bad() || (stream.fail() && !stream.eof()))
            throw std::runtime_error("Cannot complete file digest");
        if (stream.eof()) break;
    }
    hash.finish();
    return picosha2::get_hash_hex_string(hash);
}
} // namespace svut
