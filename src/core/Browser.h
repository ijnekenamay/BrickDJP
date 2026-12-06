#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace brickdjp {

constexpr int kBrowserGroupCount = 46;
constexpr int kBrowserHeaderHeight = 48;
constexpr int kBrowserTabHeight = 64;
constexpr int kBrowserRowHeight = 82;
constexpr int kBrowserHeight = 768;

inline int browserVisibleRows(int height = kBrowserHeight) {
    return std::max(0, (height - kBrowserHeaderHeight - kBrowserTabHeight) /
                           kBrowserRowHeight);
}

struct BrowserEntry {
    std::string name;
    std::u32string key;
    uint8_t group = kBrowserGroupCount - 1;
    bool directory = false;
};

BrowserEntry makeBrowserEntry(std::string name, bool directory);
bool browserEntryLess(const BrowserEntry& a, const BrowserEntry& b);

struct BrowserListing {
    std::filesystem::path directory;
    std::vector<BrowserEntry> entries;
    std::array<int, kBrowserGroupCount> first{};
    std::string error;
    uint64_t scanMicroseconds = 0;
    uint64_t sortMicroseconds = 0;
};

class BrowserScanner {
public:
    BrowserScanner() = default;
    ~BrowserScanner();
    BrowserScanner(const BrowserScanner&) = delete;
    BrowserScanner& operator=(const BrowserScanner&) = delete;
    bool request(const std::filesystem::path& directory, std::string& error);
    bool take(BrowserListing& listing);

private:
    void run();
    std::mutex mutex_;
    std::condition_variable condition_;
    std::thread thread_;
    std::filesystem::path requested_;
    BrowserListing result_;
    std::atomic<uint64_t> serial_{0};
    bool pending_ = false;
    bool ready_ = false;
    bool stopping_ = false;
};

struct BrowserPosition {
    std::string name;
    int offset = 0;
    bool directory = false;
};

struct BrowserHistory {
    std::filesystem::path lastDirectory;
    std::map<std::filesystem::path, BrowserPosition> folders;
};

bool loadBrowserHistory(const std::filesystem::path& file, BrowserHistory& history,
                        std::string& error);
bool saveBrowserHistory(const std::filesystem::path& file, const BrowserHistory& history,
                        std::string& error);
int browserFindSelection(const std::vector<BrowserEntry>& entries,
                         const BrowserPosition& position);
int browserGroupJump(const std::array<int, kBrowserGroupCount>& first,
                     int currentGroup, int direction);
int browserScrollOffset(int selected, int offset, int count, int rows);

} // namespace brickdjp
