#include "common/EventBus.hpp"
#include <iostream>
#include <string>
#include <thread>
#include <atomic>

#define DOPE_TEST(name) \
    bool Test_##name(); \
    namespace test { extern void RegisterTest(const std::string&, std::function<bool()>); } \
    struct Register_##name { \
        Register_##name() { test::RegisterTest(#name, Test_##name); } \
    } global_register_##name; \
    bool Test_##name()

using namespace dope;

struct CustomTestEvent {
    std::string message;
    int code;
};

DOPE_TEST(EventBus_PublishSubscribe) {
    EventBus::Instance().Reset();

    bool received = false;
    std::string receivedMsg;
    int receivedCode = 0;

    EventBus::Instance().Subscribe<CustomTestEvent>([&](const CustomTestEvent& ev) {
        received = true;
        receivedMsg = ev.message;
        receivedCode = ev.code;
    });

    CustomTestEvent ev{"HelloDOPE", 42};
    EventBus::Instance().Publish(ev);

    if (!received) return false;
    if (receivedMsg != "HelloDOPE") return false;
    if (receivedCode != 42) return false;

    return true;
}

DOPE_TEST(EventBus_MultiThreadedSafety) {
    EventBus::Instance().Reset();

    std::atomic<int> counter{0};
    EventBus::Instance().Subscribe<CustomTestEvent>([&](const CustomTestEvent&) {
        counter.fetch_add(1, std::memory_order_relaxed);
    });

    constexpr int kNumThreads = 4;
    constexpr int kEventsPerThread = 100;
    std::vector<std::thread> workers;

    for (int t = 0; t < kNumThreads; ++t) {
        workers.emplace_back([&]() {
            for (int i = 0; i < kEventsPerThread; ++i) {
                EventBus::Instance().Publish(CustomTestEvent{"concurrent", i});
            }
        });
    }

    for (auto& th : workers) {
        th.join();
    }

    return counter.load() == (kNumThreads * kEventsPerThread);
}
