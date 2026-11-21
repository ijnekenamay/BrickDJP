#pragma once

#include "core/settings/Settings.h"

#include <string>
#include <string_view>

namespace djplayer::settings {

class SettingsStore {
public:
    // Parses and migrates settings text. The output is only modified on
    // success, so a corrupt file never overwrites the in-memory values.
    [[nodiscard]] static bool loadText(std::string_view text,
                                       Settings& settings,
                                       std::string& error);

    [[nodiscard]] static std::string toText(const Settings& settings);

    [[nodiscard]] static bool load(const std::string& path,
                                   Settings& settings,
                                   std::string& error);

    // Writes through a temporary file and replaces the destination. The
    // target platform storage adapter will add fsync where the OS supports it.
    [[nodiscard]] static bool save(const std::string& path,
                                   const Settings& settings,
                                   std::string& error);
};

}  // namespace djplayer::settings
