#include "sip_server.hpp"

#include <array>
#include <deque>
#include <iostream>
#include <memory>
#include <sstream>
#include <string_view>
#include <utility>

namespace pocketledger::net {
namespace asio = boost::asio;
using tcp = asio::ip::tcp;
using udp = asio::ip::udp;

namespace {

std::string header(const sip::Message& message, std::string_view name) {
    const auto value = message.header(name);
    return value ? *value : std::string{};
}

std::string minimalBadRequest() {
    return "SIP/2.0 400 Bad Request\r\nContent-Length: 0\r\n\r\n";
}

}  // namespace

class TcpConnection : public std::enable_shared_from_this<TcpConnection> {
  public:
    TcpConnection(asio::io_context& io, SipServer& server, tcp::socket socket,
                  std::chrono::seconds idle)
        : socket_(std::move(socket)),
          strand_(asio::make_strand(io)),
          idleTimer_(io),
          server_(server),
          idle_(idle) {}

    void start() {
        auto self = shared_from_this();
        asio::post(strand_, [self] { self->resetIdle(); self->read(); });
    }

    void send(std::string payload) {
        auto self = shared_from_this();
        asio::post(strand_, [self, payload = std::move(payload)]() mutable {
            if (self->closed_) {
                return;
            }
            self->outbox_.push_back(std::move(payload));
            if (!self->writing_) {
                self->writing_ = true;
                self->writeNext();
            }
        });
    }

    void closeAfterWrite() {
        auto self = shared_from_this();
        asio::post(strand_, [self] { self->closeAfterWrite_ = true; });
    }

    void close() {
        if (closed_) {
            return;
        }
        closed_ = true;
        boost::system::error_code ignored;
        socket_.shutdown(tcp::socket::shutdown_both, ignored);
        socket_.close(ignored);
        idleTimer_.cancel();
    }

  private:
    void resetIdle() {
        idleTimer_.expires_after(idle_);
        auto self = shared_from_this();
        idleTimer_.async_wait(asio::bind_executor(
            strand_, [self](const boost::system::error_code& error) {
                if (!error) {
                    self->close();
                }
            }));
    }

    void read() {
        auto self = shared_from_this();
        socket_.async_read_some(
            asio::buffer(buffer_),
            asio::bind_executor(
                strand_, [self](const boost::system::error_code& error,
                                std::size_t bytes) {
                    if (error) {
                        self->close();
                        return;
                    }
                    self->resetIdle();
                    auto framed =
                        self->framing_.feed(std::string_view{self->buffer_.data(),
                                                             bytes});
                    if (framed.error) {
                        self->send(minimalBadRequest());
                        self->closeAfterWrite();
                        return;
                    }
                    for (auto& message : framed.messages) {
                        std::weak_ptr<TcpConnection> weak = self;
                        self->server_.onMessage(
                            message,
                            [weak](std::string payload) {
                                if (auto connection = weak.lock()) {
                                    connection->send(std::move(payload));
                                }
                            });
                    }
                    self->read();
                }));
    }

    void writeNext() {
        if (outbox_.empty()) {
            writing_ = false;
            if (closeAfterWrite_) {
                close();
            }
            return;
        }
        auto self = shared_from_this();
        asio::async_write(
            socket_, asio::buffer(outbox_.front()),
            asio::bind_executor(
                strand_, [self](const boost::system::error_code& error,
                                std::size_t) {
                    if (error) {
                        self->close();
                        return;
                    }
                    self->outbox_.pop_front();
                    self->writeNext();
                }));
    }

    tcp::socket socket_;
    asio::strand<asio::io_context::executor_type> strand_;
    sip::FrameBuffer framing_;
    asio::steady_timer idleTimer_;
    std::deque<std::string> outbox_;
    std::array<char, 8192> buffer_{};
    SipServer& server_;
    std::chrono::seconds idle_;
    bool writing_ = false;
    bool closeAfterWrite_ = false;
    bool closed_ = false;
};

SipServer::SipServer(asio::io_context& io, Options options)
    : io_(io),
      options_(options),
      manager_(options.ringDelay, options.linger, options.timeout),
      acceptor_(io),
      udp_(io),
      maintenance_(io) {
    tcp::endpoint tcpEndpoint(tcp::v4(), options_.tcpPort);
    acceptor_.open(tcpEndpoint.protocol());
    acceptor_.set_option(tcp::acceptor::reuse_address(true));
    acceptor_.bind(tcpEndpoint);
    acceptor_.listen();

    udp::endpoint udpEndpoint(udp::v4(), options_.udpPort);
    udp_.open(udpEndpoint.protocol());
    udp_.set_option(udp::socket::reuse_address(true));
    udp_.bind(udpEndpoint);
}

SipServer::~SipServer() = default;

void SipServer::start() {
    running_ = true;
    startAccept();
    startUdp();
    scheduleMaintenance();
}

void SipServer::stop() {
    if (!running_) {
        return;
    }
    running_ = false;
    boost::system::error_code ignored;
    acceptor_.close(ignored);
    udp_.close(ignored);
    maintenance_.cancel();
    io_.stop();
}

void SipServer::startAccept() {
    if (!running_) {
        return;
    }
    auto self = shared_from_this();
    acceptor_.async_accept(
        [self](const boost::system::error_code& error, tcp::socket socket) {
            if (!error && self->running_) {
                std::make_shared<TcpConnection>(
                    self->io_, *self, std::move(socket), self->options_.connIdle)
                    ->start();
            }
            self->startAccept();
        });
}

void SipServer::startUdp() {
    if (!running_) {
        return;
    }
    auto self = shared_from_this();
    udp_.async_receive_from(
        asio::buffer(udpBuffer_), udpSender_,
        [self](const boost::system::error_code& error, std::size_t bytes) {
            if (!error && self->running_) {
                const udp::endpoint sender = self->udpSender_;
                auto parsed = sip::parse(
                    std::string_view{self->udpBuffer_.data(), bytes});
                if (const auto* parseError = std::get_if<Error>(&parsed)) {
                    (void)parseError;
                    self->sendUdp(sender, minimalBadRequest());
                } else {
                    self->onMessage(
                        std::get<sip::Message>(parsed),
                        [self, sender](std::string payload) {
                            self->sendUdp(sender, std::move(payload));
                        });
                }
            }
            self->startUdp();
        });
}

void SipServer::scheduleMaintenance() {
    if (!running_) {
        return;
    }
    maintenance_.expires_after(std::chrono::milliseconds(50));
    auto self = shared_from_this();
    maintenance_.async_wait([self](const boost::system::error_code& error) {
        if (!error && self->running_) {
            self->poll();
            self->scheduleMaintenance();
        }
    });
}

void SipServer::poll() {
    std::lock_guard lock{mutex_};
    const auto responses = manager_.poll(sip::SessionManager::Clock::now());
    for (const auto& response : responses) {
        const auto found = routes_.find(key(response));
        if (found == routes_.end()) {
            continue;
        }
        found->second.sender(buildResponse(found->second.request, response));
    }
    logTrace();
}

std::string SipServer::key(const sip::Response& response) {
    return response.callId + '\x1f' + response.fromTag + '\x1f' +
           response.toTag;
}

std::string SipServer::buildResponse(const sip::Message& request,
                                     const sip::Response& response) const {
    std::string to = header(request, "To");
    if (!response.toTag.empty() && to.find(";tag=") == std::string::npos) {
        to += ";tag=" + response.toTag;
    }

    std::ostringstream out;
    out << "SIP/2.0 " << response.status << ' ' << response.reason << "\r\n";
    out << "Via: " << header(request, "Via") << "\r\n";
    out << "From: " << header(request, "From") << "\r\n";
    out << "To: " << to << "\r\n";
    out << "Call-ID: " << header(request, "Call-ID") << "\r\n";
    out << "CSeq: " << header(request, "CSeq") << "\r\n";
    out << "Content-Length: " << response.body.size() << "\r\n\r\n";
    out << response.body;
    return out.str();
}

void SipServer::sendForResponse(const sip::Message& request,
                                const sip::Response& response,
                                const Sender& sender) {
    sender(buildResponse(request, response));
}

void SipServer::onMessage(const sip::Message& message, Sender sender) {
    std::lock_guard lock{mutex_};
    const auto responses =
        manager_.handle(message, sip::SessionManager::Clock::now());

    for (const auto& response : responses) {
        if (message.method == "INVITE" && !response.toTag.empty()) {
            routes_[key(response)] = Route{sender, message};
        }
        sender(buildResponse(message, response));
    }
    logTrace();
}

void SipServer::sendUdp(const udp::endpoint& endpoint, std::string payload) {
    auto data = std::make_shared<std::string>(std::move(payload));
    udp_.async_send_to(
        asio::buffer(*data), endpoint,
        [data](const boost::system::error_code&, std::size_t) {});
}

void SipServer::logTrace() {
    for (const auto& line : manager_.drainTrace()) {
        std::cout << line << '\n';
    }
}

}  // namespace pocketledger::net
