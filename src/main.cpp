// mxs2mxb: convert an MX Simulator track folder into MX Bikes track sources and, when PiBoSo's
// track tools are available, compile them into a loadable track.
#include <iostream>

#ifdef _WIN32
#include <process.h>
#endif

#include "common.hpp"
#include "mxs.hpp"

namespace {

enum Material { Soil = 0, Sand, Gravel, Grass, MaterialCount };
const char* const MATERIAL_NAMES[MaterialCount] = {"soil", "sand", "gravel", "grass"};
const uint8_t FALLBACK_COLOURS[MaterialCount][3] = {{146, 108, 72}, {196, 168, 112}, {132, 126, 118}, {86, 120, 56}};

constexpr int TEXTURE_SIZE = 4096;    // baked ground texture
constexpr double TILE_REPEAT = 16.0;  // feet covered by one copy of a tile texture
constexpr int MASK_SIZE = 1024;

struct Tile {
    Material material = Soil;
    Image texture; // empty when the track uses a texture that ships with the game
};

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

class Converter {
public:
    Converter(const fs::path& source, const fs::path& outputRoot, const std::string& requestedName, const fs::path& tools)
        : source_(fs::absolute(source).lexically_normal()), tools_(tools)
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
        writeInfo();
        writeProjects();
        compile();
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

    // Finds a texture inside the track folder. Game textures ("@dirt.ppm") are not copied.
    fs::path findTexture(std::string reference) const
    {
        std::replace(reference.begin(), reference.end(), '\\', '/');
        if (!reference.empty() && reference.front() == '@') {
            reference.erase(0, 1);
            const size_t slash = reference.find('/');
            if (slash == std::string::npos) return {};
            reference.erase(0, slash + 1);
        }
        const fs::path relative = fs::path(reference).lexically_normal();
        // Stay inside the track folder, whatever the track file says.
        if (relative.empty() || relative.has_root_path() || *relative.begin() == "..") return {};
        for (const fs::path& candidate : {source_ / relative, source_ / "tile" / relative.filename()})
            if (fs::is_regular_file(candidate)) return candidate;
        return {};
    }

    void loadTiles()
    {
        int missing = 0;
        for (const std::string& reference : track_.tileTextures) {
            Tile tile;
            tile.material = materialFor(reference);
            const fs::path file = findTexture(reference);
            if (!file.empty() && lower(file.extension().string()) == ".ppm") tile.texture = readPpm(file);
            else ++missing;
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
        Image out(TEXTURE_SIZE, TEXTURE_SIZE, 3);
        for (int y = 0; y < TEXTURE_SIZE; ++y)
            for (int x = 0; x < TEXTURE_SIZE; ++x) {
                const double u = (x + 0.5) / TEXTURE_SIZE, v = (y + 0.5) / TEXTURE_SIZE;
                const Tile& tile = tiles_[tileAt(u, v)];
                const uint8_t* colour = FALLBACK_COLOURS[tile.material];
                if (!tile.texture.pixels.empty()) {
                    double tu = std::fmod(u * track_.size / TILE_REPEAT, 1.0), tv = std::fmod(v * track_.size / TILE_REPEAT, 1.0);
                    colour = tile.texture.sample(tu, tv);
                }
                const uint8_t* shade = track_.shading ? track_.shading->sample(u, v) : nullptr;
                uint8_t* p = out.at(x, y);
                for (int c = 0; c < 3; ++c)
                    p[c] = shade ? static_cast<uint8_t>(std::min(colour[c] * shade[c] * 1.25 / 255.0, 255.0)) : colour[c];
            }
        writeTga(work_ / "ground.tga", out);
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
        writeText(work_ / name_ / (name_ + ".rdf"), rdf);
    }

    void writeInfo()
    {
        const std::string title = track_.title.empty() ? name_ : track_.title;
        writeText(work_ / name_ / (name_ + ".ini"),
                  "[info]\nname=" + title + "\nshort_name=" + title.substr(0, 16) + "\nlength="
                      + std::to_string(static_cast<int>(line_.length())) + "m\naltitude=40\n\n[race]\ndefaulteventlaps=10\nreflaptime="
                      + std::to_string(static_cast<int>(line_.length() / 14)) + "\n\n[ui]\nauthor=Converted from MX Simulator\n"
                      "location=\n\n[weather]\ncloud_prob = 0.2\nrainy_prob = 0.0\n\n[data]\ncode = 2\n");

        auto colour = [](const char* key, const double c[3], double scale) {
            return std::string("\t") + key + "\n\t{\n\t\tred = " + num(c[0] * scale) + "\n\t\tgreen = " + num(c[1] * scale)
                 + "\n\t\tblue = " + num(c[2] * scale) + "\n\t}\n";
        };
        std::string amb = "sun_position\n{\n\tx = " + num(track_.sun[0] * 10) + "\n\ty = " + num(track_.sun[1] * 10)
                        + "\n\tz = " + num(-track_.sun[2] * 10) + "\n}\n";
        const double fog[3] = {0.7, 0.7, 0.85};
        for (const auto& [weather, scale] : {std::pair<const char*, double>{"clear", 1.0}, {"cloudy", 0.6}, {"rainy", 0.45}}) {
            amb += std::string(weather) + "\n{\n" + colour("ambient", track_.ambient, 1.0) + colour("sun_color", track_.sunColour, scale);
            amb += "\tfog\n\t{\n\t\tdensity = 0.0008\n\t\tred = " + num(fog[0]) + "\n\t\tgreen = " + num(fog[1]) + "\n\t\tblue = " + num(fog[2])
                 + "\n\t}\n}\n";
        }
        writeText(work_ / name_ / (name_ + ".amb"), amb);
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
        std::cout << "\nTrack ready: " << (work_ / name_).string() << "\n"
                  << "Copy that folder into Documents\\PiBoSo\\MX Bikes\\mods\\tracks.\n";
#else
        fail("compiling needs Windows; run build.bat there");
#endif
    }

    fs::path source_, work_, tools_;
    std::string name_;
    MxsTrack track_;
    std::vector<Tile> tiles_;
    std::vector<Material> materials_;
    Path main_, start_;
    Centerline line_;
    Waypoint gate_;
    double size_ = 0, heightScale_ = 0, finishAt_ = 0;
};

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
    const std::string name = option("--name"), tools = option("--tools");
    if (args.size() != 2) {
        std::cerr << "usage: mxs2mxb <MX Simulator track folder> <output folder> [--tools <PiBoSo track tools>] [--name TrackName]\n";
        return 2;
    }
    try {
        Converter(args[0], args[1], name, tools.empty() ? fs::path() : fs::absolute(tools)).run();
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
