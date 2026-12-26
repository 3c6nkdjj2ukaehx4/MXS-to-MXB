// Carries MX Simulator statues and billboards into an MX Bikes .map.
//
// terrained.exe writes a terrain-only .map whose scenery sections are empty. This fills them in:
// materials, vertices, triangles, the tree of draw batches and the textures. Layout: docs/FORMATS.md.
#pragma once

#include <array>
#include <iostream>
#include <set>
#include <unordered_map>

#include "mxs.hpp"

// ---------------------------------------------------------------- files inside a track folder

// Track files name others from the game folder ("@Track/statue/a.png"). Only files inside the track
// folder are used; pictures that ship with the game are not copied.
inline fs::path findInTrack(const fs::path& source, std::string reference)
{
    std::replace(reference.begin(), reference.end(), '\\', '/');
    if (!reference.empty() && reference.front() == '@') {
        reference.erase(0, 1);
        const size_t slash = reference.find('/');
        if (slash == std::string::npos) return {};
        reference.erase(0, slash + 1);
    }
    const fs::path relative = fs::u8path(reference).lexically_normal();
    // Stay inside the track folder, whatever the track file says.
    if (relative.empty() || relative.has_root_path() || *relative.begin() == "..") return {};
    if (fs::is_regular_file(source / relative)) return source / relative;
    return {};
}

// A PNG or PPM as RGBA, top row first. Empty for other or damaged files.
inline Image readPicture(const fs::path& path)
{
    Image out;
    if (path.empty()) return out;
    try {
        const std::string extension = lower(path.extension().string());
        if (extension == ".png") {
            const auto file = readBytes(path);
            std::vector<unsigned char> raw;
            unsigned w = 0, h = 0;
            if (lodepng::decode(raw, w, h, file, LCT_RGBA, 8) || !w || !h || w > 16384 || h > 16384) return out;
            out = Image(static_cast<int>(w), static_cast<int>(h), 4);
            out.pixels = std::move(raw);
        } else if (extension == ".ppm") {
            const Image rgb = readPpm(path);
            out = Image(rgb.width, rgb.height, 4);
            for (size_t i = 0; i < static_cast<size_t>(rgb.width) * rgb.height; ++i) {
                std::memcpy(&out.pixels[4 * i], &rgb.pixels[3 * i], 3);
                out.pixels[4 * i + 3] = 255;
            }
        }
    } catch (const std::exception&) {
        out = Image();
    }
    return out;
}

// Box-filtered resize of an RGBA picture, weighting colour by alpha so cut-outs get no dark fringe.
inline Image resize(const Image& in, int w, int h)
{
    if (w == in.width && h == in.height) return in;
    Image out(w, h, 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int x0 = x * in.width / w, x1 = std::max((x + 1) * in.width / w, x0 + 1);
            const int y0 = y * in.height / h, y1 = std::max((y + 1) * in.height / h, y0 + 1);
            double sum[3] = {}, weight = 0, alpha = 0;
            for (int sy = y0; sy < y1; ++sy)
                for (int sx = x0; sx < x1; ++sx) {
                    const uint8_t* p = in.at(sx, sy);
                    for (int c = 0; c < 3; ++c) sum[c] += p[c] * (p[3] + 1.0);
                    weight += p[3] + 1.0;
                    alpha += p[3];
                }
            uint8_t* q = out.at(x, y);
            for (int c = 0; c < 3; ++c) q[c] = static_cast<uint8_t>(sum[c] / weight + 0.5);
            q[3] = static_cast<uint8_t>(alpha / (static_cast<double>(x1 - x0) * (y1 - y0)) + 0.5);
        }
    return out;
}

// ---------------------------------------------------------------- MD5, which the .map stores per texture

inline std::array<uint8_t, 16> md5(const std::vector<uint8_t>& data)
{
    static const uint32_t shifts[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9,  14, 20, 5, 9,
                                        14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                                        4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
    uint32_t state[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    std::vector<uint8_t> message = data;
    message.push_back(0x80);
    while (message.size() % 64 != 56) message.push_back(0);
    const uint64_t bits = static_cast<uint64_t>(data.size()) * 8;
    for (int i = 0; i < 8; ++i) message.push_back(static_cast<uint8_t>(bits >> (8 * i)));
    for (size_t block = 0; block < message.size(); block += 64) {
        uint32_t words[16];
        std::memcpy(words, &message[block], 64);
        uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
        for (int i = 0; i < 64; ++i) {
            uint32_t f, g;
            if (i < 16) f = (b & c) | (~b & d), g = i;
            else if (i < 32) f = (d & b) | (~d & c), g = (5 * i + 1) % 16;
            else if (i < 48) f = b ^ c ^ d, g = (3 * i + 5) % 16;
            else f = c ^ (b | ~d), g = (7 * i) % 16;
            const uint32_t k = static_cast<uint32_t>(std::floor(std::fabs(std::sin(i + 1.0)) * 4294967296.0));
            const uint32_t sum = a + f + k + words[g];
            a = d;
            d = c;
            c = b;
            b += (sum << shifts[i]) | (sum >> (32 - shifts[i]));
        }
        state[0] += a, state[1] += b, state[2] += c, state[3] += d;
    }
    std::array<uint8_t, 16> out;
    std::memcpy(out.data(), state, 16);
    return out;
}

// ---------------------------------------------------------------- models

struct Vertex {
    float p[3], n[3], u, v; // v = 1 is the top of the picture, in both games
};

struct Model {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
};

// MX Simulator's text models: "JM1", then groups of five shading numbers, counts, vertices, triangles.
// Without the "JM1" line a file is a single group with no shading numbers.
inline Model readJm(const fs::path& path)
{
    Model model;
    std::istringstream in(readText(path));
    std::string magic;
    in >> magic;
    const bool grouped = magic == "JM1";
    if (!grouped) {
        if (magic.rfind("JM", 0) == 0) return model; // skinned models are not scenery
        in.seekg(0);
    }
    for (;;) {
        double unused;
        if (grouped && !(in >> unused >> unused >> unused >> unused >> unused)) break;
        long long nv = 0, nt = 0;
        if (!(in >> nv >> nt) || nv <= 0 || nt < 0 || nv > 4000000 || nt > 4000000) break;
        const uint32_t base = static_cast<uint32_t>(model.vertices.size());
        std::vector<Vertex> vertices(static_cast<size_t>(nv));
        for (Vertex& v : vertices) in >> v.p[0] >> v.p[1] >> v.p[2] >> v.n[0] >> v.n[1] >> v.n[2] >> v.u >> v.v;
        std::vector<long long> indices(static_cast<size_t>(nt) * 3);
        for (long long& i : indices) in >> i;
        if (!in) break;
        model.vertices.insert(model.vertices.end(), vertices.begin(), vertices.end());
        for (size_t t = 0; t < indices.size(); t += 3) {
            if (indices[t] < 0 || indices[t] >= nv || indices[t + 1] < 0 || indices[t + 1] >= nv || indices[t + 2] < 0
                || indices[t + 2] >= nv)
                continue;
            for (int k = 0; k < 3; ++k) model.indices.push_back(base + static_cast<uint32_t>(indices[t + k]));
        }
        if (!grouped) break;
    }
    return model;
}

// ---------------------------------------------------------------- the scene

class Scenery {
public:
    // maxTexture: largest texture side, 0 to keep the source size.
    Scenery(const MxsTrack& track, const fs::path& source, int maxTexture)
        : track_(track), source_(source), maxTexture_(maxTexture), sizeMetres_(track.size * METRES_PER_FOOT)
    {
    }

    void load()
    {
        loadStatues();
        loadBillboards();
        std::cout << "Scenery: " << statues_ << " objects, " << billboards_ << " billboards, " << triangles_.size() << " triangles\n";
        if (skipped_) std::cout << skipped_ << " object(s) skipped: their model or picture is not inside the track folder\n";
    }

    bool empty() const { return triangles_.empty(); }

    // Rewrites the terrain-only .map at `path` with the scenery in it.
    void addTo(const fs::path& path)
    {
        const auto base = readBytes(path);
        auto word = [&base](size_t at) {
            uint32_t v = 0;
            if (at + 4 <= base.size()) std::memcpy(&v, &base[at], 4);
            return v;
        };
        // Header, no materials, no vertices, no triangles, one empty tree node, no textures.
        if (base.size() < 76 || std::memcmp(base.data(), "MP2\0", 4) != 0 || word(4) != 304 || word(8) || word(12) || word(16)
            || word(20) != 1 || word(64) || word(68))
            fail("this version of terrained.exe writes a .map layout the converter does not know");

        std::vector<uint8_t> out(base.begin(), base.begin() + 8);
        buildTree();
        writeMaterials(out);
        writeVertices(out);
        writeTriangles(out);
        writeNodes(out);
        writeTextures(out);
        out.insert(out.end(), base.begin() + 72, base.end());
        writeBytes(path, out.data(), out.size());
    }

private:
    struct Texture {
        fs::path file;
        std::string name;
        bool cutout = false;
        int width = 0, height = 0;
        std::array<uint8_t, 16> hash{};
        std::vector<uint8_t> packed; // raw deflate of RGBA rows, bottom row first
    };
    struct Triangle {
        std::array<uint32_t, 3> corner;
        uint32_t material;
    };
    struct Node {
        float low[3], high[3];
        uint32_t child[2] = {0, 0}, triangles = 0, firstTriangle = 0;
        std::vector<std::array<uint32_t, 6>> batches;
    };

    // ------------------------------------------------------------ loading

    double terrainHeight(double x, double z) const // feet
    {
        const int n = track_.heights.width;
        const double fx = std::clamp(x / track_.size * (n - 1), 0.0, n - 1.0), fz = std::clamp(z / track_.size * (n - 1), 0.0, n - 1.0);
        const int x0 = std::min(static_cast<int>(fx), n - 2), z0 = std::min(static_cast<int>(fz), n - 2);
        const double tx = fx - x0, tz = fz - z0;
        const double value = (track_.heights.at(x0, z0) * (1 - tx) + track_.heights.at(x0 + 1, z0) * tx) * (1 - tz)
                           + (track_.heights.at(x0, z0 + 1) * (1 - tx) + track_.heights.at(x0 + 1, z0 + 1) * tx) * tz;
        return track_.minHeight + value / 65535.0 * (track_.maxHeight - track_.minHeight);
    }

    // Index of the material using this picture, or -1.
    int material(const std::string& reference)
    {
        const fs::path file = findInTrack(source_, reference);
        if (file.empty()) return -1;
        auto known = materials_.find(file.u8string());
        if (known != materials_.end()) return known->second;
        const Image source = readPicture(file);
        if (source.pixels.empty()) return materials_[file.u8string()] = -1;

        // MX Bikes wants power-of-two textures. Keeping the source size rounds up, so nothing is lost.
        auto side = [this](int n) {
            int p = 1;
            if (maxTexture_) while (p * 2 <= n && p * 2 <= maxTexture_) p *= 2;
            else while (p < n && p < 8192) p *= 2;
            return p;
        };
        const Image picture = resize(source, side(source.width), side(source.height));

        Texture texture;
        texture.file = file;
        texture.width = picture.width;
        texture.height = picture.height;
        texture.name = safeName(file.stem().string()).substr(0, 80) + "_" + std::to_string(textures_.size());
        size_t clear = 0;
        for (size_t i = 3; i < picture.pixels.size(); i += 4) clear += picture.pixels[i] < 192;
        texture.cutout = clear * 1000 > picture.pixels.size() / 4;

        std::vector<uint8_t> rows(picture.pixels.size());
        const size_t stride = static_cast<size_t>(picture.width) * 4;
        for (int y = 0; y < picture.height; ++y)
            std::memcpy(&rows[y * stride], picture.at(0, picture.height - 1 - y), stride);
        if (!texture.cutout)
            for (size_t i = 3; i < rows.size(); i += 4) rows[i] = 255;
        texture.hash = md5(rows);
        unsigned char* packed = nullptr;
        size_t packedSize = 0;
        const unsigned error = lodepng_deflate(&packed, &packedSize, rows.data(), rows.size(), &lodepng_default_compress_settings);
        if (!error) texture.packed.assign(packed, packed + packedSize);
        free(packed);
        if (error) fail(lodepng_error_text(error));
        textures_.push_back(std::move(texture));
        return materials_[file.u8string()] = static_cast<int>(textures_.size() - 1);
    }

    // MX Simulator feet (x east, y up, z south) to MX Bikes metres (x east, y up, z north).
    void place(Vertex& v, const double world[3], const double normal[3]) const
    {
        v.p[0] = static_cast<float>(world[0] * METRES_PER_FOOT);
        v.p[1] = static_cast<float>((world[1] - track_.minHeight) * METRES_PER_FOOT);
        v.p[2] = static_cast<float>(sizeMetres_ - world[2] * METRES_PER_FOOT);
        v.n[0] = static_cast<float>(normal[0]);
        v.n[1] = static_cast<float>(normal[1]);
        v.n[2] = static_cast<float>(-normal[2]);
    }

    // The three axes of a statue. A heading of -2 pi or less stands upright, 3.25 or more faces the
    // camera (kept unturned here), anything else leans with the terrain.
    void axes(double x, double z, double yaw, double axis[3][3]) const
    {
        const double c = yaw >= 3.25 ? 1 : std::cos(yaw), s = yaw >= 3.25 ? 0 : std::sin(yaw);
        double up[3] = {0, 1, 0};
        if (yaw > -2 * PI && yaw < 3.25) {
            const double h = terrainHeight(x, z), dx = h - terrainHeight(x + 1, z), dz = h - terrainHeight(x, z + 1);
            const double length = std::sqrt(dx * dx + 1 + dz * dz);
            up[0] = dx / length, up[1] = 1 / length, up[2] = dz / length;
        }
        double ahead[3] = {c, 0, -s};
        const double dot = ahead[0] * up[0] + ahead[2] * up[2];
        double length = 0;
        for (int i = 0; i < 3; ++i) ahead[i] -= up[i] * dot, length += ahead[i] * ahead[i];
        for (double& v : ahead) v /= std::sqrt(length);
        const double side[3] = {ahead[1] * up[2] - ahead[2] * up[1], ahead[2] * up[0] - ahead[0] * up[2],
                                ahead[0] * up[1] - ahead[1] * up[0]};
        for (int i = 0; i < 3; ++i) axis[0][i] = ahead[i], axis[1][i] = up[i], axis[2][i] = side[i];
    }

    // MX Bikes fronts run clockwise seen from the side the normal points to (in its own coordinates).
    void addTriangle(uint32_t a, uint32_t b, uint32_t c, uint32_t materialIndex, bool keepOrder)
    {
        const Vertex &p = vertices_[a], &q = vertices_[b], &r = vertices_[c];
        double u[3], v[3], n[3];
        for (int i = 0; i < 3; ++i) u[i] = q.p[i] - p.p[i], v[i] = r.p[i] - p.p[i], n[i] = p.n[i] + q.n[i] + r.n[i];
        const double cross[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        if (cross[0] * cross[0] + cross[1] * cross[1] + cross[2] * cross[2] < 1e-14) return;
        if (!keepOrder && cross[0] * n[0] + cross[1] * n[1] + cross[2] * n[2] > 0) std::swap(b, c);
        triangles_.push_back({{a, b, c}, materialIndex});
    }

    void loadStatues()
    {
        if (!fs::is_regular_file(source_ / "statues")) return;
        std::istringstream in(readText(source_ / "statues"));
        std::string line;
        std::map<std::string, Model> models;
        while (std::getline(in, line)) {
            std::replace(line.begin(), line.end(), '[', ' ');
            std::replace(line.begin(), line.end(), ']', ' ');
            std::istringstream words(line);
            double x, y, z, yaw;
            std::string modelName, textureName;
            if (!(words >> x >> y >> z >> yaw >> modelName >> textureName)) continue;
            if (modelName == "null" || textureName == "null") continue; // the game does not draw these
            const fs::path file = findInTrack(source_, modelName);
            const int materialIndex = file.empty() ? -1 : material(textureName);
            if (materialIndex < 0) {
                ++skipped_;
                continue;
            }
            auto found = models.find(file.u8string());
            if (found == models.end()) found = models.emplace(file.u8string(), readJm(file)).first;
            const Model& model = found->second;

            double axis[3][3];
            axes(x, z, yaw, axis);
            const double origin[3] = {x, terrainHeight(x, z) + y, z};
            const uint32_t first = static_cast<uint32_t>(vertices_.size());
            for (const Vertex& v : model.vertices) {
                double world[3], normal[3];
                for (int i = 0; i < 3; ++i) {
                    world[i] = origin[i] + v.p[0] * axis[0][i] + v.p[1] * axis[1][i] + v.p[2] * axis[2][i];
                    normal[i] = v.n[0] * axis[0][i] + v.n[1] * axis[1][i] + v.n[2] * axis[2][i];
                }
                Vertex placed = v;
                place(placed, world, normal);
                vertices_.push_back(placed);
            }
            for (size_t t = 0; t + 2 < model.indices.size(); t += 3)
                addTriangle(first + model.indices[t], first + model.indices[t + 1], first + model.indices[t + 2], materialIndex, false);
            ++statues_;
        }
    }

    // A billboard always faces the camera in MX Simulator. Two crossed, two-sided squares stand in.
    void loadBillboards()
    {
        if (!fs::is_regular_file(source_ / "billboards")) return;
        std::istringstream in(readText(source_ / "billboards"));
        std::string line;
        while (std::getline(in, line)) {
            std::replace(line.begin(), line.end(), '[', ' ');
            std::replace(line.begin(), line.end(), ']', ' ');
            std::istringstream words(line);
            double x, y, z, size, aspect;
            std::string name;
            if (!(words >> x >> y >> z >> size >> aspect >> name)) continue;
            const int materialIndex = material(name);
            if (materialIndex < 0) {
                ++skipped_;
                continue;
            }
            const double base = terrainHeight(x, z) + y, half = size * aspect / 2;
            const double up[3] = {0, 1, 0};
            for (int plane = 0; plane < 2; ++plane) {
                const double dx = plane ? 0 : half, dz = plane ? half : 0;
                const uint32_t first = static_cast<uint32_t>(vertices_.size());
                const double corners[4][5] = {{x - dx, base, z - dz, 0, 0}, {x + dx, base, z + dz, 1, 0},
                                              {x + dx, base + size, z + dz, 1, 1}, {x - dx, base + size, z - dz, 0, 1}};
                for (const auto& c : corners) {
                    Vertex v{};
                    place(v, c, up);
                    v.u = static_cast<float>(c[3]);
                    v.v = static_cast<float>(c[4]);
                    vertices_.push_back(v);
                }
                for (const auto& t : {std::array<uint32_t, 3>{0, 1, 2}, std::array<uint32_t, 3>{0, 2, 3}}) {
                    addTriangle(first + t[0], first + t[1], first + t[2], materialIndex, true);
                    addTriangle(first + t[0], first + t[2], first + t[1], materialIndex, true);
                }
            }
            ++billboards_;
        }
    }

    // ------------------------------------------------------------ writing

    // Splits the triangles [first, last) by position until each leaf is small; returns the node number.
    uint32_t split(size_t first, size_t last)
    {
        const uint32_t self = static_cast<uint32_t>(nodes_.size());
        nodes_.emplace_back();
        float low[3] = {1e30f, 1e30f, 1e30f}, high[3] = {-1e30f, -1e30f, -1e30f};
        for (size_t t = first; t < last; ++t)
            for (uint32_t v : triangles_[t].corner)
                for (int i = 0; i < 3; ++i) {
                    low[i] = std::min(low[i], vertices_[v].p[i]);
                    high[i] = std::max(high[i], vertices_[v].p[i]);
                }
        std::memcpy(nodes_[self].low, low, sizeof(low));
        std::memcpy(nodes_[self].high, high, sizeof(high));

        const int axis = high[0] - low[0] > high[2] - low[2] ? 0 : 2;
        if (last - first > 2000 && high[axis] - low[axis] > 40) {
            const size_t middle = first + (last - first) / 2;
            auto centre = [this, axis](const Triangle& t) {
                return vertices_[t.corner[0]].p[axis] + vertices_[t.corner[1]].p[axis] + vertices_[t.corner[2]].p[axis];
            };
            std::nth_element(triangles_.begin() + first, triangles_.begin() + middle, triangles_.begin() + last,
                             [&](const Triangle& a, const Triangle& b) { return centre(a) < centre(b); });
            const uint32_t one = split(first, middle), two = split(middle, last);
            nodes_[self].child[0] = one + 1; // the file numbers nodes from 1; 0 means none
            nodes_[self].child[1] = two + 1;
        } else {
            leaf(self, first, last);
        }
        return self;
    }

    // One batch per material; each batch gets its own run of vertices.
    void leaf(uint32_t node, size_t first, size_t last)
    {
        std::stable_sort(triangles_.begin() + first, triangles_.begin() + last,
                         [](const Triangle& a, const Triangle& b) { return a.material < b.material; });
        nodes_[node].firstTriangle = static_cast<uint32_t>(first);
        nodes_[node].triangles = static_cast<uint32_t>(last - first);
        for (size_t t = first; t < last;) {
            const uint32_t materialIndex = triangles_[t].material;
            const uint32_t firstVertex = static_cast<uint32_t>(sorted_.size());
            std::unordered_map<uint32_t, uint32_t> moved;
            size_t end = t;
            for (; end < last && triangles_[end].material == materialIndex; ++end)
                for (uint32_t& v : triangles_[end].corner) {
                    const auto slot = moved.emplace(v, static_cast<uint32_t>(sorted_.size()));
                    if (slot.second) sorted_.push_back(vertices_[v]);
                    v = slot.first->second;
                }
            nodes_[node].batches.push_back({0, materialIndex, static_cast<uint32_t>(t), static_cast<uint32_t>(end - t), firstVertex,
                                            static_cast<uint32_t>(sorted_.size()) - firstVertex});
            t = end;
        }
    }

    void buildTree()
    {
        nodes_.clear();
        sorted_.clear();
        split(0, triangles_.size());
    }

    template <class T> static void put(std::vector<uint8_t>& out, const T& value)
    {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(&value);
        out.insert(out.end(), p, p + sizeof(T));
    }
    static void putCount(std::vector<uint8_t>& out, size_t count) { put(out, static_cast<uint32_t>(count)); }

    void writeMaterials(std::vector<uint8_t>& out) const
    {
        putCount(out, textures_.size());
        for (size_t i = 0; i < textures_.size(); ++i) {
            put(out, uint32_t(0));
            for (int c = 0; c < 6; ++c) put(out, 1.0f);
            for (int c = 0; c < 4; ++c) put(out, uint32_t(0));
            putCount(out, i + 1); // texture number
            put(out, uint32_t(0));
            put(out, uint32_t(0));
        }
    }

    // Each property is stored as its own array.
    void writeVertices(std::vector<uint8_t>& out) const
    {
        putCount(out, sorted_.size());
        for (const Vertex& v : sorted_) put(out, v.p);
        for (const Vertex& v : sorted_) put(out, v.u), put(out, v.v);
        out.insert(out.end(), sorted_.size() * 16, 0); // second texture coordinates, unused
        for (size_t i = 0; i < sorted_.size() * 4; ++i) put(out, 1.0f); // vertex colour
        for (const Vertex& v : sorted_) put(out, v.n);
        for (const Vertex& v : sorted_) {
            // Any direction along the surface: there are no normal maps to orient.
            float t[4] = {v.n[2], 0, -v.n[0], 1};
            const float length = std::sqrt(t[0] * t[0] + t[2] * t[2]);
            if (length > 1e-4f) t[0] /= length, t[2] /= length;
            else t[0] = 1, t[2] = 0;
            put(out, t);
        }
    }

    void writeTriangles(std::vector<uint8_t>& out) const
    {
        putCount(out, triangles_.size());
        for (const Triangle& t : triangles_) put(out, t.corner);
    }

    void writeNodes(std::vector<uint8_t>& out) const
    {
        putCount(out, nodes_.size());
        for (const Node& node : nodes_) {
            put(out, node.low);
            put(out, node.high);
            put(out, node.child);
            put(out, node.triangles);
            put(out, node.firstTriangle);
            putCount(out, node.batches.size());
            for (const auto& batch : node.batches) put(out, batch);
        }
    }

    void writeTextures(std::vector<uint8_t>& out) const
    {
        putCount(out, textures_.size());
        for (const Texture& t : textures_) {
            char name[100] = {};
            std::memcpy(name, t.name.data(), std::min<size_t>(t.name.size(), 99));
            put(out, name);
            put(out, uint32_t(t.cutout ? 1 : 0));
            put(out, uint32_t(t.width));
            put(out, uint32_t(t.height));
            put(out, t.hash);
            put(out, uint32_t(0)); // frames
            putCount(out, t.packed.size() + 8);
            put(out, uint32_t(0)); // RGBA
            put(out, uint32_t(0));
            out.insert(out.end(), t.packed.begin(), t.packed.end());
            put(out, uint32_t(0)); // no normal or reflection maps
            put(out, uint32_t(0)); // not animated
        }
    }

    const MxsTrack& track_;
    fs::path source_;
    int maxTexture_;
    double sizeMetres_;
    std::vector<Vertex> vertices_, sorted_;
    std::vector<Triangle> triangles_;
    std::vector<Node> nodes_;
    std::vector<Texture> textures_;
    std::map<std::string, int> materials_;
    size_t statues_ = 0, billboards_ = 0, skipped_ = 0;
};
