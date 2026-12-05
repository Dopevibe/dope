#include "model/DownloadState.hpp"
#include <iostream>
#include <functional>

#define DOPE_TEST(name) \
    bool Test_##name(); \
    namespace test { extern void RegisterTest(const std::string&, std::function<bool()>); } \
    struct Register_##name { \
        Register_##name() { test::RegisterTest(#name, Test_##name); } \
    } global_register_##name; \
    bool Test_##name()

using namespace dope;

DOPE_TEST(DownloadStateTransitions_ValidFlow) {
    DownloadState state = DownloadState::Queued;

    // Queued -> Connecting
    if (!IsValidTransition(state, DownloadState::Connecting)) return false;
    state = DownloadState::Connecting;

    // Connecting -> Downloading
    if (!IsValidTransition(state, DownloadState::Downloading)) return false;
    state = DownloadState::Downloading;

    // Downloading -> Paused
    if (!IsValidTransition(state, DownloadState::Paused)) return false;
    state = DownloadState::Paused;

    // Paused -> Connecting (Resume)
    if (!IsValidTransition(state, DownloadState::Connecting)) return false;
    state = DownloadState::Connecting;

    // Connecting -> Downloading -> Completed
    state = DownloadState::Downloading;
    if (!IsValidTransition(state, DownloadState::Completed)) return false;
    state = DownloadState::Completed;

    return true;
}

DOPE_TEST(DownloadStateTransitions_InvalidRejection) {
    // Queued cannot directly jump to Completed without downloading
    if (IsValidTransition(DownloadState::Queued, DownloadState::Completed)) return false;

    // Completed cannot jump back to Downloading without Checking
    if (IsValidTransition(DownloadState::Completed, DownloadState::Downloading)) return false;

    // Completed cannot jump to Paused
    if (IsValidTransition(DownloadState::Completed, DownloadState::Paused)) return false;

    return true;
}

DOPE_TEST(DownloadState_StringSerialization) {
    if (DownloadStateToString(DownloadState::Downloading) != "Downloading") return false;
    if (DownloadStateToString(DownloadState::Completed) != "Completed") return false;
    if (StringToDownloadState("Connecting") != DownloadState::Connecting) return false;
    if (StringToDownloadState("NonExistentState") != DownloadState::Queued) return false;

    return true;
}
