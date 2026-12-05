#include "media/HlsParser.hpp"
#include "media/DashParser.hpp"
#include "media/MediaDetector.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <cstring>
#include <cstdint>
#include <functional>

#define DOPE_TEST(name) \
    bool Test_##name(); \
    namespace test { extern void RegisterTest(const std::string&, std::function<bool()>); } \
    struct Register_##name { \
        Register_##name() { test::RegisterTest(#name, Test_##name); } \
    } global_register_##name; \
    bool Test_##name()

using namespace dope;

DOPE_TEST(HlsParser_MasterPlaylist) {
    std::string masterM3u8 = 
        "#EXTM3U\n"
        "#EXT-X-VERSION:4\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=5000000,RESOLUTION=1920x1080,CODECS=\"avc1.64002a,mp4a.40.2\"\n"
        "1080p/index.m3u8\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS=\"avc1.4d401f,mp4a.40.2\"\n"
        "720p/index.m3u8\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\n"
        "https://cdn.example.com/360p/index.m3u8\n";

    auto playlist = HlsParser::Parse(masterM3u8, "https://cdn.example.com/live/master.m3u8");
    if (!playlist.isMaster) return false;
    if (playlist.variants.size() != 3) return false;

    // Variant 1: 1080p
    if (playlist.variants[0].bandwidth != 5000000) return false;
    if (playlist.variants[0].resolution != "1920x1080") return false;
    if (playlist.variants[0].codecs != "avc1.64002a,mp4a.40.2") return false;
    if (playlist.variants[0].uri != "https://cdn.example.com/live/1080p/index.m3u8") return false;

    // Variant 2: 720p
    if (playlist.variants[1].bandwidth != 2500000) return false;
    if (playlist.variants[1].resolution != "1280x720") return false;
    if (playlist.variants[1].uri != "https://cdn.example.com/live/720p/index.m3u8") return false;

    // Variant 3: 360p absolute URI
    if (playlist.variants[2].bandwidth != 800000) return false;
    if (playlist.variants[2].resolution != "640x360") return false;
    if (playlist.variants[2].uri != "https://cdn.example.com/360p/index.m3u8") return false;

    return true;
}

DOPE_TEST(HlsParser_MediaPlaylist) {
    std::string mediaM3u8 =
        "#EXTM3U\n"
        "#EXT-X-VERSION:3\n"
        "#EXT-X-TARGETDURATION:6\n"
        "#EXT-X-MEDIA-SEQUENCE:0\n"
        "#EXTINF:5.000,\n"
        "segment0.ts\n"
        "#EXTINF:6.000,\n"
        "segment1.ts\n"
        "#EXTINF:4.500,\n"
        "segment2.ts\n"
        "#EXT-X-ENDLIST\n";

    auto playlist = HlsParser::Parse(mediaM3u8, "https://cdn.example.com/video/stream.m3u8");
    if (playlist.isMaster) return false;
    if (playlist.segments.size() != 3) return false;
    if (playlist.segments[0].uri != "https://cdn.example.com/video/segment0.ts") return false;
    if (playlist.segments[0].duration != 5.0) return false;
    if (playlist.segments[1].uri != "https://cdn.example.com/video/segment1.ts") return false;
    if (playlist.segments[1].duration != 6.0) return false;
    if (playlist.segments[2].uri != "https://cdn.example.com/video/segment2.ts") return false;
    if (playlist.segments[2].duration != 4.5) return false;

    return true;
}

DOPE_TEST(DashParser_Mpd) {
    std::string mpdXml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" mediaPresentationDuration=\"PT1H30M0.00S\">\n"
        "  <Period id=\"1\">\n"
        "    <AdaptationSet mimeType=\"video/mp4\" contentType=\"video\">\n"
        "      <Representation id=\"v1080\" bandwidth=\"4500000\" width=\"1920\" height=\"1080\" codecs=\"avc1.640028\">\n"
        "        <BaseURL>video_1080.mp4</BaseURL>\n"
        "      </Representation>\n"
        "      <Representation id=\"v720\" bandwidth=\"2200000\" width=\"1280\" height=\"720\" codecs=\"avc1.4d401f\">\n"
        "        <BaseURL>video_720.mp4</BaseURL>\n"
        "      </Representation>\n"
        "    </AdaptationSet>\n"
        "    <AdaptationSet mimeType=\"audio/mp4\" contentType=\"audio\">\n"
        "      <Representation id=\"a128\" bandwidth=\"128000\" codecs=\"mp4a.40.2\">\n"
        "        <BaseURL>https://cdn.example.com/audio_128k.mp4</BaseURL>\n"
        "      </Representation>\n"
        "    </AdaptationSet>\n"
        "  </Period>\n"
        "</MPD>\n";

    auto manifest = DashParser::Parse(mpdXml, "https://cdn.example.com/dash/manifest.mpd");
    if (manifest.videoRepresentations.size() != 2) return false;
    if (manifest.audioRepresentations.size() != 1) return false;

    // Video representation 1
    if (manifest.videoRepresentations[0].id != "v1080") return false;
    if (manifest.videoRepresentations[0].bandwidth != 4500000) return false;
    if (manifest.videoRepresentations[0].width != 1920) return false;
    if (manifest.videoRepresentations[0].height != 1080) return false;
    if (manifest.videoRepresentations[0].baseUrl != "https://cdn.example.com/dash/video_1080.mp4") return false;

    // Video representation 2
    if (manifest.videoRepresentations[1].id != "v720") return false;
    if (manifest.videoRepresentations[1].width != 1280) return false;
    if (manifest.videoRepresentations[1].height != 720) return false;
    if (manifest.videoRepresentations[1].baseUrl != "https://cdn.example.com/dash/video_720.mp4") return false;

    // Audio representation
    if (manifest.audioRepresentations[0].id != "a128") return false;
    if (manifest.audioRepresentations[0].bandwidth != 128000) return false;
    if (manifest.audioRepresentations[0].baseUrl != "https://cdn.example.com/audio_128k.mp4") return false;

    return true;
}

DOPE_TEST(MediaDetector_UrlAndMimeAnalysis) {
    MediaDetector detector;

    if (!detector.IsMediaUrl("https://example.com/video.mp4")) return false;
    if (!detector.IsMediaUrl("https://example.com/stream.m3u8")) return false;
    if (!detector.IsMediaUrl("https://example.com/manifest.mpd")) return false;
    if (!detector.IsMediaUrl("https://example.com/track.flac")) return false;
    if (detector.IsMediaUrl("https://example.com/index.html")) return false;
    if (detector.IsMediaUrl("https://example.com/style.css")) return false;

    if (detector.DetectFormat("https://example.com/file.webm") != "WebM") return false;
    if (detector.DetectFormat("https://example.com/live/playlist.m3u8") != "HLS") return false;
    if (detector.DetectFormat("https://example.com/dash/vod.mpd") != "DASH") return false;
    if (detector.DetectFormat("https://example.com/song.m4a") != "M4A") return false;

    return true;
}

DOPE_TEST(NativeMessaging_FramingProtocol) {
    std::string payload = "{\"action\":\"ping\",\"version\":\"1.0.0\"}";
    uint32_t len = static_cast<uint32_t>(payload.size());

    // Pack 4-byte little-endian prefix
    uint8_t buffer[4 + 64];
    buffer[0] = static_cast<uint8_t>(len & 0xFF);
    buffer[1] = static_cast<uint8_t>((len >> 8) & 0xFF);
    buffer[2] = static_cast<uint8_t>((len >> 16) & 0xFF);
    buffer[3] = static_cast<uint8_t>((len >> 24) & 0xFF);
    std::memcpy(buffer + 4, payload.data(), len);

    // Unpack
    uint32_t readLen = static_cast<uint32_t>(buffer[0]) |
                      (static_cast<uint32_t>(buffer[1]) << 8) |
                      (static_cast<uint32_t>(buffer[2]) << 16) |
                      (static_cast<uint32_t>(buffer[3]) << 24);
    if (readLen != len) return false;

    std::string unpackedStr(reinterpret_cast<char*>(buffer + 4), readLen);
    if (unpackedStr != payload) return false;

    return true;
}
