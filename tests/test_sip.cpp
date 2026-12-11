#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include "pocketledger/sip/message.hpp"

namespace {

using namespace pocketledger;
using namespace pocketledger::sip;

std::string invite(std::string callId = "call-1",
                   std::string fromTag = "a1",
                   std::string body = {}) {
    return "INVITE sip:bob@127.0.0.1 SIP/2.0\r\n"
           "Via: SIP/2.0/UDP 127.0.0.1:5070;branch=z9hG4bK-1\r\n"
           "From: <sip:alice@127.0.0.1>;tag=" +
           fromTag +
           "\r\n"
           "To: <sip:bob@127.0.0.1>\r\n"
           "Call-ID: " +
           callId +
           "\r\n"
           "CSeq: 1 INVITE\r\n"
           "Content-Length: " +
           std::to_string(body.size()) + "\r\n\r\n" + body;
}

std::string replaceHeader(std::string message, const std::string& name,
                          const std::string& replacement) {
    const auto start = message.find(name + ":");
    if (start == std::string::npos) {
        return message;
    }
    const auto end = message.find("\r\n", start);
    return message.replace(start, end - start, replacement);
}

TEST(SipParse, ValidInviteExposesMandatoryHeaders) {
    const auto parsed = parse(invite("call-42", "a1", "hello"));
    ASSERT_TRUE(std::holds_alternative<Message>(parsed));
    const Message& message = std::get<Message>(parsed);

    EXPECT_EQ(message.method, "INVITE");
    EXPECT_EQ(message.requestUri, "sip:bob@127.0.0.1");
    EXPECT_EQ(message.version, "SIP/2.0");
    ASSERT_TRUE(message.header("call-id").has_value());
    EXPECT_EQ(*message.header("Call-ID"), "call-42");
    EXPECT_EQ(*message.header("from"), "<sip:alice@127.0.0.1>;tag=a1");
    EXPECT_EQ(*message.header("Content-Length"), "5");
    EXPECT_EQ(message.body, "hello");
}

TEST(SipParse, RejectsMalformedMessages) {
    EXPECT_TRUE(std::holds_alternative<Error>(parse("")));

    std::string missingCallId = invite();
    missingCallId = replaceHeader(missingCallId, "Call-ID", "X-Call-ID: call-1");
    EXPECT_TRUE(std::holds_alternative<Error>(parse(missingCallId)));

    std::string negative = invite();
    negative = replaceHeader(negative, "Content-Length", "Content-Length: -1");
    EXPECT_TRUE(std::holds_alternative<Error>(parse(negative)));

    std::string text = invite();
    text = replaceHeader(text, "Content-Length", "Content-Length: abc");
    EXPECT_TRUE(std::holds_alternative<Error>(parse(text)));

    std::string oversizedBody = invite();
    oversizedBody = replaceHeader(oversizedBody, "Content-Length",
                                  "Content-Length: 65537");
    EXPECT_TRUE(std::holds_alternative<Error>(parse(oversizedBody)));

    std::string oversizedHeader =
        "INVITE sip:bob@127.0.0.1 SIP/2.0\r\nX: " + std::string(9000, 'a') +
        "\r\n\r\n";
    EXPECT_TRUE(std::holds_alternative<Error>(parse(oversizedHeader)));
}

TEST(SipFraming, ReassemblesSplitMessages) {
    const std::string first = invite("call-split");
    const std::string second = invite("call-sticky");

    FrameBuffer buffer;
    auto result = buffer.feed(std::string_view{first}.substr(0, 12));
    EXPECT_TRUE(result.messages.empty());
    ASSERT_FALSE(result.error.has_value());

    result = buffer.feed(std::string_view{first}.substr(12));
    ASSERT_EQ(result.messages.size(), 1U);
    EXPECT_EQ(result.messages.front().method, "INVITE");

    result = buffer.feed(first + second);
    ASSERT_EQ(result.messages.size(), 2U);
    EXPECT_EQ(*result.messages[0].header("Call-ID"), "call-split");
    EXPECT_EQ(*result.messages[1].header("Call-ID"), "call-sticky");
}

TEST(SipFraming, WaitsForBodyAndOwnsMessageData) {
    const std::string body(100, 'x');
    const std::string message = invite("call-body", "a1", body);
    const std::size_t split = message.size() - 50;

    FrameBuffer buffer;
    auto result = buffer.feed(std::string_view{message}.substr(0, split));
    EXPECT_TRUE(result.messages.empty());

    result = buffer.feed(std::string_view{message}.substr(split));
    ASSERT_EQ(result.messages.size(), 1U);
    const std::string owned = result.messages.front().body;
    EXPECT_EQ(owned, body);

    result = buffer.feed(invite("call-next"));
    ASSERT_EQ(result.messages.size(), 1U);
    EXPECT_EQ(result.messages.front().body, "");
    EXPECT_EQ(owned, body);
}

TEST(SipFraming, RejectsOversizedHeaderWithoutTerminator) {
    FrameBuffer buffer;
    auto result = buffer.feed(std::string(kMaxHeaderBytes + 1, 'a'));
    ASSERT_TRUE(result.error.has_value());
    EXPECT_EQ(result.error->code, ErrorCode::InvalidState);
    EXPECT_EQ(buffer.buffered(), 0U);
}

}  // namespace
