#include <exception>
#include <string>

#include <drogon/drogon.h>

#include "pocketledger/http/plugin.hpp"

int main(int argc, char** argv) {
    const std::string config = argc > 1 ? argv[1] : "config.json";
    try {
        pocketledger::registerHttpAdvice();
        drogon::app().loadConfigFile(config);
        drogon::app().run();
    } catch (const std::exception& error) {
        LOG_ERROR << "PocketLedger failed to start: " << error.what();
        return 1;
    }
    return 0;
}
