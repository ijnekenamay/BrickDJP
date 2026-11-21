#include "core/settings/SettingsStore.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

namespace djplayer::settings {
namespace {

// Paths cross the API as UTF-8. On Windows the narrow CRT encoding cannot
// represent every user directory, so convert explicitly before opening files.
std::filesystem::path pathFromUtf8(std::string_view text) {
    return std::filesystem::u8path(text.begin(), text.end());
}

}  // namespace

bool SettingsStore::loadText(std::string_view text,
                             Settings& settings,
                             std::string& error) {
    auto parsed = json::JsonValue::parse(text, error);
    if (!parsed) {
        return false;
    }
    if (!migrate(*parsed, error)) {
        return false;
    }
    return loadFromJson(*parsed, settings, error);
}

std::string SettingsStore::toText(const Settings& settings) {
    return toJson(settings).dump(2) + "\n";
}

bool SettingsStore::load(const std::string& path,
                         Settings& settings,
                         std::string& error) {
    const std::filesystem::path file_path = pathFromUtf8(path);
    std::ifstream file(file_path, std::ios::binary);
    if (!file) {
        error = "cannot open settings file: " + file_path.u8string();
        return false;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    if (!file.good() && !file.eof()) {
        error = "cannot read settings file: " + file_path.u8string();
        return false;
    }
    if (!loadText(buffer.str(), settings, error)) {
        error = file_path.u8string() + ": " + error;
        return false;
    }
    return true;
}

bool SettingsStore::save(const std::string& path,
                         const Settings& settings,
                         std::string& error) {
    if (!validate(settings, error)) {
        return false;
    }

    const std::filesystem::path target = pathFromUtf8(path);
    std::error_code directory_error;
    if (target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(),
                                            directory_error);
        if (directory_error) {
            error = "cannot create settings directory: " +
                    directory_error.message();
            return false;
        }
    }

    const std::filesystem::path temporary =
        pathFromUtf8(path + ".tmp");
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            error = "cannot open temporary settings file: " +
                    temporary.string();
            return false;
        }
        const std::string text = toText(settings);
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
        file.flush();
        if (!file.good()) {
            error = "cannot write temporary settings file: " +
                    temporary.string();
            file.close();
            std::error_code remove_error;
            std::filesystem::remove(temporary, remove_error);
            return false;
        }
    }

    std::error_code rename_error;
    std::filesystem::rename(temporary, target, rename_error);
    if (rename_error) {
        // Windows does not replace an existing file with rename(). Remove the
        // old file and retry; the target storage adapter will use an atomic
        // platform replace where available.
        std::error_code remove_error;
        std::filesystem::remove(target, remove_error);
        rename_error.clear();
        std::filesystem::rename(temporary, target, rename_error);
    }
    if (rename_error) {
        error = "cannot replace settings file: " + rename_error.message();
        std::error_code remove_error;
        std::filesystem::remove(temporary, remove_error);
        return false;
    }
    return true;
}

}  // namespace djplayer::settings
