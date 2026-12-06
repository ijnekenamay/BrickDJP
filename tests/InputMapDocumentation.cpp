#include "input/input_map.h"

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    std::ifstream in(argv[2], std::ios::binary);
    if (!in) return 2;
    const std::string raw((std::istreambuf_iterator<char>(in)), {});
    std::string source;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n') continue;
        source += raw[i];
    }
    const std::string begin = "<!-- input-map:start -->";
    const std::string end = "<!-- input-map:end -->";
    const auto first = source.find(begin);
    const auto last = source.find(end);
    if (first == std::string::npos || last == std::string::npos || last <= first) return 2;
    std::string table = begin + "\n\n| Controller (printed labels) | Deck | Browser |\n"
                                "|---|---|---|\n";
    for (const auto& binding : brickdjp::kInputMap) {
        table += "| " + std::string(binding.input) + " | " + binding.deck +
                 " | " + binding.browser + " |\n";
    }
    table += "\n";
    const std::string updated = source.substr(0, first) + table + source.substr(last);
    if (std::string(argv[1]) == "--check") {
        if (updated != source) {
            std::cerr << "README input table is stale; run brickdjp_input_map_doc --write README.md\n";
            return 1;
        }
        return 0;
    }
    if (std::string(argv[1]) != "--write") return 2;
    std::ofstream out(argv[2], std::ios::binary | std::ios::trunc);
    if (raw.find("\r\n") != std::string::npos) {
        for (char c : updated) {
            if (c == '\n') out.put('\r');
            out.put(c);
        }
    } else {
        out << updated;
    }
    return out ? 0 : 2;
}
