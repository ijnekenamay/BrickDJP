#include "core/library/FileBrowser.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

namespace djplayer::library {
namespace {

constexpr std::size_t kBrowseVisibleRows = 9;  // Matches main.cpp

std::filesystem::path pathFromUtf8(std::string_view text) {
    return std::filesystem::u8path(text.begin(), text.end());
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

bool isHiddenFile(std::string_view filename) noexcept {
    if (filename.empty()) {
        return false;
    }
    // Files starting with '.' or macOS '._*' (FMT-004)
    if (filename.front() == '.') {
        return true;
    }
    if (filename.size() >= 2 && filename[0] == '.' && filename[1] == '_') {
        return true;
    }
    return false;
}

// Comparator functions for sorting
bool compareByName(const FileEntry& a, const FileEntry& b) {
    const std::string la = toLowerAscii(a.name);
    const std::string lb = toLowerAscii(b.name);
    if (la != lb) {
        return la < lb;
    }
    return a.name < b.name;
}

bool compareByBpm(const FileEntry& a, const FileEntry& b) {
    if (a.bpm != b.bpm) return a.bpm < b.bpm;
    return compareByName(a, b);
}

bool compareByKey(const FileEntry& a, const FileEntry& b) {
    if (a.key != b.key) return a.key < b.key;
    return compareByName(a, b);
}

bool compareByLength(const FileEntry& a, const FileEntry& b) {
    if (a.length_seconds != b.length_seconds) return a.length_seconds < b.length_seconds;
    return compareByName(a, b);
}

bool compareByDateAdded(const FileEntry& a, const FileEntry& b) {
    // For now, fall back to name since we don't have date added
    return compareByName(a, b);
}

}  // anonymous namespace

// Member functions

FileBrowser::FileBrowser() = default;

FileBrowser::FileBrowser(const std::string& root_path) {
    setRoot(root_path);
}

bool FileBrowser::setRoot(const std::string& root_path) {
    std::error_code ec;
    const std::filesystem::path p = pathFromUtf8(root_path);
    if (!std::filesystem::is_directory(p, ec)) {
        return false;
    }

    root_path_ = std::filesystem::canonical(p, ec).u8string();
    if (ec) {
        root_path_ = p.u8string();
    }
    current_path_ = root_path_;
    current_depth_ = 0;
    cursor_index_ = 0;
    refreshEntries();
    return true;
}

bool FileBrowser::navigateTo(const std::string& path) {
    std::error_code ec;
    const std::filesystem::path target = pathFromUtf8(path);
    if (!std::filesystem::is_directory(target, ec)) {
        return false;
    }

    const std::filesystem::path canonical_root = pathFromUtf8(root_path_);
    const std::filesystem::path canonical_target = std::filesystem::canonical(target, ec);
    if (ec) {
        return false;
    }

    // Calculate relative depth from root
    std::size_t depth = 0;
    std::filesystem::path cur = canonical_target;
    while (cur != canonical_root && cur.has_parent_path() && cur != cur.parent_path()) {
        ++depth;
        cur = cur.parent_path();
        if (depth > kMaxDepth) {
            return false;  // Exceeded max depth (SPEC §6.2)
        }
    }

    if (cur != canonical_root && canonical_target != canonical_root) {
        // Target is outside the root sandbox
        return false;
    }

    current_path_ = canonical_target.u8string();
    current_depth_ = depth;
    cursor_index_ = 0;
    refreshEntries();
    return true;
}

bool FileBrowser::navigateUp() {
    if (current_depth_ == 0 || current_path_ == root_path_) {
        return false;
    }

    const std::filesystem::path cur = pathFromUtf8(current_path_);
    if (!cur.has_parent_path()) {
        return false;
    }

    return navigateTo(cur.parent_path().u8string());
}

void FileBrowser::moveCursor(int delta) {
    if (entries_.empty()) {
        cursor_index_ = 0;
        return;
    }

    const auto max_index = static_cast<int>(entries_.size() - 1);
    const int new_index = static_cast<int>(cursor_index_) + delta;
    cursor_index_ = static_cast<std::size_t>(std::clamp(new_index, 0, max_index));
}

bool FileBrowser::selectNextAudio() {
    if (entries_.empty()) return false;
    std::size_t start = cursor_index_;
    std::size_t i = (start + 1) % entries_.size();
    while (i != start) {
        if (entries_[i].isAudioFile()) {
            cursor_index_ = i;
            return true;
        }
        i = (i + 1) % entries_.size();
    }
    return false;
}

bool FileBrowser::selectPrevAudio() {
    if (entries_.empty()) return false;
    std::size_t start = cursor_index_;
    std::size_t i = (start == 0) ? entries_.size() - 1 : start - 1;
    while (i != start) {
        if (entries_[i].isAudioFile()) {
            cursor_index_ = i;
            return true;
        }
        i = (i == 0) ? entries_.size() - 1 : i - 1;
    }
    return false;
}

void FileBrowser::setCursor(std::size_t index) {
    if (entries_.empty()) {
        cursor_index_ = 0;
        return;
    }
    cursor_index_ = std::min(index, entries_.size() - 1);
}

const FileEntry* FileBrowser::selectedEntry() const noexcept {
    if (cursor_index_ < entries_.size()) {
        return &entries_[cursor_index_];
    }
    return nullptr;
}

std::string FileBrowser::activateCurrent() {
    // Save cursor position before navigating away
    saveCursorPosition();

    const FileEntry* entry = selectedEntry();
    if (entry == nullptr) {
        return "";
    }

    if (entry->type == EntryType::ParentDir) {
        navigateUp();
        return "";
    }

    if (entry->type == EntryType::Directory) {
        navigateTo(entry->full_path);
        return "";
    }

    if (entry->type == EntryType::AudioFile) {
        return entry->full_path;
    }

    return "";
}

void FileBrowser::cycleSortMode() {
    sort_mode_ = static_cast<SortMode>((static_cast<std::uint8_t>(sort_mode_) + 1) %
                                       static_cast<std::uint8_t>(SortMode::Count));
    refreshEntries();
}

void FileBrowser::setSortMode(SortMode mode) {
    sort_mode_ = mode;
    refreshEntries();
}

void FileBrowser::saveCursorPosition() {
    if (!current_path_.empty() && cursor_index_ < entries_.size()) {
        cursor_positions_[current_path_] = cursor_index_;
    }
}

void FileBrowser::restoreCursorPosition() {
    auto it = cursor_positions_.find(current_path_);
    if (it != cursor_positions_.end() && it->second < entries_.size()) {
        cursor_index_ = it->second;
    }
}

void FileBrowser::setJumpMode(JumpMode mode) {
    jump_mode_ = mode;
}

void FileBrowser::jumpToLetter(char letter) {
    if (jump_mode_ != JumpMode::Alphabet) return;
    
    const char target = std::toupper(static_cast<unsigned char>(letter));
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (!entries_[i].name.empty()) {
            char first = std::toupper(static_cast<unsigned char>(entries_[i].name[0]));
            if (first == target) {
                setCursor(i);
                break;
            }
        }
    }
}

void FileBrowser::jumpToPage(std::size_t page) {
    if (jump_mode_ != JumpMode::Page) return;
    
    std::size_t page_size = kBrowseVisibleRows;
    std::size_t target = page * page_size;
    if (target < entries_.size()) {
        setCursor(target);
    } else if (!entries_.empty()) {
        setCursor(entries_.size() - 1);
    }
}

void FileBrowser::setFilterAudioOnly(bool enable) {
    filter_audio_only_ = enable;
    refreshEntries();
}

void FileBrowser::refreshEntries() {
    // Save cursor position before refresh
    std::size_t old_cursor = cursor_index_;
    
    entries_.clear();
    cursor_index_ = 0;

    if (current_path_.empty()) {
        return;
    }

    // 1. Add ".." entry if not at root
    if (current_depth_ > 0 && current_path_ != root_path_) {
        FileEntry parent;
        parent.name = "..";
        parent.full_path = pathFromUtf8(current_path_).parent_path().u8string();
        parent.type = EntryType::ParentDir;
        entries_.push_back(std::move(parent));
    }

    std::error_code ec;
    const std::filesystem::path dir_path = pathFromUtf8(current_path_);
    std::filesystem::directory_iterator it(dir_path, ec);
    if (ec) {
        return;
    }

    std::vector<FileEntry> dirs;
    std::vector<FileEntry> audio_files;
    std::vector<FileEntry> other_files;

    for (const auto& entry : it) {
        if (entries_.size() + dirs.size() + audio_files.size() + other_files.size() >= kMaxEntries) {
            break;  // Limit 10,000 entries (SPEC §6.2)
        }

        const auto filename = entry.path().filename().u8string();
        if (isHiddenFile(filename)) {
            continue;  // Skip hidden and macOS meta files (FMT-004)
        }

        FileEntry item;
        item.name = filename;
        item.full_path = entry.path().u8string();

        if (entry.is_directory(ec)) {
            item.type = EntryType::Directory;
            dirs.push_back(std::move(item));
        } else if (entry.is_regular_file(ec)) {
            item.file_size = entry.file_size(ec);
            if (isSupportedAudioExtension(filename)) {
                item.type = EntryType::AudioFile;
                audio_files.push_back(std::move(item));
            } else {
                item.type = EntryType::UnsupportedFile;
                other_files.push_back(std::move(item));
            }
        }
    }

    // Sort based on current sort mode
    switch (sort_mode_) {
        case SortMode::Name:
            std::sort(dirs.begin(), dirs.end(), compareByName);
            std::sort(audio_files.begin(), audio_files.end(), compareByName);
            std::sort(other_files.begin(), other_files.end(), compareByName);
            break;
        case SortMode::BPM:
            std::sort(audio_files.begin(), audio_files.end(), compareByBpm);
            std::sort(dirs.begin(), dirs.end(), compareByName);
            std::sort(other_files.begin(), other_files.end(), compareByName);
            break;
        case SortMode::Key:
            std::sort(audio_files.begin(), audio_files.end(), compareByKey);
            std::sort(dirs.begin(), dirs.end(), compareByName);
            std::sort(other_files.begin(), other_files.end(), compareByName);
            break;
        case SortMode::Length:
            std::sort(audio_files.begin(), audio_files.end(), compareByLength);
            std::sort(dirs.begin(), dirs.end(), compareByName);
            std::sort(other_files.begin(), other_files.end(), compareByName);
            break;
        case SortMode::DateAdded:
            std::sort(audio_files.begin(), audio_files.end(), compareByDateAdded);
            std::sort(dirs.begin(), dirs.end(), compareByName);
            std::sort(other_files.begin(), other_files.end(), compareByName);
            break;
        case SortMode::Count:
            break;  // Should never happen
    }

    entries_.insert(entries_.end(), dirs.begin(), dirs.end());
    if (!filter_audio_only_) {
        entries_.insert(entries_.end(), audio_files.begin(), audio_files.end());
        entries_.insert(entries_.end(), other_files.begin(), other_files.end());
    } else {
        entries_.insert(entries_.end(), audio_files.begin(), audio_files.end());
    }

    // Restore played markers from persistent set
    for (auto& entry : entries_) {
        if (entry.isAudioFile() && played_files_.count(entry.full_path)) {
            entry.played = true;
        }
    }

    // Restore cursor position
    if (old_cursor < entries_.size()) {
        cursor_index_ = old_cursor;
    } else if (!entries_.empty()) {
        cursor_index_ = entries_.size() - 1;
    } else {
        cursor_index_ = 0;
    }
}

bool FileBrowser::isSupportedAudioExtension(std::string_view filename) noexcept {
    const auto dot_pos = filename.rfind('.');
    if (dot_pos == std::string_view::npos) {
        return false;
    }

    const std::string ext = toLowerAscii(filename.substr(dot_pos));
    return ext == ".wav" || ext == ".wave" ||
           ext == ".mp3" ||
           ext == ".flac" || ext == ".fla";
}

void FileBrowser::markPlayed(const std::string& path) {
    played_files_.insert(path);
    for (auto& entry : entries_) {
        if (entry.full_path == path && entry.isAudioFile()) {
            entry.played = true;
            break;
        }
    }
}

void FileBrowser::updateEntryMetadata(const std::string& path, double bpm, const std::string& key, std::uint32_t length_seconds) {
    for (auto& entry : entries_) {
        if (entry.full_path == path && entry.isAudioFile()) {
            entry.bpm = bpm;
            entry.key = key;
            entry.length_seconds = length_seconds;
            entry.analyzed = true;
            break;
        }
    }
}

}  // namespace djplayer::library