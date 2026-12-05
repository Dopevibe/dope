#include "MediaDetector.hpp"
#include "HlsParser.hpp"
#include "DashParser.hpp"
#include "common/Logger.hpp"
#include <QProcess>

namespace dope {

std::vector<MediaStreamInfo> MediaDetector::InspectUrl(const std::string& pageUrl) {
    std::vector<MediaStreamInfo> streams;

    if (pageUrl.find(".m3u8") != std::string::npos) {
        DOPE_LOG_INFO("MediaDetector", "Identified HLS stream: " + pageUrl);
        MediaStreamInfo s;
        s.streamId = "hls_auto";
        s.format = "HLS Stream";
        s.resolution = "Adaptive Auto";
        s.videoUrl = pageUrl;
        streams.push_back(std::move(s));
    } else if (pageUrl.find(".mpd") != std::string::npos) {
        DOPE_LOG_INFO("MediaDetector", "Identified DASH stream: " + pageUrl);
        MediaStreamInfo s;
        s.streamId = "dash_auto";
        s.format = "DASH Manifest";
        s.resolution = "Adaptive Auto";
        s.videoUrl = pageUrl;
        streams.push_back(std::move(s));
    } else {
        // Direct progressive video
        MediaStreamInfo s;
        s.streamId = "direct_media";
        s.format = (pageUrl.find(".webm") != std::string::npos) ? "WebM" : "MP4";
        s.resolution = "Source Quality";
        s.videoUrl = pageUrl;
        streams.push_back(std::move(s));
    }

    return streams;
}

std::vector<MediaStreamInfo> MediaDetector::ParseHlsManifest(const std::string& manifestText, const std::string& baseUrl) {
    std::vector<MediaStreamInfo> streams;
    auto pl = HlsParser::Parse(manifestText, baseUrl);

    if (pl.isMaster && !pl.variants.empty()) {
        for (size_t i = 0; i < pl.variants.size(); ++i) {
            const auto& v = pl.variants[i];
            MediaStreamInfo info;
            info.streamId = "hls_" + std::to_string(i);
            info.format = v.isAudioOnly ? "AAC Audio" : "HLS TS";
            info.resolution = v.resolution.empty() ? (std::to_string(v.bandwidth / 1000) + " kbps") : v.resolution;
            info.videoUrl = v.uri;
            info.estimatedSizeBytes = static_cast<uint64_t>(v.bandwidth / 8.0 * (pl.totalDuration > 0 ? pl.totalDuration : 180.0));
            streams.push_back(std::move(info));
        }
    } else if (!pl.segments.empty()) {
        MediaStreamInfo info;
        info.streamId = "hls_single";
        info.format = "HLS Segmented";
        info.resolution = "Original";
        info.videoUrl = baseUrl;
        streams.push_back(std::move(info));
    }
    return streams;
}

std::vector<MediaStreamInfo> MediaDetector::ParseDashManifest(const std::string& mpdText, const std::string& baseUrl) {
    std::vector<MediaStreamInfo> streams;
    auto manifest = DashParser::Parse(mpdText, baseUrl);

    for (const auto& rep : manifest.videoRepresentations) {
        MediaStreamInfo info;
        info.streamId = "dash_" + rep.id;
        info.format = rep.mimeType;
        info.resolution = (rep.width > 0 && rep.height > 0)
            ? (std::to_string(rep.width) + "x" + std::to_string(rep.height))
            : (rep.id);
        info.videoUrl = rep.baseUrl;
        streams.push_back(std::move(info));
    }

    for (const auto& rep : manifest.audioRepresentations) {
        MediaStreamInfo info;
        info.streamId = "dash_audio_" + rep.id;
        info.format = "Audio (" + rep.mimeType + ")";
        info.resolution = "Audio Only";
        info.audioUrl = rep.baseUrl;
        streams.push_back(std::move(info));
    }

    return streams;
}

bool MediaDetector::RemuxAudioVideo(const std::string& videoFile,
                                   const std::string& audioFile,
                                   const std::string& outputFile) {
    DOPE_LOG_INFO("MediaDetector", "Invoking lossless FFmpeg remux: " + videoFile + " + " + audioFile + " -> " + outputFile);

    QString program = QStringLiteral("ffmpeg");
    QStringList arguments;
    arguments << QStringLiteral("-y")
              << QStringLiteral("-i") << QString::fromStdString(videoFile)
              << QStringLiteral("-i") << QString::fromStdString(audioFile)
              << QStringLiteral("-c") << QStringLiteral("copy")
              << QString::fromStdString(outputFile);

    int exitCode = QProcess::execute(program, arguments);
    if (exitCode == 0) {
        DOPE_LOG_INFO("MediaDetector", "FFmpeg remux completed successfully.");
        return true;
    } else {
        DOPE_LOG_WARN("MediaDetector", "FFmpeg remux exited with code " + std::to_string(exitCode));
        return false;
    }
}

bool MediaDetector::IsMediaUrl(const std::string& url) {
    static const std::vector<std::string> mediaExtensions = {
        ".mp4", ".mkv", ".webm", ".avi", ".mov", ".flv",
        ".m3u8", ".mpd",
        ".mp3", ".m4a", ".aac", ".flac", ".wav", ".ogg", ".opus"
    };

    std::string lower = url;
    for (auto& c : lower) c = static_cast<char>(std::tolower(c));

    for (const auto& ext : mediaExtensions) {
        if (lower.find(ext) != std::string::npos) return true;
    }
    return false;
}

std::string MediaDetector::DetectFormat(const std::string& url) {
    std::string lower = url;
    for (auto& c : lower) c = static_cast<char>(std::tolower(c));

    if (lower.find(".m3u8") != std::string::npos) return "HLS";
    if (lower.find(".mpd") != std::string::npos) return "DASH";
    if (lower.find(".webm") != std::string::npos) return "WebM";
    if (lower.find(".mkv") != std::string::npos) return "MKV";
    if (lower.find(".mp4") != std::string::npos) return "MP4";
    if (lower.find(".m4a") != std::string::npos) return "M4A";
    if (lower.find(".flac") != std::string::npos) return "FLAC";
    if (lower.find(".mp3") != std::string::npos) return "MP3";
    return "Binary";
}

} // namespace dope
