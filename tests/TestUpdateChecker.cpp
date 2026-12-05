#include "common/UpdateChecker.hpp"
#include <functional>
#include <string>

#define DOPE_TEST(name) \
    bool Test_##name(); \
    namespace test { extern void RegisterTest(const std::string&, std::function<bool()>); } \
    struct Register_##name { \
        Register_##name() { test::RegisterTest(#name, Test_##name); } \
    } global_register_##name; \
    bool Test_##name()

DOPE_TEST(UpdateChecker_SemverComparison) {
    if (dope::UpdateChecker::CompareVersions("1.0.0", "1.0.1") >= 0) return false;
    if (dope::UpdateChecker::CompareVersions("1.2.0", "1.10.0") >= 0) return false;
    if (dope::UpdateChecker::CompareVersions("v1.0.0", "1.0.0") != 0) return false;
    if (dope::UpdateChecker::CompareVersions("2.0.0", "1.9.9") <= 0) return false;
    if (dope::UpdateChecker::CompareVersions("1.0.1-beta", "1.0.2") >= 0) return false;
    return true;
}

DOPE_TEST(UpdateChecker_ParseGitHubReleaseJson) {
    const std::string newerJson = R"json({
        "tag_name": "v1.1.0",
        "name": "DOPE v1.1.0",
        "html_url": "https://github.com/Dopevibe/dope/releases/tag/v1.1.0",
        "body": "Faster HLS muxing and bug fixes.",
        "assets": [
            {
                "name": "dope-setup-win64.exe",
                "browser_download_url": "https://github.com/Dopevibe/dope/releases/download/v1.1.0/dope-setup-win64.exe"
            },
            {
                "name": "SHA256SUMS.txt",
                "browser_download_url": "https://github.com/Dopevibe/dope/releases/download/v1.1.0/SHA256SUMS.txt"
            }
        ]
    })json";

    auto up = dope::UpdateChecker::ParseGitHubReleaseJson(newerJson, "1.0.0");
    if (!up.ok || !up.updateAvailable) return false;
    if (up.latestVersion != "1.1.0") return false;
    if (up.installerDownloadUrl.find("dope-setup-win64.exe") == std::string::npos) return false;
    if (up.sha256AssetUrl.find("SHA256SUMS.txt") == std::string::npos) return false;

    auto same = dope::UpdateChecker::ParseGitHubReleaseJson(newerJson, "1.1.0");
    if (!same.ok || same.updateAvailable) return false;
    return true;
}
