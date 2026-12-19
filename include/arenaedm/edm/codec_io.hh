#pragma once

#include "arenaedm/error.hh"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace arenaedm {
namespace edm {
namespace codec_io {

using Buffer = std::vector<char>;

inline void write_bytes(Buffer & out, const void * data, std::size_t n) {
    const auto * bytes = static_cast<const char *>(data);
    out.insert(out.end(), bytes, bytes + n);
}

inline void write_u32(Buffer & out, std::uint32_t value) {
    write_bytes(out, &value, sizeof(value));
}

inline void write_string(Buffer & out, const std::string & value) {
    write_u32(out, static_cast<std::uint32_t>(value.size()));
    write_bytes(out, value.data(), value.size());
}

inline void read_bytes(const Buffer & in, std::size_t & pos, void * dest, std::size_t n) {
    if(pos + n > in.size()) {
        raise("memory codec: truncated buffer");
    }
    std::memcpy(dest, in.data() + pos, n);
    pos += n;
}

inline std::uint32_t read_u32(const Buffer & in, std::size_t & pos) {
    std::uint32_t value = 0;
    read_bytes(in, pos, &value, sizeof(value));
    return value;
}

inline std::string read_string(const Buffer & in, std::size_t & pos) {
    const auto n = read_u32(in, pos);
    std::string value(n, '\0');
    if(n) read_bytes(in, pos, &value[0], n);
    return value;
}

}  // namespace codec_io
}  // namespace edm
}  // namespace arenaedm
