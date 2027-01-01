// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Streams are lists of tagged records: int32 length, 4-char tag, length-4 bytes.
#include "table.hpp"
#include "cfb.hpp"
#include <iterator>
#include <fstream>
#include <utility>
#include <tuple>
#include <memory>
#include <algorithm>
#include <cctype>
#include <cctype>
#include <cstring>
#include <stdexcept>
#include <set>
#include <zlib.h>

namespace {
// Numbers in the file are little-endian, whatever the machine reading it is.
uint32_t le32(const uint8_t* p) { return p[0] | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

float leFloat(const uint8_t* p) {
    const uint32_t bits = le32(p);
    float v;
    std::memcpy(&v, &bits, 4);
    return v;
}

struct Record {
    char tag[5];
    const uint8_t* data;
    size_t size;

    bool is(const char* t) const { return std::memcmp(tag, t, 4) == 0; }
    float f32(size_t at = 0) const {
        return at + 4 <= size ? leFloat(data + at) : 0;
    }
    int32_t i32() const {
        return size >= 4 ? int32_t(le32(data)) : 0;
    }
    Vec2 vec2() const { return {f32(0), f32(4)}; }
    // int32 byte count followed by 8-bit characters
    std::string bytes() const {
        if (size < 4) return {};
        const size_t n = std::min<size_t>(uint32_t(i32()), size - 4);
        return std::string(reinterpret_cast<const char*>(data + 4), n);
    }
    // Names are in the Windows Latin encoding; the script names them in UTF-8.
    static void append(std::string& out, unsigned char c) {
        if (c < 0x80) out += char(c);
        else out += {char(0xc0 | (c >> 6)), char(0x80 | (c & 0x3f))};
    }
    std::string str() const {
        std::string out;
        for (char c : bytes()) append(out, static_cast<unsigned char>(c));
        return out;
    }
    // same, but stored as UTF-16; object names stay within Latin in practice
    std::string wstr() const {
        const std::string raw = bytes();
        std::string out;
        for (size_t i = 0; i < raw.size(); i += 2) append(out, static_cast<unsigned char>(raw[i]));
        return out;
    }
};

class Reader {
public:
    Reader(const std::vector<uint8_t>& d, size_t start) : d_(d), pos_(start) {}
    bool next(Record& r) {
        if (pos_ + 8 > d_.size()) return false;
        const uint32_t len = le32(&d_[pos_]);
        if (len < 4 || len > d_.size() - pos_ - 4) return false;
        std::memcpy(r.tag, &d_[pos_ + 4], 4);
        r.tag[4] = 0;
        r.data = d_.data() + pos_ + 8;
        r.size = len - 4;
        pos_ += 4 + size_t(len);
        return true;
    }
    // Reads an int32-prefixed blob that follows a record (used by CODE).
    std::string blob() {
        uint32_t n = 0;
        if (pos_ + 4 <= d_.size()) n = le32(&d_[pos_]);
        pos_ = std::min(pos_ + 4, d_.size());
        n = uint32_t(std::min<size_t>(n, d_.size() - pos_));
        std::string s(d_.begin() + pos_, d_.begin() + pos_ + n);
        pos_ += n;
        return s;
    }

private:
    const std::vector<uint8_t>& d_;
    size_t pos_;
};

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Mesh data is zlib-compressed. Returns an empty vector if it does not fit.
template <typename T>
std::vector<T> inflate(const uint8_t* data, size_t size, size_t count) {
    if (!count || count > (1u << 20)) return {};
    std::vector<T> out(count);
    uLongf bytes = uLongf(count * sizeof(T));
    if (uncompress(reinterpret_cast<Bytef*>(out.data()), &bytes, data, uLong(size)) != Z_OK ||
        bytes != count * sizeof(T))
        return {};
    // In place: vertices are all floats, indices all 16 or 32-bit whole numbers.
    uint8_t* raw = reinterpret_cast<uint8_t*>(out.data());
    if constexpr (sizeof(T) == 2) {
        for (size_t at = 0; at < bytes; at += 2) {
            const uint16_t v = uint16_t(raw[at] | raw[at + 1] << 8);
            std::memcpy(raw + at, &v, 2);
        }
    } else {
        for (size_t at = 0; at < bytes; at += 4) {
            const uint32_t v = le32(raw + at);
            std::memcpy(raw + at, &v, 4);
        }
    }
    return out;
}

Material parseMaterial(const Record& record, std::string& name, Surface& surface) {
    const std::vector<uint8_t> nested(record.data, record.data + record.size);
    Reader reader(nested, 0);
    Record r;
    Material m;
    float opacity = 1;
    bool translucent = false;
    while (reader.next(r)) {
        if (r.is("NAME")) name = r.str();
        else if (r.is("BASE")) m.color = uint32_t(r.i32());
        else if (r.is("OPAC")) opacity = r.f32();
        else if (r.is("EOPA")) translucent = r.i32() != 0;
        else if (r.is("ELAS")) surface.elasticity = r.f32();
        else if (r.is("ELFO")) surface.falloff = r.f32();
        else if (r.is("FRIC")) surface.friction = r.f32();
        else if (r.is("ENDB")) break;
    }
    if (translucent) m.opacity = opacity;
    return m;
}

Item parseItem(const std::vector<uint8_t>& d) {
    Item item;
    item.type = ItemType(int32_t(le32(d.data())));

    Reader reader(d, 4);
    Record r;
    bool inPoint = false;
    ControlPoint point;
    size_t vertexCount = 0, indexCount = 0;
    while (reader.next(r)) {
        if (r.is("FONT")) break;  // followed by a non-record font blob
        if (r.is("DPNT")) { inPoint = true; point = {}; continue; }
        if (r.is("ENDB")) {
            if (!inPoint) break;
            item.points.push_back(point);
            inPoint = false;
            continue;
        }
        if (inPoint) {
            if (r.is("VCEN")) point.pos = r.vec2();
            else if (r.is("SMTH")) point.smooth = r.i32() != 0;
            else if (r.is("POSZ")) point.z = r.f32();
            else if (r.is("SLNG")) point.slingshot = r.i32() != 0;
            continue;
        }
        if (r.is("NAME")) item.name = r.wstr();
        else if (r.is("IMAG")) item.image = r.str();
        else if (r.is("MATR") && r.size > 4) item.material = r.str();
        else if (r.is("TOMA")) item.material = r.str();
        else if (r.is("RUMA")) item.rubberMaterial = r.str();
        else if (r.is("SURF")) item.surface = r.str();
        else if (r.is("VSBL") || r.is("TVIS") || r.is("RVIS") || r.is("FVIS")) item.visible = r.i32() != 0;
        else if (r.is("HIGH")) item.decalHeight = r.f32();
        else if (r.is("ALGN")) item.wrapImage = r.i32() != 0;
        else if (r.is("TYPE") && item.type == ItemType::Ramp) item.shape = r.i32();
        else if (std::memcmp(r.tag, "RTV", 3) == 0 && r.tag[3] >= '0' && r.tag[3] <= '8')
            item.rotTra[r.tag[3] - '0'] = r.f32();
        else if (r.is("M3VN")) vertexCount = size_t(std::max(0, r.i32()));
        else if (r.is("M3FN")) indexCount = size_t(std::max(0, r.i32()));
        else if (r.is("M3CX")) item.mesh.vertices = inflate<MeshVertex>(r.data, r.size, vertexCount);
        else if (r.is("M3AY")) {
            auto frame = inflate<FrameVertex>(r.data, r.size, vertexCount);
            if (!frame.empty()) item.frames.push_back(std::move(frame));
        }
        else if (r.is("M3CI")) {
            if (vertexCount > 65535) {
                item.mesh.indices = inflate<uint32_t>(r.data, r.size, indexCount);
            } else {
                const auto shorts = inflate<uint16_t>(r.data, r.size, indexCount);
                item.mesh.indices.assign(shorts.begin(), shorts.end());
            }
        }
        else if (r.is("VCEN")) item.center = r.vec2();
        else if (r.is("VPOS")) { item.center = r.vec2(); item.z = r.f32(8); }
        else if (r.is("VSIZ")) {  // scale of the target model, about 1.6 units wide
            for (int i = 0; i < 3; ++i) item.size[i] = r.f32(4 * size_t(i));
            if (item.type == ItemType::HitTarget) item.width = 1.6f * r.f32();
        }
        else if (r.is("RADI")) item.radius = r.f32();
        else if (r.is("LGTH") || r.is("FLPR")) item.length = r.f32();
        else if (r.is("ROTA") || r.is("ROTZ")) item.rotation = r.f32();
        else if (r.is("ANGS")) item.startAngle = r.f32();
        else if (r.is("ANGE")) item.endAngle = r.f32();
        else if (r.is("BASR")) item.baseRadius = r.f32();
        else if (r.is("ENDR")) item.endRadius = r.f32();
        else if (r.is("WDBT") || r.is("WDTH")) item.width = r.f32();
        // A whole number for rubbers, a float for ramps.
        else if (r.is("WDTP")) item.widthEnd = item.type == ItemType::Rubber ? float(r.i32()) : r.f32();
        else if (r.is("HTBT")) item.heightBottom = r.f32();
        else if (r.is("HTTP")) item.heightTop = r.f32();
        else if (r.is("CLDW") || r.is("CLDR")) item.collidable = r.i32() != 0;
        else if (r.is("ISTO")) item.toy = r.i32() != 0;
        else if (r.is("RADX") && item.type == ItemType::Ramp) item.wireSpan = r.f32();
        else if (r.is("WLHL")) item.wallLeft = r.f32();
        else if (r.is("WLHR")) item.wallRight = r.f32();
        else if (r.is("HPSL")) item.stroke = r.f32();
        else if (r.is("MPRK")) item.parkPosition = r.f32();
        else if (r.is("HTEV")) item.hasHitEvent = r.i32() != 0;
        else if (r.is("DROP")) item.droppable = r.i32() != 0;
        // Hit target shapes 1, 2 and 7 are the drop targets.
        else if (r.is("TRTY")) item.droppable = r.i32() == 1 || r.i32() == 2 || r.i32() == 7;
        else if (r.is("ISDR")) item.startsDropped = r.i32() != 0;
        else if (r.is("EBLD")) item.enabled = r.i32() != 0;
        else if (r.is("THRS")) item.hitThreshold = r.f32();
        else if (r.is("TMON")) item.timerEnabled = r.i32() != 0;
        else if (r.is("TMIN")) item.timerInterval = r.i32();
        else if (r.is("STTF")) item.lightState = r.f32();
        else if (r.is("COLR")) item.color = uint32_t(r.i32());
        else if (r.is("COL2")) item.color2 = uint32_t(r.i32());
        else if (r.is("BWTH") && item.type == ItemType::Light) item.intensity = r.f32();
        else if (r.is("FASP") && item.type == ItemType::Light) item.fadeUp = r.f32();
        else if (r.is("FASD") && item.type == ItemType::Light) item.fadeDown = r.f32();
        else if (r.is("ELAS")) item.elasticity = r.f32();
        else if (r.is("ELFO")) item.falloff = r.f32();
        else if (r.is("WFCT") || r.is("RFCT") || r.is("FRIC")) item.friction = r.f32();
        else if (r.is("MAPH") && r.size > 4) item.physicsMaterial = r.str();
        else if (r.is("OVPH")) item.ownPhysics = r.i32() != 0;
        else if (r.is("FRTN")) item.returnStrength = r.f32();
        else if (r.is("RPUP")) item.rampUp = r.f32();
        else if (r.is("TODA")) item.torqueDamping = r.f32();
        else if (r.is("TDAA")) item.dampingAngle = r.f32();
        else if (r.is("ADDB")) item.additive = r.i32() != 0;
        else if (r.is("TYPE") && item.type == ItemType::Kicker) item.unseen = r.i32() == 0;
        else if (r.is("TWWA")) item.twoWay = r.i32() != 0;
        else if (r.is("BPAT")) item.blinkPattern = r.str();
        else if (r.is("BULT")) item.bulb = r.i32() != 0;
        else if (r.is("SLGF")) item.slingForce = r.f32();
        else if (r.is("STRG")) item.strength = r.f32();
        else if (r.is("FATH")) item.fallThrough = r.i32() != 0;
        else if (r.is("FALP")) item.alpha = float(r.i32());
        else if (r.is("FHEI")) item.z = r.f32();
        else if (r.is("FLAX")) item.center.x = r.f32();
        else if (r.is("FLAY")) item.center.y = r.f32();
        else if (r.is("FROZ")) item.rotation = r.f32();
        else if (r.is("FORC")) item.force = r.f32();
        else if (r.is("SPDF")) item.fireSpeed = r.f32();
        else if (r.is("MEST")) item.momentum = r.f32();
        else if (r.is("SPDP") && item.type == ItemType::Plunger) item.pullSpeed = r.f32();
        else if ((r.is("WSCT") || r.is("RSCT") || r.is("SCAT") || r.is("SCTR")) && item.type != ItemType::Kicker &&
                 item.type != ItemType::Plunger)
            item.scatter = std::clamp(r.f32(), 0.f, 20.f);
        else if (r.is("BINT")) item.blinkInterval = r.i32();
        else if (r.is("SLTH")) item.slingThreshold = r.f32();
    }
    return item;
}

// A sound is three strings (name, original path, unused) and the audio. WAV
// files are stored as their format and samples; others as the whole file.
struct Sound { std::string name; std::vector<uint8_t> data; };

Sound parseSound(const std::vector<uint8_t>& d) {
    size_t at = 0;
    const auto number = [&](size_t bytes) {
        if (bytes > d.size() - at) throw std::runtime_error("truncated sound");
        uint32_t v = 0;
        for (size_t i = 0; i < bytes; ++i) v |= uint32_t(d[at + i]) << (8 * i);
        at += bytes;
        return v;
    };
    const auto block = [&](size_t size) {
        if (size > d.size() - at) throw std::runtime_error("truncated sound");
        const uint8_t* start = d.data() + at;
        at += size;
        return std::vector<uint8_t>(start, start + size);
    };
    std::string text[3];
    for (std::string& s : text) {
        const auto bytes = block(number(4));
        s.assign(bytes.begin(), bytes.end());
    }
    std::string name = text[0], path = text[1];
    for (std::string* s : {&name, &path})
        for (char& c : *s) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (path.size() < 4 || path.compare(path.size() - 4, 4, ".wav") != 0) {
        return {name, block(number(4))};
    }
    const auto format = block(16);
    number(2);  // size of format extensions, not stored
    const auto samples = block(number(4));
    std::vector<uint8_t> wav;
    const auto tag = [&](const char* t) { wav.insert(wav.end(), t, t + 4); };
    const auto word = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) wav.push_back(uint8_t(v >> (8 * i)));
    };
    tag("RIFF");
    word(uint32_t(36 + samples.size()));
    tag("WAVE");
    tag("fmt ");
    word(16);
    wav.insert(wav.end(), format.begin(), format.end());
    tag("data");
    word(uint32_t(samples.size()));
    wav.insert(wav.end(), samples.begin(), samples.end());
    return {name, std::move(wav)};
}

struct Image { std::string name; std::vector<uint8_t> data; };

Image parseImage(const std::vector<uint8_t>& d) {
    Image image;
    Reader reader(d, 0);
    Record r;
    bool inFile = false;
    while (reader.next(r)) {
        if (r.is("JPEG")) inFile = true;  // nested record list holding the file
        else if (r.is("ENDB")) { if (!inFile) break; inFile = false; }
        else if (r.is("NAME") && !inFile) image.name = r.str();
        else if (r.is("DATA") && inFile) image.data.assign(r.data, r.data + r.size);
        else if (r.is("BITS")) break;     // legacy raw bitmap, not supported yet
    }
    return image;
}

// The width and height of a picture, from its header alone.
std::pair<int, int> pictureSize(const std::vector<uint8_t>& d) {
    const auto byte = [&](size_t i) { return i < d.size() ? int(d[i]) : 0; };
    const auto big = [&](size_t i, int n) { int v = 0; for (int k = 0; k < n; ++k) v = v << 8 | byte(i + size_t(k)); return v; };
    const auto little = [&](size_t i, int n) { int v = 0; for (int k = n - 1; k >= 0; --k) v = v << 8 | byte(i + size_t(k)); return v; };
    const auto is = [&](size_t at, const char* what) { return d.size() >= at + 4 && !std::memcmp(d.data() + at, what, 4); };
    if (is(0, "\x89PNG")) return {big(16, 4), big(20, 4)};
    if (is(8, "WEBP")) {
        if (is(12, "VP8X")) return {little(24, 3) + 1, little(27, 3) + 1};
        if (is(12, "VP8L")) return {(little(21, 4) & 0x3fff) + 1, (little(21, 4) >> 14 & 0x3fff) + 1};
        return {little(26, 2) & 0x3fff, little(28, 2) & 0x3fff};
    }
    if (byte(0) == 'B' && byte(1) == 'M') return {little(18, 4), std::abs(little(22, 4))};
    if (byte(0) == 0xff && byte(1) == 0xd8)
        for (size_t i = 2; i + 9 < d.size();) {
            const int marker = byte(i + 1);
            if (byte(i) != 0xff) ++i;
            else if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 && marker != 0xc8 && marker != 0xcc)
                return {big(i + 7, 2), big(i + 5, 2)};
            else i += 2 + size_t(marker >= 0xd0 && marker <= 0xd9 ? 0 : big(i + 2, 2));
        }
    return {2048, 2048};
}
}  // namespace

Asset::Asset(std::vector<uint8_t> bytes) {
    describe(bytes);
    fetch_ = [held = std::make_shared<const std::vector<uint8_t>>(std::move(bytes))] { return *held; };
}

Asset::Asset(std::function<std::vector<uint8_t>()> fetch, const std::vector<uint8_t>& now) : fetch_(std::move(fetch)) {
    describe(now);
}

void Asset::describe(const std::vector<uint8_t>& d) {
    size_ = d.size();
    head_.assign(d.begin(), d.begin() + std::min<size_t>(d.size(), 64));
    std::tie(width_, height_) = pictureSize(d);
}

std::vector<uint8_t> Asset::bytes() const {
    try {
        return fetch_ ? fetch_() : std::vector<uint8_t>{};
    } catch (const std::runtime_error&) {
        return {};
    }
}

bool neverDrawn(const std::string& name, bool additive) {
    const std::string n = lower(name);
    return additive || n == "playfield_mesh" || n.rfind("vr", 0) == 0 || n.rfind("pincab", 0) == 0 ||
           n.rfind("lm_", 0) == 0 || n.find("ballshadow") != std::string::npos ||
           (n.rfind("bm_", 0) == 0 && n.find("flip") != std::string::npos);
}

std::string smallerPicture(const std::string& tablePath, const std::string& image) {
    const size_t dot = tablePath.rfind('.'), slash = tablePath.find_last_of("/\\");
    const bool extension = dot != std::string::npos && (slash == std::string::npos || dot > slash);
    std::string safe = lower(image);
    for (char& c : safe)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_') c = '_';
    return (extension ? tablePath.substr(0, dot) : tablePath) + ".pictures/" + safe + ".png";
}

Table loadTable(const std::string& path) {
    const auto shared = std::make_shared<const CompoundFile>(path);
    const CompoundFile& file = *shared;
    Table table;
    const size_t slash = path.find_last_of('/');
    if (slash != std::string::npos) table.directory = path.substr(0, slash);

    const auto game = file.read("GameStg/GameData");
    Reader reader(game, 0);
    Record r;
    // The author gives the gentlest and steepest tilt; difficulty picks between them.
    float gentlest = table.slope, steepest = table.slope, difficulty = 0.5f;
    while (reader.next(r)) {
        if (r.is("SLOP")) gentlest = r.f32();
        else if (r.is("SLPX")) steepest = r.f32();
        else if (r.is("TDFT")) difficulty = r.f32();
        else if (r.is("LEFT")) table.left = r.f32();
        else if (r.is("TOPX")) table.top = r.f32();
        else if (r.is("RGHT")) table.right = r.f32();
        else if (r.is("BOTM")) table.bottom = r.f32();
        else if (r.is("IMAG")) table.playfieldImage = r.str();
        else if (r.is("CODE")) table.script = reader.blob();
        else if (r.is("NAME")) table.name = r.wstr();
        else if (r.is("MATE")) {
            // Tables saved before Visual Pinball 10.8 keep materials as an array
            // of 76-byte entries: name, colours and shading, then opacity.
            constexpr size_t kEntry = 76, kBase = 32, kOpacity = 68, kActive = 72;
            for (size_t at = 0; at + kEntry <= r.size; at += kEntry) {
                const uint8_t* e = r.data + at;
                const std::string name(e, std::find(e, e + kBase, 0));
                Material m;
                m.color = le32(e + kBase);
                const float opacity = leFloat(e + kOpacity);
                if (e[kActive] & 1) m.opacity = opacity;
                table.materials.emplace(name, m);  // a newer MATR entry wins
            }
        }
        else if (r.is("MATR")) {
            std::string name;
            Surface surface;
            const Material m = parseMaterial(r, name, surface);
            table.materials[name] = m;
            table.surfaces[name] = surface;
        }
        else if (r.is("PHMA")) {
            // The older list of physics materials: a name, then four numbers.
            constexpr size_t kEntry = 48, kValues = 32;
            for (size_t at = 0; at + kEntry <= r.size; at += kEntry) {
                const uint8_t* e = r.data + at;
                Surface surface;
                surface.elasticity = leFloat(e + kValues);
                surface.falloff = leFloat(e + kValues + 4);
                surface.friction = leFloat(e + kValues + 8);
                // Newer files leave rubbish here; theirs are in the MATR records.
                if (surface.elasticity > 0.001f && surface.elasticity < 10)
                    table.surfaces.emplace(std::string(e, std::find(e, e + kValues, 0)), surface);
            }
        }
        else if (r.is("ENDB")) break;
    }
    table.difficulty = std::clamp(difficulty, 0.f, 1.f);
    table.slope = std::clamp(gentlest + (steepest - gentlest) * std::clamp(difficulty, 0.f, 1.f), 0.5f, 15.f);

    for (int i = 0; file.has("GameStg/Sound" + std::to_string(i)); ++i) {
        try {
            const std::string stream = "GameStg/Sound" + std::to_string(i);
            const Sound sound = parseSound(file.read(stream));
            table.sounds[sound.name] = Asset([shared, stream] { return parseSound(shared->read(stream)).data; },
                                             sound.data);
        } catch (const std::runtime_error&) {
            // One damaged sound is no reason to refuse the table.
        }
    }

    for (int i = 0;; ++i) {
        const auto name = "GameStg/GameItem" + std::to_string(i);
        if (!file.has(name)) break;
        const auto data = file.read(name);
        if (data.size() >= 4) table.items.push_back(parseItem(data));
        else continue;
        // A model the ball passes through and nothing draws is only a burden: a
        // baked table can hold a hundred MB of them. The playfield's own shapes
        // the ball, so it stays unless the ball passes through it.
        Item& item = table.items.back();
        if (item.type == ItemType::Primitive && item.toy && neverDrawn(item.name, item.additive)) {
            item.mesh = {};
            item.frames = {};
        }
    }

    for (int i = 0;; ++i) {
        const auto stream = "GameStg/Collection" + std::to_string(i);
        if (!file.has(stream)) break;
        const auto data = file.read(stream);
        Collection collection;
        Reader records(data, 0);
        while (records.next(r)) {
            if (r.is("NAME")) collection.name = r.wstr();
            else if (r.is("ITEM")) collection.items.push_back(r.wstr());
            else if (r.is("EVNT")) collection.fireEvents = r.i32() != 0;
            else if (r.is("ENDB")) break;
        }
        table.collections.push_back(std::move(collection));
    }

    std::set<std::string> wanted{lower(table.playfieldImage)};
    for (const Item& item : table.items)
        // Glow overlays of baked tables are never drawn, and are huge.
        if (!item.image.empty() && lower(item.name).rfind("lm_", 0) != 0) wanted.insert(lower(item.image));
    const std::string script = lower(table.script);
    for (int i = 0;; ++i) {
        const auto name = "GameStg/Image" + std::to_string(i);
        if (!file.has(name)) break;
        Image image = parseImage(file.read(name));
        const std::string key = lower(image.name);
        // Scripts swap pictures, often building the names, so keep the others too.
        // HDR sky images are only for 3D lighting.
        // A big one is kept only if the script spells its name out.
        const bool named = !key.empty() && script.find('"' + key + '"') != std::string::npos;
        if (image.data.empty() ||
            (!wanted.count(key) && !named && (script.empty() || image.data.size() > 4'000'000)))
            continue;
        Asset asset([shared, name] { return parseImage(shared->read(name)).data; }, image.data);
        const std::string smaller = smallerPicture(path, key);
        const auto fromFile = [smaller] {
            std::ifstream in(smaller, std::ios::binary);
            return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        };
        if (std::ifstream(smaller)) {
            const std::vector<uint8_t> bytes = fromFile();
            if (!bytes.empty()) asset = Asset(fromFile, bytes);
        }
        if (key != lower(table.playfieldImage)) {
            table.images[key] = asset;
            continue;
        }
        // Raised floors may show the playfield picture too.
        for (const Item& item : table.items)
            if (item.type == ItemType::Wall && item.visible && lower(item.image) == key) {
                table.images[key] = asset;
                break;
            }
        table.playfield = asset;
    }
    return table;
}
