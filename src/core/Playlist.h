#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace brickdjp {

struct PlaylistEntry {
    std::filesystem::path path;
    std::string title;
    int durationSeconds = -1;
};

struct Playlist {
    std::filesystem::path path;
    std::string name;
    std::vector<PlaylistEntry> entries;
};

bool isPlaylistFile(const std::filesystem::path& path);
std::filesystem::path playlistDirectory(const std::filesystem::path& musicRoot);
bool loadPlaylist(const std::filesystem::path& path, Playlist& playlist,
                  std::string& error);
bool savePlaylist(const Playlist& playlist, std::string& error);
bool listPlaylists(const std::filesystem::path& musicRoot,
                   std::vector<Playlist>& playlists, std::string& error);
bool createPlaylist(const std::filesystem::path& musicRoot, Playlist& playlist,
                    std::string& error);

} // namespace brickdjp
