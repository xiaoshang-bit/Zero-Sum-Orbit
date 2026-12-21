#pragma once
#include <cstdint>
#include <memory>
#include <string>

namespace moonflight {
// All callbacks and lifetime changes run on the game window's UI thread.
class HtmlOpening {
public:
    enum class State { Starting, Playing, Finished, Skipped, Failed };
    static std::shared_ptr<HtmlOpening> open(int64_t window, const std::wstring& html,
                                             const std::wstring& profile);
    virtual ~HtmlOpening() = default;
    virtual State poll() = 0;
    virtual double seconds() const = 0;
    virtual long failure_code() const = 0;
};
}
