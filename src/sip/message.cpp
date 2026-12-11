#include "pocketledger/sip/message.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <string>
#include <string_view>
#include <utility>

namespace pocketledger::sip {
namespace {

std::string lower(std::string_view value) {
    std::string result;
    result.reserve(value.size());
    for (const char character : value) {
        result.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(character))));
    }
    return result;
}

std::string trim(std::string_view value) {
    const auto first = value.find_first_not_of(" \t");
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = value.find_last_not_of(" \t");
    return std::string{value.substr(first, last - first + 1)};
}

Error malformed(std::string message) {
    return Error{ErrorCode::InvalidState, std::move(message)};
}

Result<std::size_t> parseLength(std::string_view value) {
    const std::string text = trim(value);
    if (text.empty()) {
        return malformed("Content-Length is empty");
    }
    for (const char character : text) {
        if (character < '0' || character > '9') {
            return malformed("Content-Length must be a non-negative integer");
        }
    }

    std::size_t length = 0;
    const auto [end, error] = std::from_chars(
        text.data(), text.data() + text.size(), length);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return malformed("Content-Length is not a valid number");
    }
    if (length > kMaxBodyBytes) {
        return malformed("Content-Length exceeds 64 KiB");
    }
    return length;
}

Result<std::size_t> contentLengthFromHeader(std::string_view header) {
    std::size_t lineStart = 0;
    while (lineStart < header.size()) {
        const auto lineEnd = header.find("\r\n", lineStart);
        const auto end = lineEnd == std::string_view::npos
                             ? header.size()
                             : lineEnd;
        const auto line = header.substr(lineStart, end - lineStart);
        const auto colon = line.find(':');
        if (colon != std::string_view::npos &&
            lower(trim(line.substr(0, colon))) == "content-length") {
            return parseLength(line.substr(colon + 1));
        }
        if (lineEnd == std::string_view::npos) {
            break;
        }
        lineStart = lineEnd + 2;
    }
    return malformed("Content-Length is required");
}

bool allowedMethod(std::string_view method) {
    return method == "INVITE" || method == "ACK" || method == "BYE" ||
           method == "CANCEL" || method == "OPTIONS";
}

}  // namespace

bool CaseInsensitiveLess::operator()(const std::string& lhs,
                                     const std::string& rhs) const noexcept {
    return std::lexicographical_compare(
        lhs.begin(), lhs.end(), rhs.begin(), rhs.end(),
        [](char left, char right) {
            return std::tolower(static_cast<unsigned char>(left)) <
                   std::tolower(static_cast<unsigned char>(right));
        });
}

std::optional<std::string> Message::header(std::string_view name) const {
    const auto found = headers.find(std::string{name});
    if (found == headers.end()) {
        return std::nullopt;
    }
    return found->second;
}

Result<Message> parse(std::string_view datagram) {
    if (datagram.empty()) {
        return malformed("empty datagram");
    }

    const auto headerEnd = datagram.find("\r\n\r\n");
    if (headerEnd == std::string_view::npos) {
        return malformed("missing header terminator");
    }
    const std::size_t headerBytes = headerEnd + 4;
    if (headerBytes > kMaxHeaderBytes) {
        return malformed("header exceeds 8 KiB");
    }

    const auto startLineEnd = datagram.find("\r\n");
    if (startLineEnd == std::string_view::npos || startLineEnd > headerEnd) {
        return malformed("missing start line");
    }

    const std::string_view startLine = datagram.substr(0, startLineEnd);
    const auto firstSpace = startLine.find(' ');
    const auto secondSpace =
        firstSpace == std::string_view::npos
            ? std::string_view::npos
            : startLine.find(' ', firstSpace + 1);
    if (firstSpace == std::string_view::npos ||
        secondSpace == std::string_view::npos ||
        startLine.find(' ', secondSpace + 1) != std::string_view::npos) {
        return malformed("malformed start line");
    }

    Message message;
    message.method = std::string{startLine.substr(0, firstSpace)};
    message.requestUri = std::string{
        startLine.substr(firstSpace + 1, secondSpace - firstSpace - 1)};
    message.version = std::string{startLine.substr(secondSpace + 1)};
    if (!allowedMethod(message.method)) {
        return malformed("unsupported SIP method");
    }
    if (message.version != "SIP/2.0") {
        return malformed("unsupported SIP version");
    }

    std::size_t lineStart = startLineEnd + 2;
    while (lineStart < headerEnd) {
        const auto lineEnd = datagram.find("\r\n", lineStart);
        const auto end = std::min(lineEnd, headerEnd);
        const std::string_view line = datagram.substr(lineStart, end - lineStart);
        const auto colon = line.find(':');
        if (colon == std::string_view::npos) {
            return malformed("malformed header line");
        }
        const std::string name = trim(line.substr(0, colon));
        const std::string value = trim(line.substr(colon + 1));
        if (name.empty()) {
            return malformed("empty header name");
        }
        message.headers[name] = value;
        if (lineEnd == std::string_view::npos || lineEnd >= headerEnd) {
            break;
        }
        lineStart = lineEnd + 2;
    }

    for (const std::string_view required :
         {"Call-ID", "CSeq", "From", "To", "Content-Length"}) {
        const auto found = message.headers.find(std::string{required});
        if (found == message.headers.end() || found->second.empty()) {
            return malformed(std::string{required} + " is required");
        }
    }

    const auto length = parseLength(*message.header("Content-Length"));
    if (const auto* error = std::get_if<Error>(&length)) {
        return *error;
    }
    const std::size_t bodyLength = std::get<std::size_t>(length);
    if (datagram.size() != headerBytes + bodyLength) {
        return malformed("message length does not match Content-Length");
    }

    message.body = std::string{datagram.substr(headerBytes, bodyLength)};
    return message;
}

FrameResult FrameBuffer::feed(std::string_view bytes) {
    buffer_.append(bytes);
    FrameResult result;

    while (!buffer_.empty()) {
        const auto headerEnd = buffer_.find("\r\n\r\n");
        if (headerEnd == std::string::npos) {
            if (buffer_.size() > kMaxHeaderBytes) {
                result.error = malformed("header exceeds 8 KiB");
                buffer_.clear();
            }
            return result;
        }

        const std::size_t headerBytes = headerEnd + 4;
        if (headerBytes > kMaxHeaderBytes) {
            result.error = malformed("header exceeds 8 KiB");
            buffer_.clear();
            return result;
        }

        const auto length = contentLengthFromHeader(
            std::string_view{buffer_}.substr(0, headerEnd));
        if (const auto* error = std::get_if<Error>(&length)) {
            result.error = *error;
            buffer_.clear();
            return result;
        }

        const std::size_t total = headerBytes + std::get<std::size_t>(length);
        if (buffer_.size() < total) {
            return result;
        }

        auto message = parse(std::string_view{buffer_}.substr(0, total));
        if (const auto* error = std::get_if<Error>(&message)) {
            result.error = *error;
            buffer_.clear();
            return result;
        }
        result.messages.push_back(std::get<Message>(std::move(message)));
        buffer_.erase(0, total);
    }
    return result;
}

std::size_t FrameBuffer::buffered() const noexcept { return buffer_.size(); }

}  // namespace pocketledger::sip
