// Reader for the plain MX Simulator track files. See docs/FORMATS.md.
#pragma once

#include <regex>

#include "common.hpp"

struct MxsGate {
    double width = 0;            // feet
    double x = 0, z = 0;         // feet, centre of the gate
    double dx = 0, dz = 0;       // direction of travel
};

struct MxsStall {
    double x = 0, z = 0, angle = 0; // feet, radians; faces (-sin a, -cos a)
};

struct MxsTrack {
    Height16 heights;            // column = x, row = z
    double size = 0;             // feet
    double minHeight = 0, maxHeight = 0;
    int tileSize = 0;
    std::vector<uint8_t> tiles;  // indices into tileTextures
    std::vector<std::string> tileTextures;
    std::vector<MxsStall> stalls;
    std::vector<MxsGate> checkpoints;
    std::vector<int> firstLap, normalLap;
    std::string title;
    std::string sky[5];          // sky box pictures: north, east, south, west, up
    double sun[3] = {-0.68, 0.4, 0.55}; // x, up, z (south)
    double sunColour[3] = {1, 1, 1}, ambient[3] = {0.35, 0.35, 0.35};
};

// All numbers on a line, ignoring brackets and file references.
inline std::vector<double> numbersIn(const std::string& line)
{
    std::string clean = line.substr(0, line.find('@'));
    for (char& c : clean)
        if (c == '[' || c == ']') c = ' ';
    std::istringstream in(clean);
    std::vector<double> out;
    for (double v; in >> v;) out.push_back(v);
    return out;
}

inline void readTimingGates(const fs::path& path, MxsTrack& track)
{
    std::istringstream in(readText(path));
    std::string line, section;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty()) continue;
        if (line.back() == ':') {
            section = line.substr(0, line.size() - 1);
            continue;
        }
        auto n = numbersIn(line);
        if (section == "startinggate" && n.size() >= 4) track.stalls.push_back({n[0], n[2], n[3]});
        else if (section == "checkpoints" && n.size() >= 7) track.checkpoints.push_back({n[0], n[1], n[3], n[4], n[6]});
        else if (section == "firstlap")
            for (double v : n) track.firstLap.push_back(static_cast<int>(v));
        else if (section == "normallap")
            for (double v : n) track.normalLap.push_back(static_cast<int>(v));
    }
    auto valid = [&](std::vector<int>& list) {
        list.erase(std::remove_if(list.begin(), list.end(),
                                  [&](int i) { return i < 0 || i >= static_cast<int>(track.checkpoints.size()); }),
                   list.end());
    };
    valid(track.firstLap);
    valid(track.normalLap);
}

inline MxsTrack readMxsTrack(const fs::path& folder)
{
    if (!fs::is_directory(folder) || !fs::exists(folder / "terrain.hf"))
        fail("expected an unpacked MX Simulator track folder containing terrain.hf "
             "(protected .scram and other packaged tracks are not supported)");

    MxsTrack t;
    // "n scale min max", optionally followed by ':' and raw 16-bit heights.
    auto hf = readBytes(folder / "terrain.hf");
    auto colon = std::find(hf.begin(), hf.end(), ':');
    std::istringstream header(std::string(hf.begin(), colon));
    int n = 0;
    double spacing = 0;
    if (!(header >> n >> spacing >> t.minHeight >> t.maxHeight) || n < 4 || n > 12 || !(spacing > 0))
        fail("unrecognised terrain.hf");
    const int grid = (2 << n) + 1;
    t.size = (2 << n) * spacing;

    if (fs::exists(folder / "terrain.png")) {
        t.heights = readPng16(folder / "terrain.png");
    } else {
        size_t offset = static_cast<size_t>(colon - hf.begin()) + 1;
        const size_t count = static_cast<size_t>(grid) * grid;
        if (colon == hf.end() || hf.size() < offset + count * 2) fail("no terrain.png and no heights in terrain.hf");
        t.heights = {grid, grid, std::vector<uint16_t>(count)};
        std::memcpy(t.heights.values.data(), hf.data() + offset, count * 2);
    }
    if (t.heights.width != grid || t.heights.height != grid) fail("terrain.png does not match the size in terrain.hf");

    if (fs::exists(folder / "tilemap")) {
        t.tiles = readBytes(folder / "tilemap");
        t.tileSize = static_cast<int>(std::lround(std::sqrt(static_cast<double>(t.tiles.size()))));
        if (static_cast<size_t>(t.tileSize) * t.tileSize != t.tiles.size()) t.tiles.clear(), t.tileSize = 0;
    }

    // Tilemap values index the tileinfo blocks.
    if (fs::exists(folder / "tileinfo")) {
        std::istringstream in(readText(folder / "tileinfo"));
        std::string line, texture;
        while (std::getline(in, line)) {
            line = trim(line);
            if (line.rfind("texture ", 0) == 0) texture = trim(line.substr(8));
            if (line == "addtile") t.tileTextures.push_back(texture), texture.clear();
        }
    }

    if (fs::exists(folder / "timing_gates")) readTimingGates(folder / "timing_gates", t);
    if (fs::exists(folder / "desc")) {
        t.title = readText(folder / "desc");
        t.title = trim(t.title.substr(0, t.title.find('\n')));
    }
    if (fs::exists(folder / "lighting")) {
        std::istringstream in(readText(folder / "lighting"));
        std::string line;
        while (std::getline(in, line)) {
            std::istringstream words(line);
            std::string key;
            words >> key;
            std::string rest;
            std::getline(words, rest);
            auto v = numbersIn(rest);
            double* target = key == "sun_vector" ? t.sun : key == "sun_color" ? t.sunColour : key == "ambient" ? t.ambient : nullptr;
            if (target && v.size() >= 3) std::copy(v.begin(), v.begin() + 3, target);
            const char* const sides[5] = {"sky_n", "sky_e", "sky_s", "sky_w", "sky_u"};
            for (int i = 0; i < 5; ++i)
                if (key == sides[i]) t.sky[i] = trim(rest);
        }
    }
    return t;
}
