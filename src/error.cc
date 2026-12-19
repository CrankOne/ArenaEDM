#include "arenaedm/error.hh"

#include <cstdarg>
#include <cstdio>
#include <vector>

namespace arenaedm {

Error::Error(const char * msg)
    : std::runtime_error(msg ? msg : "")
    {}

Error::Error(const std::string & msg)
    : std::runtime_error(msg)
    {}

void raise(const char * fmt, ...) {
    if(!fmt) {
        throw Error("ArenaEDM error");
    }
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    const int n = std::vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    if(n < 0) {
        va_end(ap2);
        throw Error(fmt);
    }
    std::vector<char> buf(static_cast<size_t>(n) + 1);
    std::vsnprintf(buf.data(), buf.size(), fmt, ap2);
    va_end(ap2);
    throw Error(buf.data());
}

}  // namespace arenaedm
