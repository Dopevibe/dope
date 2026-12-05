#include "DashParser.hpp"
#include <QXmlStreamReader>
#include <QString>

namespace dope {

std::string DashParser::ResolveUri(const std::string& base, const std::string& relative) {
    if (relative.rfind("http://", 0) == 0 || relative.rfind("https://", 0) == 0) {
        return relative;
    }
    if (base.empty()) return relative;

    if (relative.rfind("/", 0) == 0) {
        auto schemeEnd = base.find("://");
        if (schemeEnd != std::string::npos) {
            auto hostEnd = base.find("/", schemeEnd + 3);
            if (hostEnd != std::string::npos) {
                return base.substr(0, hostEnd) + relative;
            }
            return base + relative;
        }
    }

    auto lastSlash = base.find_last_of('/');
    if (lastSlash != std::string::npos) {
        return base.substr(0, lastSlash + 1) + relative;
    }
    return base + "/" + relative;
}

DashManifest DashParser::Parse(const std::string& mpdXmlContent, const std::string& baseUrl) {
    DashManifest manifest;
    QXmlStreamReader xml(QString::fromStdString(mpdXmlContent));

    std::string currentAdaptationMime;
    std::string currentAdaptationType;
    std::string globalBaseUrl = baseUrl;

    while (!xml.atEnd() && !xml.hasError()) {
        auto token = xml.readNext();

        if (token == QXmlStreamReader::StartElement) {
            QString name = xml.name().toString();

            if (name == "MPD") {
                manifest.mediaDuration = xml.attributes().value("mediaPresentationDuration").toString().toStdString();
            } else if (name == "BaseURL" && currentAdaptationMime.empty()) {
                QString bUrl = xml.readElementText();
                if (!bUrl.isEmpty()) {
                    globalBaseUrl = ResolveUri(baseUrl, bUrl.toStdString());
                }
            } else if (name == "AdaptationSet") {
                currentAdaptationMime = xml.attributes().value("mimeType").toString().toStdString();
                currentAdaptationType = xml.attributes().value("contentType").toString().toStdString();
            } else if (name == "Representation") {
                DashRepresentation rep;
                rep.id = xml.attributes().value("id").toString().toStdString();
                rep.bandwidth = xml.attributes().value("bandwidth").toUInt();
                rep.width = xml.attributes().value("width").toUInt();
                rep.height = xml.attributes().value("height").toUInt();

                QString mime = xml.attributes().value("mimeType").toString();
                rep.mimeType = mime.isEmpty() ? currentAdaptationMime : mime.toStdString();
                rep.codecs = xml.attributes().value("codecs").toString().toStdString();

                bool isAudio = (currentAdaptationType == "audio" ||
                                rep.mimeType.find("audio") != std::string::npos ||
                                (rep.width == 0 && rep.height == 0 && rep.bandwidth < 256000));
                rep.isAudio = isAudio;

                // Look ahead for nested BaseURL
                while (!xml.atEnd()) {
                    auto inner = xml.readNext();
                    if (inner == QXmlStreamReader::StartElement && xml.name().toString() == "BaseURL") {
                        rep.baseUrl = ResolveUri(globalBaseUrl, xml.readElementText().toStdString());
                    } else if (inner == QXmlStreamReader::EndElement && xml.name().toString() == "Representation") {
                        break;
                    }
                }

                if (rep.baseUrl.empty()) {
                    rep.baseUrl = globalBaseUrl;
                }

                if (isAudio) {
                    manifest.audioRepresentations.push_back(rep);
                } else {
                    manifest.videoRepresentations.push_back(rep);
                }
            }
        } else if (token == QXmlStreamReader::EndElement) {
            if (xml.name().toString() == "AdaptationSet") {
                currentAdaptationMime.clear();
                currentAdaptationType.clear();
            }
        }
    }

    return manifest;
}

} // namespace dope
