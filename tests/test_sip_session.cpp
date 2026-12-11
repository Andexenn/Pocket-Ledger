#include <chrono>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include "pocketledger/sip/session.hpp"

namespace {

using namespace pocketledger;
using namespace pocketledger::sip;
using namespace std::chrono_literals;

Message request(std::string method, std::string callId = "call-1",
                std::string fromTag = "a1", std::string toTag = {},
                std::string body = {}) {
    std::string to = "<sip:bob@127.0.0.1>";
    if (!toTag.empty()) {
        to += ";tag=" + toTag;
    }
    std::string message =
        method + " sip:bob@127.0.0.1 SIP/2.0\r\n"
                 "Via: SIP/2.0/UDP 127.0.0.1:5070;branch=z9hG4bK-1\r\n"
                 "From: <sip:alice@127.0.0.1>;tag=" +
        fromTag +
        "\r\n"
        "To: " +
        to +
        "\r\n"
        "Call-ID: " +
        callId +
        "\r\n"
        "CSeq: 1 " + method +
        "\r\n"
        "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;

    const auto parsed = parse(message);
    if (!std::holds_alternative<Message>(parsed)) {
        throw std::runtime_error("test SIP request is malformed");
    }
    return std::get<Message>(parsed);
}

std::vector<int> codes(const std::vector<Response>& responses) {
    std::vector<int> result;
    for (const auto& response : responses) {
        result.push_back(response.status);
    }
    return result;
}

TEST(SipSession, FullCallFlowProducesExpectedTransitions) {
    SessionManager manager(0ms);
    const auto now = SessionManager::Clock::now();

    const auto invite = manager.handle(request("INVITE"), now);
    EXPECT_EQ(codes(invite), (std::vector<int>{100, 180, 200}));
    ASSERT_FALSE(invite.back().toTag.empty());
    EXPECT_EQ(manager.state("call-1", "a1"), State::Accepted);

    const std::string toTag = invite.back().toTag;
    EXPECT_TRUE(manager.handle(request("ACK", "call-1", "a1", toTag), now)
                    .empty());
    EXPECT_EQ(manager.state("call-1", "a1"), State::Established);

    const auto bye =
        manager.handle(request("BYE", "call-1", "a1", toTag), now);
    ASSERT_EQ(bye.size(), 1U);
    EXPECT_EQ(bye.front().status, 200);
    EXPECT_EQ(manager.state("call-1", "a1"), State::Terminated);

    const auto trace = manager.drainTrace();
    ASSERT_GE(trace.size(), 4U);
    EXPECT_NE(trace[0].find("INVITE -> RINGING"), std::string::npos);
    EXPECT_NE(trace[1].find("200 OK -> ACCEPTED"), std::string::npos);
    EXPECT_NE(trace[2].find("ACK -> ESTABLISHED"), std::string::npos);
    EXPECT_NE(trace[3].find("BYE -> TERMINATED"), std::string::npos);
}

TEST(SipSession, AckNeverReceivesAResponse) {
    SessionManager manager(0ms);
    const auto now = SessionManager::Clock::now();

    EXPECT_TRUE(manager.handle(request("ACK"), now).empty());

    const auto invite = manager.handle(request("INVITE"), now);
    const std::string toTag = invite.back().toTag;
    EXPECT_TRUE(manager.handle(request("ACK", "call-1", "a1", toTag), now)
                    .empty());
    EXPECT_TRUE(manager.handle(request("ACK", "call-1", "a1", toTag), now)
                    .empty());
    EXPECT_TRUE(manager.handle(request("ACK", "unknown", "a1", "x"), now)
                    .empty());
}

TEST(SipSession, CancelDuringRingingReturns200And487) {
    SessionManager manager(1000ms);
    const auto now = SessionManager::Clock::now();

    const auto invite = manager.handle(request("INVITE"), now);
    EXPECT_EQ(codes(invite), (std::vector<int>{100, 180}));
    const std::string toTag = invite.back().toTag;

    const auto cancel =
        manager.handle(request("CANCEL", "call-1", "a1", toTag), now);
    EXPECT_EQ(codes(cancel), (std::vector<int>{200, 487}));
    EXPECT_EQ(manager.state("call-1", "a1"), State::Terminated);

    SessionManager accepted(0ms);
    const auto acceptedInvite = accepted.handle(request("INVITE"), now);
    const std::string acceptedTag = acceptedInvite.back().toTag;
    const auto late =
        accepted.handle(request("CANCEL", "call-1", "a1", acceptedTag), now);
    ASSERT_EQ(late.size(), 1U);
    EXPECT_EQ(late.front().status, 481);
    EXPECT_EQ(accepted.state("call-1", "a1"), State::Accepted);
}

TEST(SipSession, ReInviteKeepsEstablishedAndRefreshesLiveness) {
    SessionManager manager(0ms, 32000ms, 1000ms);
    const auto now = SessionManager::Clock::now();

    const auto invite = manager.handle(request("INVITE"), now);
    const std::string tag = invite.back().toTag;
    manager.handle(request("ACK", "call-1", "a1", tag), now);
    ASSERT_EQ(manager.state("call-1", "a1"), State::Established);

    const auto again =
        manager.handle(request("INVITE", "call-1", "a1", tag), now + 500ms);
    ASSERT_EQ(again.size(), 1U);
    EXPECT_EQ(again.front().status, 200);
    EXPECT_EQ(manager.state("call-1", "a1"), State::Established);
    manager.handle(request("ACK", "call-1", "a1", tag), now + 500ms);

    EXPECT_TRUE(manager.poll(now + 1200ms).empty());
    manager.poll(now + 1600ms);
    EXPECT_EQ(manager.state("call-1", "a1"), State::Terminated);
}

TEST(SipSession, SameCallIdWithDifferentFromTagIsTwoDialogs) {
    SessionManager manager(0ms);
    const auto now = SessionManager::Clock::now();

    const auto first = manager.handle(request("INVITE", "shared", "a1"), now);
    const auto second = manager.handle(request("INVITE", "shared", "a2"), now);

    EXPECT_NE(first.back().toTag, second.back().toTag);
    EXPECT_EQ(manager.stats().handled, 2U);
    EXPECT_EQ(manager.stats().active, 2U);
    ASSERT_TRUE(manager.toTag("shared", "a1").has_value());
    ASSERT_TRUE(manager.toTag("shared", "a2").has_value());
}

TEST(SipSession, RetransmitsTwoHundredUntilAck) {
    SessionManager manager(0ms);
    const auto now = SessionManager::Clock::now();

    const auto invite = manager.handle(request("INVITE"), now);
    const std::string tag = invite.back().toTag;

    auto retransmit = manager.poll(now + 500ms);
    ASSERT_EQ(retransmit.size(), 1U);
    EXPECT_EQ(retransmit.front().status, 200);
    EXPECT_TRUE(manager.poll(now + 1499ms).empty());

    retransmit = manager.poll(now + 1500ms);
    ASSERT_EQ(retransmit.size(), 1U);
    EXPECT_EQ(retransmit.front().status, 200);

    manager.handle(request("ACK", "call-1", "a1", tag), now + 1500ms);
    EXPECT_TRUE(manager.poll(now + 10000ms).empty());
}

TEST(SipSession, TimeoutTerminatesAndLingerSweeps) {
    SessionManager manager(0ms, 1000ms, 100ms);
    const auto now = SessionManager::Clock::now();

    manager.handle(request("INVITE"), now);
    manager.poll(now + 100ms);
    EXPECT_EQ(manager.state("call-1", "a1"), State::Terminated);

    manager.poll(now + 1099ms);
    EXPECT_EQ(manager.swept(), 0U);
    manager.poll(now + 1100ms);
    EXPECT_EQ(manager.swept(), 1U);
    EXPECT_EQ(manager.state("call-1", "a1"), std::nullopt);
}

TEST(SipSession, OptionsReturnsStats) {
    SessionManager manager(0ms);
    const auto now = SessionManager::Clock::now();
    manager.handle(request("INVITE"), now);

    const auto options = manager.handle(request("OPTIONS"), now);
    ASSERT_EQ(options.size(), 1U);
    EXPECT_EQ(options.front().status, 200);
    EXPECT_NE(options.front().body.find("sessions=1"), std::string::npos);
    EXPECT_NE(options.front().body.find("handled=1"), std::string::npos);
    EXPECT_NE(options.front().body.find("active=1"), std::string::npos);
}

}  // namespace
