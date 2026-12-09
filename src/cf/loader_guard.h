#pragma once

#include <cstdint>
#include <string>

namespace cf {

// Process-scoped single-instance guard preventing two loader paths from
// both installing detours in the same game process.
class LoaderGuard {
public:
    LoaderGuard() = default;
    ~LoaderGuard();

    LoaderGuard(const LoaderGuard&) = delete;
    LoaderGuard& operator=(const LoaderGuard&) = delete;

    bool     tryClaim(uint64_t instanceTag, const std::wstring& scopeName = L"");
    void     release() noexcept;
    bool     isOwner() const noexcept { return isOwner_; }
    uint64_t activeOwnerTag() const noexcept { return observedOwner_; }
    uint32_t generation() const noexcept { return observedGeneration_; }

private:
    void*    mutexHandle_        = nullptr;
    void*    mappingHandle_      = nullptr;
    void*    mappedView_         = nullptr;
    uint64_t selfTag_            = 0u;
    uint64_t observedOwner_      = 0u;
    uint32_t observedGeneration_ = 0u;
    bool     isOwner_            = false;
};

}  // namespace cf
