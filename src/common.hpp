// Shared helpers: files, images, PiBoSo-style config blocks and centerline geometry.
#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "lodepng.h"

namespace fs = std::filesystem;

constexpr double PI = 3.14159265358979323846;
constexpr double FEET_PER_METRE = 3.280839895;
constexpr double METRES_PER_FOOT = 0.3048;

inline double deg(double r) { return r * 180.0 / PI; }
inline double rad(double d) { return d * PI / 180.0; }

[[noreturn]] inline void fail(const std::string& message) { throw std::runtime_error(message); }

// ---------------------------------------------------------------- files

inline std::vector<uint8_t> readBytes(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) fail("cannot open " + path.string());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

inline std::string readText(const fs::path& path)
{
    auto bytes = readBytes(path);
    std::string text(bytes.begin(), bytes.end());
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}

inline void writeBytes(const fs::path& path, const void* data, size_t size)
{
    std::ofstream out(path, std::ios::binary);
    out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    if (!out) fail("cannot write " + path.string());
}

inline void writeText(const fs::path& path, const std::string& text) { writeBytes(path, text.data(), text.size()); }

inline std::string lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Folder and file names that both games accept (no spaces: MX Simulator splits paths on them).
inline std::string safeName(const std::string& name)
{
    std::string out;
    for (char c : name) out += (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') ? c : '_';
    return out.empty() ? "track" : out;
}

// ---------------------------------------------------------------- images (row 0 = top of the picture)

struct Image {
    int width = 0, height = 0, channels = 0;
    std::vector<uint8_t> pixels;

    Image() = default;
    Image(int w, int h, int c) : width(w), height(h), channels(c), pixels(static_cast<size_t>(w) * h * c, 0) {}

    uint8_t* at(int x, int y) { return pixels.data() + (static_cast<size_t>(y) * width + x) * channels; }
    const uint8_t* at(int x, int y) const { return pixels.data() + (static_cast<size_t>(y) * width + x) * channels; }

    // Nearest sample at normalised coordinates.
    const uint8_t* sample(double u, double v) const
    {
        int x = std::clamp(static_cast<int>(u * width), 0, width - 1);
        int y = std::clamp(static_cast<int>(v * height), 0, height - 1);
        return at(x, y);
    }
};

inline void writePpm(const fs::path& path, const Image& image)
{
    std::string out = "P6\n" + std::to_string(image.width) + " " + std::to_string(image.height) + "\n255\n";
    out.append(image.pixels.begin(), image.pixels.end());
    writeText(path, out);
}

inline Image readPpm(const fs::path& path)
{
    auto bytes = readBytes(path);
    size_t pos = 0;
    auto token = [&]() {
        for (;;) {
            while (pos < bytes.size() && std::isspace(bytes[pos])) ++pos;
            if (pos < bytes.size() && bytes[pos] == '#') {
                while (pos < bytes.size() && bytes[pos] != '\n') ++pos;
                continue;
            }
            break;
        }
        std::string t;
        while (pos < bytes.size() && !std::isspace(bytes[pos])) t += static_cast<char>(bytes[pos++]);
        return t;
    };
    if (token() != "P6") fail("not a binary PPM: " + path.string());
    int w = std::stoi(token()), h = std::stoi(token());
    token(); // max value
    ++pos;
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384 || pos + static_cast<size_t>(w) * h * 3 > bytes.size())
        fail("truncated PPM: " + path.string());
    Image image(w, h, 3);
    std::memcpy(image.pixels.data(), bytes.data() + pos, image.pixels.size());
    return image;
}

// Uncompressed TGA, stored bottom-up like the PiBoSo example files. channels: 3 (RGB) or 4 (RGBA).
inline void writeTga(const fs::path& path, const Image& image)
{
    std::vector<uint8_t> out(18, 0);
    out[2] = 2;
    out[12] = image.width & 0xff;
    out[13] = (image.width >> 8) & 0xff;
    out[14] = image.height & 0xff;
    out[15] = (image.height >> 8) & 0xff;
    out[16] = static_cast<uint8_t>(image.channels * 8);
    out[17] = image.channels == 4 ? 8 : 0;
    for (int y = image.height - 1; y >= 0; --y)
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* p = image.at(x, y);
            out.push_back(p[2]);
            out.push_back(p[1]);
            out.push_back(p[0]);
            if (image.channels == 4) out.push_back(p[3]);
        }
    const char footer[] = "\0\0\0\0\0\0\0\0TRUEVISION-XFILE."; // 26 bytes including the final NUL
    out.insert(out.end(), footer, footer + sizeof(footer));
    writeBytes(path, out.data(), out.size());
}

// 16-bit greyscale heightmap.
struct Height16 {
    int width = 0, height = 0;
    std::vector<uint16_t> values;
    uint16_t& at(int x, int y) { return values[static_cast<size_t>(y) * width + x]; }
    uint16_t at(int x, int y) const { return values[static_cast<size_t>(y) * width + x]; }
};

inline void writePng16(const fs::path& path, const Height16& h)
{
    std::vector<unsigned char> raw;
    raw.reserve(h.values.size() * 2);
    for (uint16_t v : h.values) {
        raw.push_back(static_cast<unsigned char>(v >> 8)); // PNG samples are big-endian
        raw.push_back(static_cast<unsigned char>(v & 0xff));
    }
    std::vector<unsigned char> png;
    lodepng::State state;
    state.info_raw.colortype = LCT_GREY;
    state.info_raw.bitdepth = 16;
    state.info_png.color.colortype = LCT_GREY;
    state.info_png.color.bitdepth = 16;
    state.encoder.auto_convert = 0;
    if (unsigned error = lodepng::encode(png, raw, h.width, h.height, state)) fail(lodepng_error_text(error));
    writeBytes(path, png.data(), png.size());
}

inline Height16 readPng16(const fs::path& path)
{
    auto file = readBytes(path);
    std::vector<unsigned char> raw;
    unsigned w = 0, h = 0;
    if (unsigned error = lodepng::decode(raw, w, h, file, LCT_GREY, 16)) fail(path.string() + ": " + lodepng_error_text(error));
    Height16 out{static_cast<int>(w), static_cast<int>(h), {}};
    out.values.resize(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < out.values.size(); ++i) out.values[i] = static_cast<uint16_t>((raw[2 * i] << 8) | raw[2 * i + 1]);
    return out;
}

// ---------------------------------------------------------------- PiBoSo config files
// `key = value` lines and `name { ... }` blocks (.rdf, .amb); [section] headers (.ini) become blocks.

struct Block {
    std::map<std::string, std::string> values;
    std::map<std::string, std::unique_ptr<Block>> blocks;

    const Block* block(const std::string& name) const
    {
        auto it = blocks.find(name);
        return it == blocks.end() ? nullptr : it->second.get();
    }
    std::string text(const std::string& key, const std::string& fallback = "") const
    {
        auto it = values.find(key);
        return it == values.end() ? fallback : it->second;
    }
    double number(const std::string& key, double fallback = 0) const
    {
        auto it = values.find(key);
        if (it == values.end()) return fallback;
        try {
            return std::stod(it->second);
        } catch (const std::exception&) {
            return fallback;
        }
    }
};

inline std::string trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

inline Block parseConfig(const std::string& text)
{
    Block root;
    std::vector<Block*> stack{&root};
    Block* section = nullptr;
    std::string pending, line;
    std::istringstream in(text);
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            auto& slot = root.blocks[line.substr(1, line.size() - 2)];
            slot = std::make_unique<Block>();
            section = slot.get();
        } else if (line == "{") {
            auto& slot = stack.back()->blocks[pending];
            slot = std::make_unique<Block>();
            stack.push_back(slot.get());
        } else if (line == "}") {
            if (stack.size() > 1) stack.pop_back();
        } else if (size_t eq = line.find('='); eq != std::string::npos) {
            Block* target = (stack.size() == 1 && section) ? section : stack.back();
            target->values[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
        } else {
            pending = line;
        }
    }
    return root;
}

// ---------------------------------------------------------------- centerline geometry
// MX Bikes ground coordinates: x east, z north, heading clockwise from north.
// A positive radius turns right; positive lateral offsets are to the right of travel.

struct Vec2 {
    double x = 0, z = 0;
    Vec2 operator+(Vec2 o) const { return {x + o.x, z + o.z}; }
    Vec2 operator-(Vec2 o) const { return {x - o.x, z - o.z}; }
    Vec2 operator*(double s) const { return {x * s, z * s}; }
    double dot(Vec2 o) const { return x * o.x + z * o.z; }
    double length() const { return std::hypot(x, z); }
};

inline Vec2 forwardOf(double heading) { return {std::sin(heading), std::cos(heading)}; }
inline Vec2 rightOf(double heading) { return {std::cos(heading), -std::sin(heading)}; }
inline double headingOf(Vec2 v) { return std::atan2(v.x, v.z); }

struct Segment {
    double length = 0;
    double radius = 0; // 0 = straight
};

struct Pose {
    Vec2 position;
    double heading = 0;
};

inline Pose advance(Pose p, const Segment& s, double distance)
{
    if (s.radius == 0) return {p.position + forwardOf(p.heading) * distance, p.heading};
    double h = p.heading + distance / s.radius;
    Vec2 centre = p.position + rightOf(p.heading) * s.radius;
    return {centre - rightOf(h) * s.radius, h};
}

struct Centerline {
    Pose start;
    std::vector<Segment> segments;

    double length() const
    {
        double total = 0;
        for (const auto& s : segments) total += s.length;
        return total;
    }
    Pose at(double distance) const
    {
        Pose p = start;
        for (const auto& s : segments) {
            if (distance <= s.length) return advance(p, s, std::max(distance, 0.0));
            distance -= s.length;
            p = advance(p, s, s.length);
        }
        return p;
    }
    bool closed() const { return (at(length()).position - start.position).length() < 5.0; }
    // Distance along the line of the point closest to `target`.
    double nearest(Vec2 target) const
    {
        double best = 0, bestError = 1e300, total = length();
        for (double step = 1.0, lo = 0, hi = total; step > 1e-4; step /= 10) {
            for (double s = lo; s <= hi; s += step) {
                double error = (at(s).position - target).length();
                if (error < bestError) bestError = error, best = s;
            }
            lo = std::max(0.0, best - step);
            hi = std::min(total, best + step);
        }
        return best;
    }
};
