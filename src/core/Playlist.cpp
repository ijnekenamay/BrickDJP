#include "core/Playlist.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace brickdjp {
namespace fs = std::filesystem;
namespace {

std::string lowerExtension(const fs::path& path) {
    std::string extension = path.extension().u8string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension;
}

std::string trim(const std::string& text) {
    std::size_t first = 0;
    while (first < text.size() &&
           std::isspace(static_cast<unsigned char>(text[first]))) ++first;
    std::size_t last = text.size();
    while (last > first &&
           std::isspace(static_cast<unsigned char>(text[last - 1]))) --last;
    return text.substr(first, last - first);
}

bool startsWith(const std::string& text, const char* prefix) {
    const std::size_t length = std::char_traits<char>::length(prefix);
    return text.size() >= length && text.compare(0, length, prefix) == 0;
}

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string percentDecode(const std::string& text) {
    std::string decoded;
    decoded.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size()) {
            const int high = hexValue(text[i + 1]);
            const int low = hexValue(text[i + 2]);
            if (high >= 0 && low >= 0) {
                decoded.push_back(static_cast<char>(high * 16 + low));
                i += 2;
                continue;
            }
        }
        decoded.push_back(text[i]);
    }
    return decoded;
}

fs::path resolveEntryPath(const fs::path& playlistPath, std::string value) {
    value = trim(value);
    if (startsWith(value, "file://")) {
        value = percentDecode(value.substr(7));
        // file://localhost/path and file:///path both name a local path.
        if (startsWith(value, "localhost/")) value.erase(0, 9);
#if defined(_WIN32)
        if (value.size() > 2 && value[0] == '/' && value[2] == ':')
            value.erase(0, 1);
#endif
    }
    // Playlists written on Windows commonly use backslashes. Treat them as
    // separators on every platform; a literal backslash in a Unix filename is
    // far less likely in a DJ library than a Windows-authored playlist.
    std::replace(value.begin(), value.end(), '\\', '/');
    fs::path path = fs::u8path(value);
    if (path.is_relative()) path = playlistPath.parent_path() / path;
    return path.lexically_normal();
}

std::string entryTitle(const PlaylistEntry& entry) {
    if (!entry.title.empty()) return entry.title;
    const std::string stem = entry.path.stem().u8string();
    return stem.empty() ? entry.path.filename().u8string() : stem;
}

bool replaceFile(const fs::path& temporary, const fs::path& destination,
                 std::string& error) {
#if defined(_WIN32)
    if (!MoveFileExW(temporary.c_str(), destination.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = "PLAYLIST REPLACE FAILED";
        return false;
    }
#else
    std::error_code ec;
    fs::rename(temporary, destination, ec);
    if (ec) {
        error = "PLAYLIST REPLACE FAILED: " + ec.message();
        return false;
    }
#endif
    return true;
}

} // namespace

bool isPlaylistFile(const fs::path& path) {
    const std::string extension = lowerExtension(path);
    return extension == ".m3u" || extension == ".m3u8";
}

fs::path playlistDirectory(const fs::path& musicRoot) {
    return musicRoot / "playlists";
}

bool loadPlaylist(const fs::path& path, Playlist& playlist, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "PLAYLIST OPEN FAILED";
        return false;
    }
    Playlist loaded;
    loaded.path = path;
    loaded.name = path.stem().u8string();
    std::string line;
    std::string pendingTitle;
    int pendingDuration = -1;
    bool firstLine = true;
    while (std::getline(in, line)) {
        if (firstLine && startsWith(line, "\xEF\xBB\xBF")) line.erase(0, 3);
        firstLine = false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string value = trim(line);
        if (value.empty()) continue;
        if (startsWith(value, "#EXTINF:")) {
            const std::string rest = value.substr(8);
            const std::size_t comma = rest.find(',');
            pendingDuration = std::atoi(rest.c_str());
            pendingTitle = comma == std::string::npos
                ? std::string() : trim(rest.substr(comma + 1));
            continue;
        }
        if (startsWith(value, "#PLAYLIST:")) {
            const std::string name = trim(value.substr(10));
            if (!name.empty() && loaded.name.empty()) loaded.name = name;
            continue;
        }
        if (value.front() == '#') continue;
        PlaylistEntry entry;
        entry.path = resolveEntryPath(path, value);
        entry.title = pendingTitle;
        entry.durationSeconds = pendingDuration;
        if (entry.title.empty()) entry.title = entryTitle(entry);
        loaded.entries.push_back(std::move(entry));
        pendingTitle.clear();
        pendingDuration = -1;
    }
    if (in.bad()) {
        error = "PLAYLIST READ FAILED";
        return false;
    }
    playlist = std::move(loaded);
    error.clear();
    return true;
}

bool savePlaylist(const Playlist& playlist, std::string& error) {
    if (playlist.path.empty()) {
        error = "PLAYLIST PATH IS EMPTY";
        return false;
    }
    std::error_code ec;
    if (!playlist.path.parent_path().empty())
        fs::create_directories(playlist.path.parent_path(), ec);
    if (ec) {
        error = "PLAYLIST DIRECTORY FAILED: " + ec.message();
        return false;
    }
    fs::path temporary = playlist.path;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "PLAYLIST WRITE FAILED";
            return false;
        }
        out << "#EXTM3U\n";
        if (!playlist.name.empty()) out << "#PLAYLIST:" << playlist.name << '\n';
        for (const PlaylistEntry& entry : playlist.entries) {
            out << "#EXTINF:" << entry.durationSeconds << ','
                << entryTitle(entry) << '\n';
            fs::path stored = entry.path;
            if (stored.is_absolute() && !playlist.path.parent_path().empty()) {
                const fs::path relative =
                    stored.lexically_relative(playlist.path.parent_path());
                if (!relative.empty()) stored = relative;
            }
            out << stored.generic_u8string() << '\n';
        }
        out.flush();
        if (!out) {
            error = "PLAYLIST WRITE FAILED";
            return false;
        }
    }
    if (!replaceFile(temporary, playlist.path, error)) return false;
    error.clear();
    return true;
}

bool listPlaylists(const fs::path& musicRoot, std::vector<Playlist>& playlists,
                   std::string& error) {
    playlists.clear();
    const fs::path directory = playlistDirectory(musicRoot);
    std::error_code ec;
    if (!fs::exists(directory, ec)) {
        if (ec) error = "PLAYLIST FOLDER CHECK FAILED: " + ec.message();
        else error.clear();
        return !ec;
    }
    fs::directory_iterator it(directory, ec), end;
    if (ec) {
        error = "PLAYLIST FOLDER READ FAILED: " + ec.message();
        return false;
    }
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        std::error_code typeError;
        if (!it->is_regular_file(typeError) || !isPlaylistFile(it->path()))
            continue;
        Playlist playlist;
        std::string loadError;
        if (loadPlaylist(it->path(), playlist, loadError))
            playlists.push_back(std::move(playlist));
    }
    if (ec) {
        error = "PLAYLIST FOLDER READ FAILED: " + ec.message();
        return false;
    }
    std::sort(playlists.begin(), playlists.end(),
              [](const Playlist& a, const Playlist& b) {
                  return a.name < b.name;
              });
    error.clear();
    return true;
}

bool createPlaylist(const fs::path& musicRoot, Playlist& playlist,
                    std::string& error) {
    const fs::path directory = playlistDirectory(musicRoot);
    std::error_code ec;
    fs::create_directories(directory, ec);
    if (ec) {
        error = "PLAYLIST DIRECTORY FAILED: " + ec.message();
        return false;
    }
    for (int number = 1; number < 10000; ++number) {
        char suffix[16];
        std::snprintf(suffix, sizeof(suffix), "%03d", number);
        Playlist candidate;
        candidate.name = std::string("Playlist ") + suffix;
        candidate.path = directory / fs::u8path(candidate.name + ".m3u8");
        if (!fs::exists(candidate.path, ec) && !ec) {
            if (!savePlaylist(candidate, error)) return false;
            playlist = std::move(candidate);
            error.clear();
            return true;
        }
        ec.clear();
    }
    error = "PLAYLIST NAME SPACE EXHAUSTED";
    return false;
}

} // namespace brickdjp
