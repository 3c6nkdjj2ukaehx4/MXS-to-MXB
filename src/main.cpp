// mxs2mxb: convert an MX Simulator track folder into MX Bikes track sources and, when PiBoSo's
// track tools are available, compile them into a loadable track.
#include <iostream>

#ifdef _WIN32
#include <process.h>
#endif

#include "common.hpp"
#include "config.hpp"
#include "mxs.hpp"
#include "scenery.hpp"
#include "sky.hpp"

namespace {

enum Material { Soil = 0, Sand, Gravel, Grass, MaterialCount };
const char* const MATERIAL_NAMES[MaterialCount] = {"soil", "sand", "gravel", "grass"};
const uint8_t FALLBACK_COLOURS[MaterialCount][3] = {{146, 108, 72}, {196, 168, 112}, {132, 126, 118}, {86, 120, 56}};

constexpr int MASK_SIZE = 1024;

struct Tile {
    Material material = Soil;
    Image texture; // empty when the track uses a texture that ships with the game
};

// How much picture detail to keep. Meshes and terrain heights are the same in all.
struct Quality {
    const char* name;
    int texture; // largest scenery texture side, 0: as in the source
    int ground;  // pixels across the baked ground picture
};
const Quality QUALITIES[] = {{"original", 0, 8192}, {"high", 2048, 4096}, {"medium", 1024, 4096}, {"low", 512, 2048}};

// Accepts a number from the menu or a name; an empty answer means the first entry.
const Quality* findQuality(std::string answer)
{
    answer = lower(trim(answer));
    if (answer.empty()) return &QUALITIES[0];
    int number = 1;
    for (const Quality& q : QUALITIES)
        if (answer == q.name || answer == std::to_string(number++)) return &q;
    return nullptr;
}

const Quality& askQuality()
{
    std::cout << "Quality:\n"
                 "  1) original  textures as the track has them, sharpest ground (default)\n"
                 "  2) high      textures up to 2048\n"
                 "  3) medium    textures up to 1024\n"
                 "  4) low       textures up to 512, soft ground\n";
    std::string answer;
    for (;;) {
        std::cout << "Choose 1-4 [1]: " << std::flush;
        if (!readLine(answer)) return QUALITIES[0]; // no keyboard input
        if (const Quality* q = findQuality(answer)) return *q;
    }
}

struct Waypoint {
    Vec2 position;
    double heading = 0;
};

struct PathSegment {
    double length = 0, radius = 0, angle = 0; // angle in radians, signed like the radius
};

std::string num(double v)
{
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.6f", v);
    return buffer;
}

// Arc (or straight) leaving `from` along its heading and ending at `to`.
void appendArc(Waypoint& from, Vec2 to, std::vector<PathSegment>& out)
{
    Vec2 chord = to - from.position;
    const double distance = chord.length();
    if (distance < 1e-6) return;
    const double lateral = chord.dot(rightOf(from.heading)), along = chord.dot(forwardOf(from.heading));
    PathSegment s;
    if (std::fabs(lateral) < 1e-4 && along > 0) {
        s.length = distance;
    } else {
        s.angle = 2 * std::atan2(std::fabs(lateral) < 1e-9 ? 1e-9 : lateral, along);
        s.radius = distance * distance / (2 * (std::fabs(lateral) < 1e-9 ? 1e-9 : lateral));
        s.length = s.radius * s.angle;
    }
    out.push_back(s);
    from = {to, from.heading + s.angle};
}

// Joins two waypoints with two tangent arcs, so position and heading stay continuous.
void appendBiarc(Waypoint& from, const Waypoint& to, std::vector<PathSegment>& out)
{
    const Vec2 p0 = from.position, p1 = to.position, v = p1 - p0;
    if (v.length() < 0.5) return;
    const Vec2 t0 = forwardOf(from.heading), t1 = forwardOf(to.heading), t = t0 + t1;
    const double denominator = 2 * (1 - t0.dot(t1));
    double d = 0;
    if (denominator > 1e-9) {
        d = (-v.dot(t) + std::sqrt(v.dot(t) * v.dot(t) + denominator * v.dot(v))) / denominator;
    } else if (std::fabs(v.dot(t1)) > 1e-9) {
        d = v.dot(v) / (4 * v.dot(t1));
    }
    const Vec2 joint = (p0 + p1 + (t0 - t1) * d) * 0.5;
    appendArc(from, joint, out);
    appendArc(from, p1, out);
}

struct Path {
    Waypoint start;
    std::vector<PathSegment> segments;

    Centerline centerline() const
    {
        Centerline line;
        line.start = {start.position, start.heading};
        for (const auto& s : segments) line.segments.push_back({s.length, s.radius});
        return line;
    }
    std::string tcl() const
    {
        double heading = std::fmod(deg(start.heading) + 360, 360);
        std::string out = "x = " + num(start.position.x) + "\nz = " + num(start.position.z) + "\nangle = " + num(heading)
                        + "\nnumsegment = " + std::to_string(segments.size()) + "\n";
        for (size_t i = 0; i < segments.size(); ++i) {
            const PathSegment& s = segments[i];
            out += "segment" + std::to_string(i) + "\n{\n\ttype = " + (s.radius == 0 ? "0" : "1") + "\n\tlength = " + num(s.length)
                 + "\n\tradius = " + num(s.radius) + "\n\tangle = " + num(std::fabs(deg(s.angle)))
                 + "\n\theight = 0.000000\n\theightlock = 0\n}\n";
        }
        return out;
    }
};

Path buildPath(const std::vector<Waypoint>& points)
{
    Path path;
    path.start = points.front();
    Waypoint current = path.start;
    for (size_t i = 1; i < points.size(); ++i) appendBiarc(current, points[i], path.segments);
    return path;
}

Material materialFor(const std::string& texture)
{
    const std::string name = lower(fs::path(texture).filename().string());
    if (name.find("sand") != std::string::npos) return Sand;
    if (name.find("grass") != std::string::npos) return Grass;
    if (name.find("gravel") != std::string::npos || name.find("rock") != std::string::npos) return Gravel;
    return Soil;
}

// MX Bikes does not list a track whose .ini lacks the preview picture or the [paint] and [photo]
// sections. It reads its track files with Windows line endings; with bare "\n" the track is not listed.
void writeGameText(const fs::path& path, const std::string& text)
{
    std::string out;
    for (char c : text) {
        if (c == '\n') out += '\r';
        out += c;
    }
    writeText(path, out);
}

class Converter {
public:
    // installRoot: MX Bikes' mods\tracks\mx simulator folder, empty to leave the result in the output folder.
    Converter(const fs::path& source, const fs::path& outputRoot, const std::string& requestedName, const fs::path& tools,
              const fs::path& installRoot, const Quality& quality)
        : source_(fs::absolute(source).lexically_normal()), tools_(tools), installRoot_(installRoot), quality_(quality)
    {
        if (!source_.has_filename()) source_ = source_.parent_path();
        name_ = safeName(requestedName.empty() ? source_.filename().string() : requestedName);
        work_ = fs::absolute(outputRoot) / name_;
    }

    void run()
    {
        std::cout << "Reading " << source_.filename().string() << "\n";
        track_ = readMxsTrack(source_);
        size_ = track_.size * METRES_PER_FOOT;
        fs::create_directories(work_ / name_);

        loadTiles();
        writeHeights();
        bakeGround();
        writeMasks();
        buildCenterline();
        writeRace();
        hasSky_ = writeSky(track_, source_, work_ / name_, quality_.texture);
        writeInfo();
        writeProjects();
        Scenery scenery(track_, source_, quality_.texture);
        scenery.load();
        compile();
        if (!tools_.empty()) {
            if (!scenery.empty()) {
                std::cout << "Adding the scenery to the .map\n";
                scenery.addTo(work_ / name_ / (name_ + ".map"));
            }
            install();
        }
    }

private:
    // MX Bikes: metres, x east, z north (MX Simulator's z grows southwards).
    Vec2 toMetres(double x, double z) const { return {x * METRES_PER_FOOT, size_ - z * METRES_PER_FOOT}; }

    int tileAt(double u, double v) const // u, v across the map from the north-west corner
    {
        if (track_.tiles.empty()) return 0;
        const int n = track_.tileSize;
        int x = std::clamp(static_cast<int>(u * n), 0, n - 1), y = std::clamp(static_cast<int>(v * n), 0, n - 1);
        const int value = track_.tiles[static_cast<size_t>(y) * n + x];
        return value < static_cast<int>(tiles_.size()) ? value : 0;
    }

    void loadTiles()
    {
        int missing = 0;
        for (const std::string& reference : track_.tileTextures) {
            Tile tile;
            tile.material = materialFor(reference);
            tile.texture = readPicture(findInTrack(source_, reference));
            if (tile.texture.pixels.empty()) ++missing;
            tiles_.push_back(std::move(tile));
        }
        if (tiles_.empty()) tiles_.push_back({});
        if (missing) std::cout << missing << " ground texture(s) come with MX Simulator itself; using plain colours for them\n";
    }

    void writeHeights()
    {
        std::vector<uint8_t> raw;
        raw.reserve(track_.heights.values.size() * 2);
        for (uint16_t v : track_.heights.values) {
            raw.push_back(static_cast<uint8_t>(v & 0xff));
            raw.push_back(static_cast<uint8_t>(v >> 8));
        }
        writeBytes(work_ / "heightmap.raw", raw.data(), raw.size());
        heightScale_ = std::max((track_.maxHeight - track_.minHeight) * METRES_PER_FOOT, 0.01);
        std::cout << "Terrain: " << track_.heights.width << "x" << track_.heights.width << ", " << size_ << " m wide, "
                  << heightScale_ << " m of height\n";
    }

    void bakeGround()
    {
        const int size = quality_.ground;
        Image out(size, size, 3);
        // As in the game, one copy of a tile picture covers two height cells. Shrink each picture to the
        // pixels that leaves it, so that it averages instead of sparkling.
        const double repeat = 2 * track_.size / (track_.heights.width - 1); // feet
        const int across = std::max(1, static_cast<int>(std::ceil(size * repeat / track_.size)));
        std::vector<Image> small;
        for (const Tile& tile : tiles_) {
            if (tile.texture.pixels.empty()) small.emplace_back();
            else small.push_back(resize(tile.texture, std::min(across, tile.texture.width), std::min(across, tile.texture.height)));
        }
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const double u = (x + 0.5) / size, v = (y + 0.5) / size;
                const int index = tileAt(u, v);
                const uint8_t* colour = FALLBACK_COLOURS[tiles_[index].material];
                if (!small[index].pixels.empty())
                    colour = small[index].sample(std::fmod(u * track_.size / repeat, 1.0), std::fmod(v * track_.size / repeat, 1.0));
                std::memcpy(out.at(x, y), colour, 3);
            }
        paintDecals(out);
        writeTga(work_ / "ground.tga", out);
        writePreview(out);
    }

    // The picture shown in the track menu: the ground seen from above.
    void writePreview(const Image& ground) const
    {
        constexpr int SIZE = 1024;
        const int step = ground.width / SIZE; // the ground is a multiple of SIZE across
        Image preview(SIZE, SIZE, 3);
        for (int y = 0; y < SIZE; ++y)
            for (int x = 0; x < SIZE; ++x) {
                int sum[3] = {};
                for (int dy = 0; dy < step; ++dy)
                    for (int dx = 0; dx < step; ++dx)
                        for (int c = 0; c < 3; ++c) sum[c] += ground.at(x * step + dx, y * step + dy)[c];
                for (int c = 0; c < 3; ++c) preview.at(x, y)[c] = static_cast<uint8_t>(sum[c] / (step * step));
            }
        writeTga(work_ / name_ / (name_ + ".tga"), preview);
    }

    // Track lines, ruts and other pictures painted on the ground: "[x z] angle size stretch picture".
    void paintDecals(Image& ground) const
    {
        if (!fs::is_regular_file(source_ / "decals")) return;
        const double scale = ground.width / track_.size; // pixels per foot
        std::map<std::string, Image> pictures;
        std::istringstream in(readText(source_ / "decals"));
        std::string line;
        size_t painted = 0;
        while (std::getline(in, line)) {
            std::replace(line.begin(), line.end(), '[', ' ');
            std::replace(line.begin(), line.end(), ']', ' ');
            std::istringstream words(line);
            double x, z, angle, size, stretch;
            std::string name;
            if (!(words >> x >> z >> angle >> size >> stretch >> name)) continue;
            const double length = size * stretch;
            if (!(size > 0) || !(length > 0) || size > track_.size * 2 || length > track_.size * 2) continue;
            auto found = pictures.find(name);
            if (found == pictures.end()) {
                Image picture = readPicture(findInTrack(source_, name));
                if (!picture.pixels.empty()) {
                    auto fit = [](double wanted, int have) { return std::clamp(static_cast<int>(std::ceil(wanted)), 1, have); };
                    picture = resize(picture, fit(length * scale * 1.5, picture.width), fit(size * scale * 1.5, picture.height));
                }
                found = pictures.emplace(name, std::move(picture)).first;
            }
            const Image& picture = found->second;
            if (picture.pixels.empty()) continue;

            const double c = std::cos(angle), s = std::sin(angle);
            const double reachX = (std::fabs(c) * length + std::fabs(s) * size) / 2;
            const double reachZ = (std::fabs(s) * length + std::fabs(c) * size) / 2;
            const int x0 = std::max(0, static_cast<int>((x - reachX) * scale)), x1 = std::min(ground.width - 1, static_cast<int>((x + reachX) * scale));
            const int z0 = std::max(0, static_cast<int>((z - reachZ) * scale)), z1 = std::min(ground.height - 1, static_cast<int>((z + reachZ) * scale));
            for (int row = z0; row <= z1; ++row)
                for (int col = x0; col <= x1; ++col) {
                    const double dx = (col + 0.5) / scale - x, dz = (row + 0.5) / scale - z;
                    const double u = (dx * c - dz * s) / length + 0.5, v = (dx * s + dz * c) / size + 0.5;
                    if (u < 0 || u >= 1 || v < 0 || v >= 1) continue;
                    const uint8_t* from = picture.sample(u, v);
                    if (!from[3]) continue;
                    uint8_t* to = ground.at(col, row);
                    for (int k = 0; k < 3; ++k) to[k] = static_cast<uint8_t>((from[k] * from[3] + to[k] * (255 - from[3]) + 127) / 255);
                }
            ++painted;
        }
        if (painted) std::cout << "Painted " << painted << " decals onto the ground\n";
    }

    // Layer masks are 32-bit TGA files whose alpha channel selects the covered area.
    void writeMask(const std::string& file, const std::vector<uint8_t>& alpha) const
    {
        Image image(MASK_SIZE, MASK_SIZE, 4);
        for (size_t i = 0; i < alpha.size(); ++i) {
            uint8_t* p = image.pixels.data() + i * 4;
            p[0] = p[1] = p[2] = p[3] = alpha[i];
        }
        writeTga(work_ / file, image);
    }

    void writeMasks()
    {
        for (int material = Sand; material < MaterialCount; ++material) {
            std::vector<uint8_t> alpha(MASK_SIZE * MASK_SIZE, 0);
            bool used = false;
            for (int y = 0; y < MASK_SIZE; ++y)
                for (int x = 0; x < MASK_SIZE; ++x)
                    if (tiles_[tileAt((x + 0.5) / MASK_SIZE, (y + 0.5) / MASK_SIZE)].material == material)
                        alpha[static_cast<size_t>(y) * MASK_SIZE + x] = 255, used = true;
            if (!used) continue;
            materials_.push_back(static_cast<Material>(material));
            writeMask(std::string("mask_") + MATERIAL_NAMES[material] + ".tga", alpha);
        }

        // Start area: around the gate row.
        std::vector<uint8_t> start(MASK_SIZE * MASK_SIZE, 0);
        for (const MxsStall& s : track_.stalls) {
            const Vec2 centre{s.x / track_.size * MASK_SIZE, s.z / track_.size * MASK_SIZE};
            const int radius = std::max(2, static_cast<int>(10 / track_.size * MASK_SIZE));
            for (int dy = -radius; dy <= radius; ++dy)
                for (int dx = -radius; dx <= radius; ++dx) {
                    int x = static_cast<int>(centre.x) + dx, y = static_cast<int>(centre.z) + dy;
                    if (dx * dx + dy * dy <= radius * radius && x >= 0 && y >= 0 && x < MASK_SIZE && y < MASK_SIZE)
                        start[static_cast<size_t>(y) * MASK_SIZE + x] = 255;
                }
        }
        writeMask("mask_start.tga", start);
    }

    Waypoint waypoint(const MxsGate& g) const
    {
        return {toMetres(g.x, g.z), headingOf({g.dx, -g.dz})};
    }

    void buildCenterline()
    {
        const auto& lap = track_.normalLap;
        if (lap.size() < 2) fail("timing_gates has no usable normallap, so there is no line to build the race track from");

        // The lap ends on the finish line, so the centerline starts just before that checkpoint.
        const Waypoint finish = waypoint(track_.checkpoints[lap.back()]);
        std::vector<Waypoint> points;
        const Waypoint previous = waypoint(track_.checkpoints[lap[lap.size() - 2]]);
        finishAt_ = (finish.position - previous.position).length() > 10 ? 5.0 : 0.0;
        if (finishAt_ > 0) points.push_back({finish.position - forwardOf(finish.heading) * finishAt_, finish.heading});
        points.push_back(finish);
        for (size_t i = 0; i + 1 < lap.size(); ++i) points.push_back(waypoint(track_.checkpoints[lap[i]]));
        points.push_back(points.front());
        main_ = buildPath(points);
        line_ = main_.centerline();

        // Start straight: from the gate through the first-lap-only checkpoints until it joins the lap.
        if (!track_.stalls.empty()) {
            Waypoint gate;
            for (const MxsStall& s : track_.stalls) gate.position = gate.position + toMetres(s.x, s.z) * (1.0 / track_.stalls.size());
            gate.heading = -track_.stalls[track_.stalls.size() / 2].angle;
            gate_ = gate;
            std::vector<Waypoint> start{gate};
            for (int index : track_.firstLap) {
                start.push_back(waypoint(track_.checkpoints[index]));
                if (std::find(lap.begin(), lap.end(), index) != lap.end()) break;
            }
            if (start.size() > 1) start_ = buildPath(start);
        }
        if (start_.segments.empty()) {
            start_.start = main_.start;
            start_.segments.push_back({30.0, 0, 0});
            if (track_.stalls.empty()) gate_ = main_.start;
        }

        writeText(work_ / (name_ + ".tcl"), main_.tcl());
        writeText(work_ / (name_ + "_start.tcl"), start_.tcl());
        std::cout << "Race: " << static_cast<int>(line_.length()) << " m lap, " << track_.stalls.size() << " gate stalls\n";
    }

    std::string stall(const std::string& key, Vec2 position, double heading) const
    {
        const double along = line_.nearest(position);
        const Pose pose = line_.at(along);
        const double lateral = (position - pose.position).dot(rightOf(pose.heading));
        const double angle = std::fmod(std::fmod(deg(heading - pose.heading), 360) + 360, 360);
        return "\t" + key + "\n\t{\n\t\tlong = " + num(along) + "\n\t\tlat = " + num(lateral) + "\n\t\tangle = " + num(angle) + "\n\t}\n";
    }

    void writeRace()
    {
        const double length = line_.length();
        double width = 14;
        if (!track_.normalLap.empty()) width = track_.checkpoints[track_.normalLap.back()].width * METRES_PER_FOOT;
        auto timingLine = [&](const std::string& name, double along) {
            return name + "\n{\n\tline = 0\n\tlong = " + num(along) + "\n\tleft = " + num(-width / 2) + "\n\tright = " + num(width / 2) + "\n}\n";
        };

        std::string rdf = "type = 3\n";
        rdf += timingLine("finish_line", finishAt_);
        rdf += timingLine("holeshot", std::min(finishAt_ + 100, length * 0.25));
        rdf += timingLine("split1", length / 3);
        rdf += timingLine("split2", length * 2 / 3);

        std::vector<std::pair<Vec2, double>> gates;
        for (const MxsStall& s : track_.stalls) gates.push_back({toMetres(s.x, s.z), -s.angle});
        if (gates.empty())
            for (int i = 0; i < 20; ++i)
                gates.push_back({gate_.position + rightOf(gate_.heading) * (i - 9.5), gate_.heading});

        const int count = static_cast<int>(gates.size());
        const double spacing = count > 1 ? (gates[1].first - gates[0].first).length() : 1.0;
        const double heading = std::fmod(deg(gate_.heading) + 720, 360);

        // Pit stalls: a row behind the start gate.
        std::vector<Vec2> pits;
        for (const auto& g : gates) pits.push_back(g.first - forwardOf(g.second) * 8.0);
        rdf += "pit_lane\n{\n\tnumstalls = " + std::to_string(count) + "\n\tstarttype = 1\n\tstartstartlong = 0\n\tstartdifflong = 0\n"
               "\tstartstartlat = 0\n\tstartendlat = 0\n\tstartanglerel = 0\n";
        rdf += "\tstartposx = " + num(pits[0].x) + "\n\tstartposz = " + num(pits[0].z) + "\n";
        rdf += "\tstartspacingx = " + num(count > 1 ? pits[1].x - pits[0].x : 1) + "\n\tstartspacingz = 6\n";
        rdf += "\tstartangleabs = " + num(heading) + "\n\tstartcolumns = " + std::to_string(count) + "\n";
        for (int i = 0; i < count; ++i) rdf += stall("start_stall" + std::to_string(i), pits[i], gates[i].second);
        rdf += "}\n";

        rdf += "starting_grid\n{\n\tnumstalls = " + std::to_string(count) + "\n\ttype = 1\n";
        rdf += "\tposx = " + num(gate_.position.x) + "\n\tposz = " + num(gate_.position.z) + "\n\tangle = " + num(heading) + "\n";
        rdf += "\tnumstallsperrow = " + std::to_string(count) + "\n\tdistfromstartline = 0\n\tlanespacing = 0\n\trowspacing = 0\n"
               "\tdifflat = 0\n\tlanewidth = " + num(spacing) + "\n\tlatshift = 0\n\tside = 0\n";
        for (int i = 0; i < count; ++i) rdf += stall("stall" + std::to_string(i), gates[i].first, gates[i].second);
        rdf += "}\nnum_checkpoints = 0\n";
        writeGameText(work_ / name_ / (name_ + ".rdf"), rdf);
    }

    void writeInfo()
    {
        const std::string title = track_.title.empty() ? name_ : track_.title;
        writeGameText(work_ / name_ / (name_ + ".ini"),
                  "[info]\nname=" + title + "\nshort_name=" + trim(title.substr(0, 16)) + "\nlength="
                      + std::to_string(static_cast<int>(line_.length())) + "\naltitude=40\n\n[race]\ndefaulteventlaps=10\nreflaptime="
                      + std::to_string(static_cast<int>(line_.length() / 14)) + "\n\n[ui]\npic=" + name_ + ".tga\npic_info=" + name_
                      + ".tga\nauthor=Converted from MX Simulator\n"
                      "location=\n\n[weather]\ncloud_prob = 0.2\nrainy_prob = 0.0\n\n"
                      "[paint]\ntesting = \nrace = \n\n[photo]\nlong = \nlat = \nangle = \nsteer = -1\n");

        auto colour = [](const char* key, const double c[3], double scale) {
            return std::string("\t") + key + "\n\t{\n\t\tred = " + num(c[0] * scale) + "\n\t\tgreen = " + num(c[1] * scale)
                 + "\n\t\tblue = " + num(c[2] * scale) + "\n\t}\n";
        };
        std::string amb = "sun_position\n{\n\tx = " + num(track_.sun[0] * 10) + "\n\ty = " + num(track_.sun[1] * 10)
                        + "\n\tz = " + num(-track_.sun[2] * 10) + "\n}\n";
        if (hasSky_) amb += "background = background.edf\n";
        const double fog[3] = {0.7, 0.7, 0.85};
        for (const auto& [weather, scale] : {std::pair<const char*, double>{"clear", 1.0}, {"cloudy", 0.6}, {"rainy", 0.45}}) {
            amb += std::string(weather) + "\n{\n" + colour("ambient", track_.ambient, 1.0) + colour("sun_color", track_.sunColour, scale);
            amb += "\tfog\n\t{\n\t\tdensity = 0.0008\n\t\tred = " + num(fog[0]) + "\n\t\tgreen = " + num(fog[1]) + "\n\t\tblue = " + num(fog[2])
                 + "\n\t}\n";
            if (hasSky_) amb += "\tsky = clearsky.edf\n\tsky_rot = 0\n";
            amb += "}\n";
        }
        writeGameText(work_ / name_ / (name_ + ".amb"), amb);
    }

    void writeProjects()
    {
        const std::string samples = std::to_string(track_.heights.width);
        const std::string header = "samples_x = " + samples + "\nsamples_z = " + samples + "\n\ndata = heightmap.raw\n\nsize_x = " + num(size_)
                                 + "\nsize_z = " + num(size_) + "\nscale = " + num(heightScale_) + "\n\n";
        writeText(work_ / "track.hmf", header + "num_layers = 1\n\nlayer0\n{\n\tmap = ground.tga\n\trepetitions = 1\n}\n");

        std::string tht = header + "num_surface_layers = 1\n\nsurface_layer0\n{\n\tsurface = start\n\tmask = mask_start.tga\n}\n\n";
        tht += "num_material_layers = " + std::to_string(materials_.size() + 1) + "\n\nmaterial_layer0\n{\n\tmaterial = soil\n}\n\n";
        for (size_t i = 0; i < materials_.size(); ++i)
            tht += "material_layer" + std::to_string(i + 1) + "\n{\n\tmaterial = " + MATERIAL_NAMES[materials_[i]]
                 + "\n\tthickness = 0.05\n\tmask = mask_" + MATERIAL_NAMES[materials_[i]] + ".tga\n}\n\n";
        writeText(work_ / "track.tht", tht);

        writeText(work_ / "params.ini",
                  "[params]\nlightdir_x=" + num(track_.sun[0] * 10) + "\nlightdir_y=" + num(track_.sun[1] * 10) + "\nlightdir_z="
                      + num(-track_.sun[2] * 10) + "\nshadowvolumes_create=1\nshadowvolumes_supersampling=4\nshadowmaps_create=1\n"
                      "shadowmaps_scale=0.2\nshadowmaps_supersampling=4\n");
        writeText(work_ / "trh_params.ini", "[params]\r\ntype=3\r\ntrackcode_filename = code.txt\r\n");

        std::string bat = "@echo off\r\nrem Needs terrained.exe and tracked.exe from PiBoSo's track tools in this folder or on PATH.\r\n"
                          "cd /d \"%~dp0\"\r\n";
        for (const auto& step : steps()) {
            bat += step.tool;
            for (const auto& a : step.arguments) bat += " " + a;
            bat += "\r\nif errorlevel 1 exit /b 1\r\n";
        }
        writeText(work_ / "build.bat", bat);
    }

    struct Step {
        std::string tool;
        std::vector<std::string> arguments;
        std::string product;
    };
    std::vector<Step> steps() const
    {
        const std::string out = name_ + "/" + name_;
        return {{"terrained.exe", {"track.hmf", out + ".map", "params.ini"}, out + ".map"},
                {"terrained.exe", {"track.tht", out + ".trh", "trh_params.ini"}, out + ".trh"},
                {"tracked.exe", {"-merge", out + ".trh", "cl", name_ + ".tcl", "sa", name_ + "_start.tcl"}, out + ".trh"}};
    }

    fs::path findTool(const std::string& exe) const
    {
        const std::string stem = fs::path(exe).stem().string();
        for (const fs::path& candidate : {tools_ / exe, tools_ / stem / exe})
            if (fs::is_regular_file(candidate)) return fs::absolute(candidate);
        return {};
    }

    // Copies the files the game loads into its mods folder.
    void install()
    {
        fs::path target = work_ / name_;
        if (!installRoot_.empty()) {
            target = installRoot_ / name_;
            fs::create_directories(target);
            for (const char* extension : {".map", ".trh", ".rdf", ".ini", ".amb", ".tga"})
                fs::copy_file(work_ / name_ / (name_ + extension), target / (name_ + extension), fs::copy_options::overwrite_existing);
            if (hasSky_)
                for (const char* model : {"clearsky.edf", "background.edf"})
                    fs::copy_file(work_ / name_ / model, target / model, fs::copy_options::overwrite_existing);
            // The sources run to hundreds of megabytes and the game has what it needs.
            std::error_code error;
            fs::remove_all(work_, error);
        }
        std::cout << "\nTrack ready: " << target.string() << "\n";
    }

    void compile()
    {
        if (tools_.empty()) {
            std::cout << "Sources written to " << work_.string() << "\n"
                      << "Run build.bat there with PiBoSo's track tools, or rerun with --tools <folder>, to compile the track.\n";
            return;
        }
#ifdef _WIN32
        const fs::path before = fs::current_path();
        fs::current_path(work_);
        for (const Step& step : steps()) {
            const fs::path resolved = findTool(step.tool);
            if (resolved.empty()) fail(step.tool + " not found in the --tools folder");
            std::cout << "Running " << step.tool << " for " << step.product << "\n" << std::flush;
            // _spawnv does not quote arguments itself; none of ours contain spaces.
            const std::wstring program = resolved.wstring(), quoted = L"\"" + program + L"\"";
            std::vector<std::wstring> wide;
            for (const auto& a : step.arguments) wide.emplace_back(a.begin(), a.end());
            std::vector<const wchar_t*> argv{quoted.c_str()};
            for (const auto& a : wide) argv.push_back(a.c_str());
            argv.push_back(nullptr);
            const intptr_t code = _wspawnv(_P_WAIT, program.c_str(), argv.data());
            if (code != 0 || !fs::exists(step.product)) fail(step.tool + " failed (exit code " + std::to_string(code) + ")");
        }
        fs::current_path(before);
#else
        fail("compiling needs Windows; run build.bat there");
#endif
    }

    fs::path source_, work_, tools_, installRoot_;
    const Quality& quality_;
    std::string name_;
    MxsTrack track_;
    std::vector<Tile> tiles_;
    std::vector<Material> materials_;
    Path main_, start_;
    Centerline line_;
    Waypoint gate_;
    double size_ = 0, heightScale_ = 0, finishAt_ = 0;
    bool hasSky_ = false;
};

std::string checkMxBikes(const fs::path& folder)
{
    std::error_code error;
    if (fs::is_directory(folder / "mods", error) || fs::is_directory(folder / "profiles", error)) return "";
    if (fs::is_regular_file(folder / "mxbikes.exe", error))
        return "That is the game's program folder. Mods go in the folder under Documents, usually Documents\\PiBoSo\\MX Bikes.";
    return "That folder has no MX Bikes \"mods\" or \"profiles\" folder in it.";
}

bool hasTools(const fs::path& folder)
{
    std::error_code error;
    for (const char* tool : {"terrained", "tracked"}) {
        const std::string exe = std::string(tool) + ".exe";
        if (!fs::is_regular_file(folder / exe, error) && !fs::is_regular_file(folder / tool / exe, error)) return false;
    }
    return true;
}

// PiBoSo's track tools: beside the program, in a "tools" folder near it, or wherever the user says.
fs::path findTools()
{
    fs::path folder = exeFolder();
    if (hasTools(folder)) return folder;
    for (int i = 0; i < 4 && folder.has_relative_path(); ++i, folder = folder.parent_path())
        if (hasTools(folder / "tools")) return folder / "tools";
    return rememberedFolder("tools_dir.txt",
                            "Where are PiBoSo's track tools (terrained.exe and tracked.exe)? They are on the MX Bikes downloads page.",
                            {}, [](const fs::path& p) { return hasTools(p) ? std::string() : std::string("They are not in that folder."); });
}

} // namespace

int main(int argc, char** argv)
{
    std::vector<std::string> args(argv + 1, argv + argc);
    auto option = [&args](const std::string& key) {
        for (size_t i = 0; i + 1 < args.size(); ++i)
            if (args[i] == key) {
                std::string value = args[i + 1];
                args.erase(args.begin() + i, args.begin() + i + 2);
                return value;
            }
        return std::string();
    };
    const std::string name = option("--name"), tools = option("--tools"), wanted = option("--quality");
    const Quality* quality = wanted.empty() ? nullptr : findQuality(wanted);
    if (args.size() > 2 || (!wanted.empty() && !quality)) {
        std::cerr << "usage: mxs2mxb [MX Simulator track folder] [output folder] [--tools <PiBoSo track tools>] [--name TrackName]\n"
                     "               [--quality original|high|medium|low]\n";
        return 2;
    }
    int status = 0;
    try {
        fs::path output, install;
        if (args.size() == 2) {
            output = args[1];
        } else {
            const fs::path usual = documentsFolder() / "PiBoSo" / "MX Bikes";
            const fs::path game = rememberedFolder("mxbikes_dir.txt",
                                                   "Where is your MX Bikes folder under Documents? (PiBoSo\\MX Bikes)", usual, checkMxBikes);
            install = game / "mods" / "tracks" / "mx simulator";
            output = exeFolder() / "work";
        }
        std::string track = args.empty() ? std::string() : args[0];
        if (track.empty()) {
            std::cout << "MX Simulator track folder to convert (you can drag it onto this window):\n> " << std::flush;
            std::string answer;
            if (!readLine(answer) || answer.empty()) fail("no track folder given");
            track = fs::u8path(answer).string();
        }
        if (!quality) quality = &askQuality();
        const fs::path toolFolder = tools.empty() ? findTools() : fs::absolute(tools);
        Converter(track, output, name, toolFolder, install, *quality).run();
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        status = 1;
    }
    pauseBeforeClosing();
    return status;
}
