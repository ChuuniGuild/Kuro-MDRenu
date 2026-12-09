#pragma once

#include <cstdint>
#include <string>

namespace mm {

class LoaderGuard {
public:
    LoaderGuard() = default;
    ~LoaderGuard() noexcept { release(); }

    LoaderGuard(const LoaderGuard&) = delete;
    LoaderGuard& operator=(const LoaderGuard&) = delete;

    bool tryClaim(uint64_t ownerTag, const std::wstring& scopeName = {}) noexcept;
    void release() noexcept;

    bool     isOwner() const noexcept { return isOwner_; }
    uint64_t activeOwnerTag() const noexcept { return activeOwnerTag_; }
    uint32_t generation() const noexcept { return generation_; }

private:
    void*    mutexHandle_    = nullptr;
    void*    mappingHandle_  = nullptr;
    void*    mappingView_    = nullptr;
    uint64_t ownerTag_       = 0u;
    uint64_t activeOwnerTag_ = 0u;
    uint32_t generation_     = 0u;
    bool     isOwner_        = false;
};

}  // namespace mm
