#include "pocketledger/sip/session.hpp"

#include <algorithm>
#include <sstream>
#include <utility>

namespace pocketledger::sip {
namespace {

std::string header(const Message& message, std::string_view name) {
    const auto value = message.header(name);
    return value ? *value : std::string{};
}

std::string tag(std::string_view value) {
    const auto position = value.find(";tag=");
    if (position == std::string_view::npos) {
        return {};
    }
    const auto start = position + 5;
    const auto end = value.find(';', start);
    return std::string{value.substr(start, end - start)};
}

std::string reasonFor(int status) {
    switch (status) {
        case 100:
            return "Trying";
        case 180:
            return "Ringing";
        case 200:
            return "OK";
        case 400:
            return "Bad Request";
        case 481:
            return "Call/Transaction Does Not Exist";
        case 487:
            return "Request Terminated";
        default:
            return "Unknown";
    }
}

}  // namespace

std::string_view to_string(State state) noexcept {
    switch (state) {
        case State::Init:
            return "INIT";
        case State::Ringing:
            return "RINGING";
        case State::Accepted:
            return "ACCEPTED";
        case State::Established:
            return "ESTABLISHED";
        case State::Terminated:
            return "TERMINATED";
    }
    return "UNKNOWN";
}

bool SessionManager::DialogKey::operator<(const DialogKey& other) const {
    if (callId != other.callId) {
        return callId < other.callId;
    }
    if (fromTag != other.fromTag) {
        return fromTag < other.fromTag;
    }
    return toTag < other.toTag;
}

SessionManager::SessionManager(Duration ringDelay, Duration linger,
                               Duration timeout)
    : ringDelay_(ringDelay), linger_(linger), timeout_(timeout) {}

std::string SessionManager::toTagFor(std::size_t index) const {
    return "srv-" + std::to_string(index);
}

Response SessionManager::response(int status, std::string reason,
                                  const Session& session,
                                  std::string body) const {
    Response response;
    response.status = status;
    response.reason = std::move(reason);
    response.callId = session.dialog.callId;
    response.fromTag = session.dialog.fromTag;
    response.toTag = status == 100 ? "" : session.dialog.toTag;
    response.body = std::move(body);
    return response;
}

std::string SessionManager::dialogLabel(const Session& session) const {
    return "[" + session.dialog.callId + "|" + session.dialog.fromTag + "|" +
           session.dialog.toTag + "]";
}

void SessionManager::trace(const Session& session, std::string_view event,
                           State next) const {
    trace_.push_back(dialogLabel(session) + " " + std::string{event} + " -> " +
                     std::string{to_string(next)});
}

void SessionManager::trace(const Session& session, std::string_view event,
                           std::string_view detail) const {
    trace_.push_back(dialogLabel(session) + " " + std::string{event} + " -> " +
                     std::string{detail});
}

SessionManager::Session* SessionManager::find(const Message& message) {
    const std::string callId = header(message, "Call-ID");
    const std::string fromTag = tag(header(message, "From"));
    const std::string toTag = tag(header(message, "To"));
    for (auto& [key, session] : sessions_) {
        if (key.callId != callId || key.fromTag != fromTag) {
            continue;
        }
        if (toTag.empty() || key.toTag == toTag) {
            return &session;
        }
    }
    return nullptr;
}

const SessionManager::Session* SessionManager::find(
    const Message& message) const {
    const std::string callId = header(message, "Call-ID");
    const std::string fromTag = tag(header(message, "From"));
    const std::string toTag = tag(header(message, "To"));
    for (const auto& [key, session] : sessions_) {
        if (key.callId != callId || key.fromTag != fromTag) {
            continue;
        }
        if (toTag.empty() || key.toTag == toTag) {
            return &session;
        }
    }
    return nullptr;
}

void SessionManager::accept(Session& session, TimePoint now,
                            std::vector<Response>& out) {
    session.state = State::Accepted;
    session.acceptAt.reset();
    session.retransmitInterval = kT1;
    session.retransmitAt = now + session.retransmitInterval;
    session.retransmits = 0;
    out.push_back(response(200, reasonFor(200), session));
    trace(session, "200 OK", State::Accepted);
}

std::vector<Response> SessionManager::handle(const Message& message,
                                             TimePoint now) {
    std::vector<Response> out;
    Session* session = find(message);

    if (message.method == "INVITE") {
        if (session != nullptr && session->state != State::Terminated) {
            session->lastSeen = now;
            if (session->state == State::Ringing) {
                out.push_back(response(100, reasonFor(100), *session));
                out.push_back(response(180, reasonFor(180), *session));
                return out;
            }
            session->retransmitInterval = kT1;
            session->retransmitAt = now + session->retransmitInterval;
            session->retransmits = 0;
            out.push_back(response(200, reasonFor(200), *session));
            return out;
        }

        if (session != nullptr) {
            sessions_.erase(session->dialog);
        }

        Session created;
        created.dialog.callId = header(message, "Call-ID");
        created.dialog.fromTag = tag(header(message, "From"));
        created.dialog.toTag = toTagFor(++handled_);
        created.state = State::Ringing;
        created.lastSeen = now;
        created.acceptAt = now + ringDelay_;
        sessions_[created.dialog] = created;
        trace(created, "INVITE", State::Ringing);
        out.push_back(response(100, reasonFor(100), created));
        out.push_back(response(180, reasonFor(180), created));

        if (ringDelay_.count() <= 0) {
            Session& stored = sessions_[created.dialog];
            accept(stored, now, out);
        }
        return out;
    }

    if (message.method == "ACK") {
        if (session != nullptr) {
            session->lastSeen = now;
            if (session->state == State::Accepted) {
                session->state = State::Established;
                session->retransmitAt.reset();
                trace(*session, "ACK", State::Established);
            }
        }
        return out;
    }

    if (message.method == "BYE") {
        if (session == nullptr || session->state == State::Terminated) {
            ++rejected_;
            out.push_back(response(481, reasonFor(481),
                                   session != nullptr ? *session : Session{}));
            return out;
        }
        session->lastSeen = now;
        session->state = State::Terminated;
        session->terminatedAt = now;
        session->acceptAt.reset();
        session->retransmitAt.reset();
        trace(*session, "BYE", State::Terminated);
        out.push_back(response(200, reasonFor(200), *session));
        return out;
    }

    if (message.method == "CANCEL") {
        if (session == nullptr) {
            ++rejected_;
            out.push_back(response(481, reasonFor(481), Session{}));
            return out;
        }
        session->lastSeen = now;
        if (session->state == State::Ringing) {
            session->state = State::Terminated;
            session->terminatedAt = now;
            session->acceptAt.reset();
            out.push_back(response(200, reasonFor(200), *session));
            out.push_back(response(487, reasonFor(487), *session));
            trace(*session, "CANCEL", "200 + 487");
            return out;
        }
        ++rejected_;
        out.push_back(response(481, reasonFor(481), *session));
        return out;
    }

    if (message.method == "OPTIONS") {
        if (session != nullptr) {
            session->lastSeen = now;
        }
        const Stats snapshot = stats();
        std::ostringstream body;
        body << "sessions=" << snapshot.sessions << " active="
             << snapshot.active << " handled=" << snapshot.handled
             << " rejected=" << snapshot.rejected;
        out.push_back(response(200, reasonFor(200),
                               session != nullptr ? *session : Session{},
                               body.str()));
        return out;
    }

    ++rejected_;
    out.push_back(response(481, reasonFor(481),
                           session != nullptr ? *session : Session{}));
    return out;
}

std::vector<Response> SessionManager::poll(TimePoint now) {
    std::vector<Response> out;
    std::vector<DialogKey> expired;

    for (auto& [key, session] : sessions_) {
        if (session.state == State::Ringing && session.acceptAt &&
            now >= *session.acceptAt) {
            accept(session, now, out);
        }

        if (session.state == State::Accepted && session.retransmitAt &&
            now >= *session.retransmitAt) {
            out.push_back(response(200, reasonFor(200), session));
            ++session.retransmits;
            if (session.retransmitInterval >= kMaxRetransmit) {
                session.retransmitAt.reset();
            } else {
                session.retransmitInterval =
                    std::min(kMaxRetransmit, session.retransmitInterval * 2);
                session.retransmitAt = now + session.retransmitInterval;
            }
        }

        if (session.state == State::Terminated && session.terminatedAt &&
            now >= *session.terminatedAt + linger_) {
            expired.push_back(key);
            trace(session, "lingered", "swept");
            ++swept_;
        } else if (session.state != State::Terminated &&
                   now >= session.lastSeen + timeout_) {
            session.state = State::Terminated;
            session.terminatedAt = now;
            session.acceptAt.reset();
            session.retransmitAt.reset();
            trace(session, "timeout", State::Terminated);
        }
    }

    for (const auto& key : expired) {
        sessions_.erase(key);
    }
    return out;
}

std::optional<State> SessionManager::state(const std::string& callId,
                                           const std::string& fromTag) const {
    for (const auto& [key, session] : sessions_) {
        if (key.callId == callId && key.fromTag == fromTag) {
            return session.state;
        }
    }
    return std::nullopt;
}

std::optional<std::string> SessionManager::toTag(
    const std::string& callId, const std::string& fromTag) const {
    for (const auto& [key, session] : sessions_) {
        if (key.callId == callId && key.fromTag == fromTag) {
            return key.toTag;
        }
    }
    return std::nullopt;
}

Stats SessionManager::stats() const {
    Stats result;
    result.sessions = sessions_.size();
    result.handled = handled_;
    result.rejected = rejected_;
    for (const auto& [key, session] : sessions_) {
        (void)key;
        if (session.state != State::Terminated) {
            ++result.active;
        }
    }
    return result;
}

std::size_t SessionManager::swept() const noexcept { return swept_; }

std::vector<std::string> SessionManager::drainTrace() {
    std::vector<std::string> result;
    result.swap(trace_);
    return result;
}

}  // namespace pocketledger::sip
