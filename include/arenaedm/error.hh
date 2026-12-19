#pragma once

#include <stdexcept>
#include <string>

namespace arenaedm {

/// Base runtime error for ArenaEDM.
///
/// Messages are formatted with snprintf(). There is no logging facility.
class Error : public std::runtime_error {
public:
    explicit Error(const char * msg);
    explicit Error(const std::string & msg);
};

/// Format a message with snprintf() and throw arenaedm::Error.
[[noreturn]] void raise(const char * fmt, ...);

}  // namespace arenaedm

#define _M_arenaedm_raise(...) ::arenaedm::raise(__VA_ARGS__)
