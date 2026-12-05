// Loads a track through the real decode/audio path and reports peak RSS.
// Usage: brickdjp_memory_probe <file> [master-tempo 0|1] [seconds]
#include "audio/AudioEngine.h"
#include "core/MemoryBudget.h"
#include "decode/DecodeThread.h"

#include <SDL.h>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const bool masterTempo = argc > 2 && std::string(argv[2]) == "1";
    const int seconds = argc > 3 ? std::atoi(argv[3]) : 5;
    SDL_Init(SDL_INIT_AUDIO);
    brickdjp::AudioEngine audio;
    brickdjp::DecodeThread decoder(audio);
    std::string error;
    if (!audio.open(error) || !decoder.start(error)) {
        std::cerr << "open failed: " << error << '\n';
        return 1;
    }
    const auto before = brickdjp::readMemoryStatus();
    if (masterTempo) audio.setRate(1.06f, true, 1.06f);
    uint64_t id = 0;
    decoder.load(argv[1], id);
    audio.play();
    uint64_t peak = 0;
    for (int i = 0; i < seconds * 20; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        peak = std::max(peak, brickdjp::readMemoryStatus().rssKiB);
    }
    const auto after = brickdjp::readMemoryStatus();
    std::cout << "baseline_rss_kib=" << before.rssKiB << " peak_rss_kib=" << peak
              << " hwm_kib=" << after.peakRssKiB << " frames=" << audio.frames()
              << " underruns=" << audio.underrunCount() << '\n';
    decoder.stop();
    audio.close();
    SDL_Quit();
    return 0;
}
