#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <set>

namespace djplayer::library {

enum class EntryType : std::uint8_t {
    ParentDir,
    Directory,
    AudioFile,
    UnsupportedFile,
};

enum class SortMode : std::uint8_t {
    Name = 0,      // Alphabetical by name
    BPM = 1,       // By BPM (requires analysis)
    Key = 2,       // By musical key
    Length = 3,    // By track length
    DateAdded = 4, // By date added
    Count
};

struct FileEntry {
    std::string name;          // Filename for display (UTF-8)
    std::string full_path;     // Full filesystem path (UTF-8)
    EntryType type{EntryType::UnsupportedFile};
    std::uint64_t file_size{0};
    // Analysis metadata (populated by analyzer)
    double bpm{0.0};
    std::string key;
    std::uint32_t length_seconds{0};
    bool analyzed{false};
    bool played{false};        // Played marker (BRW-003)

    [[nodiscard]] bool isDirectory() const noexcept {
        return type == EntryType::Directory || type == EntryType::ParentDir;
    }

    [[nodiscard]] bool isAudioFile() const noexcept {
        return type == EntryType::AudioFile;
    }
};

// Pure C++17 filesystem browser for microSD/storage navigation (SPEC §6.2, FMT-004).
// Enforces max 8 directory levels and up to 10,000 entries per folder.
// Filters hidden files ('.' and macOS '._*').
class FileBrowser {
public:
    static constexpr std::size_t kMaxDepth = 8;         // SPEC §6.2
    static constexpr std::size_t kMaxEntries = 10'000;  // SPEC §6.2

    FileBrowser();
    explicit FileBrowser(const std::string& root_path);
    ~FileBrowser() = default;

    // Sets the root navigation directory and refreshes entries.
    bool setRoot(const std::string& root_path);

    // Navigates into a specific directory.
    bool navigateTo(const std::string& path);

    // Navigates up to parent directory (if depth > 0).
    bool navigateUp();

    // Cursor movement (moves cursor_index_ clamped to [0, entries.size() - 1]).
    void moveCursor(int delta);
    void setCursor(std::size_t index);

    // Activates currently selected item.
    // If it's a directory, enters it and returns empty string.
    // If it's an audio file, returns its full UTF-8 path.
    std::string activateCurrent();

    // Sort mode control (SPEC BRW-006)
    void cycleSortMode();
    void setSortMode(SortMode mode);
    [[nodiscard]] SortMode sortMode() const noexcept { return sort_mode_; }

    // Position memory (SPEC BRW-014): save/restore cursor per directory
    void saveCursorPosition();
    void restoreCursorPosition();

    // Jump modes for long-press selector (SPEC BRW-004, BRW-005)
    enum class JumpMode : std::uint8_t { None, Alphabet, Page };
    void setJumpMode(JumpMode mode);
    [[nodiscard]] JumpMode jumpMode() const noexcept { return jump_mode_; }
    void jumpToLetter(char letter);
    void jumpToPage(std::size_t page);

    // Filter: show only audio files (SPEC BRW-009)
    void setFilterAudioOnly(bool enable);
    [[nodiscard]] bool filterAudioOnly() const noexcept { return filter_audio_only_; }

    // Played marker (SPEC BRW-003): mark track as played when loaded
    void markPlayed(const std::string& path);

    // Update entry metadata (BPM, key, length) after analysis
    void updateEntryMetadata(const std::string& path, double bpm, const std::string& key, std::uint32_t length_seconds);

    // Path and entries
    [[nodiscard]] const std::string& currentPath() const noexcept { return current_path_; }
    [[nodiscard]] const std::string& rootPath() const noexcept { return root_path_; }
    [[nodiscard]] const std::vector<FileEntry>& entries() const noexcept { return entries_; }
    [[nodiscard]] std::size_t cursorIndex() const noexcept { return cursor_index_; }
    [[nodiscard]] std::size_t currentDepth() const noexcept { return current_depth_; }
    [[nodiscard]] const FileEntry* selectedEntry() const noexcept;

    // Track navigation: select next/previous audio file (for TrackNext/TrackPrev)
    bool selectNextAudio();
    bool selectPrevAudio();

    // Checks whether a filename represents a supported audio extension.
    [[nodiscard]] static bool isSupportedAudioExtension(std::string_view filename) noexcept;

private:
    void refreshEntries();
    void sortEntries();

    std::string root_path_;
    std::string current_path_;
    std::vector<FileEntry> entries_;
    std::size_t cursor_index_{0};
    std::size_t current_depth_{0};

    SortMode sort_mode_{SortMode::Name};
    bool filter_audio_only_{false};
    JumpMode jump_mode_{JumpMode::None};
    std::map<std::string, std::size_t> cursor_positions_;  // Path -> cursor index
    std::set<std::string> played_files_;  // Set of played file paths
};

}  // namespace djplayer::library
