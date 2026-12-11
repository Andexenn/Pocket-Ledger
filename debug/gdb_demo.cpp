#include <csignal>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

int add(int lhs, int rhs) {
    const int sum = lhs + rhs;
    return sum;
}

int runClean() {
    int total = 0;
    for (int i = 0; i < 5; ++i) {
        total = add(total, i);
    }
    return total;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "--clean";

    if (mode == "--div") {
        volatile int divisor = 0;
        if (divisor == 0) {
            std::raise(SIGFPE);
        }
        const int result = 10 / divisor;
        std::cout << result << '\n';
    } else if (mode == "--null") {
        int* pointer = nullptr;
        *pointer = 42;
    } else if (mode == "--throw") {
        throw std::runtime_error("intentional exception");
    } else if (mode == "--oob") {
        std::vector<int> values{1, 2, 3};
        int* data = values.data();
        data[100000] = 7;
        std::cout << data[100000] << '\n';
    } else if (mode == "--clean") {
        const int result = runClean();
        std::cout << "clean result=" << result << '\n';
        return result == 10 ? 0 : 1;
    } else {
        std::cerr << "unknown mode: " << mode << '\n';
        return 2;
    }
    return 0;
}
