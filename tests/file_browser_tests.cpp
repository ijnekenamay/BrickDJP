#include "core/library/FileBrowser.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

using djplayer::library::EntryType;
using djplayer::library::FileBrowser;

const char* gTestName = "startup";

#define expect(cond) do { \
    if (!(cond)) { \
        std::fprintf(stderr, "file_browser test failed at line %d: %s (%s)\n", __LINE__, gTestName, #cond); \
        std::abort(); \
    } \
} while(0)

std::filesystem::path createTestSandbox() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "djplayer_browser_tests";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    return root;
}

void createEmptyFile(const std::filesystem::path& path) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    ofs.write("test", 4);
}

void testNavigationAndExtensions() {
    gTestName = "Navigation and Audio Extensions";
    const auto root = createTestSandbox();

    // Create directories
    std::error_code ec;
    std::filesystem::create_directories(root / "House", ec);
    std::filesystem::create_directories(root / "Techno", ec);

    // Create files
    createEmptyFile(root / "track1.wav");
    createEmptyFile(root / "TRACK2.WAV");
    createEmptyFile(root / "song3.MP3");
    createEmptyFile(root / "audio4.flac");
    createEmptyFile(root / "cover.jpg");         // Unsupported
    createEmptyFile(root / ".hidden_track.wav");  // Hidden
    createEmptyFile(root / "._track1.wav");       // macOS meta

    FileBrowser browser(root.u8string());
    expect(browser.rootPath() == browser.currentPath());
    expect(browser.currentDepth() == 0);

    const auto& entries = browser.entries();
    // Expected: House (dir), Techno (dir), audio4.flac, song3.MP3, track1.wav, TRACK2.WAV, cover.jpg (unsupported)
    // Hidden files (.hidden_track.wav, ._track1.wav) must be filtered out!
    expect(entries.size() == 7);

    // Dirs first
    expect(entries[0].type == EntryType::Directory && entries[0].name == "House");
    expect(entries[1].type == EntryType::Directory && entries[1].name == "Techno");

    // Audio files next
    std::size_t audio_count = 0;
    std::size_t unsupported_count = 0;
    for (const auto& e : entries) {
        if (e.isAudioFile()) {
            ++audio_count;
        } else if (e.type == EntryType::UnsupportedFile) {
            ++unsupported_count;
        }
    }
    expect(audio_count == 4);
    expect(unsupported_count == 1);

    // Cursor navigation
    expect(browser.cursorIndex() == 0);
    browser.moveCursor(1);
    expect(browser.cursorIndex() == 1);
    expect(browser.selectedEntry()->name == "Techno");

    // Enter folder
    const std::string activated_dir = browser.activateCurrent();
    expect(activated_dir.empty());  // Entering dir returns empty string
    expect(browser.currentDepth() == 1);
    expect(browser.entries().size() == 1);  // Only ".." parent entry
    expect(browser.entries()[0].type == EntryType::ParentDir);

    // Activate ".." to go back
    const std::string back_res = browser.activateCurrent();
    expect(back_res.empty());
    expect(browser.currentDepth() == 0);
    expect(browser.currentPath() == browser.rootPath());

    // Select audio file
    browser.setCursor(2);
    expect(browser.selectedEntry()->isAudioFile());
    const std::string file_path = browser.activateCurrent();
    expect(!file_path.empty());
    expect(file_path.find("audio4.flac") != std::string::npos);

    std::filesystem::remove_all(root, ec);
}

void testMaxDepthLimit() {
    gTestName = "Max depth 8 enforcement (SPEC §6.2)";
    const auto root = createTestSandbox();

    // Create 9 nested directories: d1/d2/d3/d4/d5/d6/d7/d8/d9
    std::filesystem::path current = root;
    std::error_code ec;
    for (int i = 1; i <= 9; ++i) {
        current /= ("level_" + std::to_string(i));
        std::filesystem::create_directories(current, ec);
    }

    FileBrowser browser(root.u8string());
    for (int i = 1; i <= 8; ++i) {
        // At depth 0: index 0 is the subdirectory
        // At depth > 0: index 0 is "..", index 1 is the subdirectory
        std::size_t dir_index = (browser.currentDepth() == 0) ? 0 : 1;
        browser.setCursor(dir_index);
        browser.activateCurrent();
        expect(browser.currentDepth() == static_cast<std::size_t>(i));
    }

    // At depth 8, entering depth 9 must be rejected
    expect(browser.currentDepth() == 8);
    browser.setCursor(1);  // Index 0 is "..", Index 1 is "level_9"
    expect(browser.selectedEntry()->name == "level_9");
    browser.activateCurrent();
    // Must remain at depth 8!
    expect(browser.currentDepth() == 8);

    std::filesystem::remove_all(root, ec);
}

}  // namespace

int main() {
    testNavigationAndExtensions();
    testMaxDepthLimit();

    std::printf("file_browser_tests passed\n");
    return 0;
}
