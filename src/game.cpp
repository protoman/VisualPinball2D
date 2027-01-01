// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// The script sees table items as COM objects (IDispatch). Members we implement
// act on the game; any other property is just remembered, so that scripts which
// drive 3D effects we do not draw still run.
#include "game.hpp"
#include "rom.hpp"
#ifdef __MINGW32__
// The script engine's headers have their own __uuidof, which MinGW's would
// displace. Its base header goes first, so as not to come back.
#include <_mingw.h>
#undef __uuidof
#endif
#include <libwinevbs.h>

#include <libwinevbs.h>
#include <oleauto.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <deque>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#ifdef _WIN32
#include <stdlib.h>
#else
#include <unistd.h>
#endif
#include <utility>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {
const GUID kVBScript = {0xb54f3741, 0x5b07, 0x11cf, {0xa4, 0xb0, 0x00, 0xaa, 0x00, 0x4a, 0x55, 0xe8}};

std::wstring wide(const std::string& s) {  // scripts are Latin-1
    std::wstring w;
    for (unsigned char c : s) w += wchar_t(c);
    return w;
}
std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string narrow(const wchar_t* w) {
    std::string s;
    for (; w && *w; ++w) s += char(*w);
    return s;
}
bool isIdentifier(const std::string& s) {
    if (s.empty() || !std::isalpha(static_cast<unsigned char>(s[0]))) return false;
    return std::all_of(s.begin(), s.end(),
                       [](unsigned char c) { return std::isalnum(c) || c == '_'; });
}

double toNumber(const VARIANT& v) {
    VARIANT out;
    VariantInit(&out);
    if (FAILED(VariantChangeType(&out, const_cast<VARIANT*>(&v), 0, VT_R8))) return 0;
    return V_R8(&out);
}
void setNumber(VARIANT* v, double d) {
    V_VT(v) = VT_R8;
    V_R8(v) = d;
}
void setLong(VARIANT* v, long d) {
    V_VT(v) = VT_I4;
    V_I4(v) = int(d);
}
void setBool(VARIANT* v, bool b) {
    V_VT(v) = VT_BOOL;
    V_BOOL(v) = b ? VARIANT_TRUE : VARIANT_FALSE;
}
void setString(VARIANT* v, const wchar_t* s) {
    V_VT(v) = VT_BSTR;
    V_BSTR(v) = SysAllocString(s);
}

using Args = std::vector<VARIANT>;  // borrowed, in call order

// Answers just enough for VBScript's TypeName(), which scripts use to tell one
// kind of table object from another.
class TypeName : public ITypeInfo {
public:
    explicit TypeName(const std::wstring& name) : name_(name) {}
    virtual ~TypeName() = default;
    STDMETHODIMP QueryInterface(REFIID, void** out) override {
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG left = --refs_;
        if (!left) delete this;
        return left;
    }
    STDMETHODIMP GetDocumentation(MEMBERID, BSTR* name, BSTR* doc, DWORD* context, BSTR* help) override {
        if (name) *name = SysAllocString(name_.c_str());
        if (doc) *doc = nullptr;
        if (context) *context = 0;
        if (help) *help = nullptr;
        return S_OK;
    }
    STDMETHODIMP GetTypeAttr(TYPEATTR**) override { return E_NOTIMPL; }
    STDMETHODIMP GetTypeComp(ITypeComp**) override { return E_NOTIMPL; }
    STDMETHODIMP GetFuncDesc(UINT, FUNCDESC**) override { return E_NOTIMPL; }
    STDMETHODIMP GetVarDesc(UINT, VARDESC**) override { return E_NOTIMPL; }
    STDMETHODIMP GetNames(MEMBERID, BSTR*, UINT, UINT*) override { return E_NOTIMPL; }
    STDMETHODIMP GetRefTypeOfImplType(UINT, HREFTYPE*) override { return E_NOTIMPL; }
    STDMETHODIMP GetImplTypeFlags(UINT, INT*) override { return E_NOTIMPL; }
    STDMETHODIMP GetIDsOfNames(LPOLESTR*, UINT, MEMBERID*) override { return E_NOTIMPL; }
    STDMETHODIMP Invoke(PVOID, MEMBERID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*, UINT*) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP GetDllEntry(MEMBERID, INVOKEKIND, BSTR*, BSTR*, WORD*) override { return E_NOTIMPL; }
    STDMETHODIMP GetRefTypeInfo(HREFTYPE, ITypeInfo**) override { return E_NOTIMPL; }
    STDMETHODIMP AddressOfMember(MEMBERID, INVOKEKIND, PVOID*) override { return E_NOTIMPL; }
    STDMETHODIMP CreateInstance(IUnknown*, REFIID, PVOID*) override { return E_NOTIMPL; }
    STDMETHODIMP GetMops(MEMBERID, BSTR*) override { return E_NOTIMPL; }
    STDMETHODIMP GetContainingTypeLib(ITypeLib**, UINT*) override { return E_NOTIMPL; }
    STDMETHODIMP_(void) ReleaseTypeAttr(TYPEATTR*) override {}
    STDMETHODIMP_(void) ReleaseFuncDesc(FUNCDESC*) override {}
    STDMETHODIMP_(void) ReleaseVarDesc(VARDESC*) override {}

private:
    std::wstring name_;
    ULONG refs_ = 1;
};

class Object : public IDispatch {
public:
    struct Member {
        std::function<void(VARIANT*)> get;
        std::function<void(const VARIANT&)> put;
        std::function<void(const Args&, VARIANT*)> call;
        std::function<void(const Args&)> putAt;  // x(index...) = value: indexes, then value
    };

    // A closed object rejects unknown names; used for the global namespace.
    explicit Object(bool open = true) : open_(open) {}
    virtual ~Object() {
        for (auto& [id, value] : values_) VariantClear(&value);
    }

    void setType(const std::string& type) { type_ = type; }
    Member& member(const std::string& name) { return members_[id(lower(name))]; }
    void method(const std::string& name, std::function<void(const Args&, VARIANT*)> f) {
        member(name).call = std::move(f);
    }
    void property(const std::string& name, std::function<void(VARIANT*)> get,
                  std::function<void(const VARIANT&)> put = {}) {
        member(name).get = std::move(get);
        member(name).put = std::move(put);
    }
    void constant(const std::string& name, double value) {
        property(name, [value](VARIANT* out) { setNumber(out, value); });
    }
    void preset(const std::string& name, double value) {
        setNumber(&values_[id(lower(name))], value);
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (IsEqualGUID(riid, IID_IUnknown) || IsEqualGUID(riid, IID_IDispatch)) {
            *out = static_cast<IDispatch*>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    // Objects belong to the Game, not to the script's reference counts.
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP GetTypeInfoCount(UINT* n) override {
        *n = type_.empty() ? 0 : 1;
        return S_OK;
    }
    STDMETHODIMP GetTypeInfo(UINT, LCID, ITypeInfo** info) override {
        if (type_.empty()) return E_NOTIMPL;
        *info = new TypeName(wide(type_));
        return S_OK;
    }
    STDMETHODIMP GetIDsOfNames(REFIID, LPOLESTR* names, UINT count, LCID, DISPID* ids) override {
        for (UINT i = 0; i < count; ++i) {
            const std::string name = lower(narrow(names[i]));
            if (!open_ && !ids_.count(name)) return DISP_E_UNKNOWNNAME;
            ids[i] = id(name);
        }
        return S_OK;
    }
    STDMETHODIMP Invoke(DISPID which, REFIID, LCID, WORD flags, DISPPARAMS* params, VARIANT* result,
                        EXCEPINFO*, UINT*) override {
        Args args;
        for (UINT i = params ? params->cArgs : 0; i > 0; --i) args.push_back(params->rgvarg[i - 1]);
        VARIANT scratch;
        VariantInit(&scratch);
        VARIANT* out = result ? result : &scratch;
        auto found = members_.find(which);
        const Member* m = found == members_.end() ? nullptr : &found->second;

        if (flags & (DISPATCH_PROPERTYPUT | DISPATCH_PROPERTYPUTREF)) {
            if (args.empty()) return DISP_E_BADPARAMCOUNT;
            if (m && m->putAt && args.size() > 1) m->putAt(args);
            else if (m && m->put) m->put(args.back());
            else VariantCopyInd(&values_[which], &args.back());
        } else if (m && m->call) {
            m->call(args, out);
        } else if (m && m->get) {
            m->get(out);
        } else {
            auto value = values_.find(which);
            if (value != values_.end()) VariantCopy(out, &value->second);
            else setLong(out, 0);
        }
        VariantClear(&scratch);
        return S_OK;
    }

private:
    DISPID id(const std::string& name) {
        auto [it, added] = ids_.emplace(name, DISPID(ids_.size() + 1));
        return it->second;
    }
    bool open_;
    std::string type_;
    std::map<std::string, DISPID> ids_;
    std::map<DISPID, Member> members_;
    std::map<DISPID, VARIANT> values_;
};

const char* const kControllerStandIn = R"vbs(
Const DOFContactors = 1, DOFKnocker = 2, DOFChimes = 3, DOFBell = 4, DOFGear = 5
Const DOFShaker = 6, DOFFlippers = 7, DOFTargets = 8, DOFDropTargets = 9
Const DOFOff = 0, DOFOn = 1, DOFPulse = 2
Function SoundFX(sound, effect)
  SoundFX = sound
End Function
Sub DOF(number, state)
End Sub
Sub LoadEM
End Sub
)vbs";

// Finds a helper script such as core.vbs: beside the table first, then in the
// scripts folder. Only plain file names are accepted.
std::string readScript(const std::string& name, const std::string& tableDirectory) {
    if (name.empty() || name.find_first_of("/\\") != std::string::npos) return {};
    std::vector<std::string> folders{tableDirectory, tableDirectory + "/scripts"};
    if (const char* env = std::getenv("VXPINBALL_SCRIPTS")) folders.push_back(env);
    folders.push_back("scripts");
    std::string path;
#ifdef _WIN32
    char* own = nullptr;
    if (_get_pgmptr(&own) == 0 && own) path = own;
#else
    char exe[4096];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) path.assign(exe, size_t(n));
#endif
    if (!path.empty()) {
        path.erase(path.find_last_of("/\\"));
        folders.push_back(path + "/scripts");
        folders.push_back(path + "/../scripts");
    }
    for (const std::string& folder : folders) {
        std::ifstream in(folder + "/" + name, std::ios::binary);
        if (!in) {  // tables are written on Windows, where case does not matter
            std::error_code error;
            for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
                if (lower(entry.path().filename().string()) != lower(name)) continue;
                in.clear();
                in.open(entry.path(), std::ios::binary);
                break;
            }
        }
        if (!in) continue;
        std::string text(std::istreambuf_iterator<char>(in), {});
        if (text.compare(0, 3, "\xef\xbb\xbf") == 0) text.erase(0, 3);
        return text;
    }
    return {};
}

// Tables keep high scores in files, and often read back what they just wrote.
// They get files that live in memory only, so nothing on disk is touched.
struct MemoryFiles {
    static constexpr size_t kLimit = 1 << 20;  // per file, and no script needs more
    std::map<std::string, std::string> content;
    std::string open;  // one file at a time, which is how tables use them
    size_t at = 0;
} memory;

std::string argument(const Args& a, size_t i) {
    VARIANT s;
    VariantInit(&s);
    std::string text;
    if (i < a.size() && SUCCEEDED(VariantChangeType(&s, const_cast<VARIANT*>(&a[i]), 0, VT_BSTR)))
        text = narrow(V_BSTR(&s));
    VariantClear(&s);
    return text;
}
// The texts of an array, as far as there is one.
std::vector<std::string> strings(const VARIANT& v) {
    std::vector<std::string> out;
    VARIANT value;
    VariantInit(&value);
    if (SUCCEEDED(VariantCopyInd(&value, const_cast<VARIANT*>(&v))) && V_VT(&value) == (VT_ARRAY | VT_VARIANT)) {
        LONG low = 0, high = -1;
        SafeArrayGetLBound(V_ARRAY(&value), 1, &low);
        SafeArrayGetUBound(V_ARRAY(&value), 1, &high);
        for (LONG i = low; i <= high && out.size() < 100; ++i) {
            VARIANT one;
            VariantInit(&one);
            SafeArrayGetElement(V_ARRAY(&value), &i, &one);
            out.push_back(argument({one}, 0).substr(0, 60));
            VariantClear(&one);
        }
    }
    VariantClear(&value);
    return out;
}

std::wstring widened(const std::string& s) { return std::wstring(s.begin(), s.end()); }

void write(const std::string& text) {
    std::string& file = memory.content[memory.open];
    if (!memory.open.empty() && file.size() + text.size() <= MemoryFiles::kLimit) file += text;
}

// The name of the ROM a table's script asks for: cGameName = "ij_l7".
std::string romName(const std::string& script) {
    std::istringstream in(script);
    std::string line;
    while (std::getline(in, line)) {
        line = lower(line.substr(0, line.find('\'')));
        size_t at = line.find("cgamename");
        if (at == std::string::npos) continue;
        at = line.find_first_not_of(" \t", at + 9);
        if (at == std::string::npos || line[at] != '=') continue;
        at = line.find_first_not_of(" \t", at + 1);
        if (at == std::string::npos || line[at] != '"') continue;
        const size_t end = line.find('"', at + 1);
        if (end != std::string::npos) return line.substr(at + 1, end - at - 1);
    }
    return {};
}

// What core.vbs expects of "VPinMAME.Controller", over PinMAME. Settings it
// only stores, such as ShowTitle, need no members.
std::string romGame;         // the ROM on offer to the script, if any
bool romStarted = false;     // the script has started it
std::string romWanted;       // what the script set as GameName

int number(const Args& a, size_t i) { return i < a.size() ? int(toNumber(a[i])) : 0; }

// Changes as the array of (number, state) rows that core.vbs walks, or Empty.
void giveChanges(const rom::Changes& changes, VARIANT* out) {
    if (changes.empty()) return;
    SAFEARRAYBOUND bounds[2] = {{ULONG(changes.size()), 0}, {2, 0}};
    SAFEARRAY* array = SafeArrayCreate(VT_VARIANT, 2, bounds);
    for (LONG row = 0; row < LONG(changes.size()); ++row)
        for (LONG column = 0; column < 2; ++column) {
            LONG at[2] = {row, column};
            VARIANT v;
            setLong(&v, column ? changes[size_t(row)].second : changes[size_t(row)].first);
            SafeArrayPutElement(array, at, &v);
        }
    V_VT(out) = VT_ARRAY | VT_VARIANT;
    V_ARRAY(out) = array;
}

void giveObject(Object& o, VARIANT* out) {
    V_VT(out) = VT_DISPATCH;
    V_DISPATCH(out) = &o;
}

Object& romController() {
    static Object controller, games, settings;
    static const bool ready = [] {
        controller.property(
            "gamename", [](VARIANT* out) { setString(out, widened(romWanted).c_str()); },
            [](const VARIANT& v) { romWanted = lower(argument({v}, 0)); });
        controller.method("run", [](const Args&, VARIANT*) {
            // Only the ROM looked for: a script cannot name another file.
            romStarted = romWanted == romGame && rom::start(romGame);
        });
        controller.method("stop", [](const Args&, VARIANT*) { rom::stop(); });
        controller.property(
            "pause", [](VARIANT* out) { setBool(out, false); },
            [](const VARIANT& v) { rom::pause(toNumber(v) != 0); });
        controller.constant("version", 3060000);
        controller.property("isrunning", [](VARIANT* out) { setBool(out, rom::running()); });
        controller.method("switch", [](const Args& a, VARIANT* out) {
            setBool(out, rom::getSwitch(number(a, 0)) != 0);
        });
        controller.member("switch").putAt = [](const Args& a) {
            rom::setSwitch(number(a, 0), toNumber(a.back()) != 0 ? 1 : 0);
        };
        controller.method("solenoid", [](const Args& a, VARIANT* out) { setLong(out, rom::solenoid(number(a, 0))); });
        controller.method("lamp", [](const Args& a, VARIANT* out) { setLong(out, rom::lamp(number(a, 0))); });
        controller.method("getmech", [](const Args& a, VARIANT* out) { setLong(out, rom::mech(number(a, 0))); });
        controller.method("mech", [](const Args&, VARIANT* out) { setLong(out, 0); });
        controller.member("mech").putAt = [](const Args&) {};
        controller.method("dip", [](const Args& a, VARIANT* out) { setLong(out, rom::dip(number(a, 0))); });
        controller.member("dip").putAt = [](const Args& a) { rom::setDip(number(a, 0), number(a, 1)); };
        controller.method("solmask", [](const Args&, VARIANT* out) { setLong(out, -1); });
        controller.member("solmask").putAt = [](const Args& a) { rom::setSolMask(number(a, 0), number(a, 1)); };
        controller.property("changedsolenoids",
                            [](VARIANT* out) { giveChanges(rom::changedSolenoids(), out); });
        controller.property("changedlamps", [](VARIANT* out) { giveChanges(rom::changedLamps(), out); });
        controller.property("changedgistrings", [](VARIANT* out) { giveChanges(rom::changedStrings(), out); });
        // Displays we draw ourselves or do not have.
        for (const char* none : {"changedleds", "changedpdleds", "changednvram", "nvram", "rawdmdpixels",
                                 "rawdmdcoloredpixels", "newsoundcommands"})
            controller.method(none, [](const Args&, VARIANT*) {});
        controller.method("games", [](const Args&, VARIANT* out) { giveObject(games, out); });
        games.property("settings", [](VARIANT* out) { giveObject(settings, out); });
        settings.method("value", [](const Args&, VARIANT* out) { setLong(out, 0); });
        settings.member("value").putAt = [](const Args&) {};
        return true;
    }();
    (void)ready;
    return controller;
}

// Where the script's backglass calls go; null when the table has no backglass.
BackglassState* backglassState = nullptr;
// Whether to offer the script the server. Not on tables of a machine's program:
// their script would take it for the machine, and their lamps are read from the
// program anyway.
bool backglassServed = false;

// "B2S.Server", the backglass server. Lamps are numbered; the named calls stand
// for fixed numbers.
Object& backglassServer() {
    static Object server;
    static const bool ready = [] {
        server.method("b2ssetdata", [](const Args& a, VARIANT*) {
            if (backglassState && !a.empty()) backglassState->data[number(a, 0)] = a.size() > 1 ? number(a, 1) : 1;
        });
        const std::pair<const char*, int> fixed[] = {
            {"b2ssetcredits", 29}, {"b2ssetplayerup", 30}, {"b2ssetcanplay", 31}, {"b2ssetballinplay", 32},
            {"b2ssettilt", 33},    {"b2ssetmatch", 34},    {"b2ssetgameover", 35}, {"b2ssetshootagain", 36}};
        for (const auto& [name, id] : fixed)
            server.method(name, [id = id](const Args& a, VARIANT*) {
                if (backglassState) backglassState->data[id] = a.empty() ? 1 : number(a, 0);
            });
        const auto score = [](int player, const Args& a, size_t i) {
            if (backglassState && i < a.size()) backglassState->scores[player] = long(toNumber(a[i]));
        };
        server.method("b2sstartanimation", [](const Args& a, VARIANT*) {
            if (backglassState && backglassState->animations.size() < 100)
                ++backglassState->animations[argument(a, 0)];
        });
        server.method("b2sstopanimation", [](const Args& a, VARIANT*) {
            if (backglassState) backglassState->animations.erase(argument(a, 0));
        });
        server.method("b2sstopallanimations", [](const Args&, VARIANT*) {
            if (backglassState) backglassState->animations.clear();
        });
        server.method("b2sisanimationrunning", [](const Args& a, VARIANT* out) {
            setBool(out, backglassState && backglassState->animations.count(argument(a, 0)) != 0);
        });
        server.method("b2ssetled", [](const Args& a, VARIANT*) {
            if (backglassState && a.size() > 1) backglassState->leds[number(a, 0)] = uint32_t(number(a, 1));
        });
        server.method("b2ssetscoreplayer", [score](const Args& a, VARIANT*) { score(number(a, 0), a, 1); });
        for (int player = 1; player <= 6; ++player) {
            const std::string n = std::to_string(player);
            server.method("b2ssetscoreplayer" + n,
                          [score, player](const Args& a, VARIANT*) { score(player, a, 0); });
            server.method("b2ssetscorerolloverplayer" + n, [player](const Args& a, VARIANT*) {
                if (backglassState) backglassState->data[24 + player] = number(a, 0);
            });
        }
        return true;
    }();
    (void)ready;
    return server;
}

Object* newUltra();
Object* newFlexDevice();

// "FlexDMD.FlexDMD": what a script puts on it is kept in FlexScreen and
// FlexActor for the window to draw. Everything here lasts until the next game.
// An animation a script builds for an actor, and one going on. Times are in ms.
struct FlexAction {
    enum class Kind { Wait, Show, Move, Blink, Sequence, Parallel, Repeat, AddChild, RemoveChild, Remove, AddTo, Seek };
    Object object;
    Kind kind = Kind::Wait;
    float x = 0, y = 0;
    long ms = 0, hidden = 0;
    bool show = true;
    int times = -1;  // below 0: for ever
    int ease = 0;    // the shape of a move
    float position = 0;
    FlexActor* parent = nullptr;
    const FlexActor* child = nullptr;
    std::vector<const FlexAction*> parts;
};
struct FlexRun {
    const FlexAction* action = nullptr;
    long t = 0;
    size_t at = 0;
    int count = 0;
    float fromX = 0, fromY = 0;
    std::vector<FlexRun> parts;
};
struct FlexThing {
    Object object, factory;
    FlexActor own;
    FlexActor* actor = &own;  // the stage's is its screen's
    std::vector<FlexRun> running;
};
// UltraDMD: scenes of two lines, shown one after another, and a scoreboard in
// between. It is drawn with the same actors.
struct UltraScene {
    std::string background, top, bottom;
    int topBright = 15, bottomBright = 15;
    long ms = 0;
    std::string id;
    int topEdge = -1, bottomEdge = -1;  // brightness of an outline; below 0, none
    int in = 14, out = 14;              // how it comes and goes: see ultraMove
    std::vector<std::string> credits;   // lines rolling up the display
};
struct FlexDevice;
struct Ultra {
    Object object;
    FlexDevice* device = nullptr;
    FlexActor back, lines[8], scene;
    std::vector<FlexActor> roll;
    std::map<std::string, std::pair<std::vector<std::string>, int>> videos;  // by number: pictures, ms each
    std::map<std::string, bool> loops;
    int selected = 15, unselected = 6, stretch = 4;
    std::deque<UltraScene> queue;
    long shown = 0;  // ms the front scene has been up
    UltraScene board;
    std::string corners[6];  // four scores, lower left and right
    int players = 0, up = 0;
};
struct FlexDevice {
    Object object;
    FlexScreen screen;
    FlexThing stage;
};
struct Flex {
    std::vector<std::unique_ptr<FlexDevice>> devices;
    std::vector<std::unique_ptr<FlexThing>> things;
    std::vector<std::unique_ptr<FlexAction>> actions;
    std::unique_ptr<Ultra> ultra;
    static constexpr size_t kMost = 4000;
} flex;

FlexAction* flexAction(const VARIANT& v) {
    VARIANT value;
    VariantInit(&value);
    FlexAction* found = nullptr;
    if (SUCCEEDED(VariantCopyInd(&value, const_cast<VARIANT*>(&v))) && V_VT(&value) == VT_DISPATCH) {
        for (auto& a : flex.actions)
            if (static_cast<IDispatch*>(&a->object) == V_DISPATCH(&value)) found = a.get();
    }
    VariantClear(&value);
    return found;
}

FlexAction* newAction(FlexAction::Kind kind, VARIANT* out) {
    if (flex.actions.size() >= Flex::kMost) {
        setLong(out, 0);
        return nullptr;
    }
    flex.actions.push_back(std::make_unique<FlexAction>());
    FlexAction& a = *flex.actions.back();
    a.kind = kind;
    a.object.method("add", [&a](const Args& v, VARIANT*) {
        const FlexAction* part = v.empty() ? nullptr : flexAction(v[0]);
        if (part && part != &a && a.parts.size() < 200) a.parts.push_back(part);
    });
    giveObject(a.object, out);
    return &a;
}

FlexRun flexRun(const FlexAction* action, int depth = 0) {
    FlexRun run;
    run.action = action;
    if (depth < 12)  // a sequence may be put inside itself
        for (const FlexAction* part : action->parts) run.parts.push_back(flexRun(part, depth + 1));
    return run;
}

void flexRestart(FlexRun& run) {
    run.t = 0, run.at = 0, run.count = 0;
    for (FlexRun& part : run.parts) flexRestart(part);
}

// The shape of a move, from 0 to 1: straight, or one of ten curves, each easing
// in, out or both.
float flexEase(int ease, float k) {
    if (ease <= 0 || ease > 30) return k;
    const int curve = (ease - 1) / 3, way = (ease - 1) % 3;
    const auto in = [curve](float t) {
        constexpr float kPi = 3.14159265f;
        switch (curve) {
            case 0: return t <= 0 || t >= 1 ? t : -std::pow(2.f, 10 * t - 10) * std::sin((t * 10 - 10.75f) * 2 * kPi / 3);
            case 1: return t * t;
            case 2: return t * t * t;
            case 3: return t * t * t * t;
            case 4: return t * t * t * t * t;
            case 5: return 1 - std::cos(t * kPi / 2);
            case 6: {  // bounce
                float u = 1 - t;
                const float n = 7.5625f, d = 2.75f;
                if (u < 1 / d) u = n * u * u;
                else if (u < 2 / d) u -= 1.5f / d, u = n * u * u + 0.75f;
                else if (u < 2.5f / d) u -= 2.25f / d, u = n * u * u + 0.9375f;
                else u -= 2.625f / d, u = n * u * u + 0.984375f;
                return 1 - u;
            }
            case 7: return 1 - std::sqrt(std::max(0.f, 1 - t * t));
            case 8: return t <= 0 ? 0.f : std::pow(2.f, 10 * t - 10);
            default: return 2.70158f * t * t * t - 1.70158f * t * t;  // back
        }
    };
    if (way == 0) return in(k);
    if (way == 1) return 1 - in(1 - k);
    return k < 0.5f ? in(2 * k) / 2 : 1 - in(2 - 2 * k) / 2;
}

// One millisecond of an animation; true when it is over.
bool flexAdvance(FlexRun& run, FlexActor& actor) {
    using Kind = FlexAction::Kind;
    const FlexAction& a = *run.action;
    switch (a.kind) {
        case Kind::Wait: return ++run.t >= a.ms;
        case Kind::Show: actor.visible = a.show; return true;
        case Kind::Move: {
            if (run.t == 0) run.fromX = actor.x, run.fromY = actor.y;
            const float k = a.ms > 0 ? std::min(1.f, float(++run.t) / float(a.ms)) : 1.f;
            const float e = flexEase(a.ease, k);
            actor.x = run.fromX + (a.x - run.fromX) * e, actor.y = run.fromY + (a.y - run.fromY) * e;
            return k >= 1;
        }
        case Kind::Blink: {
            const long round = std::max(1L, a.ms + a.hidden);
            if (a.times >= 0 && run.t >= round * a.times) return true;
            actor.visible = run.t++ % round < a.ms;
            return false;
        }
        case Kind::Sequence:
            // Those that take no time all happen together.
            while (run.at < run.parts.size() && flexAdvance(run.parts[run.at], actor)) {
                const Kind done = run.parts[run.at++].action->kind;
                if (done == Kind::Wait || done == Kind::Move || done == Kind::Blink) break;
            }
            return run.at >= run.parts.size();
        case Kind::Parallel: {
            bool over = true;
            for (FlexRun& part : run.parts) {
                if (part.t < 0) continue;  // finished
                if (flexAdvance(part, actor)) part.t = -1;
                else over = false;
            }
            return over;
        }
        case Kind::Repeat:
            if (run.parts.empty()) return true;
            if (flexAdvance(run.parts[0], actor)) {
                flexRestart(run.parts[0]);
                if (a.times >= 0 && ++run.count >= a.times) return true;
            }
            return false;
        case Kind::AddChild:
            if (a.child && a.child != &actor && actor.children.size() < 500) actor.children.push_back(a.child);
            return true;
        case Kind::RemoveChild:
            actor.children.erase(std::remove(actor.children.begin(), actor.children.end(), a.child), actor.children.end());
            return true;
        case Kind::AddTo:
            if (a.parent && a.parent != &actor && a.parent->children.size() < 500) a.parent->children.push_back(&actor);
            return true;
        case Kind::Seek: actor.seek = a.position, ++actor.seeks; return true;
        case Kind::Remove: {
            const auto from = [&actor](FlexActor& parent) {
                parent.children.erase(std::remove(parent.children.begin(), parent.children.end(), &actor),
                                      parent.children.end());
            };
            for (auto& t : flex.things) from(*t->actor);
            for (auto& d : flex.devices) from(d->screen.stage);
            return true;
        }
    }
    return true;
}

void flexAnimate(FlexThing& t) {
    for (size_t i = 0; i < t.running.size();) {
        if (flexAdvance(t.running[i], *t.actor)) t.running.erase(t.running.begin() + i);
        else ++i;
    }
}

// How long a scene takes to come in or to go, unless it does neither.
constexpr long kChange = 400;  // ms
constexpr int kStill = 14;

long ultraTime(const UltraScene& s) {
    return s.ms + (s.in != kStill ? kChange : 0) + (s.out != kStill ? kChange : 0);
}

// Puts the scene where it stands, k of the way through coming or going. The
// numbers are UltraDMD's: fade in and out, zoom in and out, scroll off left
// and right, on left and right, off up and down, on up and down, the two fades
// through a fill, and none.
void ultraMove(FlexActor& a, int how, float k) {
    k = std::clamp(k, 0.f, 1.f);
    switch (how) {
        case 0: case 12: a.fade = k; break;
        case 1: case 13: a.fade = 1 - k; break;
        case 2: a.zoom = std::max(0.05f, k); break;
        case 3: a.zoom = std::max(0.05f, 1 - k); break;
        case 4: a.x = -128 * k; break;
        case 5: a.x = 128 * k; break;
        case 6: a.x = -128 * (1 - k); break;   // comes in from the left
        case 7: a.x = 128 * (1 - k); break;    // from the right
        case 8: a.y = -32 * k; break;
        case 9: a.y = 32 * k; break;
        case 10: a.y = 32 * (1 - k); break;    // up, from below
        case 11: a.y = -32 * (1 - k); break;
        default: break;
    }
}

void ultraChange(Ultra& u) {
    u.scene.x = u.scene.y = 0, u.scene.zoom = u.scene.fade = 1;
    if (u.queue.empty()) return;
    const UltraScene& s = u.queue.front();
    const long in = s.in != kStill ? kChange : 0, out = s.out != kStill ? kChange : 0;
    if (u.shown < in) ultraMove(u.scene, s.in, float(u.shown) / kChange);
    else if (out && u.shown > in + s.ms) ultraMove(u.scene, s.out, float(u.shown - in - s.ms) / kChange);
    for (size_t i = 0; i < s.credits.size() && i < u.roll.size(); ++i)
        u.roll[i].y = 32 + 8 * float(i) - float(u.shown) * (32 + 8 * float(s.credits.size())) / float(std::max(1L, s.ms));
}

// Lays out what UltraDMD is to show now.
void ultraShow(Ultra& u) {
    FlexActor& stage = u.device->screen.stage;
    stage.children.assign(1, &u.scene);
    u.scene.kind = FlexActor::Kind::Group;
    u.scene.width = 128, u.scene.height = 32;
    u.scene.children.clear();
    const auto level = [](int bright) {
        const int v = 60 + 13 * std::clamp(bright, 0, 15);
        return uint32_t(v) | uint32_t(v * 5 / 8) << 8;  // amber
    };
    const auto line = [&](int n, const std::string& text, float x, float y, int align, int bright, int edge) {
        if (text.empty() || bright < 0) return;
        FlexActor& a = u.lines[n];
        a.kind = FlexActor::Kind::Label;
        a.text = text.substr(0, 40), a.x = x, a.y = y, a.align = align;
        a.color = level(bright);
        a.outline = edge < 0 ? 0 : 1, a.borderColor = level(edge);
        u.scene.children.push_back(&a);
    };
    const UltraScene& s = u.queue.empty() ? u.board : u.queue.front();
    if (!s.background.empty()) {
        u.back = {};
        u.back.kind = FlexActor::Kind::Video;
        u.back.file = s.background, u.back.width = 128, u.back.height = 32;
        u.back.scaling = u.stretch == 4 ? 4 : 1;
        u.back.content = u.stretch == 1 ? 1 : u.stretch == 3 ? 7 : 4;  // cropped to the top, middle or bottom
        u.back.clip = true;
        // A number stands for something registered earlier.
        const auto known = u.videos.find(s.background);
        if (known != u.videos.end()) {
            u.back.frames = known->second.first, u.back.frameMs = known->second.second;
            u.back.file = u.back.frames.front(), u.back.loop = u.loops[s.background];
            if (u.back.frames.size() == 1) u.back.frames.clear();
        }
        u.scene.children.push_back(&u.back);
    }
    if (!u.queue.empty() && !s.credits.empty()) {
        u.roll.assign(s.credits.size(), {});
        for (size_t i = 0; i < s.credits.size(); ++i) {
            u.roll[i].kind = FlexActor::Kind::Label;
            u.roll[i].text = s.credits[i].substr(0, 40), u.roll[i].x = 64, u.roll[i].align = 1;
            u.roll[i].color = level(s.topBright);
            u.scene.children.push_back(&u.roll[i]);
        }
    } else if (!u.queue.empty()) {  // alignment 4 is by the middle
        line(0, s.top, 64, s.bottom.empty() ? 16 : 9, 4, s.topBright, s.topEdge);
        line(1, s.bottom, 64, s.top.empty() ? 16 : 23, 4, s.bottomBright, s.bottomEdge);
    } else if (u.players > 0) {
        const float at[4][2] = {{1, 1}, {127, 1}, {1, 11}, {127, 11}};
        for (int i = 0; i < std::min(u.players, 4); ++i)
            line(i, u.corners[i], at[i][0], at[i][1], i % 2 ? 2 : 0, i + 1 == u.up ? u.selected : u.unselected, -1);
        line(4, u.corners[4], 1, 23, 0, 9, -1);
        line(5, u.corners[5], 127, 23, 2, 9, -1);
    }
    ultraChange(u);
}

// One millisecond of everything on the displays.
void flexStep() {
    for (auto& t : flex.things) flexAnimate(*t);
    for (auto& d : flex.devices) flexAnimate(d->stage);
    if (Ultra* u = flex.ultra.get(); u && !u->queue.empty()) {
        if (++u->shown >= ultraTime(u->queue.front())) {
            u->queue.pop_front();
            u->shown = 0;
            ultraShow(*u);
        } else {
            ultraChange(*u);
        }
    }
}

void flexDetach(const FlexActor* child) {
    const auto from = [child](FlexActor& parent) {
        parent.children.erase(std::remove(parent.children.begin(), parent.children.end(), child),
                              parent.children.end());
    };
    for (auto& t : flex.things) from(*t->actor);
    for (auto& d : flex.devices) from(d->screen.stage);
}

// The size an actor would take by itself.
float flexPreferred(const FlexActor& a, bool across) {
    if (a.kind != FlexActor::Kind::Label) return across ? a.naturalWidth : a.naturalHeight;
    const float dot = std::max(0.5f, std::min(float(a.fontWidth) / 6, float(a.fontHeight) / 9));
    return across ? dot * float(6 * a.text.size()) : float(a.fontHeight);
}

FlexThing* flexThing(const VARIANT& v);
FlexThing* flexThing(const VARIANT& v) {
    VARIANT value;
    VariantInit(&value);
    FlexThing* found = nullptr;
    if (SUCCEEDED(VariantCopyInd(&value, const_cast<VARIANT*>(&v))) && V_VT(&value) == VT_DISPATCH) {
        for (auto& t : flex.things)
            if (static_cast<IDispatch*>(&t->object) == V_DISPATCH(&value)) found = t.get();
    }
    VariantClear(&value);
    return found;
}

template <class T>
void flexNumber(Object& o, const char* name, T& field) {
    o.property(
        name, [&field](VARIANT* out) { setNumber(out, double(field)); },
        [&field](const VARIANT& v) {
            field = std::is_same_v<T, bool> ? T(toNumber(v) != 0) : T(int64_t(toNumber(v)));
        });
}

// The maker of animations, whose times are in seconds.
void setUpFactory(Object& f) {
    using Kind = FlexAction::Kind;
    const auto ms = [](const Args& a, size_t i) {
        return i < a.size() ? long(std::clamp(toNumber(a[i]), 0.0, 3600.0) * 1000) : 0L;
    };
    f.method("wait", [ms](const Args& a, VARIANT* out) {
        if (FlexAction* x = newAction(Kind::Wait, out)) x->ms = ms(a, 0);
    });
    f.method("show", [](const Args& a, VARIANT* out) {
        if (FlexAction* x = newAction(Kind::Show, out)) x->show = a.empty() || toNumber(a[0]) != 0;
    });
    f.method("moveto", [ms](const Args& a, VARIANT* out) {
        FlexAction* x = a.size() > 1 ? newAction(Kind::Move, out) : nullptr;
        if (!x) return;
        x->x = float(toNumber(a[0])), x->y = float(toNumber(a[1])), x->ms = ms(a, 2);
        x->object.property(
            "ease", [x](VARIANT* v) { setLong(v, x->ease); }, [x](const VARIANT& v) { x->ease = int(toNumber(v)); });
    });
    f.method("delayed", [ms](const Args& a, VARIANT* out) {
        const FlexAction* then = a.size() > 1 ? flexAction(a[1]) : nullptr;
        VARIANT waiting;
        VariantInit(&waiting);
        FlexAction* wait = newAction(Kind::Wait, &waiting);
        FlexAction* both = newAction(Kind::Sequence, out);
        if (!wait || !both) return;
        wait->ms = ms(a, 0);
        both->parts.push_back(wait);
        if (then) both->parts.push_back(then);
    });
    f.method("seek", [](const Args& a, VARIANT* out) {
        if (FlexAction* x = newAction(Kind::Seek, out)) x->position = a.empty() ? 0.f : float(toNumber(a[0]));
    });
    f.method("addto", [](const Args& a, VARIANT* out) {
        const FlexThing* parent = a.empty() ? nullptr : flexThing(a[0]);
        if (FlexAction* x = newAction(Kind::AddTo, out)) x->parent = parent ? parent->actor : nullptr;
    });
    f.method("blink", [ms](const Args& a, VARIANT* out) {
        if (FlexAction* x = newAction(Kind::Blink, out))
            x->ms = ms(a, 0), x->hidden = ms(a, 1), x->times = a.size() > 2 ? number(a, 2) : -1;
    });
    f.method("sequence", [](const Args&, VARIANT* out) { newAction(Kind::Sequence, out); });
    f.method("parallel", [](const Args&, VARIANT* out) { newAction(Kind::Parallel, out); });
    f.method("repeat", [](const Args& a, VARIANT* out) {
        const FlexAction* part = a.empty() ? nullptr : flexAction(a[0]);
        if (FlexAction* x = newAction(Kind::Repeat, out)) {
            x->times = a.size() > 1 ? number(a, 1) : -1;
            if (part) x->parts.push_back(part);
        }
    });
    for (const auto& [name, kind] : {std::pair<const char*, Kind>{"addchild", Kind::AddChild},
                                     {"removechild", Kind::RemoveChild}})
        f.method(name, [kind = kind](const Args& a, VARIANT* out) {
            const FlexThing* child = a.empty() ? nullptr : flexThing(a[0]);
            if (FlexAction* x = newAction(kind, out)) x->child = child ? child->actor : nullptr;
        });
    f.method("removefromparent", [](const Args&, VARIANT* out) { newAction(Kind::Remove, out); });
}

void setUpThing(FlexThing& t) {
    Object& o = t.object;
    FlexActor& a = *t.actor;
    flexNumber(o, "x", a.x);
    flexNumber(o, "y", a.y);
    flexNumber(o, "width", a.width);
    flexNumber(o, "height", a.height);
    flexNumber(o, "visible", a.visible);
    flexNumber(o, "fill", a.fill);
    flexNumber(o, "loop", a.loop);
    flexNumber(o, "thickness", a.thickness);
    flexNumber(o, "fillcolor", a.fillColor);
    flexNumber(o, "bordercolor", a.borderColor);
    flexNumber(o, "clearbackground", a.clearBackground);
    flexNumber(o, "fillparent", a.fillParent);
    flexNumber(o, "clip", a.clip);
    flexNumber(o, "scaling", a.scaling);
    flexNumber(o, "paused", a.paused);
    o.property(
        "playspeed", [&a](VARIANT* out) { setNumber(out, a.speed); },
        [&a](const VARIANT& v) { a.speed = std::clamp(float(toNumber(v)), 0.f, 20.f); });
    o.property(
        "alignment", [&a](VARIANT* out) { setLong(out, a.content); },
        [&a](const VARIANT& v) { a.content = std::clamp(int(toNumber(v)), 0, 8); });
    o.property(
        "name", [&a](VARIANT* out) { setString(out, widened(a.name).c_str()); },
        [&a](const VARIANT& v) { a.name = argument({v}, 0).substr(0, 200); });
    o.property(
        "autopack", [](VARIANT* out) { setBool(out, false); },
        [&a](const VARIANT& v) {
            if (toNumber(v) != 0) a.width = a.height = 0;  // sized by what it says
        });
    o.property("length", [&a](VARIANT* out) { setNumber(out, a.length); });
    o.property("prefwidth", [&a](VARIANT* out) { setNumber(out, flexPreferred(a, true)); });
    o.property("prefheight", [&a](VARIANT* out) { setNumber(out, flexPreferred(a, false)); });
    o.property("childcount", [&a](VARIANT* out) { setLong(out, long(a.children.size())); });
    o.property("bitmap", [](VARIANT* out) { setLong(out, 0); }, [](const VARIANT&) {});  // no .NET pictures here
    o.method("setsize", [&a](const Args& v, VARIANT*) {
        if (v.size() > 1) a.width = float(toNumber(v[0])), a.height = float(toNumber(v[1]));
    });
    o.method("pack", [&a](const Args&, VARIANT*) {
        a.width = flexPreferred(a, true), a.height = flexPreferred(a, false);
    });
    o.method("remove", [&a](const Args&, VARIANT*) { flexDetach(&a); });
    o.method("seek", [&a](const Args& v, VARIANT*) {
        a.seek = v.empty() ? 0.f : float(toNumber(v[0])), ++a.seeks;
    });
    o.method("haschild", [&a](const Args& v, VARIANT* out) {
        const std::string name = lower(argument(v, 0));
        setBool(out, std::any_of(a.children.begin(), a.children.end(),
                                 [&](const FlexActor* c) { return lower(c->name) == name; }));
    });
    o.property(
        "text", [&a](VARIANT* out) { setString(out, widened(a.text).c_str()); },
        [&a](const VARIANT& v) { a.text = argument({v}, 0).substr(0, 200); });
    // A label takes its looks from a font object.
    o.property(
        "font", [](VARIANT* out) { setLong(out, 0); },
        [&a](const VARIANT& v) {
            if (const FlexThing* font = flexThing(v)) {
                a.fontWidth = font->own.fontWidth, a.fontHeight = font->own.fontHeight;
                a.color = font->own.color, a.borderColor = font->own.borderColor, a.outline = font->own.outline;
            }
        });
    o.method("setposition", [&a](const Args& v, VARIANT*) {
        if (v.size() > 1) a.x = float(toNumber(v[0])), a.y = float(toNumber(v[1])), a.align = 0;
    });
    o.method("setalignedposition", [&a](const Args& v, VARIANT*) {
        if (v.size() > 2)
            a.x = float(toNumber(v[0])), a.y = float(toNumber(v[1])), a.align = std::clamp(number(v, 2), 0, 8);
    });
    o.method("setbounds", [&a](const Args& v, VARIANT*) {
        if (v.size() > 3)
            a.x = float(toNumber(v[0])), a.y = float(toNumber(v[1])), a.width = float(toNumber(v[2])),
            a.height = float(toNumber(v[3])), a.align = 0;
    });
    o.method("addactor", [&a](const Args& v, VARIANT*) {
        const FlexThing* child = v.empty() ? nullptr : flexThing(v[0]);
        if (child && child->actor != &a && a.children.size() < 500) a.children.push_back(child->actor);
    });
    o.method("removeall", [&a](const Args&, VARIANT*) { a.children.clear(); });
    o.property("actionfactory", [&t](VARIANT* out) { giveObject(t.factory, out); });
    o.method("addaction", [&t](const Args& v, VARIANT*) {
        const FlexAction* action = v.empty() ? nullptr : flexAction(v[0]);
        if (action && t.running.size() < 50) t.running.push_back(flexRun(action));
    });
    o.method("clearactions", [&t](const Args&, VARIANT*) { t.running.clear(); });
    setUpFactory(t.factory);
    o.method("removeactor", [&a](const Args& v, VARIANT*) {
        if (const FlexThing* child = v.empty() ? nullptr : flexThing(v[0]))
            a.children.erase(std::remove(a.children.begin(), a.children.end(), child->actor), a.children.end());
    });
    // By name, anywhere below this one.
    for (const char* get : {"getlabel", "getgroup", "getframe", "getimage", "getvideo"})
        o.method(get, [&a](const Args& v, VARIANT* out) {
            const std::string name = lower(argument(v, 0));
            for (auto& other : flex.things) {
                if (lower(other->actor->name) != name) continue;
                std::vector<const FlexActor*> look{&a};
                for (size_t i = 0; i < look.size() && i < Flex::kMost; ++i) {
                    if (look[i] == other->actor) return giveObject(other->object, out);
                    look.insert(look.end(), look[i]->children.begin(), look[i]->children.end());
                }
            }
            setLong(out, 0);
        });
}

FlexThing* newThing(FlexActor::Kind kind, const std::string& name, VARIANT* out) {
    if (flex.things.size() >= Flex::kMost) {
        setLong(out, 0);
        return nullptr;
    }
    flex.things.push_back(std::make_unique<FlexThing>());
    FlexThing& t = *flex.things.back();
    t.own.kind = kind;
    t.own.name = name;
    setUpThing(t);
    giveObject(t.object, out);
    return &t;
}

Object* newFlexDevice() {
    if (flex.devices.size() >= 8) return nullptr;
    flex.devices.push_back(std::make_unique<FlexDevice>());
    FlexDevice& d = *flex.devices.back();
    FlexScreen& s = d.screen;
    d.stage.actor = &s.stage;
    setUpThing(d.stage);
    flexNumber(d.object, "show", s.show);
    flexNumber(d.object, "run", s.run);
    flexNumber(d.object, "width", s.width);
    flexNumber(d.object, "height", s.height);
    flexNumber(d.object, "color", s.color);
    d.object.property("stage", [&d](VARIANT* out) { giveObject(d.stage.object, out); });
    d.object.property(
        "segments", [](VARIANT* out) { setLong(out, 0); },
        [&s](const VARIANT& v) {
            VARIANT value;
            VariantInit(&value);
            if (SUCCEEDED(VariantCopyInd(&value, const_cast<VARIANT*>(&v))) &&
                V_VT(&value) == (VT_ARRAY | VT_VARIANT)) {
                LONG low = 0, high = -1;
                SafeArrayGetLBound(V_ARRAY(&value), 1, &low);
                SafeArrayGetUBound(V_ARRAY(&value), 1, &high);
                s.segments.clear();
                for (LONG i = low; i <= high && s.segments.size() < 64; ++i) {
                    VARIANT one;
                    VariantInit(&one);
                    SafeArrayGetElement(V_ARRAY(&value), &i, &one);
                    s.segments.push_back(uint16_t(int64_t(toNumber(one))));
                    VariantClear(&one);
                }
            }
            VariantClear(&value);
        });
    flexNumber(d.object, "clear", s.stage.clearBackground);
    d.object.constant("version", 1009);
    d.object.preset("runtimeversion", 1009);
    d.object.preset("rendermode", 2);
    for (const char* kept : {"gamename", "tablefile"}) d.object.preset(kept, 0);
    d.object.property(
        "projectfolder", [&s](VARIANT* out) { setString(out, widened(s.folder).c_str()); },
        [&s](const VARIANT& v) { s.folder = argument({v}, 0).substr(0, 200); });
    for (const char* quiet : {"lockrenderthread", "unlockrenderthread"}) d.object.method(quiet, [](const Args&, VARIANT*) {});
    d.object.method("newultradmd", [](const Args&, VARIANT* out) {
        if (Object* ultra = newUltra()) giveObject(*ultra, out);
    });
    d.object.method("newgroup", [](const Args& a, VARIANT* out) {
        newThing(FlexActor::Kind::Group, argument(a, 0), out);
    });
    d.object.method("newframe", [](const Args& a, VARIANT* out) {
        newThing(FlexActor::Kind::Frame, argument(a, 0), out);
    });
    for (const char* kind : {"newvideo", "newimage"})
        d.object.method(kind, [](const Args& a, VARIANT* out) {
            if (FlexThing* t = newThing(FlexActor::Kind::Video, argument(a, 0), out))
                t->own.file = argument(a, 1);
        });
    // NewFont(file, colour, outline colour, outline width). Only the size of
    // the letters is taken from the name, as in "f14by26".
    d.object.method("newfont", [](const Args& a, VARIANT* out) {
        FlexThing* t = newThing(FlexActor::Kind::Label, {}, out);
        if (!t) return;
        const std::string file = lower(argument(a, 0));
        const size_t by = file.rfind("by");
        if (by != std::string::npos && by > 0) {
            size_t from = by;
            while (from > 0 && std::isdigit(static_cast<unsigned char>(file[from - 1]))) --from;
            const int wide = std::atoi(file.c_str() + from), high = std::atoi(file.c_str() + by + 2);
            if (wide > 0 && wide < 100 && high > 0 && high < 100) t->own.fontWidth = wide, t->own.fontHeight = high;
        }
        if (a.size() > 1) t->own.color = uint32_t(toNumber(a[1]));
        if (a.size() > 2) t->own.borderColor = uint32_t(toNumber(a[2]));
        if (a.size() > 3) t->own.outline = float(std::clamp(number(a, 3), 0, 4));
    });
    d.object.method("newlabel", [](const Args& a, VARIANT* out) {
        FlexThing* t = newThing(FlexActor::Kind::Label, argument(a, 0), out);
        if (!t) return;
        if (const FlexThing* font = a.size() > 1 ? flexThing(a[1]) : nullptr) {
            t->own.fontWidth = font->own.fontWidth, t->own.fontHeight = font->own.fontHeight;
            t->own.color = font->own.color, t->own.borderColor = font->own.borderColor;
            t->own.outline = font->own.outline;
        }
        t->own.text = argument(a, 2).substr(0, 200);
    });
    return &d.object;
}

Object* newUltra() {
    if (flex.ultra) return &flex.ultra->object;
    if (!newFlexDevice()) return nullptr;
    flex.ultra = std::make_unique<Ultra>();
    Ultra& u = *flex.ultra;
    u.device = flex.devices.back().get();
    u.device->screen.run = true;
    Object& o = u.object;
    for (const char* name : {"init", "loadsetup", "settablefilename"}) o.method(name, [](const Args&, VARIANT*) {});
    for (const char* name : {"setvisiblevirtualdmd", "setflipy"})
        o.method(name, [](const Args&, VARIANT* out) { setBool(out, false); });
    const auto text = [](const Args& a, size_t i) { return i < a.size() ? argument(a, i) : std::string(); };
    const auto whole = [](const Args& a, size_t i, int otherwise) { return i < a.size() ? number(a, i) : otherwise; };
    const auto pause = [whole](const Args& a, size_t i) { return std::clamp(long(whole(a, i, 2000)), 1L, 600000L); };
    o.method("setprojectfolder", [&u, text](const Args& a, VARIANT*) { u.device->screen.folder = text(a, 0); });
    o.method("setvideostretchmode", [&u, whole](const Args& a, VARIANT*) {
        const int mode = whole(a, 0, 0);
        u.stretch = mode == 0 ? 4 : std::clamp(mode, 1, 3);
    });
    const auto clear = [&u](const Args&, VARIANT*) {
        u.queue.clear(), u.players = 0, u.board = {}, u.shown = 0;
        ultraShow(u);
    };
    for (const char* name : {"clear", "uninit"}) o.method(name, clear);
    o.method("cancelrendering", [&u](const Args&, VARIANT*) {
        u.queue.clear(), u.shown = 0;
        ultraShow(u);
    });
    const auto cancel = [&u](const std::string& id) {
        if (id.empty() || u.queue.empty()) return;
        const bool front = u.queue.front().id == id;
        u.queue.erase(std::remove_if(u.queue.begin(), u.queue.end(), [&](const UltraScene& s) { return s.id == id; }),
                      u.queue.end());
        if (front) u.shown = 0, ultraShow(u);
    };
    o.method("cancelrenderingwithid", [cancel, text](const Args& a, VARIANT*) { cancel(text(a, 0)); });
    o.method("isrendering", [&u](const Args&, VARIANT* out) { setBool(out, !u.queue.empty()); });
    for (const char* name : {"getmajorversion", "getminorversion", "getbuildnumber"})
        o.method(name, [](const Args&, VARIANT* out) { setLong(out, 1); });
    const auto add = [&u](UltraScene scene) {
        if (u.queue.size() >= 50) return;
        u.queue.push_back(std::move(scene));
        if (u.queue.size() == 1) u.shown = 0, ultraShow(u);
    };
    // Background, top text and brightness, the same of the bottom text, how it
    // comes in, ms, how it goes.
    o.method("displayscene00", [add, text, whole, pause](const Args& a, VARIANT*) {
        UltraScene s{text(a, 0), text(a, 1), text(a, 3), whole(a, 2, 15), whole(a, 4, 15), pause(a, 6)};
        s.in = whole(a, 5, kStill), s.out = whole(a, 7, kStill);
        add(s);
    });
    // The longer forms give an outline brightness after each brightness, and the
    // last has an id and whether to drop the scenes of that id first.
    for (const auto& [name, skip] : {std::pair<const char*, size_t>{"displayscene00ex", 0}, {"displayscene00exwithid", 2}})
        o.method(name, [add, cancel, text, whole, pause, skip = skip](const Args& a, VARIANT*) {
            UltraScene s{text(a, skip), text(a, skip + 1), text(a, skip + 4), whole(a, skip + 2, 15),
                         whole(a, skip + 5, 15), pause(a, skip + 8)};
            s.topEdge = whole(a, skip + 3, -1), s.bottomEdge = whole(a, skip + 6, -1);
            s.in = whole(a, skip + 7, kStill), s.out = whole(a, skip + 9, kStill);
            if (skip) {
                s.id = text(a, 0);
                if (whole(a, 1, 0)) cancel(s.id);
            }
            add(s);
        });
    // An id, a background, the text, its brightness and outline, in, ms, out.
    o.method("displayscene01", [add, text, whole, pause](const Args& a, VARIANT*) {
        UltraScene s{text(a, 1), text(a, 2), {}, whole(a, 3, 15), 15, pause(a, 6)};
        s.id = text(a, 0), s.topEdge = whole(a, 4, -1), s.in = whole(a, 5, kStill), s.out = whole(a, 7, kStill);
        add(s);
    });
    o.method("displaytext", [add, text, whole](const Args& a, VARIANT*) {
        UltraScene s{{}, text(a, 0), {}, whole(a, 1, 15), 15, 2000};
        s.topEdge = whole(a, 2, -1);
        add(s);
    });
    // A background, lines divided by bars, brightness, in, ms, out.
    o.method("scrollingcredits", [add, text, whole, pause](const Args& a, VARIANT*) {
        UltraScene s{text(a, 0), {}, {}, whole(a, 2, 15), 15, pause(a, 4)};
        s.in = whole(a, 3, kStill), s.out = whole(a, 5, kStill);
        const std::string all = text(a, 1);
        for (size_t from = 0; from <= all.size() && s.credits.size() < 100;) {
            const size_t end = std::min(all.find('|', from), all.size());
            s.credits.push_back(all.substr(from, end - from));
            from = end + 1;
        }
        add(s);
    });
    o.method("displayversioninfo", [add](const Args&, VARIANT*) { add({{}, "VXPINBALL", "ULTRADMD", 15, 9, 2000}); });
    const auto modify = [&u, text, pause](const Args& a, bool timed) {
        const std::string id = text(a, 0);
        for (UltraScene& s : u.queue) {
            if (!id.empty() && s.id != id) continue;
            s.top = text(a, 1), s.bottom = text(a, 2);
            if (timed) s.ms = pause(a, 3);
            break;
        }
        ultraShow(u);
    };
    o.method("modifyscene00", [modify](const Args& a, VARIANT*) { modify(a, false); });
    o.method("modifyscene00ex", [modify](const Args& a, VARIANT*) { modify(a, true); });
    // Both give back a number to use as a background.
    const auto keep = [&u](std::vector<std::string> pictures, int ms, bool loop, VARIANT* out) {
        if (pictures.empty() || u.videos.size() >= 500) return setLong(out, -1);
        const std::string number = std::to_string(u.videos.size() + 1);
        u.videos[number] = {std::move(pictures), ms};
        u.loops[number] = loop;
        setLong(out, long(u.videos.size()));
    };
    o.method("registervideo", [keep, text, whole](const Args& a, VARIANT* out) {
        keep(text(a, 2).empty() ? std::vector<std::string>{} : std::vector<std::string>{text(a, 2)}, 33,
             whole(a, 1, 1) != 0, out);
    });
    o.method("createanimationfromimages", [keep, text, whole](const Args& a, VARIANT* out) {
        std::vector<std::string> pictures;
        const std::string all = text(a, 2);
        for (size_t from = 0; from < all.size() && pictures.size() < 300;) {
            const size_t end = std::min(all.find(',', from), all.size());
            if (end > from) pictures.push_back(all.substr(from, end - from));
            from = end + 1;
        }
        keep(std::move(pictures), 1000 / std::clamp(whole(a, 0, 30), 1, 100), whole(a, 1, 1) != 0, out);
    });
    o.method("setscoreboardbackgroundimage", [&u, text, whole](const Args& a, VARIANT*) {
        u.board.background = text(a, 0);
        u.selected = whole(a, 1, 15), u.unselected = whole(a, 2, 6);
        ultraShow(u);
    });
    // Players, whose turn, four scores, lower left and lower right.
    for (const char* name : {"displayscoreboard", "displayscoreboard00"})
        o.method(name, [&u, text, whole](const Args& a, VARIANT*) {
            u.players = whole(a, 0, 1), u.up = whole(a, 1, 1);
            for (size_t i = 0; i < 6; ++i) u.corners[i] = text(a, 2 + i);
            ultraShow(u);
        });
    return &o;
}

HRESULT createStandIn(const WCHAR* progid, IClassFactory*, IUnknown** out) {
    static Object files, stream;
    static const bool ready = [] {
        stream.property("atendofstream",
                        [](VARIANT* v) { setBool(v, memory.at >= memory.content[memory.open].size()); });
        stream.method("readall", [](const Args&, VARIANT* v) {
            const std::string& file = memory.content[memory.open];
            setString(v, widened(file.substr(std::min(memory.at, file.size()))).c_str());
            memory.at = file.size();
        });
        stream.method("readline", [](const Args&, VARIANT* v) {
            const std::string& file = memory.content[memory.open];
            const size_t from = std::min(memory.at, file.size());
            const size_t end = std::min(file.find('\n', from), file.size());
            std::string line = file.substr(from, end - from);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            memory.at = end + 1;
            setString(v, widened(line).c_str());
        });
        stream.method("write", [](const Args& a, VARIANT*) { write(argument(a, 0)); });
        stream.method("writeline", [](const Args& a, VARIANT*) { write(argument(a, 0) + "\r\n"); });
        stream.method("close", [](const Args&, VARIANT*) {});
        const auto give = [](VARIANT* v) {
            V_VT(v) = VT_DISPATCH;
            V_DISPATCH(v) = &stream;
        };
        // The mode says read (1), replace (2) or append (8).
        const auto start = [give](const std::string& name, bool replace, VARIANT* v) {
            memory.open = lower(name);
            memory.at = 0;
            if (replace) memory.content[memory.open].clear();
            give(v);
        };
        files.method("fileexists", [](const Args& a, VARIANT* v) {
            setBool(v, memory.content.count(lower(argument(a, 0))) != 0);
        });
        // The one folder there is: the empty UserDirectory the files live in.
        files.method("folderexists",
                     [](const Args& a, VARIANT* v) { setBool(v, argument(a, 0).empty()); });
        files.method("createtextfile",
                     [start](const Args& a, VARIANT* v) { start(argument(a, 0), true, v); });
        files.method("opentextfile", [start](const Args& a, VARIANT* v) {
            start(argument(a, 0), a.size() > 1 && toNumber(a[1]) == 2, v);
        });
        files.method("getfile", [start](const Args& a, VARIANT* v) { start(argument(a, 0), false, v); });
        stream.method("openastextstream", [give](const Args&, VARIANT* v) { give(v); });
        return true;
    }();
    if (!romGame.empty() && lower(narrow(progid)) == "vpinmame.controller") {
        *out = static_cast<IDispatch*>(&romController());
        return S_OK;
    }
    if (lower(narrow(progid)) == "ultradmd.dmdobject") {
        Object* const ultra = newUltra();
        if (!ultra) return CLASS_E_CLASSNOTAVAILABLE;
        *out = static_cast<IDispatch*>(ultra);
        return S_OK;
    }
    if (lower(narrow(progid)) == "flexdmd.flexdmd") {
        Object* const device = newFlexDevice();
        if (!device) return CLASS_E_CLASSNOTAVAILABLE;
        *out = static_cast<IDispatch*>(device);
        return S_OK;
    }
    if (backglassServed && lower(narrow(progid)) == "b2s.server") {
        *out = static_cast<IDispatch*>(&backglassServer());
        return S_OK;
    }
    if (!ready || lower(narrow(progid)) != "scripting.filesystemobject") return CLASS_E_CLASSNOTAVAILABLE;
    *out = static_cast<IDispatch*>(&files);
    return S_OK;
}

// Whether the script itself starts games, leaving comments aside.
bool hasOwnGame(const std::string& script) {
    std::istringstream in(script);
    std::string line;
    while (std::getline(in, line)) {
        line = lower(line.substr(0, line.find('\'')));
        if (line.find("startgamekey") != std::string::npos || line.find("addcreditkey") != std::string::npos)
            return true;
    }
    return false;
}

// Whether the script hands the game over to a real machine's program. Many
// other tables name a "cGameName" too, only to file their settings under.
bool runsMachine(const std::string& script) {
    std::istringstream in(script);
    std::string line;
    while (std::getline(in, line)) {
        line = lower(line.substr(0, line.find('\'')));
        const size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        if (line.compare(first, 4, "sub ") == 0 || line.compare(first, 8, "private ") == 0) continue;
        if (line.find("loadvpm") != std::string::npos ||
            line.find("createobject(\"vpinmame.controller\")") != std::string::npos)
            return true;
    }
    return false;
}

// Inside "Sub Bumper1_Hit", Me means Bumper1. The engine only knows Me in
// classes, so put the item's name in its place.
std::string resolveMe(const std::string& script, const std::set<std::string>& items) {
    std::istringstream in(script);
    std::string line, out, owner;
    while (std::getline(in, line)) {
        std::vector<std::pair<size_t, std::string>> words;
        for (size_t i = 0; i < line.size();) {
            if (line[i] == '\'') break;
            if (line[i] == '"') {
                i = line.find('"', i + 1);
                if (i == std::string::npos) break;
                ++i;
            } else if (std::isalnum(static_cast<unsigned char>(line[i])) || line[i] == '_') {
                size_t end = i;
                while (end < line.size() &&
                       (std::isalnum(static_cast<unsigned char>(line[end])) || line[end] == '_'))
                    ++end;
                words.emplace_back(i, line.substr(i, end - i));
                i = end;
            } else {
                ++i;
            }
        }
        size_t shift = 0;
        for (size_t w = 0; w < words.size(); ++w) {
            const std::string word = lower(words[w].second);
            if (word == "sub" && w + 1 < words.size() && (w == 0 || lower(words[w - 1].second) != "exit")) {
                if (w > 0 && lower(words[w - 1].second) == "end") continue;
                const std::string name = words[w + 1].second;
                const size_t split = name.rfind('_');
                owner.clear();
                if (split != std::string::npos && items.count(lower(name.substr(0, split))))
                    owner = name.substr(0, split);
            } else if (word == "sub" && w > 0 && lower(words[w - 1].second) == "end") {
                owner.clear();
            } else if (word == "me" && !owner.empty()) {
                line.replace(words[w].first + shift, 2, owner);
                shift += owner.size() - 2;
            }
        }
        out += line + "\n";
    }
    return out;
}
}  // namespace

struct Game::Script : public IActiveScriptSite {
    // Virtual key codes handed to Table_KeyDown.
    static constexpr int kLeftKey = 42, kRightKey = 54, kPlungerKey = 28;
    static constexpr int kLeftMagnaKey = 29, kRightMagnaKey = 157;
    static constexpr int kStartKey = 2, kCoinKey = 6, kLeftTiltKey = 44, kRightTiltKey = 53, kCenterTiltKey = 57;

    struct Element {
        Object object;
        bool timerEnabled = false;
        int interval = 100;
        long due = 0;
        float light = 0;
        float brightness = 1;  // lamps fade through this and stay switched on
        float level = 0;       // how far a lamp has warmed up, 0 to 1
        float intensity = 1, fullIntensity = 1, fadeUp = 0, fadeDown = 0;  // lamps
        uint32_t color = 0, color2 = 0;  // lamps
        std::string text;   // text boxes
        double value = 0;   // reels
        bool visible = true, changed = false;
        std::string image;  // lower case
        float strength = 0;  // the most the script has given a flipper
        float interval_ = 125;  // ms a blinking lamp takes for each step
        std::string pattern;    // of its blinking
        // A model the script has moved: rotTra, then x, y, z and size.
        float pose[15] = {};
        unsigned moves = 0;
        float opacity = -1;       // a flasher's, percent; a model's glow below
        float glow = 0, glow0 = 0;  // BlendDisableLighting, now and as first set
        float frame = -1;         // of a model's animation
        std::string material;
    };

    const Table& table;
    Physics& physics;
    std::vector<std::unique_ptr<Element>> elements;  // one per table item
    Element tableElement;
    Object globals{false};
    std::map<std::string, IDispatch*> named;
    std::map<int, std::unique_ptr<Object>> ballObjects;
    std::map<std::string, DISPID> handlers;
    std::set<std::string> reported;
    IActiveScript* engine = nullptr;
    IActiveScriptParse* parser = nullptr;
    IDispatch* module = nullptr;
    int activeBall = 0, errors = 0;
    double musicVolume = 1;
    unsigned visibilityChanges = 0;
    std::map<std::string, float> materialOpacity;  // by lower-case name, once a script sets it
    std::vector<SoundRequest> sounds;
    std::map<std::string, std::string>* values = nullptr;  // what SaveValue keeps
    std::vector<TableOption> options;                      // what the table offers
    std::vector<size_t> lamps;                             // the elements that are lamps
    long now = 0;
    // Whether frames are being announced, and one is due its timers. Where none
    // are, as in tests, a frame is taken to be 16 ms.
    bool paced = false, frameDue = false;

    Script(const Table& t, Physics& p) : table(t), physics(p) {}
    ~Script() {
        if (module) module->Release();
        if (engine) {
            engine->Close();
            engine->Release();
        }
        if (parser) parser->Release();
    }

    // IActiveScriptSite
    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (IsEqualGUID(riid, IID_IUnknown) || IsEqualGUID(riid, IID_IActiveScriptSite)) {
            *out = static_cast<IActiveScriptSite*>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP GetLCID(LCID* lcid) override {
        *lcid = 0x409;
        return S_OK;
    }
    STDMETHODIMP GetItemInfo(LPCOLESTR name, DWORD mask, IUnknown** unknown, ITypeInfo** info) override {
        if (info) *info = nullptr;
        auto it = named.find(lower(narrow(name)));
        if (!(mask & SCRIPTINFO_IUNKNOWN) || !unknown || it == named.end()) return TYPE_E_ELEMENTNOTFOUND;
        *unknown = it->second;
        return S_OK;
    }
    STDMETHODIMP GetDocVersionString(BSTR*) override { return E_NOTIMPL; }
    STDMETHODIMP OnScriptTerminate(const VARIANT*, const EXCEPINFO*) override { return S_OK; }
    STDMETHODIMP OnStateChange(SCRIPTSTATE) override { return S_OK; }
    STDMETHODIMP OnEnterScript() override { return S_OK; }
    STDMETHODIMP OnLeaveScript() override { return S_OK; }
    STDMETHODIMP OnScriptError(IActiveScriptError* error) override {
        EXCEPINFO info{};
        DWORD context = 0;
        ULONG line = 0;
        LONG column = 0;
        error->GetExceptionInfo(&info);
        error->GetSourcePosition(&context, &line, &column);
        std::string text = "line " + std::to_string(line + 1) + ": " +
                           (info.bstrDescription ? narrow(info.bstrDescription) : "unknown error");
        BSTR source = nullptr;  // not every error knows its line
        if (SUCCEEDED(error->GetSourceLineText(&source)) && source) text += " in: " + narrow(source).substr(0, 200);
        SysFreeString(source);
        ++errors;
        if (reported.insert(text).second) std::fprintf(stderr, "script error, %s\n", text.c_str());
        SysFreeString(info.bstrDescription);
        SysFreeString(info.bstrSource);
        SysFreeString(info.bstrHelpFile);
        return S_OK;
    }

    Object* ballObject(int id) {
        auto& slot = ballObjects[id];
        if (slot) return slot.get();
        slot = std::make_unique<Object>();
        auto field = [this, id](Object& o, const char* name, std::function<float&(Ball&)> ref, float scale) {
            o.property(
                name,
                [this, id, ref, scale](VARIANT* out) {
                    Ball* b = physics.findBall(id);
                    setNumber(out, b ? ref(*b) / scale : 0);
                },
                [this, id, ref, scale](const VARIANT& v) {
                    if (Ball* b = physics.findBall(id)) ref(*b) = float(toNumber(v)) * scale;
                });
        };
        // Script velocities are VP units per 10 ms.
        field(*slot, "x", [](Ball& b) -> float& { return b.pos.x; }, 1);
        field(*slot, "y", [](Ball& b) -> float& { return b.pos.y; }, 1);
        field(*slot, "velx", [](Ball& b) -> float& { return b.vel.x; }, 100);
        field(*slot, "vely", [](Ball& b) -> float& { return b.vel.y; }, 100);
        // Angular momentum about the upright axis: a ball's inertia, 250, times
        // radians per 10 ms, against our speed at the surface in units a second.
        field(*slot, "angmomz", [](Ball& b) -> float& { return b.spin; }, 10);
        slot->property(  // upwards
            "velz",
            [this, id](VARIANT* out) {
                Ball* b = physics.findBall(id);
                setNumber(out, b ? b->vz / 100 : 0);
            },
            [this, id](const VARIANT& v) {
                Ball* b = physics.findBall(id);
                if (!b || b->ramp >= 0 || b->heldBy >= 0) return;
                b->vz = float(toNumber(v)) * 100;
                if (b->vz > 0) b->z = std::max(b->z, 0.01f);  // off the playfield
            });
        slot->property(  // the script's height is that of the centre
            "z",
            [this, id](VARIANT* out) {
                Ball* b = physics.findBall(id);
                setNumber(out, b ? b->z + Physics::kBallRadius : 0);
            },
            [this, id](const VARIANT& v) {
                if (Ball* b = physics.findBall(id)) b->z = std::max(0.f, float(toNumber(v)) - Physics::kBallRadius);
            });
        return slot.get();
    }

    static const char* typeName(ItemType type) {
        switch (type) {
            case ItemType::Wall: return "Wall";
            case ItemType::Flipper: return "Flipper";
            case ItemType::Timer: return "Timer";
            case ItemType::Plunger: return "Plunger";
            case ItemType::Bumper: return "Bumper";
            case ItemType::Trigger: return "Trigger";
            case ItemType::Light: return "Light";
            case ItemType::Kicker: return "Kicker";
            case ItemType::Decal: return "Decal";
            case ItemType::Gate: return "Gate";
            case ItemType::Spinner: return "Spinner";
            case ItemType::Ramp: return "Ramp";
            case ItemType::Reel: return "DispReel";
            case ItemType::Primitive: return "Primitive";
            case ItemType::Flasher: return "Flasher";
            case ItemType::Rubber: return "Rubber";
            case ItemType::HitTarget: return "HitTarget";
            default: return "Textbox";
        }
    }

    void setupElement(int index) {
        const Item& item = table.items[size_t(index)];
        Element& e = *elements[size_t(index)];
        Object& o = e.object;
        e.interval = item.timerInterval;
        e.timerEnabled = item.timerEnabled;
        e.due = std::max(1, e.interval);
        e.light = item.lightState;
        e.color = item.color;
        e.color2 = item.color2;
        e.interval_ = float(item.blinkInterval);
        e.pattern = item.blinkPattern;
        e.intensity = e.fullIntensity = item.intensity;
        e.fadeUp = item.fadeUp, e.fadeDown = item.fadeDown;
        e.opacity = item.alpha;
        if (item.type == ItemType::Primitive) e.color = 0xffffff;  // no tint
        e.material = item.material;
        for (int i = 0; i < 9; ++i) e.pose[i] = item.rotTra[i];
        if (item.type == ItemType::Flasher) e.pose[2] = item.rotation;
        e.pose[9] = item.center.x, e.pose[10] = item.center.y, e.pose[11] = item.z;
        for (int i = 0; i < 3; ++i) e.pose[12 + i] = item.size[i];

        o.setType(typeName(item.type));
        e.visible = item.visible;
        e.image = lower(item.image);
        o.property(
            "image", [&e](VARIANT* out) { setString(out, wide(e.image).c_str()); },
            [this, &e, &item](const VARIANT& v) {
                VARIANT s;
                VariantInit(&s);
                if (SUCCEEDED(VariantChangeType(&s, const_cast<VARIANT*>(&v), 0, VT_BSTR)))
                    e.image = lower(narrow(V_BSTR(&s)));
                VariantClear(&s);
                if (!e.changed && e.image != lower(item.image)) {
                    e.changed = true;
                    ++visibilityChanges;
                }
            });
        o.property(
            "visible", [&e](VARIANT* out) { setBool(out, e.visible); },
            [this, &e, &item](const VARIANT& v) {
                e.visible = toNumber(v) != 0;
                if (!e.changed && e.visible != item.visible) {
                    e.changed = true;
                    ++visibilityChanges;
                }
            });
        o.property("name", [&item](VARIANT* out) { setString(out, wide(item.name).c_str()); });

        o.property("x", [&item](VARIANT* out) { setNumber(out, item.center.x); });
        o.property("y", [&item](VARIANT* out) { setNumber(out, item.center.y); });
        o.property(
            "timerenabled", [&e](VARIANT* out) { setBool(out, e.timerEnabled); },
            [this, &e](const VARIANT& v) {
                const bool on = toNumber(v) != 0;
                if (on && !e.timerEnabled) e.due = now + std::max(1, e.interval);
                e.timerEnabled = on;
            });
        o.property(
            "timerinterval", [&e](VARIANT* out) { setLong(out, e.interval); },
            [this, &e](const VARIANT& v) {
                e.interval = int(toNumber(v));
                e.due = now + std::max(1, e.interval);
            });
        if (item.type == ItemType::Timer) {  // for timer objects these are the same thing
            o.member("enabled") = o.member("timerenabled");
            o.member("interval") = o.member("timerinterval");
        }

        switch (item.type) {
            case ItemType::Flipper:
                o.method("rotatetoend", [this, index](const Args&, VARIANT*) { physics.setFlipper(index, true); });
                o.method("rotatetostart", [this, index](const Args&, VARIANT*) { physics.setFlipper(index, false); });
                o.property("startangle", [&item](VARIANT* out) { setNumber(out, item.startAngle); });
                o.property("length", [&item](VARIANT* out) { setNumber(out, item.length); });
                // Settings of VPinball's flipper that table scripts read back.
                // Settings of VPinball's flipper, which scripts tune as they play.
                for (const auto& [name, start] : {std::pair<const char*, float Flipper::*>{"return", &Flipper::returnStrength},
                                                   {"rampup", &Flipper::rampUp},
                                                   {"endangle", &Flipper::up},
                                                   {"mass", &Flipper::mass},
                                                   {"elasticity", &Flipper::elasticity},
                                                   {"elasticityfalloff", &Flipper::falloff},
                                                   {"friction", &Flipper::friction},
                                                   {"eostorque", &Flipper::torqueDamping},
                                                   {"eostorqueangle", &Flipper::dampingAngle}})
                    o.property(
                        name,
                        [this, index, start = start](VARIANT* out) {
                            for (const Flipper& f : physics.flippers())
                                if (f.item == index) setNumber(out, f.*start);
                        },
                        [this, index, name = std::string(name)](const VARIANT& v) {
                            physics.tuneFlipper(index, name, float(toNumber(v)));
                        });
                o.property(
                    "strength", [&e, &item](VARIANT* out) { setNumber(out, e.strength > 0 ? e.strength : item.strength); },
                    // Scripts lower it for the start of a stroke; the full value is what counts.
                    [this, &e, index](const VARIANT& v) {
                        e.strength = std::max(e.strength, float(toNumber(v)));
                        physics.setFlipperStrength(index, e.strength);
                    });
                o.property("currentangle", [this, index](VARIANT* out) {
                    for (const Flipper& f : physics.flippers())
                        if (f.item == index) setNumber(out, f.angle);
                });
                for (const auto& [name, at] : {std::pair<const char*, int>{"x", 9}, {"y", 10}})
                    o.property(
                        name, [&e, at = at](VARIANT* out) { setNumber(out, e.pose[at]); },
                        [this, &e, index, at = at](const VARIANT& v) {
                            e.pose[at] = float(toNumber(v));
                            physics.moveFlipper(index, {e.pose[9], e.pose[10]});
                        });
                break;
            case ItemType::Plunger:
                // Where the rod is: 25 pulled right back, its park position at rest.
                o.property("position", [this, &item](VARIANT* out) {
                    const float travel = physics.plungerDrawnPull(0);
                    setNumber(out, 25 * (item.parkPosition + travel * (1 - item.parkPosition)));
                });
                o.method("pullback", [this](const Args&, VARIANT*) { physics.setPlunger(true); });
                o.method("pullbackandretract", [this](const Args&, VARIANT*) { physics.setPlunger(true); });
                o.method("fire", [this](const Args&, VARIANT*) { physics.firePlunger(); });
                o.method("createball", [this, index](const Args&, VARIANT* out) { newBall(index, out); });
                o.property(
                    "firespeed", [&item](VARIANT* out) { setNumber(out, item.fireSpeed); },
                    [this](const VARIANT& v) { physics.setFireSpeed(float(toNumber(v))); });
                o.property(
                    "mechstrength", [this](VARIANT* out) { setNumber(out, physics.momentum()); },
                    [this](const VARIANT& v) { physics.setMomentum(float(toNumber(v))); });
                o.property(
                    "pullspeed", [this](VARIANT* out) { setNumber(out, physics.pullSpeed()); },
                    [this](const VARIANT& v) { physics.setPullSpeed(float(toNumber(v))); });
                break;
            case ItemType::Bumper:
                o.property(
                    "force", [&item](VARIANT* out) { setNumber(out, item.force); },
                    [this, index](const VARIANT& v) { physics.setBumperForce(index, float(toNumber(v))); });
                o.property(
                    "threshold", [&item](VARIANT* out) { setNumber(out, item.hitThreshold); },
                    [this, index](const VARIANT& v) { physics.setThreshold(index, float(toNumber(v))); });
                break;
            case ItemType::Gate:
            case ItemType::Spinner:
                o.property("currentangle",
                           [this, index](VARIANT* out) { setNumber(out, physics.swingAngle(index)); });
                if (item.type == ItemType::Gate) {
                    o.property(
                        "open", [this, index](VARIANT* out) { setBool(out, physics.open(index)); },
                        [this, index](const VARIANT& v) { physics.setOpen(index, toNumber(v) != 0); });
                    o.property(
                        "collidable", [this, index](VARIANT* out) { setBool(out, physics.collidable(index)); },
                        [this, index](const VARIANT& v) { physics.setCollidable(index, toNumber(v) != 0); });
                }
                break;
            case ItemType::Flasher:
                o.property(
                    "opacity", [&e](VARIANT* out) { setNumber(out, e.opacity); },
                    [&e](const VARIANT& v) { e.opacity = float(toNumber(v)); });
                o.property(
                    "color", [&e](VARIANT* out) { setLong(out, int(e.color)); },
                    [&e](const VARIANT& v) { e.color = uint32_t(toNumber(v)); });
                o.property(
                    "intensityscale", [&e](VARIANT* out) { setNumber(out, e.brightness); },
                    [&e](const VARIANT& v) { e.brightness = float(toNumber(v)); });
                o.member("imagea") = o.member("image");
                for (const auto& [name, at] : {std::pair<const char*, int>{"rotx", 0}, {"roty", 1}, {"rotz", 2}})
                    o.property(
                        name, [&e, at = at](VARIANT* out) { setNumber(out, e.pose[at]); },
                        [&e, at = at](const VARIANT& v) { e.pose[at] = float(toNumber(v)); });
                for (const auto& [name, at] : {std::pair<const char*, int>{"x", 9}, {"y", 10}, {"height", 11}})
                    o.property(
                        name, [&e, at = at](VARIANT* out) { setNumber(out, e.pose[at]); },
                        [&e, at = at](const VARIANT& v) { e.pose[at] = float(toNumber(v)); });
                break;
            case ItemType::Primitive: {
                o.property(
                    "material", [&e](VARIANT* out) { setString(out, wide(e.material).c_str()); },
                    [&e](const VARIANT& v) {
                        VARIANT s;
                        VariantInit(&s);
                        if (SUCCEEDED(VariantChangeType(&s, const_cast<VARIANT*>(&v), 0, VT_BSTR)))
                            e.material = narrow(V_BSTR(&s));
                        VariantClear(&s);
                    });
                o.property(
                    "color", [&e](VARIANT* out) { setLong(out, int(e.color)); },
                    [&e](const VARIANT& v) { e.color = uint32_t(toNumber(v)); });
                o.property(
                    "opacity", [&e](VARIANT* out) { setNumber(out, e.opacity); },
                    [&e](const VARIANT& v) { e.opacity = float(toNumber(v)); });
                o.property(
                    "blenddisablelighting", [&e](VARIANT* out) { setNumber(out, e.glow); },
                    [&e](const VARIANT& v) { e.glow = float(toNumber(v)); });
                o.method("showframe", [&e](const Args& a, VARIANT*) {
                    if (a.empty()) return;
                    const float to = float(toNumber(a[0]));
                    if (std::fabs(to - e.frame) < 0.05f) return;
                    e.frame = to;
                    ++e.moves;
                });
                static const char* const names[15] = {"rotx", "roty", "rotz", "transx", "transy", "transz",
                                                      "objrotx", "objroty", "objrotz", "x", "y", "z",
                                                      "size_x", "size_y", "size_z"};
                for (int i = 0; i < 15; ++i)
                    o.property(
                        names[i], [&e, i](VARIANT* out) { setNumber(out, e.pose[i]); },
                        [this, &e, i](const VARIANT& v) {
                            const float to = float(toNumber(v));
                            if (std::fabs(to - e.pose[i]) < 0.05f) return;
                            e.pose[i] = to;
                            ++e.moves;
                        });
                // The editor's numbering of the first nine, which scripts use too.
                for (int i = 0; i < 9; ++i) o.member("rotandtra" + std::to_string(i)) = o.member(names[i]);
                break;
            }
            case ItemType::Kicker:
                o.method("createball", [this, index](const Args&, VARIANT* out) { newBall(index, out); });
                o.method("createsizedball", [this, index](const Args&, VARIANT* out) { newBall(index, out); });
                o.method("createsizedballwithmass", [this, index](const Args&, VARIANT* out) { newBall(index, out); });
                o.method("destroyball", [this, index](const Args&, VARIANT*) { physics.destroyBall(index); });
                o.method("kick", [this, index](const Args& a, VARIANT*) {
                    if (a.size() < 2) return;
                    // An incline is in radians; a few scripts give degrees.
                    float incline = a.size() >= 3 ? float(toNumber(a[2])) : 0;
                    if (incline > 1.6f) incline *= 3.14159265f / 180;
                    physics.kick(index, float(toNumber(a[0])), float(toNumber(a[1])),
                                 std::clamp(incline, 0.f, 1.55f));
                });
                o.property(
                    "enabled", [this, index](VARIANT* out) { setBool(out, physics.enabled(index)); },
                    [this, index](const VARIANT& v) { physics.setEnabled(index, toNumber(v) != 0); });
                o.property("ballcntover", [this, index](VARIANT* out) { setLong(out, physics.ballCount(index)); });
                o.property("ballcount", [this, index](VARIANT* out) { setLong(out, physics.ballCount(index)); });
                break;
            case ItemType::Trigger:
                o.property("ballcntover", [this, index](VARIANT* out) { setLong(out, physics.ballCount(index)); });
                break;
            case ItemType::TextBox:
                o.property(
                    "text", [&e](VARIANT* out) { setString(out, wide(e.text).c_str()); },
                    [&e](const VARIANT& v) {
                        VARIANT s;
                        VariantInit(&s);
                        if (SUCCEEDED(VariantChangeType(&s, const_cast<VARIANT*>(&v), 0, VT_BSTR)))
                            e.text = narrow(V_BSTR(&s));
                        VariantClear(&s);
                    });
                break;
            case ItemType::Reel:
                o.method("setvalue", [&e](const Args& a, VARIANT*) {
                    if (!a.empty()) e.value = toNumber(a[0]);
                });
                o.method("addvalue", [&e](const Args& a, VARIANT*) {
                    if (!a.empty()) e.value += toNumber(a[0]);
                });
                o.method("resettozero", [&e](const Args&, VARIANT*) { e.value = 0; });
                o.property(
                    "value", [&e](VARIANT* out) { setNumber(out, e.value); },
                    [&e](const VARIANT& v) { e.value = toNumber(v); });
                break;
            case ItemType::Light:
                for (const auto& [name, at] : {std::pair<const char*, int>{"x", 9}, {"y", 10}})
                    o.property(
                        name, [&e, at = at](VARIANT* out) { setNumber(out, e.pose[at]); },
                        [&e, at = at](const VARIANT& v) { e.pose[at] = float(toNumber(v)); });
                // How bright it is this moment, part way through fading or not.
                o.property("getinplayintensity", [this, &e](VARIANT* out) {
                    const float to = powered(e) ? 1.f : 0.f;
                    const float level = (to > e.level ? e.fadeUp : e.fadeDown) > 0 ? e.level : to;
                    setNumber(out, level * e.intensity);
                });
                o.property(
                    "color", [&e](VARIANT* out) { setLong(out, int(e.color)); },
                    [&e](const VARIANT& v) { e.color = uint32_t(toNumber(v)); });
                o.property(
                    "colorfull", [&e](VARIANT* out) { setLong(out, int(e.color2)); },
                    [&e](const VARIANT& v) { e.color2 = uint32_t(toNumber(v)); });
                o.property(
                    "blinkpattern", [&e](VARIANT* out) { setString(out, wide(e.pattern).c_str()); },
                    [&e](const VARIANT& v) {
                        VARIANT s;
                        VariantInit(&s);
                        if (SUCCEEDED(VariantChangeType(&s, const_cast<VARIANT*>(&v), 0, VT_BSTR)))
                            e.pattern = narrow(V_BSTR(&s));
                        VariantClear(&s);
                    });
                o.property(
                    "blinkinterval", [&e](VARIANT* out) { setNumber(out, e.interval_); },
                    [&e](const VARIANT& v) { e.interval_ = float(toNumber(v)); });
                o.property(
                    "state", [&e](VARIANT* out) { setNumber(out, e.light); },
                    [&e](const VARIANT& v) { e.light = float(toNumber(v)); });
                o.property(
                    "intensityscale", [&e](VARIANT* out) { setNumber(out, e.brightness); },
                    [&e](const VARIANT& v) { e.brightness = float(toNumber(v)); });
                o.property(
                    "intensity", [&e](VARIANT* out) { setNumber(out, e.intensity); },
                    [&e](const VARIANT& v) { e.intensity = float(toNumber(v)); });
                o.property(
                    "fadespeedup", [&e](VARIANT* out) { setNumber(out, e.fadeUp); },
                    [&e](const VARIANT& v) { e.fadeUp = float(toNumber(v)); });
                o.property(
                    "fadespeeddown", [&e](VARIANT* out) { setNumber(out, e.fadeDown); },
                    [&e](const VARIANT& v) { e.fadeDown = float(toNumber(v)); });
                break;
            case ItemType::Wall:
            case ItemType::HitTarget:
                o.property(
                    "isdropped", [this, index](VARIANT* out) { setBool(out, physics.dropped(index)); },
                    [this, index](const VARIANT& v) { physics.setDropped(index, toNumber(v) != 0); });
                if (item.type == ItemType::Wall) {
                    o.property(
                        "disabled", [this, index](VARIANT* out) { setBool(out, physics.kickOff(index)); },
                        [this, index](const VARIANT& v) { physics.setKickOff(index, toNumber(v) != 0); });
                    o.property(
                        "slingshotthreshold", [&item](VARIANT* out) { setNumber(out, item.slingThreshold); },
                        [this, index](const VARIANT& v) { physics.setThreshold(index, float(toNumber(v))); });
                }
                break;
            default: break;
        }
        if (item.type == ItemType::Wall || item.type == ItemType::Ramp || item.type == ItemType::Rubber ||
            item.type == ItemType::Primitive || item.type == ItemType::HitTarget)
            o.property(
                "collidable", [this, index](VARIANT* out) { setBool(out, physics.collidable(index)); },
                [this, index](const VARIANT& v) { physics.setCollidable(index, toNumber(v) != 0); });
    }

    void newBall(int item, VARIANT* out) {
        V_VT(out) = VT_DISPATCH;
        V_DISPATCH(out) = ballObject(physics.createBall(item));
    }

    void sound(const Args& a, bool stop) {
        // PlaySound name, loops, volume, pan, randompitch, pitch, reuse, restart
        SoundRequest r;
        VARIANT text;
        VariantInit(&text);
        if (!a.empty() && SUCCEEDED(VariantChangeType(&text, const_cast<VARIANT*>(&a[0]), 0, VT_BSTR)))
            r.name = lower(narrow(V_BSTR(&text)));
        VariantClear(&text);
        const auto number = [&](size_t i, double fallback) { return i < a.size() ? toNumber(a[i]) : fallback; };
        r.stop = stop;
        r.loops = int(number(1, 0));
        r.volume = std::clamp(float(number(2, 1)), 0.f, 1.f);
        r.pan = std::clamp(float(number(3, 0)), -1.f, 1.f);
        r.randomPitch = std::clamp(float(number(4, 0)), 0.f, 1.f);
        r.pitch = float(number(5, 0));
        r.reuse = number(6, 0) != 0;
        r.restart = number(7, 0) != 0;
        if (!r.name.empty() && sounds.size() < 256) sounds.push_back(std::move(r));
    }

    // PlayMusic name, volume; EndMusic; MusicVolume = x
    void music(const std::string& name, double volume, bool stop) {
        SoundRequest r;
        r.music = true;
        r.name = name;
        r.stop = stop;
        r.volume = std::clamp(float(volume), 0.f, 1.f);
        if (sounds.size() < 256) sounds.push_back(std::move(r));
    }

    void setupGlobals() {
        globals.constant("leftflipperkey", kLeftKey);
        globals.constant("rightflipperkey", kRightKey);
        globals.constant("plungerkey", kPlungerKey);
        globals.constant("leftmagnasave", kLeftMagnaKey);
        globals.constant("rightmagnasave", kRightMagnaKey);
        globals.constant("lefttiltkey", kLeftTiltKey);
        globals.constant("righttiltkey", kRightTiltKey);
        globals.constant("centertiltkey", kCenterTiltKey);
        globals.constant("startgamekey", kStartKey);
        globals.constant("lockbarkey", 31);  // the button on a cabinet's front rail
        globals.constant("stagedleftflipperkey", 219);
        globals.constant("stagedrightflipperkey", 220);
        globals.constant("nightday", 50);  // the room brightness, 0 to 100
        globals.constant("addcreditkey2", 4);
        globals.constant("addcreditkey", kCoinKey);
        globals.constant("mechanicaltilt", 20);
        globals.constant("renderingmode", 0);  // a plain desktop screen, not VR
        if (!romGame.empty()) {  // controller.vbs and core.vbs ask what runs them
            globals.constant("vpbuildversion", 10800);
            globals.constant("getplayerhwnd", 0);
            // The key codes VPinball has bound to its actions, such as coin (9).
            globals.method("vpxactionkey", [](const Args& a, VARIANT* out) {
                const int action = number(a, 0);
                setLong(out, action == 9 ? kCoinKey : 1000 + action);
            });
        }
        // Things that only affect Visual Pinball's 3D look.
        globals.property(
            "disablestaticprerendering", [](VARIANT* out) { setBool(out, false); }, [](const VARIANT&) {});
        // A material's opacity, which scripts fade to light parts up: the name,
        // then the opacity eighth and whether it applies thirteenth.
        globals.method("updatematerial", [this](const Args& a, VARIANT*) {
            if (a.size() < 13 || toNumber(a[12]) == 0) return;
            VARIANT s;
            VariantInit(&s);
            if (SUCCEEDED(VariantChangeType(&s, const_cast<VARIANT*>(&a[0]), 0, VT_BSTR)))
                materialOpacity[lower(narrow(V_BSTR(&s)))] = std::clamp(float(toNumber(a[7])), 0.f, 1.f);
            VariantClear(&s);
        });
        for (const char* quiet : {"updatematerialphysics", "getmaterial", "getmaterialphysics"})
            globals.method(quiet, [](const Args&, VARIANT*) {});
        globals.method("materialcolor", [](const Args&, VARIANT*) {});
        globals.method("nudgesensorstatus", [](const Args&, VARIANT*) {});  // no accelerometer
        globals.constant("showdt", 1);  // table settings are also visible on their own
        for (const char* folder : {"userdirectory", "tablesdirectory", "scriptsdirectory"})
            globals.property(folder, [](VARIANT* out) { setString(out, L""); });
        globals.method("playsound", [this](const Args& a, VARIANT*) { sound(a, false); });
        globals.method("stopsound", [this](const Args& a, VARIANT*) { sound(a, true); });
        globals.method("playmusic", [this](const Args& a, VARIANT*) {
            VARIANT text;
            VariantInit(&text);
            if (!a.empty() && SUCCEEDED(VariantChangeType(&text, const_cast<VARIANT*>(&a[0]), 0, VT_BSTR)) &&
                V_BSTR(&text))
                music(narrow(V_BSTR(&text)), a.size() > 1 ? toNumber(a[1]) : 1, false);
            VariantClear(&text);
        });
        globals.method("endmusic", [this](const Args&, VARIANT*) { music("", 0, true); });
        globals.property(
            "musicvolume", [this](VARIANT* out) { setNumber(out, musicVolume); },
            [this](const VARIANT& v) { music("", musicVolume = toNumber(v), false); });
        // SaveValue(table, name, value) and LoadValue(table, name).
        globals.method("savevalue", [this](const Args& a, VARIANT*) {
            const std::string value = argument(a, 2);
            if (values && a.size() > 2 && value.size() <= 4096 && values->size() < 1000)
                (*values)[lower(argument(a, 0) + "/" + argument(a, 1))] = value;
        });
        globals.method("loadvalue", [this](const Args& a, VARIANT* out) {
            std::string value;
            if (values) {
                const auto found = values->find(lower(argument(a, 0) + "/" + argument(a, 1)));
                if (found != values->end()) value = found->second;
            }
            setString(out, widened(value).c_str());
        });
        globals.method("gettextfile", [this](const Args& a, VARIANT* out) {
            VARIANT s;
            VariantInit(&s);
            std::string name;
            if (!a.empty() && SUCCEEDED(VariantChangeType(&s, const_cast<VARIANT*>(&a[0]), 0, VT_BSTR)))
                name = narrow(V_BSTR(&s));
            VariantClear(&s);
            std::string text = readScript(name, table.directory);
            // Enough of controller.vbs for tables without cabinet hardware.
            if (text.empty() && lower(name) == "controller.vbs") {
                text = kControllerStandIn;
                // With a backglass to show, loading an original table's cabinet
                // support connects it, as the real helper script does.
                if (backglassServed) {
                    const std::string empty = "Sub LoadEM\nEnd Sub";
                    text.replace(text.find(empty), empty.size(),
                                 "Sub LoadEM\n  B2SOn = True\n  Set Controller = CreateObject(\"B2S.Server\")\nEnd Sub");
                }
            }
            if (text.empty() && reported.insert("missing " + name).second)
                std::fprintf(stderr, "helper script %s not found (see tools/get-scripts.sh)\n", name.c_str());
            setString(out, wide(text).c_str());
        });
        globals.method("msgbox", [](const Args& a, VARIANT* out) {
            VARIANT s;
            VariantInit(&s);
            if (!a.empty() && SUCCEEDED(VariantChangeType(&s, const_cast<VARIANT*>(&a[0]), 0, VT_BSTR)))
                std::fprintf(stderr, "table says: %s\n", narrow(V_BSTR(&s)).c_str());
            VariantClear(&s);
            setLong(out, 1);
        });
        globals.method("nudge", [this](const Args& a, VARIANT*) {
            if (a.size() >= 2) physics.nudge(float(toNumber(a[0])), float(toNumber(a[1])));
        });
        globals.property("gametime", [this](VARIANT* out) { setLong(out, now); });
        globals.property("activeball", [this](VARIANT* out) {
            V_VT(out) = VT_DISPATCH;
            V_DISPATCH(out) = ballObject(activeBall);
        });
        globals.method("getballs", [this](const Args&, VARIANT* out) {
            const auto& balls = physics.balls();
            SAFEARRAY* array = SafeArrayCreateVector(VT_VARIANT, 0, ULONG(balls.size()));
            for (LONG i = 0; i < LONG(balls.size()); ++i) {
                VARIANT v;
                V_VT(&v) = VT_DISPATCH;
                V_DISPATCH(&v) = ballObject(balls[size_t(i)].id);
                SafeArrayPutElement(array, &i, &v);
            }
            V_VT(out) = VT_ARRAY | VT_VARIANT;
            V_ARRAY(out) = array;
        });
    }

    bool parse(const std::string& code) {
        EXCEPINFO info{};
        return SUCCEEDED(parser->ParseScriptText(wide(code).c_str(), nullptr, nullptr, nullptr, 0, 0,
                                                 SCRIPTTEXT_ISVISIBLE, nullptr, &info));
    }

    bool start() {
        static const bool initialised = [] {
            memory = {};  // one table cannot see what another wrote
            libwinevbs_callbacks_t callbacks{};
            callbacks.create_object = createStandIn;
            libwinevbs_init(&callbacks);
            return true;
        }();
        (void)initialised;

        setupGlobals();
        named["vxglobals"] = &globals;
        std::set<std::string> names;
        for (int i = 0; i < int(table.items.size()); ++i) {
            elements.push_back(std::make_unique<Element>());
            setupElement(i);
            if (table.items[size_t(i)].type == ItemType::Light) lamps.push_back(size_t(i));
            const std::string name = lower(table.items[size_t(i)].name);
            if (isIdentifier(name) && named.emplace(name, &elements.back()->object).second) names.insert(name);
        }
        Object& t = tableElement.object;
        t.constant("showdt", 1);  // ask the table to use its on-screen score displays
        t.constant("width", table.right - table.left);
        t.constant("height", table.bottom - table.top);
        t.preset("showdt", -1);
        // Option(name, min, max, step, default, unit, names): declares a setting
        // and gives what the player chose.
        t.method("option", [this](const Args& a, VARIANT* out) {
            if (a.size() < 5 || options.size() > 200) return;
            TableOption o;
            o.name = argument(a, 0).substr(0, 60);
            o.min = float(toNumber(a[1]));
            o.max = std::max(o.min, float(toNumber(a[2])));
            o.step = float(toNumber(a[3]));
            if (!(o.step > 0)) o.step = 1;
            o.value = float(toNumber(a[4]));
            o.unit = a.size() > 5 ? number(a, 5) : 0;
            if (a.size() > 6) o.literals = strings(a[6]);
            if (values) {
                const auto kept = values->find("option/" + lower(o.name));
                if (kept != values->end()) o.value = float(std::atof(kept->second.c_str()));
            }
            o.value = std::clamp(o.value, o.min, o.max);
            const auto same = std::find_if(options.begin(), options.end(),
                                           [&o](const TableOption& other) { return other.name == o.name; });
            if (same == options.end()) options.push_back(o);
            else *same = o;
            setNumber(out, o.value);
        });
        if (named.emplace(lower(table.name), &t).second) names.insert(lower(table.name));

        if (FAILED(CoCreateInstance(kVBScript, nullptr, CLSCTX_INPROC_SERVER, IID_IActiveScriptParse,
                                    reinterpret_cast<void**>(&parser))) ||
            FAILED(parser->QueryInterface(IID_IActiveScript, reinterpret_cast<void**>(&engine))))
            return false;
        engine->SetScriptSite(this);
        parser->InitNew();
        engine->AddNamedItem(L"vxglobals", SCRIPTITEM_ISVISIBLE | SCRIPTITEM_GLOBALMEMBERS);
        for (const auto& [name, object] : named)
            if (name != "vxglobals") engine->AddNamedItem(wide(name).c_str(), SCRIPTITEM_ISVISIBLE);
        engine->SetScriptState(SCRIPTSTATE_STARTED);

        // Collections become arrays, which is enough for "For Each".
        for (const Collection& c : table.collections) {
            std::string list;
            for (const std::string& item : c.items)
                if (names.count(lower(item))) list += (list.empty() ? "" : ",") + item;
            if (isIdentifier(c.name) && !names.count(lower(c.name)))
                parse("Dim " + c.name + "\n" + c.name + " = Array(" + list + ")\n");
        }
        // Every table object, for scripts that search through them.
        if (lower(table.script).find("getelements") != std::string::npos) {
            std::string all = "Function GetElements()\nDim a(), n\nReDim a(" + std::to_string(table.items.size()) + ")\nn = 0\n";
            for (const Item& item : table.items)
                if (names.count(lower(item.name))) all += "Set a(n) = " + item.name + ": n = n + 1\n";
            parse(all + "ReDim Preserve a(n - 1)\nGetElements = a\nEnd Function\n");
        }
        const bool ok = parse(resolveMe(table.script, names));
        engine->GetScriptDispatch(nullptr, &module);
        if (!ok || !module) return false;

        fire(table.name + "_Init");
        for (const Item& item : table.items) fire(item.name + "_Init");
        // Then the table puts its options into effect, as when a player opens them.
        const int opening = 0;
        fire(table.name + "_OptionEvent", &opening);
        return true;
    }

    // Calls a Sub if the script defines it.
    void fire(const std::string& name, const int* argument = nullptr) {
        if (!module) return;
        auto found = handlers.find(name);
        if (found == handlers.end()) {
            std::wstring w = wide(name);
            LPOLESTR text = w.data();
            DISPID id = DISPID_UNKNOWN;
            if (FAILED(module->GetIDsOfNames(IID_NULL, &text, 1, 0, &id))) id = DISPID_UNKNOWN;
            found = handlers.emplace(name, id).first;
        }
        if (found->second == DISPID_UNKNOWN) return;
        VARIANT value;
        VariantInit(&value);
        if (argument) setLong(&value, *argument);
        DISPPARAMS params{argument ? &value : nullptr, nullptr, argument ? 1u : 0u, 0};
        EXCEPINFO info{};
        module->Invoke(found->second, IID_NULL, 0, DISPATCH_METHOD, &params, nullptr, &info, nullptr);
    }

    void dispatch(const Event& event) {
        const Item& item = table.items[size_t(event.item)];
        activeBall = event.ball;
        static const char* suffix[] = {"_Hit", "_Unhit", "_Slingshot", "_Spin"};
        fire(item.name + suffix[event.type]);
        if (event.type != Event::Hit) return;
        for (const Collection& c : table.collections) {
            if (!c.fireEvents) continue;
            auto it = std::find(c.items.begin(), c.items.end(), item.name);
            if (it == c.items.end()) continue;
            const int index = int(it - c.items.begin());
            fire(c.name + "_Hit", &index);
        }
    }

    // Whether a lamp has its power on now, its blinking counted.
    bool powered(const Element& e) const {
        if (e.light == 0) return false;
        if (e.light != 2 || e.pattern.empty()) return true;  // 2 blinks
        const long step = now / std::max(1L, long(e.interval_));
        return e.pattern[size_t(step) % e.pattern.size()] != '0';
    }

    void tick() {
        ++now;
        for (const size_t i : lamps) {  // a filament takes a moment to glow and to go out
            Element& e = *elements[i];
            const float to = powered(e) ? 1.f : 0.f;
            if (e.level == to) continue;
            const float speed = to > e.level ? e.fadeUp : e.fadeDown;
            const float step = speed > 0 && e.fullIntensity > 0 ? std::max(speed / e.fullIntensity, 0.001f) : 1.f;
            e.level = to > e.level ? std::min(to, e.level + step) : std::max(to, e.level - step);
        }
        for (size_t i = 0; i < elements.size(); ++i) {
            Element& e = *elements[i];
            if (!e.timerEnabled || now < e.due) continue;
            // -1 means once per displayed frame: on a slow machine that is far
            // fewer times than every 16 ms, and these are often the costly ones.
            if (e.interval == -1 && paced && !frameDue) continue;
            e.due = now + (e.interval > 0 ? e.interval : e.interval == -1 && paced ? 10 : 16);
            fire(table.items[i].name + "_Timer");
        }
        frameDue = false;
    }
};

Game::Game(const Table& table, bool useScript, std::string saveFile, bool backglass)
    : table_(table), saveFile_(std::move(saveFile)) {
    if (!saveFile_.empty()) save_.load(saveFile_);
    saved_ = save_.text();
    memory = {};
    memory.content = save_.files;
    const bool scripted = useScript && table.script.find_first_not_of(" \t\r\n") != std::string::npos;
    physics_ = std::make_unique<Physics>(table, scripted);
    if (!scripted) return;
    // A machine's table has no game without its ROM: its script waits for the
    // machine to serve balls and work the flippers. Do without the script then.
    const std::string machine = runsMachine(table.script) ? romName(table.script) : std::string();
    if (!machine.empty() && !rom::available(machine)) {
        missing_ = "NO ROM: " + machine + ".ZIP";
        std::fprintf(stderr, "%s; playing with basic rules\n", missing_.c_str());
        rom::stop();
        physics_ = std::make_unique<Physics>(table);
        return;
    }
    backglassState = backglass ? &backglass_ : nullptr;
    houseRules_ = !hasOwnGame(table.script);
    glf_ = lower(table.script).find("glf_gamestarted") != std::string::npos;
    rom::stop();
    romStarted = false;
    romWanted.clear();
    romGame = romName(table.script);
    flex = {};  // the last game's scripts are gone
    backglassServed = backglass && !rom::available(romGame) && lower(table.script).find("loadvpm") == std::string::npos;
    if (!rom::available(romGame)) romGame.clear();
    script_ = std::make_unique<Script>(table, *physics_);
    script_->values = &save_.values;
    const bool loaded = script_->start();
    if (romStarted) houseRules_ = false;  // the machine keeps the rules
    // Likewise a ROM that did not start, for lack of some of its files.
    if (loaded && !machine.empty() && !romStarted) {
        missing_ = "ROM INCOMPLETE: " + machine;
        std::fprintf(stderr, "%s; playing with basic rules\n", missing_.c_str());
        rom::stop();
    }
    if (!loaded || !missing_.empty()) {
        if (!loaded) std::fprintf(stderr, "the table script failed to load; playing without it\n");
        script_.reset();
        physics_ = std::make_unique<Physics>(table);
        houseRules_ = true;
    }
}

Game::~Game() {
    if (!saveFile_.empty()) {
        if (script_) script_->fire(table_.name + "_Exit");  // where many tables save
        persist();
    }
    backglassState = nullptr;
    backglassServed = false;
    rom::stop();
}

// Writes the file if what it should hold has changed.
void Game::persist() {
    if (saveFile_.empty()) return;
    if (script_) {
        // High scores and settings are text; the rest a table writes is its
        // working files and logs.
        for (const auto& [name, content] : memory.content) {
            const std::string end = name.size() > 4 ? name.substr(name.size() - 4) : std::string();
            if ((end == ".txt" || end == ".ini") && !content.empty() && content.size() <= Save::kLargest)
                save_.files[name] = content;
        }
    }
    const std::string text = save_.text();
    if (text == saved_) return;
    if (Save::store(saveFile_, text)) saved_ = text;
    else std::fprintf(stderr, "cannot save to %s\n", saveFile_.c_str());
}

void Game::step() {
    if (++stepped_ % 5000 == 0) persist();
    const size_t sounded = scriptSounds();
    const int drained = physics_->drains(), created = physics_->created();
    // A machine's score digits go to its backglass, numbered as the server does.
    if (backglassState == &backglass_ && stepped_ % 20 == 0 && rom::running()) {
        const auto digits = rom::segments();
        for (size_t i = 0; i < digits.size() && i < 128; ++i) {
            const uint32_t bits = digits[i];
            // Its middle bar is both halves of ours, and its upright middle
            // bars are ours too: a to f, the left half, dot, ..., right half.
            backglass_.leds[int(i) + 1] = (bits & 0xff) | (bits & 0x40 ? 0x800u : 0u) |
                                          (bits & 0x100 ? 0x200u : 0u) | (bits & 0x200 ? 0x2000u : 0u);
        }
    }
    physics_->step();
    const auto events = physics_->takeEvents();
    ++time_;
    for (const Event& e : events)
        if (e.type == Event::Hit && table_.items[size_t(e.item)].type == ItemType::Bumper) struck_[e.item] = time_;
    if (houseRules_ && !over())
        for (const Event& e : events) award(e);
    if (!script_) {
        ++clock_;
        flashUntil_.resize(table_.items.size(), 0);
        for (const Event& e : events)  // the lamps around whatever was struck
            for (size_t i = 0; i < table_.items.size(); ++i) {
                const Item& lamp = table_.items[i];
                const Vec2 at = table_.items[size_t(e.item)].center;
                if (lamp.type == ItemType::Light && std::hypot(lamp.center.x - at.x, lamp.center.y - at.y) < 150)
                    flashUntil_[i] = clock_ + 600;
            }
    }
    if (script_) {
        for (const Event& e : events) script_->dispatch(e);
        script_->tick();
        flexStep();
        // Tables built on the "GLF" framework keep the score in script variables
        // and show it on a second screen, which we put in the score bar.
        if (glf_ && ++sinceStatus_ >= 200) {
            sinceStatus_ = 0;
            if (evaluate("glf_gameStarted") != 0) {
                status_ = "BALL " + std::to_string(long(evaluate("GetPlayerState(GLF_CURRENT_BALL)"))) +
                          "   SCORE " + std::to_string(long(evaluate("GetPlayerState(GLF_SCORE)")));
                played_ = status_;
            } else {
                status_ = played_.empty() ? "PRESS 1 TO START" : "GAME OVER   1 START";
            }
        }
    }
    if (!houseRules_) return;
    if (script_) searchHoles(events);
    rollEffects(sounded);
    // These tables hand what happens to a game ROM before getting to their
    // sounds, so play those here, unless the script did play one.
    if (!over() && !scriptSounded(sounded)) {
        for (const Event& e : events) eventEffect(e);
        const float middle = (table_.left + table_.right) / 2;
        if (physics_->drains() > drained) effect({"drain", "fx_drain"}, middle, 0.8f);
        if (physics_->created() > created) effect({"ballrelease", "ball_release", "fx_ballrel"}, table_.right, 0.8f);
    }
    // A turn ends when a ball drains and either a fresh one is served or none
    // is left; draining one of several is not the end of it.
    if (!over() && physics_->drains() > drained && (physics_->created() > created || physics_->balls().empty())) {
        if (++ball_ > kBalls) {
            for (Key k : {Key::LeftFlipper, Key::RightFlipper}) send(k, false);
            newBest_ = save_.record(score_);
            persist();
        }
    }
    if (over()) physics_->clearBalls();
}

// Practice mode has no machine to fire the coils, so a ball caught in a hole
// during play is thrown back out after a moment.
void Game::searchHoles(const std::vector<Event>& events) {
    constexpr int kWait = 2000;  // ms
    ++clock_;
    for (const Event& e : events) {
        const Item& it = table_.items[size_t(e.item)];
        // Holes at the foot of the table are the drain and the trough.
        if (e.type == Event::Hit && it.type == ItemType::Kicker && it.center.y < table_.bottom * 0.85f)
            caught_[e.item].since = clock_;
    }
    for (auto& [item, hole] : caught_) {
        if (!hole.since || clock_ - hole.since < kWait) continue;
        hole.since = 0;
        if (!physics_->ballCount(item)) continue;  // the script dealt with it
        // Toward the flippers first; elsewhere if the ball keeps coming back.
        constexpr float kDirections[] = {170, 190, 135, 225, 30, 330};
        physics_->kick(item, kDirections[hole.kicks++ % 6], 9);
        effect({"saucer_kick", "kickerkick", "popper_ball", "popper", "fx_kicker", "fx_popper", "fx_holekick",
                "fx_solenoid", "solenoid"},
               table_.items[size_t(item)].center.x, 0.8f);
    }
}

void Game::award(const Event& e) {
    const ItemType type = table_.items[size_t(e.item)].type;
    if (e.type == Event::Slingshot) score_ += 10;
    else if (e.type == Event::Spin) score_ += 10;
    else if (e.type != Event::Hit) return;
    else if (type == ItemType::Bumper || type == ItemType::Trigger) score_ += 100;
    else if (type == ItemType::HitTarget) score_ += 500;
    else if (type == ItemType::Wall) score_ += 50;
    else if (type == ItemType::Kicker) {
        std::string name = table_.items[size_t(e.item)].name;
        if (lower(name).find("drain") == std::string::npos) score_ += 1000;
    }
}

void Game::key(Key key, bool down) {
    if (key == Key::Plunger && (!down || launchSince_ < 0)) launchSince_ = down ? stepped_ : -1;
    if (over()) return;
    const size_t sounded = scriptSounds();
    send(key, down);
    if (houseRules_ && !scriptSounded(sounded)) keyEffect(key, down);
}

size_t Game::scriptSounds() const { return script_ ? script_->sounds.size() : 0; }

// Whether the script has asked for a one-off sound since. Loops, such as a ball
// rolling, go on whatever happens and do not count.
bool Game::scriptSounded(size_t since) const {
    for (size_t i = since; i < scriptSounds(); ++i) {
        const SoundRequest& s = script_->sounds[i];
        if (!s.music && !s.stop && !s.reuse && s.loops == 0) return true;
    }
    return false;
}

// Plays the first of these that the table holds. A name stands for all its
// numbered takes: "sling_l" for "sling_l1", "sling_l2" and so on.
void Game::effect(std::initializer_list<const char*> names, float x, float volume) {
    const auto last = heard_.find(*names.begin());
    if (last != heard_.end() && stepped_ - last->second < 60) return;
    for (const std::string name : names) {
        std::vector<const std::string*> takes;
        for (const auto& [key, data] : table_.sounds) {
            const size_t end = key.find_last_not_of("0123456789_ ");
            if (end != std::string::npos && key.compare(0, end + 1, name) == 0) takes.push_back(&key);
        }
        if (takes.empty()) continue;
        SoundRequest s;
        s.name = *takes[take_++ % takes.size()];
        s.volume = volume;
        const float half = std::max(1.f, (table_.right - table_.left) / 2);
        s.pan = std::clamp((x - table_.left - half) / half, -1.f, 1.f) * 0.7f;
        effects_.push_back(s);
        heard_[*names.begin()] = stepped_;
        return;
    }
}

// The rumble of each ball, louder and higher the faster it goes. A table holds
// several takes of it, so that balls do not have to share one.
void Game::rollEffects(size_t sounded) {
    for (size_t i = sounded; i < scriptSounds(); ++i) {
        const SoundRequest& s = script_->sounds[i];
        if ((s.reuse || s.loops != 0) && s.name.find("ballroll") != std::string::npos) scriptRolls_ = true;
    }
    if (scriptRolls_ || stepped_ % 20) return;
    std::vector<const std::string*> takes;
    for (const std::string name : {"ballroll", "fx_ballrolling", "ballrolling"}) {
        for (const auto& [key, data] : table_.sounds) {
            const size_t end = key.find_last_not_of("0123456789_ ");
            if (end != std::string::npos && key.compare(0, end + 1, name) == 0) takes.push_back(&key);
        }
        if (!takes.empty()) break;
    }
    if (takes.empty()) return;
    constexpr float kSlowest = 80, kLoudest = 2000;  // units a second
    std::map<std::string, std::pair<float, float>> wanted;  // speed and place, by take
    for (const Ball& ball : physics_->balls()) {
        const float speed = std::hypot(ball.vel.x, ball.vel.y);
        if (ball.heldBy >= 0 || speed < kSlowest) continue;
        auto& loudest = wanted[*takes[size_t(ball.id) % takes.size()]];
        if (speed > loudest.first) loudest = {speed, ball.pos.x};
    }
    const float half = std::max(1.f, (table_.right - table_.left) / 2);
    for (const auto& [name, ball] : wanted) {
        SoundRequest s;
        s.name = name;
        s.loops = -1;
        s.reuse = true;
        s.volume = 0.5f * std::min(1.f, ball.first / kLoudest);
        s.pan = std::clamp((ball.second - table_.left - half) / half, -1.f, 1.f) * 0.7f;
        s.pitch = std::min(ball.first, 2.f * kLoudest);
        effects_.push_back(s);
        rolling_.insert(name);
    }
    for (auto it = rolling_.begin(); it != rolling_.end();) {
        if (wanted.count(*it)) {
            ++it;
            continue;
        }
        SoundRequest s;
        s.name = *it;
        s.stop = true;
        effects_.push_back(s);
        it = rolling_.erase(it);
    }
}

void Game::eventEffect(const Event& e) {
    const Item& it = table_.items[size_t(e.item)];
    const float x = it.center.x;
    const bool left = x < (table_.left + table_.right) / 2;
    if (e.type == Event::Slingshot) {
        if (left)
            effect({"sling_l", "leftslingshot", "left_slingshot", "fx_slingshot", "slingshot"}, table_.left, 0.8f);
        else
            effect({"sling_r", "rightslingshot", "right_slingshot", "fx_slingshot", "slingshot"}, table_.right, 0.8f);
        return;
    }
    if (e.type == Event::Spin) effect({"spinner", "fx_spinner"}, x);
    if (e.type != Event::Hit) return;
    switch (it.type) {
        case ItemType::Bumper:
            effect({"bumpers_top", "bumpers_middle", "bumpers_bottom", "leftjet", "fx_bumper"}, x, 0.8f);
            break;
        case ItemType::HitTarget:
            if (physics_->dropped(e.item))
                effect({"drop_target_down", "droptarget_down", "dtdrop", "fx_droptarget", "dropdown"}, x);
            else
                effect({"target_hit", "target", "droptargethit", "fx_target"}, x);
            break;
        case ItemType::Trigger: effect({"rollover", "fx_sensor"}, x, 0.4f); break;
        case ItemType::Gate: effect({"gate", "fx_gate"}, x, 0.4f); break;
        case ItemType::Kicker: {
            const std::string name = lower(it.name);
            if (name.find("drain") == std::string::npos && name.find("trough") == std::string::npos)
                effect({"saucer_enter", "kickerenter", "kicker_enter_center", "fx_hole_enter", "fx_kicker_enter",
                        "fx_hole"},
                       x);
            break;
        }
        case ItemType::Wall:
        case ItemType::Rubber:
            effect({"rubber_strong", "rubber_hit", "rubber", "fx_rubber_band", "fx_rubber"}, x, 0.4f);
            break;
        default: break;
    }
}

void Game::keyEffect(Key key, bool down) {
    const float middle = (table_.left + table_.right) / 2;
    switch (key) {
        case Key::LeftFlipper:
            if (down) effect({"flipper_l", "flipperupleft", "fx_flipperup", "flip_hit"}, table_.left, 0.8f);
            else effect({"flipper_left_down", "fx_flipperdown", "flipperdown"}, table_.left, 0.5f);
            break;
        case Key::RightFlipper:
            if (down) effect({"flipper_r", "flipperuprightboth", "fx_flipperup", "flip_hit"}, table_.right, 0.8f);
            else effect({"flipper_right_down", "fx_flipperdown", "flipperdown"}, table_.right, 0.5f);
            break;
        case Key::Plunger:
            if (down) effect({"plunger_pull", "plungerpull", "fx_plungerpull"}, table_.right);
            else effect({"plunger_release_ball", "fx_plunger", "plunger", "plungercatapult"}, table_.right, 0.8f);
            break;
        case Key::Start: if (down) effect({"start_button"}, middle); break;
        case Key::Coin: if (down) effect({"coin_in", "fx_coin", "coin"}, middle); break;
        default: break;
    }
}

void Game::send(Key key, bool down) {
    if (script_) {
        int code = 0;
        switch (key) {
            case Key::LeftFlipper: code = Script::kLeftKey; break;
            case Key::RightFlipper: code = Script::kRightKey; break;
            case Key::Plunger: code = Script::kPlungerKey; break;
            case Key::LeftNudge: code = Script::kLeftTiltKey; break;
            case Key::RightNudge: code = Script::kRightTiltKey; break;
            case Key::CenterNudge: code = Script::kCenterTiltKey; break;
            case Key::Start:
                code = Script::kStartKey;
                if (down && coin_) startedAt_ = script_->now, coin_ = false;
                break;
            case Key::LeftMagna: code = Script::kLeftMagnaKey; break;
            // The codes VPXActionKey gives for actions 25 to 28 and 24.
            case Key::ServiceCancel: code = 1025; break;
            case Key::ServiceDown: code = 1026; break;
            case Key::ServiceUp: code = 1027; break;
            case Key::ServiceEnter: code = 1028; break;
            case Key::CoinDoor: code = 1024; break;
            case Key::RightMagna: code = Script::kRightMagnaKey; break;
            case Key::Coin:
                code = Script::kCoinKey;
                coin_ = coin_ || down;
                break;
        }
        script_->fire(table_.name + (down ? "_KeyDown" : "_KeyUp"), &code);
        return;
    }
    switch (key) {
        case Key::Plunger: physics_->setPlunger(down); break;
        case Key::LeftNudge: if (down) physics_->nudge(90, 2); break;
        case Key::RightNudge: if (down) physics_->nudge(270, 2); break;
        case Key::CenterNudge: if (down) physics_->nudge(0, 2); break;
        case Key::LeftFlipper:
        case Key::RightFlipper:
            for (const Flipper& f : physics_->flippers())
                if (f.left == (key == Key::LeftFlipper)) physics_->setFlipper(f.item, down);
            break;
        default: break;
    }
}

void Game::musicEnded() {
    if (script_) script_->fire(table_.name + "_MusicDone");
}

std::vector<SoundRequest> Game::takeSounds() {
    std::vector<SoundRequest> all = script_ ? std::exchange(script_->sounds, {}) : std::vector<SoundRequest>{};
    all.insert(all.end(), effects_.begin(), effects_.end());
    effects_.clear();
    return all;
}

bool Game::romRunning() const { return rom::running(); }

void Game::pause(bool on) { rom::pause(on); }

std::string TableOption::shown() const {
    const long at = std::lround((value - min) / step);
    if (at >= 0 && at < long(literals.size())) return literals[size_t(at)];
    if (unit == 1) return std::to_string(std::lround(value * 100)) + "%";
    char text[32];
    std::snprintf(text, sizeof text, "%g", double(value));
    return text;
}

const std::vector<TableOption>& Game::options() const {
    static const std::vector<TableOption> none;
    return script_ ? script_->options : none;
}

void Game::changeOption(size_t index, int steps) {
    if (index >= options().size()) return;
    const TableOption o = script_->options[index];
    const long last = std::lround((o.max - o.min) / o.step);
    long at = std::lround((o.value - o.min) / o.step) + steps;
    at = at < 0 ? last : at > last ? 0 : at;
    char text[32];
    std::snprintf(text, sizeof text, "%g", double(o.min + float(at) * o.step));
    save_.values["option/" + lower(o.name)] = text;
    script_->options[index].value = std::min(o.max, o.min + float(at) * o.step);
    const int changed = 1;
    script_->fire(table_.name + "_OptionEvent", &changed);
    persist();
}

// The display the script is showing: one with things on its stage, or else one
// with segments lit.
const FlexScreen* Game::screen() const {
    const FlexScreen* lit = nullptr;
    for (const auto& d : flex.devices) {
        const FlexScreen& s = d->screen;
        if (!script_ || !s.show || !s.run) continue;
        if (!s.stage.children.empty()) return &s;
        if (std::any_of(s.segments.begin(), s.segments.end(), [](uint16_t bits) { return bits != 0; })) lit = &s;
    }
    return lit;
}

std::vector<std::string> Game::display() const {
    if (rom::running()) return {};  // it has its own display
    if (houseRules_) {
        const std::string points = "SCORE " + std::to_string(score_);
        const std::string record = "BEST " + std::to_string(best());
        if (over())
            return {"GAME OVER   " + points,
                    newBest_ ? "NEW HIGH SCORE!  PRESS 1" : (best() ? record + "   " : "") + "PRESS 1 TO PLAY"};
        std::vector<std::string> lines{"BALL " + std::to_string(ball_) + "/" + std::to_string(kBalls) + "   " + points};
        if (!missing_.empty()) lines.push_back(missing_);
        if (best()) lines.push_back(record);
        return lines;
    }
    if (script_ && !status_.empty()) return {status_};
    // The table keeps its own score: show what it writes to its displays.
    std::vector<std::string> lines;
    std::string reels;
    bool hasReels = false;
    for (size_t i = 0; script_ && i < table_.items.size(); ++i) {
        const Item& it = table_.items[i];
        const auto& e = *script_->elements[i];
        if (it.type == ItemType::TextBox && !e.text.empty() && lines.size() < 3) lines.push_back(e.text);
        // Reels that stand at zero, such as those of other players, are left out.
        if (it.type == ItemType::Reel) {
            hasReels = true;
            if (e.visible && e.value != 0) reels += (reels.empty() ? "" : "   ") + std::to_string(long(e.value));
        }
    }
    if (hasReels) lines.insert(lines.begin(), reels.empty() ? "0" : reels);
    // Such a table stays dead until it has a coin and Start, so say so.
    const bool waiting = script_ && physics_->balls().empty();
    if (waiting && startedAt_ >= 0 && script_->now - startedAt_ < 10000)
        lines.push_back("GET READY");
    else if (waiting || lines.empty())
        lines.push_back("5 COIN   1 START");
    return lines;
}

void Game::newBall() {
    if (!script_) physics_->resetBall();
}

bool Game::lit(int item) const {
    if (script_) return brightness(item) > 0.02f;
    // No script to run the lamps, as with tables whose rules are in a ROM:
    // general lighting stays on and the inserts, named L and a number, chase.
    const std::string name = lower(table_.items[size_t(item)].name);
    if (name.rfind("gi", 0) == 0) return true;
    if (name.size() < 2 || name[0] != 'l' || !std::isdigit(static_cast<unsigned char>(name[1]))) return false;
    if (size_t(item) < flashUntil_.size() && flashUntil_[size_t(item)] > clock_) return true;
    return (clock_ / 400 + item) % 6 == 0;
}
Look Game::look(int item) const {
    Look l;
    if (!script_) return l;
    const auto& e = *script_->elements[size_t(item)];
    if (!script_->materialOpacity.empty() && !e.material.empty()) {
        std::string name = e.material;
        for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
        const auto found = script_->materialOpacity.find(name);
        if (found != script_->materialOpacity.end()) l.opacity = found->second;
    }
    const Item& it = table_.items[size_t(item)];
    if (it.type == ItemType::Primitive) {
        l.color = e.color & 0xffffff;
        if (e.opacity != it.alpha) l.opacity = std::clamp(e.opacity / 100, 0.f, 1.f);
    }
    // Glow counts from where the script first left it dim.
    l.glow = std::clamp((e.glow - 0.3f) / 4, 0.f, 0.6f);
    return l;
}
Flash Game::flash(int item) const {
    const Item& it = table_.items[size_t(item)];
    if (!script_) return {it.visible ? std::clamp(it.alpha / 100, 0.f, 1.f) : 0, it.color};
    const auto& e = *script_->elements[size_t(item)];
    return {e.visible ? std::clamp(e.opacity / 100, 0.f, 1.f) * std::clamp(e.brightness, 0.f, 1.f) : 0, e.color,
            {e.pose[9] - it.center.x, e.pose[10] - it.center.y}, e.pose[11] - it.z, e.pose[2] - it.rotation,
            // Seen from above, tipping it shortens it.
            std::clamp(std::fabs(std::cos(e.pose[0] * 0.0174532925f)) /
                           std::max(0.1f, std::fabs(std::cos(it.rotTra[0] * 0.0174532925f))), 0.05f, 4.f)};
}
Vec2 Game::shift(int item) const {
    if (!script_) return {};
    const auto& e = *script_->elements[size_t(item)];
    const Vec2 at = table_.items[size_t(item)].center;
    return {e.pose[9] - at.x, e.pose[10] - at.y};
}
float Game::struck(int item) const {
    constexpr int kFor = 220;  // ms
    const auto found = struck_.find(item);
    if (found == struck_.end() || time_ - found->second >= kFor) return 0;
    return 1 - float(time_ - found->second) / kFor;
}
float Game::swing(int item) const { return physics_->swingAngle(item); }
unsigned Game::moves(int item) const { return script_ ? script_->elements[size_t(item)]->moves : 0; }
void Game::pose(Item& item, int index) const {
    if (!script_) return;
    const float* p = script_->elements[size_t(index)]->pose;
    const float frame = script_->elements[size_t(index)]->frame;
    if (frame >= 0 && !item.frames.empty()) {
        const size_t last = item.frames.size() - 1;
        const size_t a = std::min(size_t(frame), last), b = std::min(a + 1, last);
        const float k = std::clamp(frame - float(a), 0.f, 1.f);
        for (size_t i = 0; i < item.mesh.vertices.size() && i < item.frames[a].size(); ++i) {
            const FrameVertex &from = item.frames[a][i], &to = item.frames[b][i];
            MeshVertex& v = item.mesh.vertices[i];
            const auto mix = [k](float x, float y) { return x + (y - x) * k; };
            v.x = mix(from.x, to.x), v.y = mix(from.y, to.y), v.z = mix(from.z, to.z);
            v.nx = mix(from.nx, to.nx), v.ny = mix(from.ny, to.ny), v.nz = mix(from.nz, to.nz);
        }
    }
    for (int i = 0; i < 9; ++i) item.rotTra[i] = p[i];
    item.center = {p[9], p[10]};
    item.z = p[11];
    for (int i = 0; i < 3; ++i) item.size[i] = p[12 + i];
}
void Game::frame() {
    if (script_) script_->paced = script_->frameDue = true;
}

float Game::launchPull() const {
    return launchSince_ < 0 ? 0.f : std::min(1.f, float(stepped_ - launchSince_) / 800.f);
}
float Game::brightness(int item) const {
    if (!script_) return 1;
    const auto& e = *script_->elements[size_t(item)];
    float scale = e.brightness;
    if (table_.items[size_t(item)].type == ItemType::Light && e.fullIntensity > 0) {
        // One that does not fade has changed already, whatever the clock says.
        const float to = script_->powered(e) ? 1.f : 0.f;
        const float level = (to > e.level ? e.fadeUp : e.fadeDown) > 0 ? e.level : to;
        scale *= level * e.intensity / e.fullIntensity;  // the script may dim it too
    }
    return std::clamp(scale, 0.f, 1.f);
}
bool Game::visible(int item) const {
    return script_ ? script_->elements[size_t(item)]->visible : table_.items[size_t(item)].visible;
}
bool Game::changed(int item) const { return script_ && script_->elements[size_t(item)]->changed; }
std::string Game::image(int item) const {
    return script_ ? script_->elements[size_t(item)]->image : std::string();
}
unsigned Game::changes() const { return script_ ? script_->visibilityChanges : 0; }
uint32_t Game::lampColor(int item, bool full) const {
    if (!script_) return full ? table_.items[size_t(item)].color2 : table_.items[size_t(item)].color;
    const auto& e = *script_->elements[size_t(item)];
    return full ? e.color2 : e.color;
}
int Game::scriptErrors() const { return script_ ? script_->errors : 0; }

double Game::evaluate(const char* expression) {
    if (!script_) return 0;
    VARIANT result;
    VariantInit(&result);
    EXCEPINFO info{};
    script_->parser->ParseScriptText(wide(expression).c_str(), nullptr, nullptr, nullptr, 0, 0,
                                     SCRIPTTEXT_ISEXPRESSION, &result, &info);
    const double value = toNumber(result);
    VariantClear(&result);
    return value;
}
