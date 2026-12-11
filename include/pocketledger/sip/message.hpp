#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "pocketledger/domain/error.hpp"

namespace pocketledger::sip {

inline constexpr std::size_t kMaxHeaderBytes = 8U * 1024U;
inline constexpr std::size_t kMaxBodyBytes = 64U * 1024U;

struct CaseInsensitiveLess {
    bool operator()(const std::string& lhs, const std::string& rhs) const
        noexcept;
};

using Headers = std::map<std::string, std::string, CaseInsensitiveLess>;

struct Message {
    std::string method;
    std::string requestUri;
    std::string version;
    Headers headers;
    std::string body;

    std::optional<std::string> header(std::string_view name) const;
};

Result<Message> parse(std::string_view datagram);

struct FrameResult {
    std::vector<Message> messages;
    std::optional<Error> error;
};

class FrameBuffer {
  public:
    FrameResult feed(std::string_view bytes);
    std::size_t buffered() const noexcept;

  private:
    std::string buffer_;
};

}  // namespace pocketledger::sip
