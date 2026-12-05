// Standalone loopback benchmark runner using DOPE's real C++ DirectDownloader engine.
#include "direct/DirectDownloader.hpp"
#include "model/DownloadTask.hpp"
#include "common/Sha256.hpp"
#include "common/Logger.hpp"

#include <QCoreApplication>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    if (argc < 4) {
        std::cerr << "Usage: dope_bench <probe|download> <url> <out_path> [connections]\n";
        return 2;
    }

    std::string mode = argv[1];
    std::string url = argv[2];
    std::string outPath = argv[3];
    uint32_t conns = (argc >= 5) ? static_cast<uint32_t>(std::stoul(argv[4])) : 16u;

    if (mode == "probe") {
        auto t0 = std::chrono::steady_clock::now();
        auto res = dope::DirectDownloader::ProbeUrl(url);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::cout << "{\"ok\":" << ((res.httpCode == 200 || res.httpCode == 206) ? "true" : "false")
                  << ",\"http_code\":" << res.httpCode
                  << ",\"elapsed_ms\":" << ms << "}\n";
        return (res.httpCode == 200 || res.httpCode == 206) ? 0 : 1;
    }

    std::error_code ec;
    std::filesystem::remove(outPath, ec);
    std::filesystem::remove(outPath + ".dope.part", ec);

    auto task = std::make_shared<dope::DownloadTask>("bench_task", dope::Protocol::DirectHttp, url, outPath);
    task->SetMaxConnections(conns);

    dope::DirectDownloader dl;
    dl.SetMaxConnections(conns);

    auto t0 = std::chrono::steady_clock::now();
    if (!dl.Start(task)) {
        std::cout << "{\"ok\":false,\"error\":\"Start failed\"}\n";
        return 1;
    }

    while (task->GetState() != dope::DownloadState::Completed &&
           task->GetState() != dope::DownloadState::Error) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    if (task->GetState() != dope::DownloadState::Completed) {
        std::cout << "{\"ok\":false,\"error\":\"" << task->GetErrorMessage() << "\"}\n";
        return 1;
    }

    uint64_t bytes = std::filesystem::file_size(outPath, ec);
    std::string sha = dope::Sha256::ComputeFile(outPath);
    double mbps = (ms > 0.0) ? (static_cast<double>(bytes) / (1024.0 * 1024.0)) / (ms / 1000.0) : 0.0;

    std::cout << "{\"ok\":true,\"bytes\":" << bytes
              << ",\"elapsed_ms\":" << ms
              << ",\"mbps\":" << mbps
              << ",\"connections\":" << conns
              << ",\"sha256\":\"" << sha << "\"}\n";
    return 0;
}
