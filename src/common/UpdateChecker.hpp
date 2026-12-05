#pragma once

#include "Version.hpp"
#include <string>

namespace dope {

struct UpdateReleaseInfo {
    bool ok{false};
    bool updateAvailable{false};
    std::string currentVersion;
    std::string latestVersion;
    std::string releaseName;
    std::string releaseNotes;
    std::string htmlUrl;
    std::string installerDownloadUrl;
    std::string sha256AssetUrl;
    std::string errorMsg;
};

class UpdateChecker {
public:
    // Compares semantic version strings (e.g., "v1.0.0" vs "1.0.1" or "1.10.0").
    // Returns < 0 if a < b, 0 if equal, > 0 if a > b.
    static int CompareVersions(const std::string& a, const std::string& b);

    // Parses GitHub Releases API JSON payload against currentVersion.
    static UpdateReleaseInfo ParseGitHubReleaseJson(
        const std::string& jsonBody,
        const std::string& currentVersion = DOPE_VERSION_STR);

    // Queries GitHub Releases latest endpoint using libcurl.
    static UpdateReleaseInfo CheckLatestRelease(
        const std::string& apiUrl = "https://api.github.com/repos/Dopevibe/dope/releases/latest",
        const std::string& currentVersion = DOPE_VERSION_STR);
};

} // namespace dope
