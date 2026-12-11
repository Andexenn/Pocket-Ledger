#include <iomanip>
#include <iostream>
#include <string>

int main() {
    std::cout << "PocketLedger benchmark\n";
    std::cout << std::left << std::setw(32) << "concept" << std::right
              << std::setw(12) << "operations" << std::setw(16) << "value"
              << "  unit\n";
    std::cout << std::string(32, '-') << ' ' << std::string(12, '-') << ' '
              << std::string(16, '-') << "  " << std::string(8, '-') << '\n';
    std::cout << "(measured rows are appended by concept tickets)\n";
    return 0;
}
