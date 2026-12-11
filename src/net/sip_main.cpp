#include "sip_server.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <boost/asio/signal_set.hpp>

namespace {

void usage(const char* program) {
    std::cout
        << "Usage: " << program << " [options]\n"
        << "  --tcp-port N      TCP port (default 5070)\n"
        << "  --udp-port N      UDP port (default 5071)\n"
        << "  --timeout S       session timeout seconds (default 30)\n"
        << "  --linger S        terminated linger seconds (default 32)\n"
        << "  --conn-idle S     per-connection idle seconds (default 30)\n"
        << "  --ring-delay MS   delay before 200 OK (default 200)\n"
        << "  --threads N       io_context threads (default 2)\n";
}

int value(int argc, char** argv, int& index, const char* name) {
    if (index + 1 >= argc) {
        throw std::runtime_error(std::string{name} + " needs a value");
    }
    return std::stoi(argv[++index]);
}

}  // namespace

int main(int argc, char** argv) {
    pocketledger::net::Options options;
    try {
        for (int i = 1; i < argc; ++i) {
            const std::string argument = argv[i];
            if (argument == "--help" || argument == "-h") {
                usage(argv[0]);
                return 0;
            }
            if (argument == "--tcp-port") {
                options.tcpPort = static_cast<std::uint16_t>(
                    value(argc, argv, i, "--tcp-port"));
            } else if (argument == "--udp-port") {
                options.udpPort = static_cast<std::uint16_t>(
                    value(argc, argv, i, "--udp-port"));
            } else if (argument == "--timeout") {
                options.timeout =
                    std::chrono::seconds(value(argc, argv, i, "--timeout"));
            } else if (argument == "--linger") {
                options.linger =
                    std::chrono::seconds(value(argc, argv, i, "--linger"));
            } else if (argument == "--conn-idle") {
                options.connIdle =
                    std::chrono::seconds(value(argc, argv, i, "--conn-idle"));
            } else if (argument == "--ring-delay") {
                options.ringDelay = std::chrono::milliseconds(
                    value(argc, argv, i, "--ring-delay"));
            } else if (argument == "--threads") {
                options.threads = value(argc, argv, i, "--threads");
            } else {
                throw std::runtime_error("unknown option: " + argument);
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        usage(argv[0]);
        return 2;
    }

    try {
        boost::asio::io_context io;
        auto server = std::make_shared<pocketledger::net::SipServer>(io, options);
        server->start();

        boost::asio::signal_set signals(io, SIGINT, SIGTERM);
        signals.async_wait([server](const boost::system::error_code& error,
                                    int signal) {
            if (!error) {
                std::cout << "signal " << signal << " -> shutting down\n";
                server->stop();
            }
        });

        const int threadCount = std::max(1, options.threads);
        std::vector<std::thread> threads;
        threads.reserve(static_cast<std::size_t>(threadCount - 1));
        for (int i = 1; i < threadCount; ++i) {
            threads.emplace_back([&io] { io.run(); });
        }
        io.run();
        for (auto& thread : threads) {
            thread.join();
        }
    } catch (const std::exception& error) {
        std::cerr << "pocketledger_asio: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
