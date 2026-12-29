#include "core/Browser.h"

#include "core/Playlist.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <string_view>
#include <system_error>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace brickdjp {
namespace fs = std::filesystem;
namespace {

std::u32string decodeUtf8(const std::string& text) {
    std::u32string out;
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i++]);
        char32_t cp = first;
        int extra = 0;
        if (first >= 0xC2 && first <= 0xDF) { cp = first & 0x1F; extra = 1; }
        else if (first >= 0xE0 && first <= 0xEF) { cp = first & 0x0F; extra = 2; }
        else if (first >= 0xF0 && first <= 0xF4) { cp = first & 0x07; extra = 3; }
        else if (first >= 0x80) { out.push_back(0xFFFD); continue; }
        std::size_t start = i;
        while (extra > 0 && i < text.size() &&
               (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) {
            cp = (cp << 6) | (static_cast<unsigned char>(text[i++]) & 0x3F);
            --extra;
        }
        if (extra != 0 || (i - start == 2 && cp < 0x800) ||
            (i - start == 3 && cp < 0x10000) || cp > 0x10FFFF ||
            (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
        out.push_back(cp);
    }
    return out;
}

char32_t normalizeChar(char32_t cp) {
    static constexpr char32_t halfKana[] =
        U"。｢｣、・ヲァィゥェォャュョッーアイウエオカキクケコサシスセソ"
        U"タチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレロワン";
    if (cp >= 0xFF01 && cp <= 0xFF5E) cp -= 0xFEE0;
    else if (cp >= 0xFF61 && cp <= 0xFF9D) cp = halfKana[cp - 0xFF61];
    if (cp == 0x3000) cp = U' ';
    if (cp >= U'A' && cp <= U'Z') cp += U'a' - U'A';
    if (cp >= 0x30A1 && cp <= 0x30F6) cp -= 0x60;
    else if (cp >= 0x30F7 && cp <= 0x30FA) {
        constexpr char32_t bases[] = {U'わ', U'ゐ', U'ゑ', U'を'};
        cp = bases[cp - 0x30F7];
    }
    return cp;
}

bool ignoredPrefix(char32_t cp) {
    if (cp <= 0x7F) return !((cp >= U'a' && cp <= U'z') ||
                             (cp >= U'0' && cp <= U'9'));
    return (cp >= 0x2000 && cp <= 0x206F) ||
           (cp >= 0x3000 && cp <= 0x303F) || cp == 0x30FB;
}

int groupFor(char32_t cp) {
    if (cp >= U'1' && cp <= U'9') return static_cast<int>(cp - U'1');
    if (cp >= U'a' && cp <= U'z') return 9 + static_cast<int>(cp - U'a');
    constexpr const char32_t* rows[] = {
        U"あいうえおぁぃぅぇぉゔ",
        U"かきくけこがぎぐげごゕゖ",
        U"さしすせそざじずぜぞ",
        U"たちつてとだぢづでどっ",
        U"なにぬねの",
        U"はひふへほばびぶべぼぱぴぷぺぽ",
        U"まみむめも",
        U"やゆよゃゅょ",
        U"らりるれろ",
        U"わゐゑをんゎ"
    };
    for (int i = 0; i < 10; ++i) {
        if (std::u32string_view(rows[i]).find(cp) != std::u32string_view::npos)
            return 35 + i;
    }
    return 45;
}

bool audioFile(const fs::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return ext == ".wav" || ext == ".mp3" || ext == ".flac" ||
           ext == ".m4a" || ext == ".aac" ||
           ext == ".aif" || ext == ".aiff";
}

BrowserListing scanDirectory(fs::path directory, const std::atomic<uint64_t>& serial,
                             uint64_t request) {
    const auto started = std::chrono::steady_clock::now();
    BrowserListing result;
    result.first.fill(-1);
    std::error_code ec;
    while (!directory.empty() && !fs::is_directory(directory, ec)) {
        if (ec && ec != std::errc::no_such_file_or_directory &&
            ec != std::errc::not_a_directory) {
            result.error = "CANNOT READ FOLDER: " + ec.message();
            return result;
        }
        ec.clear();
        const fs::path parent = directory.parent_path();
        if (parent == directory) break;
        directory = parent;
    }
    result.directory = directory;
    fs::directory_iterator it(directory, ec), end;
    if (ec) {
        result.error = "CANNOT READ FOLDER: " + ec.message();
        return result;
    }
    for (; it != end; it.increment(ec)) {
        if (serial.load(std::memory_order_relaxed) != request) return {};
        if (ec) break;
        std::error_code typeError;
        const bool folder = it->is_directory(typeError);
        const bool regular = !folder && it->is_regular_file(typeError);
        if (typeError) {
            if (typeError == std::errc::no_such_file_or_directory) continue;
            result.error = "CANNOT READ FOLDER ENTRY: " + typeError.message();
            return result;
        }
        const std::string filename = it->path().filename().u8string();
        if (filename.rfind("._", 0) == 0) continue;  // macOS AppleDouble
        const bool playlist = regular && isPlaylistFile(it->path());
        if (folder || (regular && (audioFile(it->path()) || playlist))) {
            result.entries.push_back(makeBrowserEntry(
                filename, folder, playlist));
        }
    }
    if (ec) {
        result.error = "CANNOT READ FOLDER: " + ec.message();
        return result;
    }
    const auto sorting = std::chrono::steady_clock::now();
    result.scanMicroseconds = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(sorting - started).count());
    std::sort(result.entries.begin(), result.entries.end(), browserEntryLess);
    for (std::size_t i = 0; i < result.entries.size(); ++i) {
        int& first = result.first[result.entries[i].group];
        if (first < 0) first = static_cast<int>(i);
    }
    result.sortMicroseconds = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - sorting).count());
    return result;
}

} // namespace

BrowserEntry makeBrowserEntry(std::string name, bool directory, bool playlist) {
    BrowserEntry result;
    result.name = std::move(name);
    result.directory = directory;
    result.playlist = playlist;
    for (char32_t cp : decodeUtf8(result.name)) {
        cp = normalizeChar(cp);
        if (cp != 0x3099 && cp != 0x309A && cp != 0xFF9E && cp != 0xFF9F)
            result.key.push_back(cp);
    }
    std::size_t start = 0;
    while (start < result.key.size() && ignoredPrefix(result.key[start])) ++start;
    if (result.key.compare(start, 4, U"the ") == 0) {
        start += 4;
        while (start < result.key.size() && ignoredPrefix(result.key[start])) ++start;
    }
    result.key.erase(0, start);
    if (!result.key.empty()) result.group = static_cast<uint8_t>(groupFor(result.key[0]));
    return result;
}

bool browserEntryLess(const BrowserEntry& a, const BrowserEntry& b) {
    if (a.directory != b.directory) return a.directory;
    if (a.group != b.group) return a.group < b.group;
    if (a.key != b.key) return a.key < b.key;
    return a.name < b.name;
}

BrowserScanner::~BrowserScanner() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        serial_.fetch_add(1, std::memory_order_relaxed);
    }
    condition_.notify_one();
    if (thread_.joinable()) thread_.join();
}

bool BrowserScanner::request(const fs::path& directory, std::string& error) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        requested_ = directory;
        serial_.fetch_add(1, std::memory_order_relaxed);
        pending_ = true;
        ready_ = false;
        if (!thread_.joinable()) {
            try {
                thread_ = std::thread(&BrowserScanner::run, this);
            } catch (const std::system_error& exception) {
                pending_ = false;
                error = std::string("BROWSER SCANNER START FAILED: ") + exception.what();
                return false;
            }
        }
    }
    error.clear();
    condition_.notify_one();
    return true;
}

bool BrowserScanner::take(BrowserListing& listing) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!ready_) return false;
    listing = std::move(result_);
    ready_ = false;
    return true;
}

void BrowserScanner::run() {
    for (;;) {
        fs::path directory;
        uint64_t request;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            condition_.wait(lock, [this] { return stopping_ || pending_; });
            if (stopping_) return;
            directory = requested_;
            request = serial_.load(std::memory_order_relaxed);
            pending_ = false;
        }
        BrowserListing listing = scanDirectory(directory, serial_, request);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!stopping_ && request == serial_.load(std::memory_order_relaxed)) {
                result_ = std::move(listing);
                ready_ = true;
            }
        }
    }
}

int browserFindSelection(const std::vector<BrowserEntry>& entries,
                         const BrowserPosition& position) {
    if (entries.empty() || position.name.empty()) return 0;
    for (std::size_t i = 0; i < entries.size(); ++i)
        if (entries[i].name == position.name) return static_cast<int>(i);
    const BrowserEntry key = makeBrowserEntry(position.name, position.directory);
    const auto it = std::lower_bound(entries.begin(), entries.end(), key, browserEntryLess);
    return static_cast<int>(std::min<std::size_t>(it - entries.begin(), entries.size() - 1));
}

int browserGroupJump(const std::array<int, kBrowserGroupCount>& first,
                     int currentGroup, int direction) {
    if (direction != -1 && direction != 1) return -1;
    for (int group = currentGroup + direction;
         group >= 0 && group < kBrowserGroupCount; group += direction) {
        if (first[group] >= 0) return first[group];
    }
    return -1;
}

int browserScrollOffset(int selected, int offset, int count, int rows) {
    if (rows <= 0 || count <= 0) return 0;
    const int margin = std::min(2, (rows - 1) / 2);
    if (selected < offset + margin) offset = selected - margin;
    if (selected >= offset + rows - margin) offset = selected - rows + margin + 1;
    return std::clamp(offset, 0, std::max(0, count - rows));
}

bool loadBrowserHistory(const fs::path& file, BrowserHistory& history, std::string& error) {
    std::error_code ec;
    if (!fs::exists(file, ec)) {
        if (ec) error = "BROWSER STATE CHECK FAILED: " + ec.message();
        return false;
    }
    std::ifstream in(file, std::ios::binary);
    std::string magic, last;
    unsigned version = 0;
    std::size_t count = 0;
    if (!(in >> magic >> version >> std::quoted(last) >> count) ||
        magic != "BRICKDJP_BROWSER" || version != 1 || count > 10000) {
        error = "BROWSER STATE INVALID";
        return false;
    }
    BrowserHistory loaded;
    loaded.lastDirectory = fs::u8path(last);
    for (std::size_t i = 0; i < count; ++i) {
        std::string dir, name;
        int offset = 0, folder = 0;
        if (!(in >> std::quoted(dir) >> std::quoted(name) >> offset >> folder) ||
            dir.empty() || offset < 0 || (folder != 0 && folder != 1)) {
            error = "BROWSER STATE INVALID";
            return false;
        }
        loaded.folders.emplace(fs::u8path(dir), BrowserPosition{name, offset, folder != 0});
    }
    in >> std::ws;
    if (!in.eof()) { error = "BROWSER STATE INVALID"; return false; }
    history = std::move(loaded);
    error.clear();
    return true;
}

bool saveBrowserHistory(const fs::path& file, const BrowserHistory& history,
                        std::string& error) {
    std::error_code ec;
    if (!file.parent_path().empty()) fs::create_directories(file.parent_path(), ec);
    if (ec) { error = "BROWSER STATE DIRECTORY FAILED: " + ec.message(); return false; }
    fs::path temporary = file;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << "BRICKDJP_BROWSER 1 " << std::quoted(history.lastDirectory.u8string())
            << ' ' << history.folders.size() << '\n';
        for (const auto& pair : history.folders) {
            out << std::quoted(pair.first.u8string()) << ' '
                << std::quoted(pair.second.name) << ' ' << pair.second.offset << ' '
                << (pair.second.directory ? 1 : 0) << '\n';
        }
        out.flush();
        if (!out) { error = "BROWSER STATE WRITE FAILED"; return false; }
    }
#if defined(_WIN32)
    if (!MoveFileExW(temporary.c_str(), file.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = "BROWSER STATE REPLACE FAILED";
        return false;
    }
#else
    fs::rename(temporary, file, ec);
    if (ec) { error = "BROWSER STATE REPLACE FAILED: " + ec.message(); return false; }
#endif
    error.clear();
    return true;
}

} // namespace brickdjp
