"""De kleren van de poppen (gear.cpp) met een nep-spel dat stukken na elkaar laadt. Gebruik : test_gear_swap.py pad/naar/zig.exe
gear.cpp heeft kopregels van de Switch nodig ; daarom een kopie met een nepklok, twee keer gebouwd (drie poppen in het spel, hier twee).
Drie rondes : kleding met eigen reeksen ; kleding die het lijf volgt (de echte model_calc.cpp en bone_follow.hpp, met nepmodellen : elk stuk
staat elk beeld in precies de stand van het lijf, het spel mag het tekenen en de huid gaat pas weg als dat klopt) ; en dat laatste als de aanroep in het spel niet verlegd kon worden."""
import os, shutil, subprocess, sys, tempfile

SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "plugin", "overlay", "source", "program")
FILES = {
    "lib.hpp": "#pragma once\n#include <cstddef>\n#include <cstdint>\n#include <cstring>\n#include <initializer_list>\n",
    "lib/log/logger_mgr.hpp": "#pragma once\nstruct FakeLog { void Log(const char*, ...); };\ninline FakeLog Logging;\n",
    "lib/util/sys/modules.hpp": """#pragma once
#include <cstdint>
inline std::uintptr_t g_Main = 0;
namespace exl::util { struct Range { std::uintptr_t m_Start; }; struct Info { Range m_Total; }; inline Info GetMainModuleInfo() { return { { g_Main } }; } }
namespace exl::patch { struct CodePatcher { std::uintptr_t m_At; explicit CodePatcher(std::uintptr_t at) : m_At(g_Main + at) {} template <typename T> void Write(T v) { *reinterpret_cast<T*>(m_At) = v; } }; }
""",
    "clock.hpp": "#pragma once\n#include <cstdint>\nnamespace coop::clock { inline std::uint64_t g_Now = 1000; inline std::uint64_t NowMs() { return g_Now; } }\n",
    "pop_b.cpp": '#include "anim_state.hpp"\n#include "pops.hpp"\n#define gear gear_b\n#undef COOP_POP\n#define COOP_POP 2\n#include "gear.cpp"\n',
    "pop_a.cpp": '#include "gear.cpp"\n',
    "main.cpp": r'''
#include "gear.hpp"
#include "clock.hpp"
#include "anim_state.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "flags.hpp"
#include "game.hpp"
#include "notify.hpp"
#include "players.hpp"
#include "warp_look.hpp"
#include "bone_follow.hpp"
#include "model_calc.hpp"
#include "lib/util/sys/modules.hpp"
#include "lib/log/logger_mgr.hpp"
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <map>
#include <string>
#include <vector>
#include <cstdlib>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#undef IsPlayer
namespace coop::gear_b {
    extern std::atomic<std::uint32_t> g_Remote[3];
    bool OnFramePuppet(std::uintptr_t, const float[12], const char*, bool, const char*);
    void Prepare(const float[3], bool); void RemoveAll(bool, bool); bool Dressed();
}
static int g_Fout = 0, g_Frame = 0, g_LoadFrames = 18, g_Logs = 0; static bool g_Verbose = false; static std::string g_Block;
#define EIS(x) do { if (!(x)) { g_Fout++; std::printf("FOUT regel %d beeld %d : %s\n", __LINE__, g_Frame, #x); } } while (0)
void FakeLog::Log(const char* f, ...) { g_Logs++; if (!g_Verbose) return; va_list a; va_start(a, f); std::printf("%6d ", g_Frame); std::vprintf(f, a); std::puts(""); va_end(a); }
/* Nepmodel : botten met een naam en een stand. m_Drawn is wat er dit beeld getekend wordt. */
struct Unit { const std::uintptr_t* vt; std::vector<std::string> names; std::vector<float> local, drawn; float at = 0; int calcs = 0; };
static float g_Rest = -1.0f;
static int UCount(Unit* u) { return static_cast<int>(u->names.size()); }
static int UFind(Unit* u, const coop::bone_follow::Name* n) { for (int i = 0; i < UCount(u); i++) if (u->names[i] == n->m_Str) return i; return -1; }
static coop::bone_follow::Name UName(Unit* u, int i) { coop::bone_follow::Name n; n.m_Str = u->names[i].c_str(); return n; }
static void USet(Unit* u, const float* m, const float* s, int i) { u->local[i] = m[3] + s[1]; }
static void UGet(Unit* u, float* m, float* s, int i) { std::memset(m, 0, 48); m[3] = u->local[i]; s[0] = s[1] = s[2] = 0; }
static void UWorld(Unit* u, float* m, int i) { std::memset(m, 0, 48); m[0] = m[5] = m[10] = 1; m[3] = u->at; m[7] = u->drawn[i] * 0.1f; }
static const std::uintptr_t* Table() { static std::uintptr_t t[32] = {}; t[6] = (std::uintptr_t)UCount; t[7] = (std::uintptr_t)UFind; t[8] = (std::uintptr_t)UName; t[9] = (std::uintptr_t)USet; t[12] = (std::uintptr_t)UGet; t[14] = (std::uintptr_t)UWorld; return t; }
template <typename T> static T& At(std::uintptr_t a, std::uintptr_t o) { return *reinterpret_cast<T*>(a + o); }
static Unit* UnitOf(std::uintptr_t a) { return *At<Unit**>(At<std::uintptr_t>(a, 0x4e0), 0x100); }
static std::uintptr_t Block() { return reinterpret_cast<std::uintptr_t>(std::calloc(1, 0x800)); }
static std::uint32_t g_Id = 100;
static std::uintptr_t MakeActor(std::vector<std::string> bones) {
    const auto a = Block(), models = Block(); auto* u = new Unit { Table(), bones, std::vector<float>(bones.size(), g_Rest), std::vector<float>(bones.size(), g_Rest) };
    At<std::uint32_t>(a, 0x60) = ++g_Id; At<std::uint8_t>(a, 0x64) = 1; At<std::uintptr_t>(a, 0x4e0) = models;
    At<int>(models, 0x38) = 1; At<std::uintptr_t>(models, 0x100) = models + 0x110; At<Unit*>(models, 0x110) = u; At<std::uintptr_t>(models, 0x40) = models + 0x120; At<std::uintptr_t>(models, 0x120) = models + 0x110;
    const auto list = Block(), blender = Block(); At<std::uintptr_t>(a, 0x560) = list; At<std::uintptr_t>(list, 0xb0) = blender; At<std::uintptr_t>(blender, 0) = g_Main + 0x1d1e2e0; At<std::uint8_t>(blender, 0x20) = 1;
    return a;
}
static int g_Hidden[2] = {}; static std::uintptr_t g_Body[2]; static int g_Mode = 0; /* 0 eigen reeksen, 1 volgt, 2 volgt zonder verlegde aanroep */
struct Act { std::string name; bool awake = false, gone = false; float m[12] = {}; std::string seq; };
static std::map<std::uintptr_t, Act> g_Acts;
struct Req { std::uintptr_t unit; std::string name; int left; };
static std::deque<Req> g_Queue; static std::map<std::uintptr_t, std::uintptr_t> g_Ready; static std::uintptr_t g_Next = 0x1000; static int g_Requests = 0, g_Max = 0;
static std::map<std::uint32_t, std::string> g_Names;
namespace coop::config { const char* GearActorFor(std::uint32_t h) { auto it = g_Names.find(h); return it == g_Names.end() ? nullptr : it->second.c_str(); } }
namespace coop::anim_state { const char* RunningOn(std::uintptr_t a, int) { return g_Acts[a].seq.c_str(); } }
namespace coop::warp_look { void Dissolve(std::uintptr_t, float) {} }
namespace coop::cutscene { bool IsEventActive() { return false; } }
namespace coop::game {
    bool RequestCreateActor(const char* n, const float*, ActorHandle& h, bool) { h.m_Unit = g_Next += 16; g_Queue.push_back({ h.m_Unit, n, g_LoadFrames }); g_Requests++; return true; }
    int GetHandleStatus(const ActorHandle& h) { return g_Ready.count(h.m_Unit) ? 2 : 1; }
    std::uintptr_t ReleaseAndWakeActor(ActorHandle& h) { auto a = g_Ready[h.m_Unit]; g_Ready.erase(h.m_Unit); h = {}; g_Acts[a].awake = true; return a; }
    void CancelActorRequest(ActorHandle& h) { std::erase_if(g_Queue, [&](const Req& r) { return r.unit == h.m_Unit; });
        if (auto it = g_Ready.find(h.m_Unit); it != g_Ready.end()) { g_Acts.erase(it->second); g_Ready.erase(it); } h = {}; }
    bool DeleteActor(std::uintptr_t a) { return g_Acts.erase(a) != 0; }
    bool KeepCalculating(std::uintptr_t, bool*) { return true; }
    void AllowPause(std::uintptr_t) {}
    std::uint32_t PauseReasons() { return 0; }
    int SelectedRune() { return 0; }   /* er is al een rune gekozen : niets te doen */
    int SelectFirstRune() { return -1; }
    bool IsActorListed(std::uintptr_t a) { return g_Acts.count(a) != 0; }
    int GetActorState(std::uintptr_t) { return 1; }
    std::uint32_t GetActorId(std::uintptr_t a) { return At<std::uint32_t>(a, 0x60); }
    void SetActorMtx(std::uintptr_t a, const float m[12]) { EIS(g_Acts.count(a)); std::memcpy(g_Acts[a].m, m, 48); std::memcpy(&At<float>(a, 0x398), m, 48); }
    const char* GetActorName(std::uintptr_t a) { return g_Acts[a].name.c_str(); }
    bool PlayActorSequence(std::uintptr_t a, const char* s, int) { EIS(g_Mode == 0); g_Acts[a].seq = s; return true; }
    std::uintptr_t ModelsOf(std::uintptr_t a) { return At<std::uintptr_t>(a, 0x4e0); }
    /* Het lijf zonder kleren : nul stukken verborgen. */
    void ShowSkin(std::uintptr_t body, std::uintptr_t piece, bool visible) { auto& n = g_Hidden[body == ModelsOf(g_Body[1])]; if (visible) n = 0; else if (piece != 0) n++; }
    /* Alleen voor de linker : de helft over Link zelf draait hier niet. */
    bool IsSupported() { return false; } bool IsWorldReady() { return false; } bool IsPouchTemporary() { return false; }
    bool ReadPlayer(PlayerState&) { return false; } bool CanReadMemory(std::uintptr_t, std::size_t) { return false; }
    void ForEachListedActor(bool (*)(const ActorInfo&, void*), void*) { return void(); }
    int ReadPouch(PouchEntry*, int, unsigned) { return 0; } bool AddInventoryItem(const char*, int, int&, int&, const WeaponBonus*) { return false; }
    bool SetPlayerVitals(int, float) { return false; } bool GetPlayerLife(int&, int&, std::uint64_t&) { return false; }
}
namespace coop::flags { bool ReadSavedS32(std::uint32_t, int&) { return false; } bool ApplyStarterKitFlags() { return bool(); } }
namespace coop::notify { void Post(const char*, int) {} }
namespace coop::minigame_guard { bool Isolated() { return false; } }
namespace coop::game { void ForEachNamedActor(bool (*)(const char*), bool (*)(const ActorInfo&, void*), void*) {} }
static void Load() {
    if (!g_Queue.empty() && g_Queue.front().name != g_Block && --g_Queue.front().left <= 0) {
        const auto a = MakeActor({ "Mantel", "Heup", "Been", "Hoofd" }); g_Acts[a].name = g_Queue.front().name; g_Ready[g_Queue.front().unit] = a; g_Queue.pop_front();
    }
    g_Max = std::max(g_Max, static_cast<int>(g_Acts.size() + g_Queue.size()));
}
/* Wat er op de plek van de pop (x) op ware grootte staat, bv. "5H5U5L". */
static std::string Seen(float x) {
    std::string h, u, l;
    for (auto& [a, v] : g_Acts) if (v.awake && v.m[3] == x && v.m[7] == 0 && v.m[0] == 1) (v.name.back() == 'H' ? h : v.name.back() == 'U' ? u : l) += v.name;
    return h + u + l;
}
static void Wear(std::atomic<std::uint32_t>* g, int h, int u, int l) { g[0] = h ? h * 10 : 0; g[1] = u ? u * 10 + 1 : 0; g[2] = l ? l * 10 + 2 : 0; }
/* Het spel rekent alle acteurs door, de poppen aan het begin, midden of eind. */
static int g_Break = 0; static bool g_SkipBody = false; static int g_Grace = 0, g_Frozen = 0, g_Leaving = 0 /* oud stuk in het ene beeld van de ruil : volgt al niet meer */, g_Followed = 0, g_Stale = 0;
static void FakeCalc(std::uintptr_t a) { Unit* u = UnitOf(a); u->drawn = u->local; u->at = At<float>(a, 0x398 + 12); u->calcs++; }
static std::uintptr_t CallTarget() { const auto site = g_Main + 0x151fc30; auto d = static_cast<std::int64_t>(At<std::uint32_t>(site, 0) & 0x3ffffff); if (d & 0x2000000) d -= 0x4000000; return site + d * 4; }
static void Job(std::uintptr_t a) {
    if ((At<std::uint32_t>(a, 0x518) & 0x41) == 0 && a != g_Body[0] && a != g_Body[1] && At<std::uint8_t>(At<std::uintptr_t>(At<std::uintptr_t>(a, 0x560), 0xb0), 0x20)) for (float& f : UnitOf(a)->local) f = g_Rest; /* main+0x10caeac */
    if ((At<std::uint32_t>(a, 0x518) & 1) == 0) reinterpret_cast<void (*)(std::uintptr_t)>(CallTarget())(a); }
static void Calculate() {
    if (g_Mode == 0) return;
    std::vector<std::uintptr_t> all; for (auto& [a, v] : g_Acts) if (v.awake) all.push_back(a);
    all.insert(all.begin() + (all.size() * (g_Frame % 3)) / 2, g_Body, g_Body + 2);
    for (auto a : all) UnitOf(a)->calcs = 0;
    for (auto a : all) {
        const bool body = a == g_Body[0] || a == g_Body[1];
        if (body && g_SkipBody) continue;
        if (body) for (std::size_t i = 0; i < 4; i++) UnitOf(a)->local[i] = g_Frame * 10.0f + i + (a == g_Body[1] ? 0.5f : 0.0f); /* de reeks */
        Job(a);
    }
    for (auto& [a, v] : g_Acts) if (v.awake && v.m[7] == 0 && v.m[0] == 1) { /* te zien : precies een keer doorgerekend, op de plek en in de stand van zijn lijf */
        EIS((At<std::uint32_t>(a, 0x518) & 0x10021) == 0 || g_Break == 1); /* anders tekent het spel hem niet (main+0x1523d0c) */
        const Unit& b = *UnitOf(g_Body[v.m[3] == 200]); const Unit& p = *UnitOf(a); EIS(p.calcs == 1 || (g_SkipBody && p.calcs == 0)); g_Frozen += p.calcs == 0; if (g_SkipBody || g_Grace > 0) continue; EIS(p.at == v.m[3]);
        const float late = g_Mode == 2 ? 10.0f : 0.0f; /* zonder verlegde aanroep een beeld later */
        for (int i = 1; i < 4; i++) { const float d = b.drawn[p.names[i] == "Hoofd" ? 2 : i - 1] - p.drawn[i]; if (d == late + 10) g_Leaving++; else { EIS(d == 0 || d == late); g_Stale += d != 0; } }
        EIS(p.drawn[0] == g_Rest); g_Followed++;
    }
    if (!g_SkipBody && g_Grace > 0) g_Grace--;
}
static bool g_A = false, g_B = false, g_LoadA = false, g_LoadB = false; static const float g_At[3] = {};
static void Step() {
    g_Frame++; coop::clock::g_Now += 33; Load();
    float m[12] = { 1, 0, 0, 100, 0, 1, 0, 0, 0, 0, 1, 0 };
    if (g_A) coop::gear::OnFramePuppet(g_Body[0], m, "Wait", false, "Wait"); else coop::gear::Prepare(g_At, g_LoadA);
    std::memcpy(&At<float>(g_Body[0], 0x398), m, 48); m[3] = 200; std::memcpy(&At<float>(g_Body[1], 0x398), m, 48);
    if (g_B) coop::gear_b::OnFramePuppet(g_Body[1], m, "Wait", false, "Wait"); else coop::gear_b::Prepare(g_At, g_LoadB);
    Calculate();
}
/* Beelden tot de pop dit draagt ; onderweg mag alleen te zien zijn wat hij al had, en bij de ruil een beeld oud en nieuw samen (nooit bloot). */
static int Until(float x, const std::string& want, int limit = 900) {
    const std::string was = Seen(x);
    for (int i = 1; i <= limit; i++) { Step(); const auto s = Seen(x); if (s == want) return i; if (s != was) { Step(); if (s.size() >= was.size() && s.size() >= want.size() && Seen(x) == want) return i + 1; EIS(s == was); std::printf("   zag %s\n", s.c_str()); return -1; } }
    std::printf("FOUT : %s kwam niet, nog %s\n", want.c_str(), Seen(x).c_str()); g_Fout++; return -1;
}
int main(int argc, char** argv) {
    g_Mode = std::atoi(argv[1]); g_Verbose = argc > 2;
    coop::config::g_GearFollows.store(g_Mode != 0);
    for (auto& body : g_Body) body = MakeActor({ "Heup", "Been", "Hoofd", "Hand" });
    /* Een stukje nepspel vlak bij dit programma : de aanroep, en een doorrekenfunctie die naar FakeCalc springt. */
    for (std::uintptr_t spot = (reinterpret_cast<std::uintptr_t>(&FakeCalc) + 0x2000000) & ~0xffffull; g_Main == 0 && spot < reinterpret_cast<std::uintptr_t>(&FakeCalc) + 0x5000000; spot += 0x10000)
        g_Main = reinterpret_cast<std::uintptr_t>(VirtualAlloc(reinterpret_cast<void*>(spot), 0x1530000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    EIS(g_Main != 0); if (g_Main == 0) return 1;
    At<std::uint32_t>(g_Main, 0x151fc30) = 0x940018c3u;
    std::memcpy(reinterpret_cast<void*>(g_Main + 0x1525f3c), "\x48\xb8", 2); At<std::uintptr_t>(g_Main, 0x1525f3e) = reinterpret_cast<std::uintptr_t>(&FakeCalc); std::memcpy(reinterpret_cast<void*>(g_Main + 0x1525f46), "\xff\xe0", 2);
    if (g_Mode == 2) At<std::uint32_t>(g_Main, 0x151fc30) = 0; /* andere code : niet verleggen */
    if (g_Mode != 0) coop::model_calc::Install();
    if (g_Mode == 2) At<std::uint32_t>(g_Main, 0x151fc30) = 0x940018c3u;
    EIS(coop::model_calc::Installed() == (g_Mode == 1)); EIS((CallTarget() == g_Main + 0x1525f3c) == (g_Mode != 1));
    for (int n : { 1, 5, 20 }) for (int s = 0; s < 3; s++) g_Names[n * 10 + s] = std::to_string(n) + "HUL"[s];
    g_Names[31] = "5U"; /* verbeterd, zelfde model */
    Wear(coop::gear::g_Remote, 5, 5, 5); Wear(coop::gear_b::g_Remote, 20, 20, 20);
    for (int i = 0; i < 5; i++) Step();
    EIS(g_Requests == 0);
    g_A = g_B = true;
    int a = 0, b = 0;
    for (int i = 1; i < 400 && (!a || !b); i++) { Step(); const auto p = Seen(100), q = Seen(200); EIS(p == "" || p == "5H5U5L"); EIS(q == "" || q == "20H20U20L"); if (!a && p != "") a = i; if (!b && q != "") b = i; }
    std::printf("twee poppen kaal erbij : eerste compleet na %d, tweede na %d beelden\n", a, b); EIS(a > 0 && a < 85 && b > a && b < 145);
    EIS(coop::gear::Dressed() && coop::gear_b::Dressed());
    Wear(coop::gear::g_Remote, 1, 1, 1); std::printf("ander pak : %d beelden\n", Until(100, "1H1U1L"));
    int n = g_Requests; Wear(coop::gear::g_Remote, 5, 5, 5); int t = Until(100, "5H5U5L"); std::printf("terug : %d beelden\n", t); EIS(n == g_Requests && t < 20);
    n = g_Requests; coop::gear::g_Remote[1] = 31; for (int i = 0; i < 60; i++) { Step(); EIS(Seen(100) == "5H5U5L"); } EIS(n == g_Requests);
    /* stuk voor stuk gemeld, 0,5 s ertussen */
    Wear(coop::gear::g_Remote, 20, 5, 5); for (int i = 0; i < 15; i++) { Step(); EIS(Seen(100) == "5H5U5L"); }
    Wear(coop::gear::g_Remote, 20, 20, 5); for (int i = 0; i < 15; i++) { Step(); EIS(Seen(100) == "5H5U5L"); }
    Wear(coop::gear::g_Remote, 20, 20, 20); std::printf("stuk voor stuk gemeld : %d beelden na het laatste\n", Until(100, "20H20U20L"));
    /* romp uit, broek anders */
    Wear(coop::gear::g_Remote, 20, 0, 1); std::printf("romp uit en andere broek : %d beelden\n", Until(100, "20H1L"));
    /* pop weg en terug, en vooruit laden */
    n = g_Requests; coop::gear::RemoveAll(true, true); g_A = false; for (int i = 0; i < 90; i++) { Step(); EIS(Seen(100) == ""); }
    g_A = true; t = Until(100, "20H1L"); std::printf("weg en terug : %d beelden\n", t); EIS(n == g_Requests && t < 20);
    coop::gear::RemoveAll(true, false); g_A = false; Wear(coop::gear::g_Remote, 5, 5, 5); g_LoadA = true; for (int i = 0; i < 70; i++) { Step(); EIS(Seen(100) == ""); }
    g_A = true; t = Until(100, "5H5U5L"); std::printf("vooruit geladen : %d beelden\n", t); EIS(t < 20);
    /* wissel tijdens het laden */
    Wear(coop::gear::g_Remote, 1, 1, 1); for (int i = 0; i < 25; i++) Step(); Wear(coop::gear::g_Remote, 20, 20, 20); Until(100, "20H20U20L");
    /* een stuk komt nooit : na 8 s de rest */
    for (int i = 0; i < 2000; i++) Step(); /* wat klaarlag is op */
    EIS(g_Acts.size() == 6);
    g_Block = "1U"; Wear(coop::gear::g_Remote, 1, 1, 1);
    t = 0; for (int i = 1; i < 700 && !t; i++) { Step(); if (Seen(100) != "20H20U20L") t = i; }
    std::printf("een stuk hangt : na %d beelden toch %s\n", t, Seen(100).c_str()); EIS(t > 230 && t < 280);
    g_Block = ""; for (int i = 0; i < 1500 && Seen(100) != "1H1U1L"; i++) Step(); EIS(Seen(100) == "1H1U1L");
    if (g_Mode != 0) { /* het spel rekent de poppen even niet door (buiten beeld) : de stukken blijven staan, en daarna weer samen */
        g_SkipBody = true; for (int i = 0; i < 20; i++) Step(); g_SkipBody = false; g_Grace = 1; for (int i = 0; i < 20; i++) Step();
        EIS(g_Frozen <= (g_Mode == 1 ? 6 * 3 : 0));
        std::printf("volgen : %d keer een stuk in de stand van zijn lijf gezien, %d botten een beeld later, %d in het beeld van een ruil\n", g_Followed, g_Stale, g_Leaving); EIS(g_Leaving <= 60); EIS(g_Followed > 5000); EIS((g_Stale == 0) == (g_Mode == 1));
    }
    if (g_Mode != 0) { /* vangnet : een stuk dat het spel niet tekent -> de huid terug ; daarna weer weg */
        EIS(g_Hidden[0] == 3 && g_Hidden[1] == 3);
        std::uintptr_t romp = 0; for (auto& [a, v] : g_Acts) if (v.name == "1U" && v.m[3] == 100 && v.m[7] == 0) romp = a;
        EIS(romp != 0); g_Break = 1; At<std::uint32_t>(romp, 0x518) |= 0x20; for (int i = 0; i < 5; i++) Step(); EIS(g_Hidden[0] == 3); for (int i = 0; i < 10; i++) Step(); EIS(g_Hidden[0] == 2 && g_Hidden[1] == 3);
        At<std::uint32_t>(romp, 0x518) &= ~0x20u; for (int i = 0; i < 4; i++) Step(); g_Break = 0; EIS(g_Hidden[0] == 3);
        coop::bone_follow::Map map; EIS(map.Build(g_Body[0], romp)); coop::bone_follow::Map::Place at; EIS(map.Fits(g_Mode == 2 ? 3.0f : 0.5f, at) && at.m_Bone[0] != 0);
        UnitOf(romp)->at += 7; EIS(!map.Fits(0.5f, at) && at.m_Piece[0] == at.m_Body[0] + 7); UnitOf(romp)->at -= 7;
    }
    /* wereld weg */
    coop::gear::RemoveAll(true, false); coop::gear_b::RemoveAll(true, false); g_A = g_B = g_LoadA = false; Step(); EIS(g_Acts.empty() && g_Queue.empty());
    std::printf("hoogstens %d stukken tegelijk (twee poppen)\n%s\n", g_Max, g_Fout ? "FOUTEN" : "alles goed"); return g_Fout != 0;
}
''',
}
with tempfile.TemporaryDirectory() as tmp:
    shutil.copytree(SRC, tmp, dirs_exist_ok=True)
    for name, text in FILES.items():
        os.makedirs(os.path.dirname(os.path.join(tmp, name)) or tmp, exist_ok=True)
        with open(os.path.join(tmp, name), "w", encoding="utf-8") as f:
            f.write(text)
    exe = os.path.join(tmp, "t.exe")
    built = subprocess.run([sys.argv[1], "c++", "-std=c++23", "-O1", "-I" + tmp] + [os.path.join(tmp, f) for f in ("main.cpp", "pop_a.cpp", "pop_b.cpp", "model_calc.cpp")] + ["-o", exe])
    if built.returncode:
        sys.exit(built.returncode)
    failed = 0
    for mode, name in enumerate(("eigen reeksen", "volgt het lijf", "volgt het lijf, aanroep niet verlegd")):
        print(f"--- {name}", flush=True)
        failed |= subprocess.run([exe, str(mode)] + sys.argv[2:]).returncode != 0
    sys.exit(failed)
