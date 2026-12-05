#include <QCoreApplication>
#include <iostream>
#include <vector>
#include <string>
#include <functional>

namespace test {

struct TestCase {
    std::string name;
    std::function<bool()> testFunc;
};

std::vector<TestCase>& GetTestRegistry() {
    static std::vector<TestCase> registry;
    return registry;
}

void RegisterTest(const std::string& name, std::function<bool()> func) {
    GetTestRegistry().push_back({name, func});
}

} // namespace test

#define DOPE_TEST(name) \
    bool Test_##name(); \
    struct Register_##name { \
        Register_##name() { test::RegisterTest(#name, Test_##name); } \
    } global_register_##name; \
    bool Test_##name()

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);

    std::cout << "======================================\n";
    std::cout << "  DOPE Stage 5 Automated Test Suite  \n";
    std::cout << "======================================\n";

    int passed = 0;
    int failed = 0;

    for (const auto& testCase : test::GetTestRegistry()) {
        std::cout << "[ RUN      ] " << testCase.name << "\n";
        bool ok = false;
        try {
            ok = testCase.testFunc();
        } catch (const std::exception& e) {
            std::cout << "[ EXCEPTION] " << e.what() << "\n";
            ok = false;
        }

        if (ok) {
            std::cout << "[       OK ] " << testCase.name << "\n";
            passed++;
        } else {
            std::cout << "[  FAILED  ] " << testCase.name << "\n";
            failed++;
        }
    }

    std::cout << "======================================\n";
    std::cout << "Tests Passed: " << passed << " | Failed: " << failed << "\n";
    std::cout << "======================================\n";

    return (failed == 0) ? 0 : 1;
}
