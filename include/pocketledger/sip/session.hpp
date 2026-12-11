#pragma once

#include <chrono>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "pocketledger/sip/message.hpp"

namespace pocketledger::sip {

enum class State {
    Init,
    Ringing,
    Accepted,
    Established,
    Terminated,
};

std::string_view to_string(State state) noexcept;

struct Response {
    int status = 0;
    std::string reason;
    std::string callId;
    std::string fromTag;
    std::string toTag;
    std::string body;
};

struct Stats {
    std::size_t sessions = 0;
    std::size_t active = 0;
    std::size_t handled = 0;
    std::size_t rejected = 0;
};

class SessionManager {
  public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;
    using Duration = std::chrono::milliseconds;

    explicit SessionManager(Duration ringDelay = Duration{200},
                            Duration linger = Duration{32000},
                            Duration timeout = Duration{30000});

    std::vector<Response> handle(const Message& message, TimePoint now);
    std::vector<Response> poll(TimePoint now);

    std::optional<State> state(const std::string& callId,
                               const std::string& fromTag) const;
    std::optional<std::string> toTag(const std::string& callId,
                                     const std::string& fromTag) const;

    Stats stats() const;
    std::size_t swept() const noexcept;
    std::vector<std::string> drainTrace();

  private:
    struct DialogKey {
        std::string callId;
        std::string fromTag;
        std::string toTag;

        bool operator<(const DialogKey& other) const;
    };

    struct Session {
        DialogKey dialog;
        State state = State::Init;
        TimePoint lastSeen{};
        std::optional<TimePoint> acceptAt;
        std::optional<TimePoint> retransmitAt;
        std::optional<TimePoint> terminatedAt;
        Duration retransmitInterval{500};
        std::size_t retransmits = 0;
    };

    static constexpr Duration kT1{500};
    static constexpr Duration kMaxRetransmit{32000};

    Response response(int status, std::string reason,
                      const Session& session, std::string body = {}) const;
    Session* find(const Message& message);
    const Session* find(const Message& message) const;
    std::string dialogLabel(const Session& session) const;
    void trace(const Session& session, std::string_view event,
               State next) const;
    void trace(const Session& session, std::string_view event,
               std::string_view detail) const;
    void accept(Session& session, TimePoint now, std::vector<Response>& out);
    std::string toTagFor(std::size_t index) const;

    Duration ringDelay_;
    Duration linger_;
    Duration timeout_;
    std::map<DialogKey, Session> sessions_;
    mutable std::vector<std::string> trace_;
    std::size_t swept_ = 0;
    std::size_t handled_ = 0;
    std::size_t rejected_ = 0;
};

}  // namespace pocketledger::sip
