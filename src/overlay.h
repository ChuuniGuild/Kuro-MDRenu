#pragma once

#include "overlay_policy.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace kuro {

void writeOverlayPreview(const std::wstring& pngPath, const std::wstring& bannerPath, const OverlaySnapshot& snapshot);

class Overlay {
public:
    Overlay() = default;
    ~Overlay() { stop(); }
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;
    void update(const OverlaySnapshot& snapshot);
    void setBannerPath(std::wstring path) { bannerPath_ = std::move(path); }
    void stop();

private:
    void ensureStarted();
    void threadMain(const std::wstring& bannerPath);
    std::mutex mu_;
    OverlaySnapshotTracker tracker_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<uintptr_t> hwnd_{0};
    std::thread worker_;
    std::wstring bannerPath_;
};

} // namespace kuro
