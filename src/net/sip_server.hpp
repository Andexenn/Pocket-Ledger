#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include <boost/asio.hpp>

#include "pocketledger/sip/message.hpp"
#include "pocketledger/sip/session.hpp"

namespace pocketledger::net {

struct Options {
    std::uint16_t tcpPort = 5070;
    std::uint16_t udpPort = 5071;
    std::chrono::seconds timeout{30};
    std::chrono::seconds linger{32};
    std::chrono::seconds connIdle{30};
    std::chrono::milliseconds ringDelay{200};
    int threads = 2;
};

class SipServer : public std::enable_shared_from_this<SipServer> {
  public:
    using Sender = std::function<void(std::string)>;

    SipServer(boost::asio::io_context& io, Options options);
    ~SipServer();

    SipServer(const SipServer&) = delete;
    SipServer& operator=(const SipServer&) = delete;

    void start();
    void stop();

    void onMessage(const sip::Message& message, Sender sender);
    void sendUdp(const boost::asio::ip::udp::endpoint& endpoint,
                 std::string payload);

    const Options& options() const noexcept { return options_; }
    boost::asio::io_context& io() noexcept { return io_; }

  private:
    struct Route {
        Sender sender;
        sip::Message request;
    };

    static std::string key(const sip::Response& response);
    std::string buildResponse(const sip::Message& request,
                              const sip::Response& response) const;
    void startAccept();
    void startUdp();
    void startMaintenance();
    void scheduleMaintenance();
    void poll();
    void logTrace();
    void sendForResponse(const sip::Message& request,
                         const sip::Response& response, const Sender& sender);

    boost::asio::io_context& io_;
    Options options_;
    sip::SessionManager manager_;
    std::mutex mutex_;
    std::map<std::string, Route> routes_;

    boost::asio::ip::tcp::acceptor acceptor_;
    boost::asio::ip::udp::socket udp_;
    boost::asio::ip::udp::endpoint udpSender_;
    std::array<char, 65536> udpBuffer_{};
    boost::asio::steady_timer maintenance_;
    bool running_ = false;
};

}  // namespace pocketledger::net
