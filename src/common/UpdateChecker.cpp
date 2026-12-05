#include "UpdateChecker.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <curl/curl.h>
#include <algorithm>
#include <cctype>
#include <sstream>
#include <vector>

namespace dope {

namespace {

std::vector<int> ParseVersionParts(std::string v) {
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) {
        v.erase(0, 1);
    }
    auto dashPos = v.find('-');
    if (dashPos != std::string::npos) {
        v = v.substr(0, dashPos);
    }
    auto plusPos = v.find('+');
    if (plusPos != std::string::npos) {
        v = v.substr(0, plusPos);
    }
    std::vector<int> parts;
    std::stringstream ss(v);
    std::string item;
    while (std::getline(ss, item, '.')) {
        int val = 0;
        for (char ch : item) {
            if (std::isdigit(static_cast<unsigned char>(ch))) {
                val = val * 10 + (ch - '0');
            } else {
                break;
            }
        }
        parts.push_back(val);
    }
    while (parts.size() < 3) {
        parts.push_back(0);
    }
    return parts;
}

size_t UpdateWriteCb(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    if (!out) return 0;
    size_t total = size * nmemb;
    if (out->size() + total > 512 * 1024) {
        return 0;
    }
    out->append(static_cast<const char*>(ptr), total);
    return total;
}

} // namespace

int UpdateChecker::CompareVersions(const std::string& a, const std::string& b) {
    auto pa = ParseVersionParts(a);
    auto pb = ParseVersionParts(b);
    size_t n = std::max(pa.size(), pb.size());
    pa.resize(n, 0);
    pb.resize(n, 0);
    for (size_t i = 0; i < n; ++i) {
        if (pa[i] < pb[i]) return -1;
        if (pa[i] > pb[i]) return 1;
    }
    return 0;
}

UpdateReleaseInfo UpdateChecker::ParseGitHubReleaseJson(
    const std::string& jsonBody,
    const std::string& currentVersion) {
    UpdateReleaseInfo info;
    info.currentVersion = currentVersion;

    QJsonParseError err{};
    QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(jsonBody), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        info.errorMsg = "Invalid release metadata JSON";
        return info;
    }

    QJsonObject obj = doc.object();
    QString tag = obj.value(QStringLiteral("tag_name")).toString().trimmed();
    if (tag.isEmpty()) {
        info.errorMsg = "Missing tag_name in release metadata";
        return info;
    }

    info.ok = true;
    info.latestVersion = tag.toStdString();
    if (!info.latestVersion.empty() && (info.latestVersion[0] == 'v' || info.latestVersion[0] == 'V')) {
        info.latestVersion = info.latestVersion.substr(1);
    }
    info.releaseName = obj.value(QStringLiteral("name")).toString().trimmed().toStdString();
    info.releaseNotes = obj.value(QStringLiteral("body")).toString().trimmed().toStdString();
    info.htmlUrl = obj.value(QStringLiteral("html_url")).toString().trimmed().toStdString();

    QJsonArray assets = obj.value(QStringLiteral("assets")).toArray();
    for (const auto& item : assets) {
        if (!item.isObject()) continue;
        QJsonObject aObj = item.toObject();
        QString name = aObj.value(QStringLiteral("name")).toString().trimmed();
        QString dlUrl = aObj.value(QStringLiteral("browser_download_url")).toString().trimmed();
        if (dlUrl.isEmpty()) continue;

        QString low = name.toLower();
        if (low.endsWith(QStringLiteral(".exe")) && info.installerDownloadUrl.empty()) {
            info.installerDownloadUrl = dlUrl.toStdString();
        } else if (low.contains(QStringLiteral("sha256")) && info.sha256AssetUrl.empty()) {
            info.sha256AssetUrl = dlUrl.toStdString();
        }
    }

    info.updateAvailable = CompareVersions(currentVersion, info.latestVersion) < 0;
    return info;
}

UpdateReleaseInfo UpdateChecker::CheckLatestRelease(
    const std::string& apiUrl,
    const std::string& currentVersion) {
    UpdateReleaseInfo info;
    info.currentVersion = currentVersion;

    CURL* curl = curl_easy_init();
    if (!curl) {
        info.errorMsg = "Failed to initialize HTTP client";
        return info;
    }

    std::string body;
    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Accept: application/vnd.github+json");
    headers = curl_slist_append(headers, "X-GitHub-Api-Version: 2022-11-28");

    curl_easy_setopt(curl, CURLOPT_URL, apiUrl.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, DOPE_USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, UpdateWriteCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);

    CURLcode res = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        info.errorMsg = curl_easy_strerror(res);
        return info;
    }
    if (httpCode != 200) {
        info.errorMsg = "HTTP " + std::to_string(httpCode);
        return info;
    }

    return ParseGitHubReleaseJson(body, currentVersion);
}

} // namespace dope
