#include "core/Playlist.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

using namespace brickdjp;
namespace fs = std::filesystem;
namespace {
int failures = 0;
void check(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}
} // namespace

int main() {
    const fs::path root = fs::temp_directory_path() / "brickdjp-playlist-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "music" / "sub");
    std::ofstream(root / "music" / "a.mp3") << "x";
    std::ofstream(root / "music" / "sub" / "b.flac") << "x";

    Playlist created;
    std::string error;
    check(createPlaylist(root / "music", created, error), "create playlist");
    check(created.name == "Playlist 001", "automatic playlist name");
    created.entries.push_back({root / "music" / "a.mp3", "First", 123});
    created.entries.push_back({root / "music" / "sub" / "b.flac", "Second", -1});
    created.entries.push_back({root / "music" / "a.mp3", "First again", 123});
    check(savePlaylist(created, error), "save playlist");

    std::ifstream saved(created.path, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(saved)), {});
    check(text.find("../a.mp3") != std::string::npos, "relative path written");
    check(text.find("#EXTINF:123,First") != std::string::npos, "EXTINF written");

    Playlist loaded;
    check(loadPlaylist(created.path, loaded, error), "load playlist");
    check(loaded.entries.size() == 3, "duplicates preserved");
    check(loaded.entries[1].path == root / "music" / "sub" / "b.flac",
          "relative path resolved");
    check(loaded.entries[0].durationSeconds == 123, "duration parsed");

    const fs::path external = root / "music" / "external.m3u";
    {
        std::ofstream out(external, std::ios::binary);
        out << "\xEF\xBB\xBF#EXTM3U\r\n"
            << "#EXTINF:42,Windows path\r\n"
            << "sub\\b.flac\r\n"
            << "# a comment\r\n"
            << "missing.mp3\r\n";
    }
    check(loadPlaylist(external, loaded, error), "load external playlist");
    check(loaded.entries.size() == 2, "comments ignored");
    check(loaded.entries[0].path == root / "music" / "sub" / "b.flac",
          "Windows separator resolved");
    check(loaded.entries[1].title == "missing", "missing track retained");

    std::vector<Playlist> listed;
    check(listPlaylists(root / "music", listed, error), "list playlists");
    check(listed.size() == 1 && listed[0].entries.size() == 3,
          "dedicated playlist listed");

    fs::remove_all(root, ec);
    return failures ? 1 : 0;
}
