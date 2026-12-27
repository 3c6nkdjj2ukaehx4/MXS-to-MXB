// The sky. MX Bikes draws a dome (an .edf model) named by the track's .amb; without one it is black.
//
// The dome is copied from the user's own MX Bikes installation and given a new picture, made from the
// five sides of the MX Simulator track's sky box. A track without one keeps the stock picture.
#pragma once

#include "config.hpp"
#include "scenery.hpp"

// ---------------------------------------------------------------- the dome shipped with MX Bikes

// One file out of a zip archive (MX Bikes .pkz files that are not locked). Empty if it is not there.
inline std::vector<uint8_t> unzipEntry(const fs::path& archive, const std::string& wanted)
{
    std::ifstream in(archive, std::ios::binary);
    if (!in) return {};
    const uint64_t size = fs::file_size(archive);
    auto read = [&](uint64_t at, size_t count) {
        std::vector<uint8_t> out(at + count <= size ? count : 0);
        in.seekg(static_cast<std::streamoff>(at));
        if (!out.empty()) in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
        return out;
    };
    auto u16 = [](const uint8_t* p) { return static_cast<uint32_t>(p[0] | p[1] << 8); };
    auto u32 = [&u16](const uint8_t* p) { return u16(p) | u16(p + 2) << 16; };

    // The end record lies within the last 64 KB and points at the list of files.
    const size_t tailSize = static_cast<size_t>(std::min<uint64_t>(size, 65557));
    const auto tail = read(size - tailSize, tailSize);
    size_t end = tail.size();
    for (size_t i = tail.size() >= 22 ? tail.size() - 22 : 0; tail.size() >= 22; --i) {
        if (u32(&tail[i]) == 0x06054b50) {
            end = i;
            break;
        }
        if (i == 0) break;
    }
    if (end == tail.size()) return {};
    const auto list = read(u32(&tail[end + 16]), u32(&tail[end + 12]));
    for (size_t p = 0; p + 46 <= list.size() && u32(&list[p]) == 0x02014b50;) {
        const uint32_t method = u16(&list[p + 10]), packed = u32(&list[p + 20]), unpacked = u32(&list[p + 24]);
        const size_t nameLength = u16(&list[p + 28]);
        if (p + 46 + nameLength > list.size()) break;
        const std::string name(reinterpret_cast<const char*>(&list[p + 46]), nameLength);
        if (name == wanted && !(u16(&list[p + 8]) & 1)) { // never an encrypted entry
            const uint64_t local = u32(&list[p + 42]);
            const auto header = read(local, 30);
            if (header.size() != 30) return {};
            auto data = read(local + 30 + u16(&header[26]) + u16(&header[28]), packed);
            if (method == 0) return data;
            if (method != 8) return {};
            unsigned char* out = nullptr;
            size_t outSize = 0;
            const unsigned error = lodepng_inflate(&out, &outSize, data.data(), data.size(), &lodepng_default_decompress_settings);
            std::vector<uint8_t> result;
            if (!error && outSize == unpacked) result.assign(out, out + outSize);
            free(out);
            return result;
        }
        p += 46 + nameLength + u16(&list[p + 30]) + u16(&list[p + 32]);
    }
    return {};
}

inline bool isMxBikesProgram(const fs::path& folder)
{
    std::error_code error;
    return fs::is_regular_file(folder / "tracks.pkz", error);
}

// MX Bikes' program folder: looked for in the Steam libraries, else asked for once. Empty to skip.
inline fs::path findMxBikesProgram()
{
    const fs::path store = exeFolder() / "mxbikes_game_dir.txt";
    if (fs::is_regular_file(store)) {
        std::string saved = readText(store);
        const fs::path folder = fs::u8path(saved.substr(0, saved.find('\n')));
        if (isMxBikesProgram(folder)) return folder;
    }

    wchar_t value[1024] = {};
    DWORD bytes = sizeof(value);
    std::vector<fs::path> libraries{"C:\\Program Files (x86)\\Steam"};
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, value, &bytes) == ERROR_SUCCESS)
        libraries.emplace_back(value);
    for (size_t i = 0, known = libraries.size(); i < known; ++i) {
        const fs::path list = libraries[i] / "steamapps" / "libraryfolders.vdf";
        if (!fs::is_regular_file(list)) continue;
        std::istringstream in(readText(list));
        std::string line;
        while (std::getline(in, line)) {
            // "path"    "D:\\SteamLibrary"
            const size_t key = line.find("\"path\"");
            if (key == std::string::npos) continue;
            const size_t a = line.find('"', key + 6), b = line.rfind('"');
            if (a == std::string::npos || b <= a) continue;
            std::string path = line.substr(a + 1, b - a - 1);
            for (size_t at = path.find("\\\\"); at != std::string::npos; at = path.find("\\\\", at + 1)) path.erase(at, 1);
            libraries.push_back(fs::u8path(path));
        }
    }
    for (const fs::path& library : libraries)
        if (isMxBikesProgram(library / "steamapps" / "common" / "MX Bikes")) return library / "steamapps" / "common" / "MX Bikes";

    std::cout << "Where is MX Bikes installed? It is needed for the sky. Press Enter to skip.\n> " << std::flush;
    std::string answer;
    if (!readLine(answer) || answer.empty() || !isMxBikesProgram(fs::u8path(answer))) return {};
    writeText(store, answer);
    return fs::u8path(answer);
}

// ---------------------------------------------------------------- the new picture

// The colour of MX Simulator's sky box in a direction (x east, y up, z south). Sides in the order the
// lighting file names them: north, east, south, west, up.
inline void sampleSkyBox(const std::array<Image, 5>& sides, double x, double y, double z, uint8_t* out)
{
    int side;
    double u, v;
    const double ax = std::fabs(x), az = std::fabs(z);
    if (y >= ax && y >= az) side = 4, u = x / y, v = -z / y;
    else if (az >= ax) side = z < 0 ? 0 : 2, u = (z < 0 ? x : -x) / az, v = -y / az;
    else side = x > 0 ? 1 : 3, u = (x > 0 ? z : -z) / ax, v = -y / ax;

    const Image& image = sides[side];
    const double fx = std::clamp((u + 1) / 2 * image.width - 0.5, 0.0, image.width - 1.0);
    const double fy = std::clamp((v + 1) / 2 * image.height - 0.5, 0.0, image.height - 1.0);
    const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
    const int x1 = std::min(x0 + 1, image.width - 1), y1 = std::min(y0 + 1, image.height - 1);
    const double tx = fx - x0, ty = fy - y0;
    for (int c = 0; c < 3; ++c)
        out[c] = static_cast<uint8_t>((image.at(x0, y0)[c] * (1 - tx) + image.at(x1, y0)[c] * tx) * (1 - ty)
                                      + (image.at(x0, y1)[c] * (1 - tx) + image.at(x1, y1)[c] * tx) * ty + 0.5);
}

// The dome's picture: once round it from left to right, the horizon in the first row and the zenith in
// the last (the stock dome's own mapping).
inline std::vector<uint8_t> domePicture(const std::array<Image, 5>& sides, int width, int height, double turned)
{
    // Picture height (0..1) against degrees above the horizon, read off the stock dome's vertices.
    static const double table[][2] = {{0.002, 0},    {0.225, 13.4}, {0.436, 26.6}, {0.482, 31.7}, {0.65, 42.4},
                                      {0.814, 58.3}, {0.849, 63.4}, {0.959, 74.1}, {0.992, 90}};
    std::vector<uint8_t> out(static_cast<size_t>(width) * height * 4, 255);
    for (int row = 0; row < height; ++row) {
        const double v = (row + 0.5) / height;
        double degrees = v < table[0][0] ? 0 : 90;
        for (size_t i = 1; i < std::size(table); ++i)
            if (v >= table[i - 1][0] && v < table[i][0]) {
                degrees = table[i - 1][1] + (table[i][1] - table[i - 1][1]) * (v - table[i - 1][0]) / (table[i][0] - table[i - 1][0]);
                break;
            }
        const double elevation = rad(degrees);
        for (int column = 0; column < width; ++column) {
            // Halfway across is the model's own east and the picture runs on towards its north; the
            // model is then turned by `turned`.
            const double azimuth = ((column + 0.5) / width - 0.5) * 2 * PI - turned;
            sampleSkyBox(sides, std::cos(elevation) * std::cos(azimuth), std::sin(elevation), -std::cos(elevation) * std::sin(azimuth),
                         &out[(static_cast<size_t>(row) * width + column) * 4]);
        }
    }
    return out;
}

// How far the dome model is turned from north: from the matrix of the object stored after the
// triangles. An .edf has 72 bytes per vertex.
inline double domeTurn(const std::vector<uint8_t>& dome)
{
    auto u32 = [&dome](uint64_t at) {
        uint32_t v = 0;
        if (at + 4 <= dome.size()) std::memcpy(&v, &dome[static_cast<size_t>(at)], 4);
        return v;
    };
    const uint64_t counts = 32 + 56ull * u32(28), triangles = counts + 4 + 72ull * u32(counts);
    const uint64_t matrix = triangles + 4 + 12ull * u32(triangles) + 4 + 104;
    float x = 1, z = 0;
    if (matrix + 12 <= dome.size()) {
        std::memcpy(&x, &dome[static_cast<size_t>(matrix)], 4);
        std::memcpy(&z, &dome[static_cast<size_t>(matrix + 8)], 4);
    }
    return std::atan2(z, x);
}

// Replaces the picture of the stock dome, the last thing in the file. False if the file is not as expected.
inline bool repaintDome(std::vector<uint8_t>& dome, const std::vector<uint8_t>& pixels, int width, int height)
{
    // A picture record: name[100], flags, width, height, hash[16], frames, size, data; then 8 bytes.
    size_t record = 0;
    for (size_t p = 0; p + 144 <= dome.size() && !record; ++p) {
        uint32_t frames, size;
        std::memcpy(&frames, &dome[p + 128], 4);
        std::memcpy(&size, &dome[p + 132], 4);
        if (frames == 0 && size > 8 && p + 136 + static_cast<size_t>(size) + 8 == dome.size() && dome[p]) record = p;
    }
    if (!record) return false;

    unsigned char* packed = nullptr;
    size_t packedSize = 0;
    if (lodepng_deflate(&packed, &packedSize, pixels.data(), pixels.size(), &lodepng_default_compress_settings)) return false;
    auto put = [&dome](const void* data, size_t count) {
        const uint8_t* bytes = static_cast<const uint8_t*>(data);
        dome.insert(dome.end(), bytes, bytes + count);
    };
    const uint32_t header[3] = {0, static_cast<uint32_t>(width), static_cast<uint32_t>(height)}, zero = 0,
                   size = static_cast<uint32_t>(packedSize + 8);
    const auto hash = md5(pixels);
    dome.resize(record + 100);
    put(header, 12);
    put(hash.data(), 16);
    put(&zero, 4); // frames
    put(&size, 4);
    put(&zero, 4); // RGBA
    put(&zero, 4);
    put(packed, packedSize);
    put(&zero, 4);
    put(&zero, 4);
    free(packed);
    return true;
}

// Writes clearsky.edf and background.edf (the ring below the horizon) into `folder`. False if the
// game's models were not found.
inline bool writeSky(const MxsTrack& track, const fs::path& source, const fs::path& folder, int quality)
{
    const fs::path game = findMxBikesProgram();
    std::vector<uint8_t> dome, ring;
    if (!game.empty()) {
        dome = unzipEntry(game / "tracks.pkz", "tracks/enduro/enduro/clearsky.edf");
        ring = unzipEntry(game / "tracks.pkz", "tracks/enduro/enduro/background.edf");
    }
    if (dome.empty() || ring.empty()) {
        std::cout << "Sky: the MX Bikes sky models were not found, so the sky will be black\n";
        return false;
    }

    std::array<Image, 5> sides;
    bool complete = true;
    for (size_t i = 0; i < 5; ++i) {
        sides[i] = readPicture(findInTrack(source, track.sky[i]));
        complete = complete && !sides[i].pixels.empty();
    }
    // quality is the largest scenery texture side: 0 (original), 2048, 1024 or 512.
    const int width = quality == 0 ? 8192 : quality == 512 ? 2048 : 4096;
    if (complete && repaintDome(dome, domePicture(sides, width, width / 4, domeTurn(dome)), width, width / 4))
        std::cout << "Sky: made from the track's sky pictures\n";
    else
        std::cout << "Sky: the stock MX Bikes sky (the track has none of its own)\n";
    writeBytes(folder / "clearsky.edf", dome.data(), dome.size());
    writeBytes(folder / "background.edf", ring.data(), ring.size());
    return true;
}
