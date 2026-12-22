// RbxLauncher: лаунчер для Roblox. Dear ImGui + DirectX 11. Всё в одном файле.
// Берёт уже установленные Roblox Player и Roblox Studio, ничего своего не качает.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
using std::min;
using std::max;
#include <objidl.h>
#include <gdiplus.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <winhttp.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include <nlohmann/json.hpp>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace fs = std::filesystem;
using json = nlohmann::json;

// ===================== утилиты =====================
static std::string W2U(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static std::wstring U2W(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
static fs::path P(const std::string& s) { return fs::path(U2W(s)); }
static std::string S(const fs::path& p) { return W2U(p.wstring()); }
static fs::path envPath(const wchar_t* n, const wchar_t* def = L"") {
    wchar_t b[2048];
    DWORD l = GetEnvironmentVariableW(n, b, 2048);
    return (l && l < 2048) ? fs::path(std::wstring(b, l)) : fs::path(def);
}
static std::string lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
static std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream o; o << f.rdbuf(); return o.str();
}
static bool writeFile(const fs::path& p, const std::string& d) {
    SetFileAttributesW(p.wstring().c_str(), FILE_ATTRIBUTE_NORMAL);
    std::ofstream f(p, std::ios::binary);
    if (!f) return false;
    f.write(d.data(), (std::streamsize)d.size());
    return (bool)f;
}
static void setStr(char* dst, size_t n, const std::string& s) { snprintf(dst, n, "%s", s.c_str()); }

static fs::path BASE, CFGF, BACKUP, SKIES, AVATARF;
static const char* FACES[6] = {"bk", "dn", "ft", "lf", "rt", "up"};
typedef std::array<fs::path, 6> FaceSet;

// ===================== конфиг =====================
struct Flags {
    bool enabled = false, toStudio = true, grass = false, shadows = false, postfx = false, d3d11 = true;
    int fps = 144, tex = 3, msaa = 2;  // msaa: индекс 0..3 => 0,1,2,4
    char extra[1024] = "";
};
struct Config {
    int accent = 0, target = 0, hotkey = 8, vstyle = 0, vcount = 60;
    bool anim = true, autoApply = true, minAfter = false, overlay = true, ring = true, gradient = true, onboarded = false, autoRotate = true, flipV = true;
    char nick[64] = "", game[64] = "", playerPath[512] = "", studioPath[512] = "", centerImg[512] = "";
    std::string skyKind, skyKey;
    Flags fl;
    std::map<std::string, std::array<float, 2>> layout;
};
static Config cfg;
static bool cfgDirty = false;
static const int MSAA_VAL[4] = {0, 1, 2, 4};

static std::map<std::string, std::array<float, 2>> defLayout() {
    return {{"shop", {.1f, .18f}}, {"skin", {.1f, .34f}}, {"sky", {.1f, .5f}}, {"opt", {.1f, .66f}},
            {"vis", {.9f, .18f}}, {"folder", {.9f, .34f}}, {"settings", {.9f, .5f}},
            {"bar", {.5f, .74f}}, {"friends", {.5f, .9f}}};
}
static void loadCfg() {
    cfg.layout = defLayout();
    try {
        json j = json::parse(readFile(CFGF), nullptr, false);
        if (j.is_discarded()) return;
        auto I = [&](const char* k, int& v) { if (j.contains(k) && j[k].is_number()) v = j[k].get<int>(); };
        auto B = [&](const char* k, bool& v) { if (j.contains(k) && j[k].is_boolean()) v = j[k].get<bool>(); };
        auto St = [&](const char* k, char* d, size_t n) { if (j.contains(k) && j[k].is_string()) setStr(d, n, j[k].get<std::string>()); };
        I("accent", cfg.accent); I("target", cfg.target); I("hotkey", cfg.hotkey); I("vstyle", cfg.vstyle); I("vcount", cfg.vcount);
        B("anim", cfg.anim); B("autoApply", cfg.autoApply); B("minAfter", cfg.minAfter); B("overlay", cfg.overlay);
        B("ring", cfg.ring); B("gradient", cfg.gradient); B("onboarded", cfg.onboarded); B("autoRotate", cfg.autoRotate); B("flipV", cfg.flipV);
        St("nick", cfg.nick, 64); St("game", cfg.game, 64); St("playerPath", cfg.playerPath, 512);
        St("studioPath", cfg.studioPath, 512); St("centerImg", cfg.centerImg, 512);
        if (j.contains("skyKind")) cfg.skyKind = j["skyKind"].get<std::string>();
        if (j.contains("skyKey")) cfg.skyKey = j["skyKey"].get<std::string>();
        if (j.contains("fl")) {
            auto& f = j["fl"];
            auto fb = [&](const char* k, bool& v) { if (f.contains(k) && f[k].is_boolean()) v = f[k].get<bool>(); };
            auto fi = [&](const char* k, int& v) { if (f.contains(k) && f[k].is_number()) v = f[k].get<int>(); };
            fb("enabled", cfg.fl.enabled); fb("toStudio", cfg.fl.toStudio); fb("grass", cfg.fl.grass);
            fb("shadows", cfg.fl.shadows); fb("postfx", cfg.fl.postfx); fb("d3d11", cfg.fl.d3d11);
            fi("fps", cfg.fl.fps); fi("tex", cfg.fl.tex); fi("msaa", cfg.fl.msaa);
            if (f.contains("extra") && f["extra"].is_string()) setStr(cfg.fl.extra, 1024, f["extra"].get<std::string>());
        }
        if (j.contains("layout") && j.value("layout_v", 0) == 2)
            for (auto& [k, v] : j["layout"].items())
                if (v.is_array() && v.size() == 2) cfg.layout[k] = {v[0].get<float>(), v[1].get<float>()};
    } catch (...) {}
}
static void saveCfg() {
    json j;
    j["accent"] = cfg.accent; j["target"] = cfg.target; j["hotkey"] = cfg.hotkey; j["vstyle"] = cfg.vstyle; j["vcount"] = cfg.vcount;
    j["anim"] = cfg.anim; j["autoApply"] = cfg.autoApply; j["minAfter"] = cfg.minAfter; j["overlay"] = cfg.overlay;
    j["ring"] = cfg.ring; j["gradient"] = cfg.gradient; j["onboarded"] = cfg.onboarded; j["autoRotate"] = cfg.autoRotate; j["flipV"] = cfg.flipV; j["nick"] = cfg.nick; j["game"] = cfg.game;
    j["playerPath"] = cfg.playerPath; j["studioPath"] = cfg.studioPath; j["centerImg"] = cfg.centerImg;
    j["skyKind"] = cfg.skyKind; j["skyKey"] = cfg.skyKey; j["layout_v"] = 2;
    j["fl"] = {{"enabled", cfg.fl.enabled}, {"toStudio", cfg.fl.toStudio}, {"grass", cfg.fl.grass}, {"shadows", cfg.fl.shadows},
               {"postfx", cfg.fl.postfx}, {"d3d11", cfg.fl.d3d11}, {"fps", cfg.fl.fps}, {"tex", cfg.fl.tex},
               {"msaa", cfg.fl.msaa}, {"extra", cfg.fl.extra}};
    for (auto& [k, v] : cfg.layout) j["layout"][k] = {v[0], v[1]};
    std::error_code ec;
    fs::create_directories(BASE, ec);
    writeFile(CFGF, j.dump(1));
    cfgDirty = false;
}

// ===================== поиск Roblox / Studio =====================
static fs::path latestVer(const fs::path& root, const char* exe) {
    std::error_code ec;
    fs::path best;
    fs::file_time_type bt{};
    if (!fs::exists(root, ec)) return best;
    for (auto& d : fs::directory_iterator(root, ec)) {
        std::string n = S(d.path().filename());
        if (n.rfind("version-", 0) != 0 || !fs::exists(d.path() / exe, ec)) continue;
        auto t = fs::last_write_time(d.path(), ec);
        if (best.empty() || t > bt) { best = d.path(); bt = t; }
    }
    return best;
}
static void findVersions(fs::path& player, fs::path& studio) {
    player = cfg.playerPath[0] ? P(cfg.playerPath) : fs::path();
    studio = cfg.studioPath[0] ? P(cfg.studioPath) : fs::path();
    fs::path roots[3] = {envPath(L"LOCALAPPDATA") / "Roblox" / "Versions",
                         envPath(L"ProgramFiles(x86)", L"C:\\Program Files (x86)") / "Roblox" / "Versions",
                         envPath(L"ProgramFiles", L"C:\\Program Files") / "Roblox" / "Versions"};
    for (auto& r : roots) {
        if (player.empty()) player = latestVer(r, "RobloxPlayerBeta.exe");
        if (studio.empty()) studio = latestVer(r, "RobloxStudioBeta.exe");
    }
}

// ===================== небо =====================
static bool faceParse(const std::string& n, std::string& pre, std::string& face) {
    static const std::regex re(R"(^(.+)_(bk|dn|ft|lf|rt|up)\.(\w+)$)", std::regex::icase);
    std::smatch m;
    if (!std::regex_match(n, m, re)) return false;
    pre = m[1]; face = lower(m[2]);
    return true;
}
static int faceIdx(const std::string& f) { for (int i = 0; i < 6; i++) if (f == FACES[i]) return i; return -1; }

static std::vector<std::pair<fs::path, int>> skyTargets(const fs::path& ver) {
    std::vector<std::pair<fs::path, int>> out;
    if (ver.empty()) return out;
    fs::path content = ver / "content", dir;
    std::error_code ec;
    auto hasFaces = [&](const fs::path& d) {
        std::error_code e;
        if (!fs::is_directory(d, e)) return false;
        for (auto& x : fs::directory_iterator(d, e)) {
            std::string p, f;
            if (faceParse(S(x.path().filename()), p, f)) return true;
        }
        return false;
    };
    for (const char* rel : {"sky", "textures/sky"})
        if (hasFaces(content / rel)) { dir = content / rel; break; }
    if (dir.empty() && fs::exists(content, ec)) {
        for (auto it = fs::recursive_directory_iterator(content, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::string p, f;
            if (it->is_regular_file(ec) && faceParse(S(it->path().filename()), p, f)) { dir = it->path().parent_path(); break; }
        }
    }
    if (dir.empty()) return out;
    for (auto& x : fs::directory_iterator(dir, ec)) {
        std::string p, f;
        if (faceParse(S(x.path().filename()), p, f)) out.push_back({x.path(), faceIdx(f)});
    }
    return out;
}
static std::map<std::string, FaceSet> scanSets(const fs::path& studio) {
    std::map<std::string, FaceSet> sets;
    std::error_code ec;
    fs::path root = studio / "content";
    if (studio.empty() || !fs::exists(root, ec)) return sets;
    std::map<std::string, FaceSet> tmp;
    std::map<std::string, int> cnt;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::string pre, face;
        if (!it->is_regular_file(ec) || !faceParse(S(it->path().filename()), pre, face)) continue;
        std::string rel = W2U(fs::relative(it->path().parent_path(), root, ec).generic_wstring());
        std::string key = rel + "|" + pre;
        int fi = faceIdx(face);
        if (fi < 0) continue;
        if (tmp[key][fi].empty()) cnt[key]++;
        tmp[key][fi] = it->path();
    }
    for (auto& [k, v] : tmp) if (cnt[k] == 6) sets[k] = v;
    return sets;
}
static void backupFiles(const fs::path& ver, const std::vector<std::pair<fs::path, int>>& t) {
    std::error_code ec;
    fs::path b = BACKUP / ver.filename();
    fs::create_directories(b, ec);
    for (auto& [f, i] : t)
        if (!fs::exists(b / f.filename(), ec)) fs::copy_file(f, b / f.filename(), ec);
}
static std::string applySky(const fs::path& ver, const std::string& kind, const std::string& key,
                            const std::map<std::string, FaceSet>& sets) {
    auto t = skyTargets(ver);
    if (t.empty()) return "Не нашёл файлы неба в этой версии Roblox";
    backupFiles(ver, t);
    int n = 0;
    for (auto& [f, fi] : t) {
        if (fi < 0) continue;
        fs::path src;
        if (kind == "mine") src = SKIES / P(key) / (std::string(FACES[fi]) + ".png");  // Roblox читает PNG и под именем .tex
        else { auto it = sets.find(key); if (it != sets.end()) src = it->second[fi]; }
        std::error_code ec;
        if (!src.empty() && fs::exists(src, ec) && writeFile(f, readFile(src))) n++;
    }
    return n ? "Небо применено (" + std::to_string(n) + " граней)" : "Небо не найдено или набор пуст";
}
static std::string restoreSky(const fs::path& ver) {
    std::error_code ec;
    fs::path b = BACKUP / ver.filename();
    if (ver.empty() || !fs::exists(b, ec)) return "Оригинал ещё не сохранялся: небо не менялось";
    int n = 0;
    for (auto& [f, fi] : skyTargets(ver))
        if (fs::exists(b / f.filename(), ec) && writeFile(f, readFile(b / f.filename()))) n++;
    return "Оригинальное небо возвращено (" + std::to_string(n) + ")";
}
static std::vector<std::string> mySkies() {
    std::vector<std::string> v;
    std::error_code ec;
    if (fs::exists(SKIES, ec))
        for (auto& d : fs::directory_iterator(SKIES, ec))
            if (fs::exists(d.path() / "bk.png", ec)) v.push_back(S(d.path().filename()));
    std::sort(v.begin(), v.end());
    return v;
}

// ===================== картинки (GDI+) =====================
struct Img { int w = 0, h = 0; std::vector<uint8_t> rgba; };
static ULONG_PTR gdipToken;
static bool getEncoder(const WCHAR* mime, CLSID* clsid) {
    UINT n = 0, sz = 0;
    Gdiplus::GetImageEncodersSize(&n, &sz);
    if (!sz) return false;
    std::vector<uint8_t> buf(sz);
    auto* ci = (Gdiplus::ImageCodecInfo*)buf.data();
    Gdiplus::GetImageEncoders(n, sz, ci);
    for (UINT i = 0; i < n; i++) if (wcscmp(ci[i].MimeType, mime) == 0) { *clsid = ci[i].Clsid; return true; }
    return false;
}
static std::unique_ptr<Gdiplus::Bitmap> scaled(Gdiplus::Bitmap& b, int maxSide) {
    int w = b.GetWidth(), h = b.GetHeight();
    float k = 1.f;
    if (maxSide > 0 && std::max(w, h) > maxSide) k = (float)maxSide / (float)std::max(w, h);
    int nw = std::max(1, (int)(w * k)), nh = std::max(1, (int)(h * k));
    auto nb = std::make_unique<Gdiplus::Bitmap>(nw, nh, PixelFormat32bppARGB);
    Gdiplus::Graphics g(nb.get());
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.DrawImage(&b, 0, 0, nw, nh);
    return nb;
}
static bool bmpToImg(Gdiplus::Bitmap& b, Img& o) {
    int w = b.GetWidth(), h = b.GetHeight();
    if (!w || !h) return false;
    Gdiplus::BitmapData d;
    Gdiplus::Rect r(0, 0, w, h);
    if (b.LockBits(&r, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &d) != Gdiplus::Ok) return false;
    o.w = w; o.h = h; o.rgba.resize((size_t)w * h * 4);
    for (int y = 0; y < h; y++) {
        const uint8_t* row = (const uint8_t*)d.Scan0 + (ptrdiff_t)y * d.Stride;
        uint8_t* out = &o.rgba[(size_t)y * w * 4];
        for (int x = 0; x < w; x++) { out[x * 4] = row[x * 4 + 2]; out[x * 4 + 1] = row[x * 4 + 1]; out[x * 4 + 2] = row[x * 4]; out[x * 4 + 3] = row[x * 4 + 3]; }
    }
    b.UnlockBits(&d);
    return true;
}
static bool loadImgFile(const fs::path& p, Img& o, int maxSide = 0) {
    Gdiplus::Bitmap b(p.wstring().c_str());
    if (b.GetLastStatus() != Gdiplus::Ok) return false;
    auto s = scaled(b, maxSide);
    return bmpToImg(*s, o);
}
static bool loadImgMem(const std::string& data, Img& o) {
    IStream* st = SHCreateMemStream((const BYTE*)data.data(), (UINT)data.size());
    if (!st) return false;
    bool ok = false;
    {
        Gdiplus::Bitmap b(st);
        ok = b.GetLastStatus() == Gdiplus::Ok && bmpToImg(b, o);
    }
    st->Release();
    return ok;
}
static bool savePng(const fs::path& src, const fs::path& dst, int maxSide) {
    Gdiplus::Bitmap b(src.wstring().c_str());
    if (b.GetLastStatus() != Gdiplus::Ok) return false;
    auto s = scaled(b, maxSide);
    CLSID c;
    if (!getEncoder(L"image/png", &c)) return false;
    return s->Save(dst.wstring().c_str(), &c, nullptr) == Gdiplus::Ok;
}
static bool detectFaces(const fs::path& folder, FaceSet& out) {
    static const std::vector<std::vector<std::string>> AL = {{"bk", "back"}, {"dn", "down", "bottom", "bot"}, {"ft", "front"},
                                                              {"lf", "left"}, {"rt", "right"}, {"up", "top"}};
    int found = 0;
    std::error_code ec;
    for (auto& f : fs::directory_iterator(folder, ec)) {
        std::string ext = lower(S(f.path().extension()));
        if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".bmp" && ext != ".gif") continue;
        std::string stem = lower(S(f.path().stem()));
        std::vector<std::string> toks;
        std::string cur;
        for (char c : stem) { if (isalpha((unsigned char)c)) cur += c; else { if (!cur.empty()) toks.push_back(cur); cur.clear(); } }
        if (!cur.empty()) toks.push_back(cur);
        for (int i = 0; i < 6; i++)
            for (auto& t : toks)
                if (std::find(AL[i].begin(), AL[i].end(), t) != AL[i].end()) { if (out[i].empty()) found++; out[i] = f.path(); }
    }
    return found == 6;
}
static std::string saveSky(std::string name, const FaceSet& faces) {
    for (auto& c : name) if (strchr("\\/:*?\"<>|", c)) c = '_';
    if (name.empty()) name = "sky";
    std::error_code ec;
    fs::path d = SKIES / P(name);
    fs::create_directories(d, ec);
    for (int i = 0; i < 6; i++) savePng(faces[i], d / (std::string(FACES[i]) + ".png"), 1024);
    return name;
}

// ===================== сеть (WinHTTP) =====================
static bool httpReq(const std::string& url, std::string& out, const std::string* body = nullptr) {
    std::wstring wu = U2W(url);
    wchar_t host[256] = {}, path[2048] = {}, extra[2048] = {};
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(wu.c_str(), 0, 0, &uc)) return false;
    HINTERNET s = WinHttpOpen(L"Mozilla/5.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!s) return false;
    WinHttpSetTimeouts(s, 10000, 10000, 10000, 10000);
    bool ok = false;
    HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, body ? L"POST" : L"GET", (std::wstring(path) + extra).c_str(), nullptr, nullptr, nullptr,
                                         uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    if (r) {
        std::wstring hdr = L"Content-Type: application/json\r\n";
        if (WinHttpSendRequest(r, hdr.c_str(), (DWORD)-1L, body ? (LPVOID)body->data() : nullptr, body ? (DWORD)body->size() : 0,
                               body ? (DWORD)body->size() : 0, 0) && WinHttpReceiveResponse(r, nullptr)) {
            DWORD code = 0, sz = sizeof(code);
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &sz, nullptr);
            DWORD avail = 0;
            out.clear();
            while (WinHttpQueryDataAvailable(r, &avail) && avail) {
                std::string buf(avail, 0);
                DWORD got = 0;
                if (!WinHttpReadData(r, buf.data(), avail, &got) || !got) break;
                out.append(buf.data(), got);
            }
            ok = code >= 200 && code < 300;
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok;
}
static bool userId(const std::string& nick, long long& id) {
    json b = {{"usernames", json::array({nick})}, {"excludeBannedUsers", true}};
    std::string body = b.dump(), r;
    if (!httpReq("https://users.roblox.com/v1/usernames/users", r, &body)) return false;
    json j = json::parse(r, nullptr, false);
    if (j.is_discarded() || !j.contains("data") || j["data"].empty()) return false;
    id = j["data"][0]["id"].get<long long>();
    return true;
}

// ===================== оптимизация (FFlags) =====================
struct Preset { const char* name; int fps, tex, msaa; bool grass, shadows, postfx; };
static const Preset PRESETS[3] = {{"Макс FPS", 999, 0, 0, true, true, true}, {"Баланс", 144, 2, 2, false, false, false},
                                  {"Красота", 144, 3, 3, false, false, false}};
static json buildFlags(const Flags& f) {
    json d;
    d["DFIntTaskSchedulerTargetFps"] = f.fps;
    d["DFFlagTextureQualityOverrideEnabled"] = true;
    d["DFIntTextureQualityOverride"] = f.tex;
    d["FIntDebugForceMSAASamples"] = MSAA_VAL[std::clamp(f.msaa, 0, 3)];
    if (f.grass) { d["FIntFRMMinGrassDistance"] = 0; d["FIntFRMMaxGrassDistance"] = 0; d["FIntRenderGrassDetailStrips"] = 0; }
    if (f.shadows) { d["FIntRenderShadowIntensity"] = 0; d["DFFlagDebugRenderForceTechnologyVoxel"] = true; }
    if (f.postfx) d["FFlagDisablePostFx"] = true;
    if (f.d3d11) d["FFlagDebugGraphicsPreferD3D11"] = true;
    json ex = json::parse(f.extra, nullptr, false);
    if (ex.is_object()) for (auto& [k, v] : ex.items()) d[k] = v;
    return d;
}
static fs::path flagFile(const fs::path& v) { return v / "ClientSettings" / "ClientAppSettings.json"; }
static void writeFlags(const std::vector<fs::path>& vers) {
    for (auto& v : vers) {
        if (v.empty()) continue;
        std::error_code ec;
        fs::create_directories(v / "ClientSettings", ec);
        writeFile(flagFile(v), buildFlags(cfg.fl).dump(2));
    }
}
static void removeFlags(const std::vector<fs::path>& vers) {
    for (auto& v : vers) { std::error_code ec; if (!v.empty()) fs::remove(flagFile(v), ec); }
}

// ===================== DirectX / текстуры =====================
static ID3D11Device* g_dev = nullptr;
static ID3D11DeviceContext* g_ctx = nullptr;
static IDXGISwapChain* g_sc = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static HWND g_hwnd = nullptr;
struct Tex { ID3D11ShaderResourceView* srv = nullptr; int w = 0, h = 0; };
static Tex makeTex(const Img& im) {
    Tex t;
    if (im.w <= 0 || !g_dev) return t;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = im.w; d.Height = im.h; d.MipLevels = 1; d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sd{};
    sd.pSysMem = im.rgba.data(); sd.SysMemPitch = im.w * 4;
    ID3D11Texture2D* tx = nullptr;
    if (FAILED(g_dev->CreateTexture2D(&d, &sd, &tx))) return t;
    g_dev->CreateShaderResourceView(tx, nullptr, &t.srv);
    tx->Release();
    t.w = im.w; t.h = im.h;
    return t;
}
static void freeTex(Tex& t) { if (t.srv) t.srv->Release(); t = Tex(); }
static ImTextureID TID(const Tex& t) { return (ImTextureID)(intptr_t)t.srv; }

static bool createDevice(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1; sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL lv[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, lv, 2, D3D11_SDK_VERSION, &sd, &g_sc, &g_dev, &fl, &g_ctx);
    if (FAILED(hr)) hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, lv, 2, D3D11_SDK_VERSION, &sd, &g_sc, &g_dev, &fl, &g_ctx);
    return SUCCEEDED(hr);
}
static void createRTV() {
    ID3D11Texture2D* bb = nullptr;
    g_sc->GetBuffer(0, IID_PPV_ARGS(&bb));
    g_dev->CreateRenderTargetView(bb, nullptr, &g_rtv);
    bb->Release();
}
static void freeRTV() { if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; } }

// ===================== состояние приложения =====================
struct Accent { const char* name; unsigned a, a2; };
static const Accent ACC[5] = {{"Фиолетовый", 0x8b5cf6, 0x7c3aed}, {"Голубой", 0x38bdf8, 0x0ea5e9}, {"Розовый", 0xf472b6, 0xec4899},
                              {"Зелёный", 0x4ade80, 0x22c55e}, {"Оранжевый", 0xfb923c, 0xf97316}};
static const unsigned BG = 0x0b0d17, PANEL = 0x141829, PANEL2 = 0x1c2138, TXT = 0xe8eaf6, MUTED = 0x8c93b5;
static const float PI_F = 3.14159265f;

struct Vtx { float p[3], n[3], uv[2]; };
struct SubDef { int start = 0, count = 0, mat = -1; };
struct MatDef { std::string name; int tex = -1; float kd[3] = {1, 1, 1}; };
struct Model {
    std::vector<Vtx> v; std::vector<SubDef> subs; std::vector<MatDef> mats; std::vector<Img> texs;
    float mn[3] = {0, 0, 0}, mx[3] = {1, 1, 1}, cam[3] = {0, 0, 0}, fov = 30; bool hasCam = false;
};
struct GpuModel {
    ID3D11Buffer* vb = nullptr; std::vector<SubDef> subs; std::vector<MatDef> mats; std::vector<Tex> texs;
    float c[3] = {0, 0, 0}, sz[3] = {1, 1, 1}, phi0 = 0, fov = 30; bool ready = false;
};
struct FriendUI { std::string name; Tex tex; };
struct Async {
    std::mutex m;
    bool avReady = false, frReady = false, setsReady = false, modelReady = false, loginOk = false, loginFail = false;
    Img avImg; std::string avBytes;
    std::vector<std::pair<std::string, Img>> fr;
    std::map<std::string, FaceSet> sets;
    Model model;
    std::string msg;
};
static Async A;
static std::atomic<int> model3dState{0};  // 0 нет, 1 грузится, 2 готово, 3 ошибка
struct State {
    fs::path player, studio;
    std::string lastKey, status = "Готов";
    int page = 0;  // 0 главная 1 небо 2 оптимизация 3 визуалы в игре 4 настройки 5 библиотека
    float fade = 0;
    bool edit = false, overlayMode = false, overlayTab = false, askName = false;
    std::map<std::string, FaceSet> sets;
    int selKind = -1; std::string selKey;
    std::array<Tex, 6> thumbs;
    std::map<std::string, Tex> prev;
    Tex avatar, center, bg, icons[2]; std::string centerLoaded, bgKey;
    std::vector<FriendUI> friends;
    GpuModel gm;
    float frScroll = 0, yaw = 0, pitch = 0, zoom = 1.f;
    double lastDrag = -10;
    int loginState = 0; std::string loginErr; char nickBuf[64] = "";
    FaceSet pending; char nameBuf[64] = "";
    RECT savedRect{};
    double lastWatch = -10, lastSave = 0;
} G;
static ImFont *fReg, *fSmall, *fBold, *fBig;
static float ga = 1.f;
static std::mt19937 rng{std::random_device{}()};
static float rnd(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }

static unsigned MIX(unsigned a, unsigned b, float t) {
    auto ch = [&](int s) { int x = (a >> s) & 255, y = (b >> s) & 255; return (unsigned)std::clamp((int)(x + (y - x) * t), 0, 255); };
    return (ch(16) << 16) | (ch(8) << 8) | ch(0);
}
static ImU32 C(unsigned hex, float a = 1.f) {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(((hex >> 16) & 255) / 255.f, ((hex >> 8) & 255) / 255.f, (hex & 255) / 255.f, a * ga));
}
static ImVec4 CV(unsigned hex, float a = 1.f) { return ImVec4(((hex >> 16) & 255) / 255.f, ((hex >> 8) & 255) / 255.f, (hex & 255) / 255.f, a); }
static unsigned ACa() { return ACC[cfg.accent].a; }
static unsigned ACb() { return ACC[cfg.accent].a2; }
static void say(const std::string& s) { G.status = s; }
static void shellOpen(const std::string& what) { ShellExecuteW(nullptr, L"open", U2W(what).c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

// ===================== моды содержимого игры =====================
static fs::path MODS;
static std::string applyMods(const fs::path& ver) {
    std::error_code ec;
    if (ver.empty() || !fs::exists(MODS, ec)) return "";
    fs::path bdir = BACKUP / ver.filename() / "mods";
    int n = 0;
    for (auto it = fs::recursive_directory_iterator(MODS, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        fs::path rel = fs::relative(it->path(), MODS, ec), dst = ver / rel, bk = bdir / rel;
        fs::create_directories(bk.parent_path(), ec);
        fs::create_directories(dst.parent_path(), ec);
        if (!fs::exists(bk, ec) && !fs::exists(fs::path(bk).concat(".new"), ec)) {
            if (fs::exists(dst, ec)) fs::copy_file(dst, bk, ec);
            else writeFile(fs::path(bk).concat(".new"), "");
        }
        if (writeFile(dst, readFile(it->path()))) n++;
    }
    return n ? "Моды применены (" + std::to_string(n) + " файлов)" : "";
}
static std::string restoreMods(const fs::path& ver) {
    std::error_code ec;
    if (ver.empty()) return "Roblox не найден";
    fs::path bdir = BACKUP / ver.filename() / "mods";
    if (!fs::exists(bdir, ec)) return "Нечего откатывать";
    int n = 0;
    for (auto it = fs::recursive_directory_iterator(bdir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        fs::path rel = fs::relative(it->path(), bdir, ec);
        if (rel.extension() == ".new") { fs::path r2 = rel; r2.replace_extension(""); fs::remove(ver / r2, ec); n++; }
        else if (writeFile(ver / rel, readFile(it->path()))) n++;
    }
    return "Моды откачены (" + std::to_string(n) + ")";
}

// ===================== иконки exe =====================
static bool exeIcon(const fs::path& exe, Img& out) {
    if (exe.empty()) return false;
    HICON ic = nullptr;
    UINT id = 0;
    std::wstring w = exe.wstring();
    if (PrivateExtractIconsW(w.c_str(), 0, 256, 256, &ic, &id, 1, 0) < 1 || !ic) {
        HICON small = nullptr;
        if (ExtractIconExW(w.c_str(), 0, &ic, &small, 1) < 1 || !ic) return false;
        if (small) DestroyIcon(small);
    }
    Gdiplus::Bitmap* b = Gdiplus::Bitmap::FromHICON(ic);
    bool ok = b && bmpToImg(*b, out);
    delete b;
    DestroyIcon(ic);
    return ok;
}
static void loadIcons() {
    for (int i = 0; i < 2; i++) {
        freeTex(G.icons[i]);
        Img im;
        if (exeIcon((i == 0 ? G.player : G.studio) / (i == 0 ? "RobloxPlayerBeta.exe" : "RobloxStudioBeta.exe"), im)) G.icons[i] = makeTex(im);
    }
}

// ===================== 3D-аватар: загрузка и разбор =====================
static std::string hashUrl(const std::string& h) {
    int i = 31;
    for (size_t k = 0; k < h.size() && k < 32; k++) i ^= (unsigned char)h[k];
    return "https://t" + std::to_string(i % 8) + ".rbxcdn.com/" + h;
}
static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
static std::vector<std::string> splitWs(const std::string& s) {
    std::vector<std::string> v; std::istringstream is(s); std::string t;
    while (is >> t) v.push_back(t);
    return v;
}
static bool parseModel(const std::string& obj, const std::string& mtl, const std::vector<std::string>& hashes, Model& m) {
    std::map<std::string, int> matIdx;
    {
        std::istringstream ms(mtl);
        std::string line;
        int cur = -1;
        while (std::getline(ms, line)) {
            line = trim(line);
            if (line.rfind("newmtl ", 0) == 0) { MatDef d; d.name = trim(line.substr(7)); m.mats.push_back(d); cur = (int)m.mats.size() - 1; matIdx[d.name] = cur; }
            else if (cur >= 0 && line.rfind("Kd ", 0) == 0) sscanf(line.c_str() + 3, "%f %f %f", &m.mats[cur].kd[0], &m.mats[cur].kd[1], &m.mats[cur].kd[2]);
            else if (cur >= 0 && line.rfind("map_Kd", 0) == 0) {
                std::string ref = trim(line.substr(6));
                for (size_t k = 0; k < hashes.size(); k++) if (ref.find(hashes[k]) != std::string::npos) m.mats[cur].tex = (int)k;
            }
        }
        bool any = false;
        for (auto& d : m.mats) any |= d.tex >= 0;
        if (!any && m.mats.size() == hashes.size()) for (size_t k = 0; k < m.mats.size(); k++) m.mats[k].tex = (int)k;
    }
    std::vector<float> P, T, N;
    std::istringstream os(obj);
    std::string line;
    int curMat = -1;
    bool haveSub = false;
    auto idx = [](const std::string& tok, int out[3]) {
        out[0] = out[1] = out[2] = 0;
        size_t a = 0;
        for (int k = 0; k < 3 && a <= tok.size(); k++) {
            size_t b = tok.find('/', a);
            std::string part = tok.substr(a, b == std::string::npos ? std::string::npos : b - a);
            if (!part.empty()) out[k] = atoi(part.c_str());
            if (b == std::string::npos) break;
            a = b + 1;
        }
    };
    while (std::getline(os, line)) {
        if (line.size() < 2) continue;
        if (line[0] == 'v' && line[1] == ' ') { float x, y, z; if (sscanf(line.c_str() + 2, "%f %f %f", &x, &y, &z) == 3) { P.push_back(x); P.push_back(y); P.push_back(z); } }
        else if (line[0] == 'v' && line[1] == 't') { float u, v; if (sscanf(line.c_str() + 3, "%f %f", &u, &v) == 2) { T.push_back(u); T.push_back(v); } }
        else if (line[0] == 'v' && line[1] == 'n') { float x, y, z; if (sscanf(line.c_str() + 3, "%f %f %f", &x, &y, &z) == 3) { N.push_back(x); N.push_back(y); N.push_back(z); } }
        else if (line.rfind("usemtl ", 0) == 0) {
            std::string nm = trim(line.substr(7));
            curMat = matIdx.count(nm) ? matIdx[nm] : -1;
            SubDef s; s.start = (int)m.v.size(); s.mat = curMat; m.subs.push_back(s); haveSub = true;
        } else if (line[0] == 'f' && line[1] == ' ') {
            if (!haveSub) { SubDef s; s.start = (int)m.v.size(); s.mat = -1; m.subs.push_back(s); haveSub = true; }
            auto toks = splitWs(line.substr(2));
            std::vector<Vtx> fv;
            bool hasN = true;
            for (auto& t : toks) {
                int id[3]; idx(t, id);
                Vtx v{};
                int pi = id[0] < 0 ? (int)P.size() / 3 + id[0] : id[0] - 1;
                if (pi < 0 || pi * 3 + 2 >= (int)P.size()) continue;
                v.p[0] = P[pi * 3]; v.p[1] = P[pi * 3 + 1]; v.p[2] = P[pi * 3 + 2];
                int ti = id[1] < 0 ? (int)T.size() / 2 + id[1] : id[1] - 1;
                if (id[1] && ti >= 0 && ti * 2 + 1 < (int)T.size()) { v.uv[0] = T[ti * 2]; v.uv[1] = T[ti * 2 + 1]; }
                int ni = id[2] < 0 ? (int)N.size() / 3 + id[2] : id[2] - 1;
                if (id[2] && ni >= 0 && ni * 3 + 2 < (int)N.size()) { v.n[0] = N[ni * 3]; v.n[1] = N[ni * 3 + 1]; v.n[2] = N[ni * 3 + 2]; }
                else hasN = false;
                fv.push_back(v);
            }
            for (size_t i = 1; i + 1 < fv.size(); i++) {
                Vtx tri[3] = {fv[0], fv[i], fv[i + 1]};
                if (!hasN) {
                    float e1[3], e2[3], n[3];
                    for (int k = 0; k < 3; k++) { e1[k] = tri[1].p[k] - tri[0].p[k]; e2[k] = tri[2].p[k] - tri[0].p[k]; }
                    n[0] = e1[1] * e2[2] - e1[2] * e2[1]; n[1] = e1[2] * e2[0] - e1[0] * e2[2]; n[2] = e1[0] * e2[1] - e1[1] * e2[0];
                    float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) + 1e-8f;
                    for (auto& t : tri) for (int k = 0; k < 3; k++) t.n[k] = n[k] / l;
                }
                for (auto& t : tri) m.v.push_back(t);
            }
            m.subs.back().count = (int)m.v.size() - m.subs.back().start;
        }
    }
    if (m.v.empty()) return false;
    for (int k = 0; k < 3; k++) { m.mn[k] = 1e9f; m.mx[k] = -1e9f; }
    for (auto& v : m.v) for (int k = 0; k < 3; k++) { m.mn[k] = std::min(m.mn[k], v.p[k]); m.mx[k] = std::max(m.mx[k], v.p[k]); }
    return true;
}
static bool fetchModel(long long id, Model& m) {
    std::string r;
    json j;
    for (int a = 0; a < 8; a++) {
        if (!httpReq("https://thumbnails.roblox.com/v1/users/avatar-3d?userId=" + std::to_string(id), r)) return false;
        j = json::parse(r, nullptr, false);
        if (j.is_object() && j.value("state", std::string("")) == "Completed" && j.contains("imageUrl") && j["imageUrl"].is_string()) break;
        if (a == 7) return false;
        Sleep(1500);
    }
    std::string meta;
    if (!httpReq(j["imageUrl"].get<std::string>(), meta)) return false;
    json md = json::parse(meta, nullptr, false);
    if (!md.is_object() || !md.contains("obj") || !md.contains("mtl")) return false;
    std::string objs, mtls;
    if (!httpReq(hashUrl(md["obj"].get<std::string>()), objs) || !httpReq(hashUrl(md["mtl"].get<std::string>()), mtls)) return false;
    std::vector<std::string> hashes;
    if (md.contains("textures"))
        for (auto& t : md["textures"]) {
            hashes.push_back(t.get<std::string>());
            std::string tb;
            Img im;
            if (httpReq(hashUrl(hashes.back()), tb)) loadImgMem(tb, im);
            m.texs.push_back(std::move(im));
        }
    if (!parseModel(objs, mtls, hashes, m)) return false;
    try {
        if (md.contains("aabb")) {
            auto& a = md["aabb"];
            m.mn[0] = a["min"]["x"]; m.mn[1] = a["min"]["y"]; m.mn[2] = a["min"]["z"];
            m.mx[0] = a["max"]["x"]; m.mx[1] = a["max"]["y"]; m.mx[2] = a["max"]["z"];
        }
        if (md.contains("camera")) {
            auto& c = md["camera"];
            m.cam[0] = c["position"]["x"]; m.cam[1] = c["position"]["y"]; m.cam[2] = c["position"]["z"];
            m.hasCam = true;
            if (c.contains("fov")) m.fov = c["fov"].get<float>();
        }
    } catch (...) {}
    return true;
}

// ===================== 3D-рендер в текстуру =====================
struct Mat { float m[16]; };
static Mat mI() { Mat r{}; r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1; return r; }
static Mat mmul(const Mat& a, const Mat& b) {
    Mat r{};
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { float s = 0; for (int k = 0; k < 4; k++) s += a.m[i * 4 + k] * b.m[k * 4 + j]; r.m[i * 4 + j] = s; }
    return r;
}
static Mat mRotY(float a) { Mat r = mI(); float c = std::cos(a), s = std::sin(a); r.m[0] = c; r.m[2] = -s; r.m[8] = s; r.m[10] = c; return r; }
static Mat mRotX(float a) { Mat r = mI(); float c = std::cos(a), s = std::sin(a); r.m[5] = c; r.m[6] = s; r.m[9] = -s; r.m[10] = c; return r; }
static Mat mTrans(float x, float y, float z) { Mat r = mI(); r.m[12] = x; r.m[13] = y; r.m[14] = z; return r; }
static Mat mPersp(float fov, float asp, float zn, float zf) {
    Mat r{}; float f = 1.f / std::tan(fov / 2);
    r.m[0] = f / asp; r.m[5] = f; r.m[10] = zf / (zn - zf); r.m[11] = -1; r.m[14] = zn * zf / (zn - zf);
    return r;
}
static Mat mLookAt(const float e[3], const float at[3], const float up[3]) {
    float z[3] = {e[0] - at[0], e[1] - at[1], e[2] - at[2]};
    float zl = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]); for (auto& q : z) q /= zl;
    float x[3] = {up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0]};
    float xl = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]); for (auto& q : x) q /= xl;
    float y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    Mat r = mI();
    r.m[0] = x[0]; r.m[1] = y[0]; r.m[2] = z[0];
    r.m[4] = x[1]; r.m[5] = y[1]; r.m[6] = z[1];
    r.m[8] = x[2]; r.m[9] = y[2]; r.m[10] = z[2];
    r.m[12] = -(x[0] * e[0] + x[1] * e[1] + x[2] * e[2]);
    r.m[13] = -(y[0] * e[0] + y[1] * e[1] + y[2] * e[2]);
    r.m[14] = -(z[0] * e[0] + z[1] * e[1] + z[2] * e[2]);
    return r;
}
struct CB { float mvp[16], rot[16], ldir[4], tint[4], misc[4]; };
static const int RTW = 800, RTH = 1100;
static ID3D11VertexShader* vs3 = nullptr; static ID3D11PixelShader* ps3 = nullptr; static ID3D11InputLayout* il3 = nullptr;
static ID3D11Buffer* cb3 = nullptr; static ID3D11RasterizerState* rs3 = nullptr; static ID3D11DepthStencilState* ds3 = nullptr;
static ID3D11BlendState* bs3 = nullptr; static ID3D11SamplerState* ss3 = nullptr;
static ID3D11Texture2D *rtTex = nullptr, *dsTex = nullptr; static ID3D11RenderTargetView* rtvAv = nullptr;
static ID3D11DepthStencilView* dsvAv = nullptr; static Tex rtSrv, whiteTex;
static const char* HLSL = R"HLSL(
cbuffer CB : register(b0) { row_major float4x4 mvp; row_major float4x4 rot; float4 ldir; float4 tint; float4 misc; };
struct VI { float3 p : POSITION; float3 n : NORMAL; float2 uv : TEXCOORD; };
struct PI { float4 pos : SV_POSITION; float3 n : NORMAL; float2 uv : TEXCOORD; };
PI vs(VI i) { PI o; o.pos = mul(float4(i.p, 1), mvp); o.n = mul(float4(i.n, 0), rot).xyz; o.uv = i.uv; return o; }
Texture2D tx : register(t0); SamplerState sm : register(s0);
float4 ps(PI i) : SV_Target {
    float2 uv = i.uv; if (misc.y > 0.5) uv.y = 1.0 - uv.y;
    float4 c = misc.x > 0.5 ? tx.Sample(sm, uv) : tint;
    clip(c.a - 0.1);
    float l = saturate(dot(normalize(i.n), -ldir.xyz)) * 0.6 + 0.45;
    return float4(c.rgb * l, 1);
}
)HLSL";
static bool init3D() {
    ID3DBlob *vb = nullptr, *pb = nullptr, *er = nullptr;
    if (FAILED(D3DCompile(HLSL, strlen(HLSL), nullptr, nullptr, nullptr, "vs", "vs_4_0", 0, 0, &vb, &er))) return false;
    if (FAILED(D3DCompile(HLSL, strlen(HLSL), nullptr, nullptr, nullptr, "ps", "ps_4_0", 0, 0, &pb, &er))) return false;
    g_dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, &vs3);
    g_dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, &ps3);
    D3D11_INPUT_ELEMENT_DESC el[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                     {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                     {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    g_dev->CreateInputLayout(el, 3, vb->GetBufferPointer(), vb->GetBufferSize(), &il3);
    vb->Release(); pb->Release();
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(CB); bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    g_dev->CreateBuffer(&bd, nullptr, &cb3);
    D3D11_RASTERIZER_DESC rd{}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
    g_dev->CreateRasterizerState(&rd, &rs3);
    D3D11_DEPTH_STENCIL_DESC dd{}; dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    g_dev->CreateDepthStencilState(&dd, &ds3);
    D3D11_BLEND_DESC bl{}; bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    g_dev->CreateBlendState(&bl, &bs3);
    D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    g_dev->CreateSamplerState(&sd, &ss3);
    D3D11_TEXTURE2D_DESC td{}; td.Width = RTW; td.Height = RTH; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    g_dev->CreateTexture2D(&td, nullptr, &rtTex);
    g_dev->CreateRenderTargetView(rtTex, nullptr, &rtvAv);
    g_dev->CreateShaderResourceView(rtTex, nullptr, &rtSrv.srv);
    rtSrv.w = RTW; rtSrv.h = RTH;
    td.Format = DXGI_FORMAT_D32_FLOAT; td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    g_dev->CreateTexture2D(&td, nullptr, &dsTex);
    g_dev->CreateDepthStencilView(dsTex, nullptr, &dsvAv);
    Img w; w.w = w.h = 1; w.rgba = {255, 255, 255, 255};
    whiteTex = makeTex(w);
    return vs3 && ps3 && il3 && cb3 && rtvAv && dsvAv;
}
static void freeGpuModel() {
    if (G.gm.vb) G.gm.vb->Release();
    for (auto& t : G.gm.texs) freeTex(t);
    G.gm = GpuModel();
}
static void buildGpuModel(const Model& m) {
    freeGpuModel();
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = (UINT)(m.v.size() * sizeof(Vtx)); bd.Usage = D3D11_USAGE_IMMUTABLE; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd{}; sd.pSysMem = m.v.data();
    if (FAILED(g_dev->CreateBuffer(&bd, &sd, &G.gm.vb))) return;
    G.gm.subs = m.subs; G.gm.mats = m.mats;
    for (auto& im : m.texs) G.gm.texs.push_back(makeTex(im));
    for (int k = 0; k < 3; k++) { G.gm.c[k] = (m.mn[k] + m.mx[k]) / 2; G.gm.sz[k] = m.mx[k] - m.mn[k]; }
    G.gm.fov = m.fov > 5 ? m.fov : 30;
    if (m.hasCam) G.gm.phi0 = std::atan2(m.cam[0] - G.gm.c[0], m.cam[2] - G.gm.c[2]);
    G.gm.ready = true;
}
static void render3D() {
    if (!G.gm.ready || !rtvAv || G.page != 0 || G.overlayMode || !cfg.onboarded) return;
    ID3D11ShaderResourceView* nul = nullptr;
    g_ctx->PSSetShaderResources(0, 1, &nul);
    const float clr[4] = {0, 0, 0, 0};
    g_ctx->OMSetRenderTargets(1, &rtvAv, dsvAv);
    g_ctx->ClearRenderTargetView(rtvAv, clr);
    g_ctx->ClearDepthStencilView(dsvAv, D3D11_CLEAR_DEPTH, 1.f, 0);
    D3D11_VIEWPORT vp{0, 0, (float)RTW, (float)RTH, 0, 1};
    g_ctx->RSSetViewports(1, &vp);
    float fov = G.gm.fov * PI_F / 180.f, asp = (float)RTW / RTH;
    float h = G.gm.sz[1], w = std::max(G.gm.sz[0], G.gm.sz[2]);
    float dist = std::max((h * .5f * 1.15f) / std::tan(fov / 2), (w * .5f * 1.4f) / (std::tan(fov / 2) * asp)) * G.zoom;
    float eye[3] = {0, 0, dist + G.gm.sz[2] * .5f}, at[3] = {0, 0, 0}, up[3] = {0, 1, 0};
    Mat rot = mmul(mRotY(-G.gm.phi0 + G.yaw), mRotX(G.pitch));
    Mat model = mmul(mTrans(-G.gm.c[0], -G.gm.c[1], -G.gm.c[2]), rot);
    Mat mvp = mmul(mmul(model, mLookAt(eye, at, up)), mPersp(fov, asp, std::max(.1f, dist * .05f), dist * 4 + 50));
    UINT stride = sizeof(Vtx), off = 0;
    g_ctx->IASetVertexBuffers(0, 1, &G.gm.vb, &stride, &off);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->IASetInputLayout(il3);
    g_ctx->VSSetShader(vs3, nullptr, 0);
    g_ctx->PSSetShader(ps3, nullptr, 0);
    g_ctx->VSSetConstantBuffers(0, 1, &cb3);
    g_ctx->PSSetConstantBuffers(0, 1, &cb3);
    g_ctx->PSSetSamplers(0, 1, &ss3);
    g_ctx->RSSetState(rs3);
    g_ctx->OMSetDepthStencilState(ds3, 0);
    g_ctx->OMSetBlendState(bs3, nullptr, 0xffffffff);
    CB cb{};
    memcpy(cb.mvp, mvp.m, sizeof(cb.mvp));
    memcpy(cb.rot, rot.m, sizeof(cb.rot));
    float L[3] = {-.4f, -.35f, -.85f};
    float ll = std::sqrt(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
    for (int k = 0; k < 3; k++) cb.ldir[k] = L[k] / ll;
    cb.misc[1] = cfg.flipV ? 1.f : 0.f;
    for (auto& s : G.gm.subs) {
        if (s.count <= 0) continue;
        ID3D11ShaderResourceView* srv = whiteTex.srv;
        cb.misc[0] = 0;
        cb.tint[0] = cb.tint[1] = cb.tint[2] = cb.tint[3] = 1;
        if (s.mat >= 0 && s.mat < (int)G.gm.mats.size()) {
            auto& mt = G.gm.mats[s.mat];
            for (int k = 0; k < 3; k++) cb.tint[k] = mt.kd[k];
            if (mt.tex >= 0 && mt.tex < (int)G.gm.texs.size() && G.gm.texs[mt.tex].srv) { srv = G.gm.texs[mt.tex].srv; cb.misc[0] = 1; }
        }
        g_ctx->UpdateSubresource(cb3, 0, nullptr, &cb, 0, 0);
        g_ctx->PSSetShaderResources(0, 1, &srv);
        g_ctx->Draw((UINT)s.count, (UINT)s.start);
    }
    g_ctx->PSSetShaderResources(0, 1, &nul);
}

// ===================== действия =====================
static std::vector<fs::path> targets() {
    std::vector<fs::path> v{G.player};
    if (cfg.fl.toStudio) v.push_back(G.studio);
    return v;
}
static std::string skyUse(const std::string& kind, const std::string& key) {
    std::string m;
    if (G.player.empty()) m = "Roblox не найден";
    else { m = applySky(G.player, kind, key, G.sets) + ". Перезайди в игру"; cfg.skyKind = kind; cfg.skyKey = key; cfgDirty = true; }
    say(m);
    return m;
}
static std::string skyRestore() {
    std::string m = G.player.empty() ? "Roblox не найден" : restoreSky(G.player);
    cfg.skyKind.clear(); cfg.skyKey.clear(); cfgDirty = true;
    say(m);
    return m;
}
static std::string optWrite() {
    std::string m;
    try {
        if (cfg.fl.enabled) { writeFlags(targets()); m = "Оптимизация записана. Перезапусти Roblox"; }
        else m = "Сохранено (оптимизация выключена)";
    } catch (...) { m = "Ошибка записи флагов"; }
    cfgDirty = true;
    say(m);
    return m;
}
static std::string optQuick(int preset) {
    if (preset < 0) { cfg.fl.enabled = false; removeFlags({G.player, G.studio}); cfgDirty = true; say("Оптимизация выключена"); return "Оптимизация выключена"; }
    const Preset& p = PRESETS[preset];
    cfg.fl.fps = p.fps; cfg.fl.tex = p.tex; cfg.fl.msaa = p.msaa; cfg.fl.grass = p.grass; cfg.fl.shadows = p.shadows; cfg.fl.postfx = p.postfx;
    cfg.fl.d3d11 = true; cfg.fl.enabled = true;
    return optWrite();
}
static void applyAll() {
    std::string m;
    if (!G.player.empty() && !cfg.skyKind.empty()) m = applySky(G.player, cfg.skyKind, cfg.skyKey, G.sets);
    if (cfg.fl.enabled) { writeFlags(targets()); m += (m.empty() ? "" : " · ") + std::string("Флаги оптимизации записаны"); }
    std::string mm = applyMods(G.player);
    if (!mm.empty()) m += (m.empty() ? "" : " · ") + mm;
    if (!m.empty()) say(m);
}
static bool launchExe(const fs::path& exe, const std::wstring& args) {
    std::wstring cmd = L"\"" + exe.wstring() + L"\" " + args;
    STARTUPINFOW si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring dir = exe.parent_path().wstring();
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) return false;
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return true;
}
static void doPlay() {
    if (G.player.empty()) { say("Roblox не найден. Установи его с roblox.com или укажи папку в настройках"); return; }
    applyAll();
    std::string g = cfg.game;
    bool digits = !g.empty() && std::all_of(g.begin(), g.end(), ::isdigit);
    if (digits) { shellOpen("roblox://experiences/start?placeId=" + g); say("Запускаю игру в Roblox..."); }
    else if (launchExe(G.player / "RobloxPlayerBeta.exe", L"--app")) say("Запускаю клиент Roblox...");
    else shellOpen("roblox://");
    if (cfg.minAfter) ShowWindow(g_hwnd, SW_MINIMIZE);
}
static void doStudio() {
    if (G.studio.empty()) { say("Roblox Studio не найден (укажи папку в настройках)"); return; }
    applyAll();
    if (!launchExe(G.studio / "RobloxStudioBeta.exe", L"")) say("Не удалось запустить Studio");
    else say("Studio запускается...");
    if (cfg.minAfter) ShowWindow(g_hwnd, SW_MINIMIZE);
}
static void doLaunch() { if (cfg.target == 1) doStudio(); else doPlay(); }

static std::string pickPath(bool folder, int kind = 1) {  // kind: 1 картинки, 2 звук ogg
    std::string res;
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return res;
    DWORD o = 0;
    d->GetOptions(&o);
    d->SetOptions(o | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : 0));
    if (!folder) {
        COMDLG_FILTERSPEC f1[] = {{L"Картинки", L"*.png;*.jpg;*.jpeg;*.bmp;*.gif"}};
        COMDLG_FILTERSPEC f2[] = {{L"Звук OGG", L"*.ogg"}};
        if (kind == 2) d->SetFileTypes(1, f2); else d->SetFileTypes(1, f1);
    }
    if (SUCCEEDED(d->Show(g_hwnd))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(d->GetResult(&it))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { res = W2U(p); CoTaskMemFree(p); }
            it->Release();
        }
    }
    d->Release();
    return res;
}

// ===================== фоновые задачи =====================
static std::vector<std::pair<std::string, Img>> fetchFriendsList(long long id) {
    std::vector<std::pair<std::string, Img>> out;
    std::string r;
    if (!httpReq("https://friends.roblox.com/v1/users/" + std::to_string(id) + "/friends", r)) return out;
    json fr = json::parse(r, nullptr, false);
    std::string ids;
    std::vector<std::pair<long long, std::string>> list;
    if (fr.is_object() && fr.contains("data"))
        for (auto& x : fr["data"]) {
            if (list.size() >= 20) break;
            std::string nm = x.value("displayName", x.value("name", std::string("?")));
            list.push_back({x["id"].get<long long>(), nm});
            ids += (ids.empty() ? "" : ",") + std::to_string(list.back().first);
        }
    std::map<long long, std::string> urls;
    if (!list.empty() && httpReq("https://thumbnails.roblox.com/v1/users/avatar-headshot?userIds=" + ids + "&size=60x60&format=Png&isCircular=true", r)) {
        json th = json::parse(r, nullptr, false);
        if (th.is_object() && th.contains("data"))
            for (auto& t : th["data"]) if (t.contains("imageUrl") && t["imageUrl"].is_string()) urls[t["targetId"].get<long long>()] = t["imageUrl"].get<std::string>();
    }
    for (auto& [uid, nm] : list) {
        Img im; std::string bytes;
        if (urls.count(uid) && httpReq(urls[uid], bytes)) loadImgMem(bytes, im);
        out.push_back({nm, std::move(im)});
    }
    return out;
}
static void startFriends() {
    std::string nick = cfg.nick;
    if (nick.empty()) return;
    std::thread([nick] {
        std::vector<std::pair<std::string, Img>> out;
        try { long long id; if (userId(nick, id)) out = fetchFriendsList(id); } catch (...) {}
        std::lock_guard<std::mutex> l(A.m);
        A.fr = std::move(out); A.frReady = true;
    }).detach();
}
static void startLogin() {
    std::string nick = cfg.nick;
    if (nick.empty()) return;
    G.loginState = 1; G.loginErr.clear();
    model3dState = 1;
    std::thread([nick] {
        long long id = 0;
        try {
            if (!userId(nick, id)) { std::lock_guard<std::mutex> l(A.m); A.loginFail = true; model3dState = 0; return; }
            { std::lock_guard<std::mutex> l(A.m); A.loginOk = true; }
            std::string r;
            if (httpReq("https://thumbnails.roblox.com/v1/users/avatar?userIds=" + std::to_string(id) + "&size=420x420&format=Png&isCircular=false", r)) {
                json j = json::parse(r, nullptr, false);
                if (j.is_object() && j.contains("data") && !j["data"].empty() && j["data"][0].contains("imageUrl") && j["data"][0]["imageUrl"].is_string()) {
                    std::string bytes; Img im;
                    if (httpReq(j["data"][0]["imageUrl"].get<std::string>(), bytes) && loadImgMem(bytes, im)) {
                        std::lock_guard<std::mutex> l(A.m);
                        A.avImg = std::move(im); A.avBytes = bytes; A.avReady = true;
                    }
                }
            }
            auto fr = fetchFriendsList(id);
            { std::lock_guard<std::mutex> l(A.m); A.fr = std::move(fr); A.frReady = true; }
            Model m;
            if (fetchModel(id, m)) { std::lock_guard<std::mutex> l(A.m); A.model = std::move(m); A.modelReady = true; model3dState = 2; }
            else model3dState = 3;
        } catch (...) { model3dState = 3; }
    }).detach();
}
static void startScan() {
    fs::path st = G.studio;
    std::thread([st] {
        auto s = scanSets(st);
        std::lock_guard<std::mutex> l(A.m);
        A.sets = std::move(s); A.setsReady = true;
    }).detach();
}
static void reloadCenter() {
    std::string p = cfg.centerImg;
    if (p == G.centerLoaded) return;
    G.centerLoaded = p;
    freeTex(G.center);
    Img im;
    if (!p.empty() && loadImgFile(P(p), im, 1024)) G.center = makeTex(im);
}
static void updateBg() {
    std::string key = cfg.skyKind == "mine" ? cfg.skyKey : "";
    if (key == G.bgKey) return;
    G.bgKey = key;
    freeTex(G.bg);
    Img im;
    if (!key.empty() && loadImgFile(SKIES / P(key) / "ft.png", im, 1280)) G.bg = makeTex(im);
}
static void pollAsync() {
    std::lock_guard<std::mutex> l(A.m);
    if (A.avReady) {
        freeTex(G.avatar); G.avatar = makeTex(A.avImg); A.avReady = false;
        std::error_code ec; fs::create_directories(BASE, ec); writeFile(AVATARF, A.avBytes);
    }
    if (A.frReady) {
        for (auto& f : G.friends) freeTex(f.tex);
        G.friends.clear();
        for (auto& [n, im] : A.fr) G.friends.push_back({n, makeTex(im)});
        A.fr.clear(); A.frReady = false;
    }
    if (A.setsReady) { G.sets = A.sets; A.setsReady = false; }
    if (A.modelReady) { buildGpuModel(A.model); A.model = Model(); A.modelReady = false; }
    if (A.loginOk) { A.loginOk = false; cfg.onboarded = true; cfgDirty = true; G.loginState = 0; }
    if (A.loginFail) { A.loginFail = false; G.loginState = 2; G.loginErr = "Игрок не найден или нет интернета. Проверь ник."; }
}
static void watchVersions() {
    fs::path p, s;
    findVersions(p, s);
    std::string key = S(p) + "|" + S(s);
    if (key != G.lastKey) {
        G.lastKey = key; G.player = p; G.studio = s;
        startScan();
        loadIcons();
        if (cfg.autoApply) applyAll();
    }
}
static void registerHotkey() {
    UnregisterHotKey(g_hwnd, 1);
    if (cfg.overlay && cfg.hotkey >= 1 && cfg.hotkey <= 12) RegisterHotKey(g_hwnd, 1, MOD_NOREPEAT, VK_F1 + cfg.hotkey - 1);
}
static void toggleOverlay() {
    if (!G.overlayMode) {
        GetWindowRect(g_hwnd, &G.savedRect);
        if (IsIconic(g_hwnd) || IsZoomed(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
        SetWindowPos(g_hwnd, HWND_TOPMOST, 40, 70, 420, 660, SWP_SHOWWINDOW);
        SetForegroundWindow(g_hwnd);
        G.overlayMode = true;
    } else {
        SetWindowPos(g_hwnd, HWND_NOTOPMOST, G.savedRect.left, G.savedRect.top, G.savedRect.right - G.savedRect.left,
                     G.savedRect.bottom - G.savedRect.top, SWP_SHOWWINDOW);
        G.overlayMode = false;
    }
}
static void loadThumbs(const std::string& name) {
    for (auto& t : G.thumbs) freeTex(t);
    for (int i = 0; i < 6; i++) {
        Img im;
        if (loadImgFile(SKIES / P(name) / (std::string(FACES[i]) + ".png"), im, 256)) G.thumbs[i] = makeTex(im);
    }
}
static std::string setCursorMod(const std::string& path) {
    std::error_code ec;
    fs::path d = MODS / "content" / "textures" / "Cursors" / "KeyboardMouse";
    fs::create_directories(d, ec);
    bool a = savePng(P(path), d / "ArrowCursor.png", 64), b = savePng(P(path), d / "ArrowFarCursor.png", 64);
    return (a && b) ? "Курсор добавлен в Mods. Нажми «Применить моды»" : "Не удалось прочитать картинку";
}
static std::string setSoundMod(const std::string& path) {
    std::error_code ec;
    fs::path d = MODS / "content" / "sounds";
    fs::create_directories(d, ec);
    return writeFile(d / "ouch.ogg", readFile(P(path))) ? "Звук смерти добавлен в Mods. Нажми «Применить моды»" : "Не удалось скопировать звук";
}

// ===================== сцена, частицы =====================
struct Part { float x, y, vx, vy, s, ph; };
static std::vector<Part> parts;
static int pStyle = -1, pCount = -1;
static ImVec2 pArea{0, 0};
static void ensureParts(ImVec2 a) {
    if (pStyle == cfg.vstyle && pCount == cfg.vcount && std::fabs(a.x - pArea.x) < 250) return;
    pStyle = cfg.vstyle; pCount = cfg.vcount; pArea = a; parts.clear();
    if (cfg.vstyle == 3) return;
    for (int i = 0; i < cfg.vcount; i++) {
        Part p{rnd(0, a.x), rnd(0, a.y), 0, 0, 0, rnd(0, 6.28f)};
        if (cfg.vstyle == 1) { p.s = rnd(1.5f, 3.5f); p.vx = rnd(-.3f, .3f); p.vy = rnd(.4f, 1.2f); }
        else if (cfg.vstyle == 2) { p.s = rnd(4, 10); p.vx = rnd(-.15f, .15f); p.vy = -rnd(.2f, .6f); }
        else { p.s = rnd(1.5f, 3.5f); p.vx = rnd(-.3f, .3f); p.vy = -rnd(.2f, .9f); }
        parts.push_back(p);
    }
}
static void drawParts(ImDrawList* dl, ImVec2 o, ImVec2 a, float dt) {
    ensureParts(a);
    for (auto& p : parts) {
        if (cfg.anim) {
            p.x += p.vx * 60 * dt; p.y += p.vy * 60 * dt; p.ph += dt * 2;
            if (p.y < -20) p.y = a.y + 20;
            if (p.y > a.y + 20) p.y = -20;
            if (p.x < -20) p.x = a.x + 20;
            if (p.x > a.x + 20) p.x = -20;
        }
        ImVec2 c{o.x + p.x, o.y + p.y};
        float tw = .5f + .5f * std::sin(p.ph);
        if (cfg.vstyle == 1) dl->AddCircleFilled(c, p.s, C(0xffffff, .35f + .4f * tw));
        else if (cfg.vstyle == 2) dl->AddCircle(c, p.s, C(ACa(), .25f + .4f * tw), 0, 1.2f);
        else { dl->AddCircleFilled(c, p.s * 3, C(ACa(), .05f + .05f * tw)); dl->AddCircleFilled(c, p.s, C(ACa(), .35f + .5f * tw)); }
    }
}
static void drawScene(ImDrawList* dl, ImVec2 o, ImVec2 a, float dt) {
    ImVec2 br{o.x + a.x, o.y + a.y};
    if (G.bg.srv) {
        float k = std::max(a.x / G.bg.w, a.y / G.bg.h);
        float uw = a.x / (G.bg.w * k), uh = a.y / (G.bg.h * k);
        dl->AddImage(TID(G.bg), o, br, {(1 - uw) / 2, (1 - uh) / 2}, {(1 + uw) / 2, (1 + uh) / 2}, C(0xffffff));
        dl->AddRectFilledMultiColor(o, br, C(0x000000, .25f), C(0x000000, .25f), C(0x000000, .75f), C(0x000000, .75f));
    } else {
        unsigned top = 0x070a18, mid = MIX(0x0b0d17, ACa(), .28f), bot = MIX(0x0b0d17, ACa(), .12f);
        dl->AddRectFilledMultiColor(o, {br.x, o.y + a.y * .6f}, C(top), C(top), C(mid), C(mid));
        dl->AddRectFilledMultiColor({o.x, o.y + a.y * .6f}, br, C(mid), C(mid), C(bot), C(bot));
        static std::vector<Part> stars;
        if (stars.empty()) for (int i = 0; i < 160; i++) stars.push_back({rnd(0, 1), rnd(0, .62f), 0, 0, rnd(.7f, 1.8f), rnd(0, 6.28f)});
        float t = (float)ImGui::GetTime();
        for (auto& s : stars) dl->AddCircleFilled({o.x + s.x * a.x, o.y + s.y * a.y}, s.s, C(0xffffff, .25f + .5f * (.5f + .5f * std::sin(t * 1.5f + s.ph))));
        ImVec2 moon{o.x + a.x * .78f, o.y + a.y * .2f};
        for (int i = 4; i >= 1; i--) dl->AddCircleFilled(moon, 40 + i * 18, C(0xcfd8ff, .03f));
        dl->AddCircleFilled(moon, 40, C(0xe6ebff, .95f));
        dl->AddCircleFilled({moon.x - 12, moon.y - 8}, 9, C(0xcfd6f5, .8f));
        dl->AddCircleFilled({moon.x + 14, moon.y + 12}, 6, C(0xcfd6f5, .8f));
        for (int layer = 0; layer < 3; layer++) {
            float base = a.y * (.7f + layer * .09f), amp = 70 - layer * 18;
            unsigned col = MIX(0x0b0d17, ACa(), .10f + layer * .08f);
            for (float x = 0; x < a.x; x += 8) {
                float h = base - amp * (.5f + .5f * std::sin(x * .006f + layer * 2.1f)) - amp * .5f * std::sin(x * .017f + layer) - 20 * std::sin(x * .041f + layer * 3);
                dl->AddRectFilled({o.x + x, o.y + h}, {o.x + x + 9, br.y}, C(col));
            }
        }
    }
    drawParts(dl, o, a, dt);
}

// ===================== виджеты =====================
static bool AccBtn(const char* l, ImVec2 sz = ImVec2(0, 0));
static std::map<ImGuiID, float> hovMap;
struct Hit { bool clicked; float hv; };
static Hit hit(const char* id, ImVec2 p, ImVec2 s) {
    ImGui::SetCursorScreenPos(p);
    bool c = ImGui::InvisibleButton(id, s);
    float& h = hovMap[ImGui::GetItemID()];
    h += ((ImGui::IsItemHovered() ? 1.f : 0.f) - h) * std::min(1.f, ImGui::GetIO().DeltaTime * 14.f);
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return {c, h};
}
static void textAt(ImDrawList* dl, ImFont* f, float size, ImVec2 p, ImU32 col, const char* t) { dl->AddText(f, size, p, col, t); }
static ImVec2 textSize(ImFont* f, float size, const char* t) { return f->CalcTextSizeA(size, FLT_MAX, 0, t); }
static void textCenter(ImDrawList* dl, ImFont* f, float size, ImVec2 c, ImU32 col, const char* t) {
    ImVec2 s = textSize(f, size, t);
    dl->AddText(f, size, ImVec2(c.x - s.x / 2, c.y - s.y / 2), col, t);
}
static void icon(ImDrawList* dl, int k, ImVec2 c, float s, ImU32 col, ImU32 hole) {
    switch (k) {
        case 0:
            dl->AddRectFilled({c.x - s * .55f, c.y - s * .2f}, {c.x + s * .55f, c.y + s * .6f}, col, s * .15f);
            dl->PathArcTo({c.x, c.y - s * .2f}, s * .3f, PI_F, PI_F * 2); dl->PathStroke(col, 0, s * .12f); break;
        case 1:
            dl->AddCircleFilled({c.x, c.y - s * .3f}, s * .3f, col);
            dl->AddRectFilled({c.x - s * .5f, c.y + s * .1f}, {c.x + s * .5f, c.y + s * .65f}, col, s * .3f); break;
        case 2:
            dl->AddCircleFilled(c, s * .55f, col); dl->AddCircleFilled({c.x + s * .3f, c.y - s * .15f}, s * .48f, hole); break;
        case 3:
            dl->AddTriangleFilled({c.x + s * .15f, c.y - s * .65f}, {c.x - s * .45f, c.y + s * .1f}, {c.x + s * .05f, c.y + s * .1f}, col);
            dl->AddTriangleFilled({c.x - s * .15f, c.y + s * .65f}, {c.x + s * .45f, c.y - s * .1f}, {c.x - s * .05f, c.y - s * .1f}, col); break;
        case 4:
            dl->AddQuadFilled({c.x, c.y - s * .65f}, {c.x + s * .15f, c.y}, {c.x, c.y + s * .65f}, {c.x - s * .15f, c.y}, col);
            dl->AddQuadFilled({c.x - s * .65f, c.y}, {c.x, c.y - s * .15f}, {c.x + s * .65f, c.y}, {c.x, c.y + s * .15f}, col); break;
        case 5:
            dl->AddRectFilled({c.x - s * .6f, c.y - s * .4f}, {c.x - s * .1f, c.y - s * .15f}, col, 3);
            dl->AddRectFilled({c.x - s * .6f, c.y - s * .25f}, {c.x + s * .6f, c.y + s * .45f}, col, 4); break;
        case 6:
            for (int i = 0; i < 8; i++) { float a = i * PI_F / 4; dl->AddLine({c.x + std::cos(a) * s * .35f, c.y + std::sin(a) * s * .35f}, {c.x + std::cos(a) * s * .62f, c.y + std::sin(a) * s * .62f}, col, s * .2f); }
            dl->AddCircleFilled(c, s * .45f, col); dl->AddCircleFilled(c, s * .2f, hole); break;
        case 7:
            dl->AddTriangleFilled({c.x - s * .35f, c.y - s * .5f}, {c.x - s * .35f, c.y + s * .5f}, {c.x + s * .5f, c.y}, col); break;
    }
}
struct SideDef { const char* key; const char* label; unsigned col; int icon; };
static const SideDef SIDE[] = {{"shop", "Магазин", 0xe11d48, 0}, {"skin", "Мой скин", 0x2563eb, 1}, {"sky", "Небо", 0x7c3aed, 2},
                               {"opt", "Оптимизация", 0x16a34a, 3}, {"vis", "Визуалы в игре", 0xea580c, 4},
                               {"folder", "Папка Roblox", 0x475569, 5}, {"settings", "Настройки", 0x334155, 6}};
static const char* TNAME[2] = {"Roblox Player", "Roblox Studio"};
static const unsigned TCOL[2] = {0x16a34a, 0x2563eb};

static void dragHandle(const char* key, ImVec2 tl, ImVec2 sz, ImVec2 o, ImVec2 area) {
    static ImVec2 grab;
    ImGui::SetCursorScreenPos(tl);
    ImGui::InvisibleButton((std::string("drag_") + key).c_str(), sz);
    ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    if (ImGui::IsItemActivated()) grab = ImVec2(io.MousePos.x - (tl.x + sz.x / 2), io.MousePos.y - (tl.y + sz.y / 2));
    if (ImGui::IsItemActive()) {
        float cx = (io.MousePos.x - grab.x - o.x) / area.x, cy = (io.MousePos.y - grab.y - o.y) / area.y;
        float mx = sz.x / 2 / area.x + .005f, my = sz.y / 2 / area.y + .005f;
        cx = std::clamp(std::round(cx * 50) / 50, mx, 1 - mx);
        cy = std::clamp(std::round(cy * 50) / 50, my, 1 - my);
        cfg.layout[key] = {cx, cy};
        cfgDirty = true;
    }
    ImGui::GetWindowDrawList()->AddRect(tl, {tl.x + sz.x, tl.y + sz.y}, C(0xffffff, .85f), 14, 0, 2);
}
static ImVec2 itemTL(const char* key, ImVec2 o, ImVec2 area, ImVec2 sz) {
    auto& l = cfg.layout[key];
    return ImVec2(o.x + l[0] * area.x - sz.x / 2, o.y + l[1] * area.y - sz.y / 2);
}
static void goPage(int p) { G.page = p; G.fade = 0; G.edit = false; }

// ===================== главная =====================
static void drawHome(ImVec2 o, ImVec2 area, float dt) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGuiIO& io = ImGui::GetIO();
    drawScene(dl, o, area, dt);
    float t = (float)ImGui::GetTime();

    // 3D-скин по центру
    float ah = area.y * .58f, aw = ah * RTW / RTH;
    ImVec2 atl{o.x + area.x / 2 - aw / 2, o.y + area.y * .05f};
    ImVec2 abr{atl.x + aw, atl.y + ah};
    float pulse = .5f + .5f * std::sin(t * 2);
    if (cfg.ring) {
        ImVec2 ec{o.x + area.x / 2, abr.y - 6};
        dl->AddEllipse(ec, {aw * .62f, 20}, C(ACa(), .25f + .5f * pulse), 0, 64, 2);
        dl->AddEllipse(ec, {aw * .48f, 14}, C(ACa(), .2f + .4f * pulse), 0, 64, 2);
        dl->AddEllipseFilled(ec, {aw * .6f, 18}, C(ACa(), .06f + .06f * pulse));
    }
    if (G.gm.ready) {
        dl->AddImage(TID(rtSrv), atl, abr, {0, 0}, {1, 1}, C(0xffffff));
    } else {
        const Tex& tx = G.center.srv ? G.center : G.avatar;
        if (tx.srv) {
            float k = std::min(aw / tx.w, ah / tx.h);
            ImVec2 hs{tx.w * k / 2, tx.h * k / 2}, c{(atl.x + abr.x) / 2, (atl.y + abr.y) / 2};
            dl->AddImage(TID(tx), {c.x - hs.x, c.y - hs.y}, {c.x + hs.x, c.y + hs.y}, {0, 0}, {1, 1}, C(0xffffff));
        } else {
            unsigned sc = MIX(PANEL2, ACa(), .5f);
            ImVec2 c{(atl.x + abr.x) / 2, (atl.y + abr.y) / 2};
            dl->AddCircleFilled({c.x, c.y - ah * .22f}, ah * .09f, C(sc));
            dl->AddRectFilled({c.x - ah * .14f, c.y - ah * .1f}, {c.x + ah * .14f, c.y + ah * .25f}, C(sc), ah * .06f);
        }
        if (model3dState == 1) textCenter(dl, fReg, 15, {(atl.x + abr.x) / 2, abr.y + 4}, C(MUTED), "Загружаю 3D-скин...");
        else if (model3dState == 3) textCenter(dl, fReg, 15, {(atl.x + abr.x) / 2, abr.y + 4}, C(MUTED), "3D-скин не загрузился, показываю картинку");
    }
    if (G.gm.ready && !G.edit) {
        ImGui::SetCursorScreenPos(atl);
        ImGui::InvisibleButton("avatar3d", {aw, ah});
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        if (ImGui::IsItemActive()) { G.yaw += io.MouseDelta.x * .012f; G.pitch = std::clamp(G.pitch + io.MouseDelta.y * .006f, -.5f, .5f); G.lastDrag = ImGui::GetTime(); }
        else if (cfg.autoRotate && ImGui::GetTime() - G.lastDrag > 2.5) G.yaw += dt * .45f;
        if (ImGui::IsItemHovered() && io.MouseWheel != 0) G.zoom = std::clamp(G.zoom - io.MouseWheel * .06f, .6f, 1.6f);
        if (ImGui::GetTime() - G.lastDrag > 600) textCenter(dl, fSmall, 13, {(atl.x + abr.x) / 2, abr.y + 4}, C(MUTED, .8f), "Тяни мышью, чтобы покрутить");
    }

    // профиль справа сверху
    {
        ImVec2 sz{300, 58}, tl{o.x + area.x - sz.x - 12, o.y + 12};
        dl->AddRectFilled(tl, {tl.x + sz.x, tl.y + sz.y}, C(PANEL, .85f), 16);
        if (G.avatar.srv) dl->AddImageRounded(TID(G.avatar), {tl.x + 8, tl.y + 8}, {tl.x + 50, tl.y + 50}, {.2f, 0}, {.8f, .4f}, C(0xffffff), 12);
        else dl->AddRectFilled({tl.x + 8, tl.y + 8}, {tl.x + 50, tl.y + 50}, C(MIX(PANEL2, ACa(), .5f)), 12);
        textAt(dl, fBold, 18, {tl.x + 60, tl.y + 8}, C(TXT), cfg.nick[0] ? cfg.nick : "Гость");
        std::string st = G.player.empty() ? "Roblox не найден" : "Roblox найден";
        textAt(dl, fSmall, 13, {tl.x + 60, tl.y + 32}, C(G.player.empty() ? 0xf87171 : 0x4ade80), st.c_str());
        Hit g = hit("gear", {tl.x + sz.x - 48, tl.y + 9}, {40, 40});
        dl->AddRectFilled({tl.x + sz.x - 48, tl.y + 9}, {tl.x + sz.x - 8, tl.y + 49}, C(MIX(PANEL2, ACa(), .4f * g.hv)), 12);
        icon(dl, 6, {tl.x + sz.x - 28, tl.y + 29}, 15, C(TXT), C(PANEL2));
        if (g.clicked) goPage(4);
        // кнопки раскладки слева от профиля
        ImVec2 eb{tl.x - 140, tl.y + 12};
        Hit h = hit("editbtn", eb, {130, 34});
        dl->AddRectFilled(eb, {eb.x + 130, eb.y + 34}, C(G.edit ? ACb() : MIX(PANEL2, ACa(), .35f * h.hv), .9f), 17);
        textCenter(dl, fBold, 15, {eb.x + 65, eb.y + 17}, C(0xffffff), G.edit ? "Готово" : "Раскладка");
        if (h.clicked) { G.edit = !G.edit; if (!G.edit) { cfgDirty = true; say("Раскладка сохранена"); } }
        if (G.edit) {
            ImVec2 rb{eb.x - 110, eb.y};
            Hit r = hit("resetbtn", rb, {100, 34});
            dl->AddRectFilled(rb, {rb.x + 100, rb.y + 34}, C(MIX(PANEL2, ACa(), .35f * r.hv), .9f), 17);
            textCenter(dl, fBold, 15, {rb.x + 50, rb.y + 17}, C(0xffffff), "Сброс");
            if (r.clicked) { cfg.layout = defLayout(); cfgDirty = true; }
        }
    }
    textAt(dl, fBig, 28, {o.x + 24, o.y + 12}, C(TXT), "RBX LAUNCHER");
    if (G.edit) textCenter(dl, fBold, 18, {o.x + area.x / 2, o.y + 18}, C(ACa()), "Режим раскладки: перетаскивай блоки мышью");

    // боковые карточки
    for (auto& d : SIDE) {
        ImVec2 sz{150, 84}, tl = itemTL(d.key, o, area, sz);
        float lift = 0;
        Hit h{false, 0};
        if (G.edit) dragHandle(d.key, tl, sz, o, area);
        else {
            h = hit(d.key, tl, sz); lift = -3 * h.hv;
            if (h.clicked) {
                std::string k = d.key;
                if (k == "shop") shellOpen("https://www.roblox.com/catalog");
                else if (k == "skin") shellOpen("https://www.roblox.com/my/avatar");
                else if (k == "sky") goPage(1);
                else if (k == "opt") goPage(2);
                else if (k == "vis") goPage(3);
                else if (k == "settings") goPage(4);
                else if (k == "folder") { if (!G.player.empty()) shellOpen(S(G.player)); else say("Roblox не найден"); }
            }
        }
        ImVec2 a{tl.x, tl.y + lift}, b{tl.x + sz.x, tl.y + sz.y + lift};
        unsigned col = MIX(d.col, 0xffffff, .18f * h.hv);
        dl->AddRectFilled({a.x, a.y + 5}, {b.x, b.y + 5}, C(0x000000, .35f), 14);
        dl->AddRectFilled(a, b, C(col), 14);
        dl->AddRectFilled(a, {b.x, a.y + sz.y * .45f}, C(0xffffff, .08f), 14, ImDrawFlags_RoundCornersTop);
        icon(dl, d.icon, {a.x + sz.x / 2, a.y + 31}, 21, C(0xffffff, .95f), C(col));
        textCenter(dl, fBold, 15, {a.x + sz.x / 2, a.y + 65}, C(0xffffff), d.label);
    }

    // панель запуска
    {
        ImVec2 sz{660, 96}, tl = itemTL("bar", o, area, sz);
        if (G.edit) dragHandle("bar", tl, sz, o, area);
        dl->AddRectFilled(tl, {tl.x + sz.x, tl.y + sz.y}, C(PANEL, .92f), 18);
        ImVec2 tp{tl.x + 10, tl.y + 10}, ts{420, 76};
        unsigned tc = TCOL[cfg.target];
        Hit h1{false, 0}, h2{false, 0};
        if (!G.edit) h1 = hit("targetcard", tp, ts);
        dl->AddRectFilled(tp, {tp.x + ts.x, tp.y + ts.y}, C(MIX(tc, 0xffffff, .15f * h1.hv)), 14);
        float tx0 = 16;
        const Tex& ic = G.icons[cfg.target];
        if (ic.srv) { dl->AddImage(TID(ic), {tp.x + 10, tp.y + 10}, {tp.x + 66, tp.y + 66}, {0, 0}, {1, 1}, C(0xffffff)); tx0 = 78; }
        textAt(dl, fSmall, 13, {tp.x + tx0, tp.y + 8}, C(0xffffff, .75f), "СЕГОДНЯ ЗАПУСКАЕМ");
        textAt(dl, fBig, 26, {tp.x + tx0, tp.y + 24}, C(0xffffff), TNAME[cfg.target]);
        fs::path v = cfg.target == 0 ? G.player : G.studio;
        std::string vs = (v.empty() ? std::string("не найдено") : S(v.filename()).substr(0, 22)) + "  ·  Сменить >";
        textAt(dl, fSmall, 14, {tp.x + tx0, tp.y + 56}, C(0xffffff, .85f), vs.c_str());
        ImVec2 pp{tl.x + 10 + 420 + 8, tl.y + 10}, ps{sz.x - 10 - 420 - 8 - 10, 76};
        if (!G.edit) h2 = hit("playbtn", pp, ps);
        float glow = .5f + .5f * std::sin(t * 3);
        dl->AddRectFilled({pp.x - 3, pp.y - 3}, {pp.x + ps.x + 3, pp.y + ps.y + 3}, C(ACa(), .12f + .18f * glow), 16);
        dl->AddRectFilled(pp, {pp.x + ps.x, pp.y + ps.y}, C(MIX(ACb(), ACa(), h2.hv)), 14);
        icon(dl, 7, {pp.x + 38, pp.y + ps.y / 2}, 22, C(0xffffff), 0);
        textCenter(dl, fBig, 24, {pp.x + ps.x / 2 + 16, pp.y + ps.y / 2}, C(0xffffff), "ИГРАТЬ");
        if (h1.clicked) goPage(5);
        if (h2.clicked) doLaunch();
    }

    // друзья
    {
        ImVec2 sz{660, 96}, tl = itemTL("friends", o, area, sz);
        if (G.edit) dragHandle("friends", tl, sz, o, area);
        dl->AddRectFilled(tl, {tl.x + sz.x, tl.y + sz.y}, C(PANEL, .92f), 16);
        textAt(dl, fBold, 16, {tl.x + 16, tl.y + 8}, C(TXT), "Друзья мои");
        ImVec2 rb{tl.x + sz.x - 40, tl.y + 8};
        Hit hr{false, 0};
        if (!G.edit) hr = hit("frrefresh", rb, {28, 24});
        dl->AddRectFilled(rb, {rb.x + 28, rb.y + 24}, C(MIX(PANEL2, ACa(), .4f * hr.hv)), 8);
        textCenter(dl, fReg, 16, {rb.x + 14, rb.y + 12}, C(TXT), "R");
        if (hr.clicked) startLogin();
        ImVec2 ca{tl.x + 10, tl.y + 36}, cb{tl.x + sz.x - 10, tl.y + sz.y - 8};
        dl->PushClipRect(ca, cb, true);
        if (G.friends.empty()) textAt(dl, fReg, 15, {ca.x + 6, ca.y + 12}, C(MUTED), "Друзей не видно (список скрыт, пуст или ещё грузится)");
        float total = 0;
        for (auto& f : G.friends) total += 48 + textSize(fReg, 15, f.name.substr(0, 14).c_str()).x + 18;
        float maxS = std::max(0.f, total - (cb.x - ca.x));
        if (ImGui::IsMouseHoveringRect(ca, cb) && !G.edit) G.frScroll -= io.MouseWheel * 40;
        G.frScroll = std::clamp(G.frScroll, 0.f, maxS);
        float x = ca.x - G.frScroll;
        for (auto& f : G.friends) {
            std::string nm = f.name.substr(0, 14);
            float w = 48 + textSize(fReg, 15, nm.c_str()).x + 10;
            dl->AddRectFilled({x, ca.y + 2}, {x + w, ca.y + 42}, C(PANEL2), 12);
            if (f.tex.srv) dl->AddImageRounded(TID(f.tex), {x + 6, ca.y + 6}, {x + 40, ca.y + 38}, {0, 0}, {1, 1}, C(0xffffff), 17);
            else dl->AddCircleFilled({x + 23, ca.y + 22}, 16, C(MIX(PANEL2, ACa(), .5f)));
            textAt(dl, fReg, 15, {x + 46, ca.y + 12}, C(TXT), nm.c_str());
            x += w + 8;
        }
        dl->PopClipRect();
    }
}

// ===================== библиотека (выбор игры) =====================
static void drawLibrary(ImVec2 o, ImVec2 area, float dt) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    drawScene(dl, o, area, dt);
    dl->AddRectFilled(o, {o.x + area.x, o.y + area.y}, C(0x000000, .35f));
    Hit b = hit("libback", {o.x + 24, o.y + 20}, {130, 44});
    dl->AddRectFilled({o.x + 24, o.y + 20}, {o.x + 154, o.y + 64}, C(MIX(ACb(), ACa(), b.hv)), 14);
    textCenter(dl, fBold, 17, {o.x + 89, o.y + 42}, C(0xffffff), "<  Лобби");
    if (b.clicked) goPage(0);
    textAt(dl, fBig, 40, {o.x + 40, o.y + 90}, C(TXT), "Библиотека");
    textAt(dl, fReg, 17, {o.x + 42, o.y + 140}, C(MUTED), "Выбери, что запускать. Лаунчер использует установленные Roblox и Studio.");
    for (int i = 0; i < 2; i++) {
        ImVec2 sz{360, 230}, tl{o.x + 40 + i * (sz.x + 28), o.y + 190};
        Hit h = hit(i ? "libstudio" : "libroblox", tl, sz);
        tl.y -= 4 * h.hv;
        bool ok = !(i == 0 ? G.player : G.studio).empty();
        unsigned col = TCOL[i];
        dl->AddRectFilled({tl.x, tl.y + 6}, {tl.x + sz.x, tl.y + sz.y + 6}, C(0x000000, .4f), 20);
        dl->AddRectFilled(tl, {tl.x + sz.x, tl.y + sz.y}, C(MIX(col, 0xffffff, .12f * h.hv)), 20);
        dl->AddRectFilled({tl.x, tl.y + sz.y * .5f}, {tl.x + sz.x, tl.y + sz.y}, C(0x000000, .22f), 20, ImDrawFlags_RoundCornersBottom);
        const Tex& ic = G.icons[i];
        if (ic.srv) dl->AddImage(TID(ic), {tl.x + 24, tl.y + 24}, {tl.x + 120, tl.y + 120}, {0, 0}, {1, 1}, C(0xffffff));
        else dl->AddRectFilled({tl.x + 24, tl.y + 24}, {tl.x + 120, tl.y + 120}, C(0xffffff, .15f), 18);
        textAt(dl, fBig, 32, {tl.x + 24, tl.y + 134}, C(0xffffff), TNAME[i]);
        fs::path v = i == 0 ? G.player : G.studio;
        std::string vs = v.empty() ? "не найдено" : S(v.filename());
        textAt(dl, fReg, 16, {tl.x + 24, tl.y + 178}, C(0xffffff, .85f), vs.c_str());
        textAt(dl, fSmall, 14, {tl.x + 24, tl.y + 200}, C(0xffffff, .7f), ok ? "готово к запуску" : "установи с roblox.com или укажи путь в настройках");
        if (cfg.target == i) {
            dl->AddRectFilled({tl.x + sz.x - 118, tl.y + 16}, {tl.x + sz.x - 16, tl.y + 44}, C(0xffffff, .95f), 14);
            textCenter(dl, fBold, 14, {tl.x + sz.x - 67, tl.y + 30}, C(col), "ВЫБРАНО");
        }
        if (h.clicked) { cfg.target = i; cfgDirty = true; goPage(0); }
    }
    ImVec2 q{o.x + 40, o.y + 450};
    Hit d = hit("libdl", q, {260, 40});
    dl->AddRectFilled(q, {q.x + 260, q.y + 40}, C(MIX(PANEL2, ACa(), .4f * d.hv)), 12);
    textCenter(dl, fBold, 15, {q.x + 130, q.y + 20}, C(TXT), "Скачать Roblox (roblox.com)");
    if (d.clicked) shellOpen("https://www.roblox.com/download");
}

// ===================== вход (первый запуск) =====================
static void drawOnboarding(ImVec2 ds, float dt) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ga = 1;
    drawScene(dl, {0, 0}, ds, dt);
    dl->AddRectFilled({0, 0}, ds, C(0x000000, .3f));
    ImVec2 sz{560, 380}, tl{(ds.x - sz.x) / 2, (ds.y - sz.y) / 2};
    float glow = .5f + .5f * std::sin((float)ImGui::GetTime() * 2);
    dl->AddRectFilled({tl.x - 4, tl.y - 4}, {tl.x + sz.x + 4, tl.y + sz.y + 4}, C(ACa(), .08f + .08f * glow), 28);
    dl->AddRectFilled(tl, {tl.x + sz.x, tl.y + sz.y}, C(PANEL, .96f), 24);
    textCenter(dl, fBig, 34, {tl.x + sz.x / 2, tl.y + 52}, C(TXT), "RBX LAUNCHER");
    textCenter(dl, fReg, 17, {tl.x + sz.x / 2, tl.y + 96}, C(MUTED), "Введи свой ник в Roblox: загрузим твоего 3D-персонажа и друзей");
    ImGui::SetCursorScreenPos({tl.x + 50, tl.y + 140});
    ImGui::SetNextItemWidth(sz.x - 100);
    bool enter = ImGui::InputTextWithHint("##nick", "Ник в Roblox", G.nickBuf, sizeof(G.nickBuf), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SetCursorScreenPos({tl.x + 50, tl.y + 200});
    bool go = AccBtn("Войти", {sz.x - 100, 52}) || enter;
    if (go && G.nickBuf[0] && G.loginState != 1) { setStr(cfg.nick, 64, G.nickBuf); cfgDirty = true; startLogin(); }
    if (G.loginState == 1) textCenter(dl, fReg, 16, {tl.x + sz.x / 2, tl.y + 280}, C(ACa()), "Ищу игрока и загружаю скин...");
    if (G.loginState == 2) textCenter(dl, fReg, 16, {tl.x + sz.x / 2, tl.y + 280}, C(0xf87171), G.loginErr.c_str());
    Hit sk = hit("skip", {tl.x + sz.x / 2 - 90, tl.y + 320}, {180, 34});
    textCenter(dl, fReg, 15, {tl.x + sz.x / 2, tl.y + 337}, C(MIX(MUTED, TXT, sk.hv)), "Пропустить, войти позже");
    if (sk.clicked) { cfg.onboarded = true; cfgDirty = true; }
}

// ===================== стиль и общие виджеты =====================
static void applyStyle() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 0; s.ChildRounding = 14; s.FrameRounding = 10; s.GrabRounding = 10; s.PopupRounding = 14;
    s.ScrollbarRounding = 10; s.FramePadding = {12, 8}; s.ItemSpacing = {10, 10}; s.WindowPadding = {16, 14};
    s.FrameBorderSize = 0; s.WindowBorderSize = 0; s.PopupBorderSize = 0;
    auto* c = s.Colors;
    unsigned a = ACa(), b = ACb();
    c[ImGuiCol_Text] = CV(TXT); c[ImGuiCol_TextDisabled] = CV(MUTED);
    c[ImGuiCol_WindowBg] = CV(BG); c[ImGuiCol_ChildBg] = CV(PANEL); c[ImGuiCol_PopupBg] = CV(PANEL);
    c[ImGuiCol_FrameBg] = CV(PANEL2); c[ImGuiCol_FrameBgHovered] = CV(MIX(PANEL2, a, .25f)); c[ImGuiCol_FrameBgActive] = CV(MIX(PANEL2, a, .4f));
    c[ImGuiCol_Button] = CV(PANEL2); c[ImGuiCol_ButtonHovered] = CV(MIX(PANEL2, a, .4f)); c[ImGuiCol_ButtonActive] = CV(b);
    c[ImGuiCol_Header] = CV(b, .6f); c[ImGuiCol_HeaderHovered] = CV(a, .5f); c[ImGuiCol_HeaderActive] = CV(b);
    c[ImGuiCol_CheckMark] = CV(a); c[ImGuiCol_SliderGrab] = CV(a); c[ImGuiCol_SliderGrabActive] = CV(b);
    c[ImGuiCol_ScrollbarBg] = CV(PANEL); c[ImGuiCol_ScrollbarGrab] = CV(PANEL2);
    c[ImGuiCol_ModalWindowDimBg] = CV(0x000000, .6f);
}
static bool AccBtn(const char* l, ImVec2 sz) {
    ImGui::PushStyleColor(ImGuiCol_Button, CV(ACb())); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, CV(ACa()));
    bool r = ImGui::Button(l, sz);
    ImGui::PopStyleColor(2);
    return r;
}
static void pathRow(const char* label, char* buf, size_t n, bool folder) {
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(520);
    if (ImGui::InputTextWithHint("##p", label, buf, n)) cfgDirty = true;
    ImGui::SameLine();
    if (AccBtn("Выбрать...", {0, 0})) { std::string p = pickPath(folder); if (!p.empty()) { setStr(buf, n, p); cfgDirty = true; } }
    ImGui::PopID();
}
static void childBegin(const char* id, ImVec2 o, ImVec2 area) {
    ImGui::SetCursorScreenPos({o.x + 20, o.y + 16});
    ImGui::BeginChild(id, {area.x - 40, area.y - 32}, false);
}

// ===================== страницы =====================
static void pageSky(ImVec2 o, ImVec2 area) {
    ImGui::SetCursorScreenPos({o.x + 16, o.y + 16});
    ImGui::BeginChild("skyL", {330, area.y - 32}, false);
    ImGui::PushFont(fBold); ImGui::TextColored(CV(ACa()), "МОИ НЕБЕСА"); ImGui::PopFont();
    auto mine = mySkies();
    for (auto& n : mine)
        if (ImGui::Selectable(n.c_str(), G.selKind == 0 && G.selKey == n)) { G.selKind = 0; G.selKey = n; loadThumbs(n); }
    if (mine.empty()) ImGui::TextDisabled("пока пусто");
    ImGui::Spacing();
    ImGui::PushFont(fBold); ImGui::TextColored(CV(ACa()), "ИЗ ROBLOX STUDIO"); ImGui::PopFont();
    for (auto& [k, v] : G.sets) {
        std::string label = k; std::replace(label.begin(), label.end(), '|', '/');
        if (ImGui::Selectable(label.c_str(), G.selKind == 1 && G.selKey == k)) { G.selKind = 1; G.selKey = k; for (auto& t : G.thumbs) freeTex(t); }
    }
    if (G.sets.empty()) ImGui::TextDisabled("Studio не найдена");
    ImGui::EndChild();
    ImGui::SetCursorScreenPos({o.x + 362, o.y + 16});
    ImGui::BeginChild("skyR", {area.x - 378, area.y - 32}, false);
    ImGui::PushFont(fBig);
    std::string title = G.selKind < 0 ? "Выбери небо слева" : G.selKey;
    std::replace(title.begin(), title.end(), '|', '/');
    ImGui::TextWrapped("%s", title.c_str());
    ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text, CV(MUTED));
    ImGui::TextWrapped("Наборы из Roblox Studio ищутся автоматически. Свои: папка с 6 картинками (bk, dn, ft, lf, rt, up) или одна картинка. "
                       "Работает в играх без собственного неба; после смены нужен перезаход в игру. Выбранное своё небо показывается и фоном лаунчера.");
    ImGui::PopStyleColor();
    if (G.selKind == 0) {
        const char* nm[6] = {"сзади", "низ", "спереди", "слева", "справа", "верх"};
        for (int i = 0; i < 6; i++) {
            ImGui::BeginGroup();
            if (G.thumbs[i].srv) ImGui::Image(TID(G.thumbs[i]), {150, 150}); else ImGui::Dummy({150, 150});
            ImGui::TextDisabled("%s", nm[i]);
            ImGui::EndGroup();
            if (i % 3 != 2) ImGui::SameLine();
        }
    }
    if (AccBtn("Применить", {170, 42})) { if (G.selKind >= 0) skyUse(G.selKind == 0 ? "mine" : "studio", G.selKey); else say("Сначала выбери небо"); }
    ImGui::SameLine();
    if (ImGui::Button("Удалить", {130, 42}) && G.selKind == 0) {
        std::error_code ec; fs::remove_all(SKIES / P(G.selKey), ec); G.selKind = -1; for (auto& t : G.thumbs) freeTex(t);
    }
    ImGui::SameLine();
    if (ImGui::Button("Оригинал", {140, 42})) skyRestore();
    if (ImGui::Button("Добавить папку (6 граней)", {250, 42})) {
        std::string d = pickPath(true);
        if (!d.empty()) {
            FaceSet f;
            if (detectFaces(P(d), f)) { G.pending = f; G.askName = true; G.nameBuf[0] = 0; }
            else say("Нужно 6 картинок: bk/dn/ft/lf/rt/up (или back/down/front/left/right/top) в названии");
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Добавить одну картинку", {230, 42})) {
        std::string f = pickPath(false);
        if (!f.empty()) { for (auto& p : G.pending) p = P(f); G.askName = true; G.nameBuf[0] = 0; }
    }
    ImGui::EndChild();
}
static void pageOpt(ImVec2 o, ImVec2 area) {
    childBegin("opt", o, area);
    Flags& f = cfg.fl;
    ImGui::PushFont(fBig); ImGui::Text("Оптимизация игры"); ImGui::PopFont();
    ImGui::TextDisabled("Настройки самого Roblox (FPS, текстуры, тени), а не лаунчера.");
    for (int i = 0; i < 3; i++) {
        if (i) ImGui::SameLine();
        if (ImGui::Button(PRESETS[i].name, {160, 40})) {
            f.fps = PRESETS[i].fps; f.tex = PRESETS[i].tex; f.msaa = PRESETS[i].msaa; f.grass = PRESETS[i].grass;
            f.shadows = PRESETS[i].shadows; f.postfx = PRESETS[i].postfx; f.d3d11 = true; f.enabled = true; cfgDirty = true;
        }
    }
    bool ch = false;
    ch |= ImGui::Checkbox("Включить оптимизацию (писать флаги при запуске)", &f.enabled);
    ch |= ImGui::Checkbox("Применять и к Roblox Studio", &f.toStudio);
    ch |= ImGui::Checkbox("Убрать траву", &f.grass);
    ch |= ImGui::Checkbox("Упрощённые тени (Voxel)", &f.shadows);
    ch |= ImGui::Checkbox("Отключить пост-эффекты", &f.postfx);
    ch |= ImGui::Checkbox("Предпочитать DirectX 11", &f.d3d11);
    ImGui::SetNextItemWidth(420);
    ch |= ImGui::SliderInt("Лимит FPS", &f.fps, 30, 999);
    ImGui::SetNextItemWidth(420);
    ch |= ImGui::SliderInt("Качество текстур (0 мин, 3 макс)", &f.tex, 0, 3);
    ImGui::SetNextItemWidth(120);
    ch |= ImGui::Combo("Сглаживание MSAA", &f.msaa, "0\0" "1\0" "2\0" "4\0");
    ImGui::TextDisabled("Свои флаги (JSON), для опытных:");
    ch |= ImGui::InputTextMultiline("##extra", f.extra, sizeof(f.extra), {620, 90});
    if (ch) cfgDirty = true;
    if (AccBtn("Сохранить и применить", {240, 44})) optWrite();
    ImGui::SameLine();
    if (ImGui::Button("Удалить все флаги", {190, 44})) { removeFlags({G.player, G.studio}); say("Флаги удалены"); }
    ImGui::PushStyleColor(ImGuiCol_Text, CV(MUTED));
    ImGui::TextWrapped("Roblox сам решает, какие флаги принимать: неизвестные или запрещённые он игнорирует. Используй на свой риск.");
    ImGui::PopStyleColor();
    ImGui::EndChild();
}
static void pageMods(ImVec2 o, ImVec2 area) {
    childBegin("mods", o, area);
    ImGui::PushFont(fBig); ImGui::Text("Визуалы в игре"); ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text, CV(MUTED));
    ImGui::TextWrapped("Подмена файлов самого клиента Roblox: курсор, звук смерти и любые файлы из папки content. Всё кладётся в папку Mods лаунчера "
                       "и копируется в установленный Roblox при запуске (оригиналы сохраняются, можно откатить). Небо настраивается на вкладке «Небо».");
    ImGui::PopStyleColor();
    ImGui::TextColored(CV(ACa()), "Быстрые подмены");
    if (AccBtn("Свой курсор (картинка)...", {260, 42})) { std::string p = pickPath(false, 1); if (!p.empty()) say(setCursorMod(p)); }
    ImGui::SameLine();
    if (AccBtn("Свой звук смерти (.ogg)...", {260, 42})) { std::string p = pickPath(false, 2); if (!p.empty()) say(setSoundMod(p)); }
    ImGui::TextColored(CV(ACa()), "Любые файлы");
    ImGui::TextWrapped("Положи файлы в папку Mods с той же структурой, как в папке версии Roblox (например Mods\\content\\textures\\...). Они заменят оригиналы.");
    if (ImGui::Button("Открыть папку Mods", {220, 42})) { std::error_code ec; fs::create_directories(MODS, ec); shellOpen(S(MODS)); }
    ImGui::SameLine();
    if (AccBtn("Применить моды сейчас", {240, 42})) { std::string m = applyMods(G.player); say(m.empty() ? "В папке Mods пусто или Roblox не найден" : m); }
    ImGui::SameLine();
    if (ImGui::Button("Откатить моды", {190, 42})) say(restoreMods(G.player));
    ImGui::TextDisabled("Файлы в Mods:");
    std::error_code ec;
    int n = 0;
    if (fs::exists(MODS, ec))
        for (auto it = fs::recursive_directory_iterator(MODS, ec); !ec && it != fs::recursive_directory_iterator() && n < 40; it.increment(ec))
            if (it->is_regular_file(ec)) { ImGui::BulletText("%s", S(fs::relative(it->path(), MODS, ec)).c_str()); n++; }
    if (!n) ImGui::TextDisabled("пока пусто");
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, CV(MUTED));
    ImGui::TextWrapped("Следы за персонажем, круги при прыжке и анимации убийств лаунчер сделать не может: такие эффекты рисуются кодом внутри игры, "
                       "а вмешательство в код клиента Roblox запрещено правилами и ведёт к бану.");
    ImGui::PopStyleColor();
    ImGui::EndChild();
}
static void pageSettings(ImVec2 o, ImVec2 area) {
    childBegin("set", o, area);
    bool ch = false;
    ImGui::PushFont(fBig); ImGui::Text("Настройки"); ImGui::PopFont();
    ImGui::TextColored(CV(ACa()), "Профиль");
    ImGui::Text("Игрок: %s", cfg.nick[0] ? cfg.nick : "не указан");
    ImGui::SameLine();
    if (AccBtn("Сменить игрока", {0, 0})) { setStr(G.nickBuf, 64, cfg.nick); G.loginState = 0; cfg.onboarded = false; cfgDirty = true; }
    ImGui::SameLine();
    if (ImGui::Button("Обновить скин и друзей")) startLogin();
    pathRow("Своя картинка по центру вместо 3D (необязательно)", cfg.centerImg, sizeof(cfg.centerImg), false);
    ImGui::SetNextItemWidth(520);
    ch |= ImGui::InputTextWithHint("##game", "ID игры (place id). Пусто: запустится клиент Roblox", cfg.game, sizeof(cfg.game));
    ImGui::TextColored(CV(ACa()), "Внешний вид лаунчера");
    ImGui::SetNextItemWidth(200);
    if (ImGui::Combo("Цвет акцента", &cfg.accent, "Фиолетовый\0Голубой\0Розовый\0Зелёный\0Оранжевый\0")) { applyStyle(); ch = true; }
    ImGui::SetNextItemWidth(200);
    ch |= ImGui::Combo("Частицы", &cfg.vstyle, "Искры\0Снег\0Пузыри\0Нет\0");
    ImGui::SetNextItemWidth(300);
    ch |= ImGui::SliderInt("Количество частиц", &cfg.vcount, 10, 150);
    ch |= ImGui::Checkbox("Кольца под персонажем", &cfg.ring);
    ch |= ImGui::Checkbox("Анимации", &cfg.anim);
    ch |= ImGui::Checkbox("Персонаж медленно вращается сам", &cfg.autoRotate);
    ch |= ImGui::Checkbox("Перевернуть текстуры скина (если выглядит неправильно)", &cfg.flipV);
    if (ImGui::Button("Сбросить раскладку блоков", {260, 38})) { cfg.layout = defLayout(); ch = true; }
    ImGui::TextColored(CV(ACa()), "Оверлей поверх игры");
    bool hk = false;
    hk |= ImGui::Checkbox("Включить оверлей (небо и оптимизация по горячей клавише, лаунчер должен быть запущен)", &cfg.overlay);
    int idx = cfg.hotkey - 1;
    ImGui::SetNextItemWidth(120);
    if (ImGui::Combo("Горячая клавиша", &idx, "F1\0F2\0F3\0F4\0F5\0F6\0F7\0F8\0F9\0F10\0F11\0F12\0")) { cfg.hotkey = idx + 1; hk = true; }
    if (hk) { registerHotkey(); ch = true; }
    ImGui::TextColored(CV(ACa()), "Запуск");
    ch |= ImGui::Checkbox("Автоприменять небо, моды и оптимизацию (в том числе после обновления Roblox)", &cfg.autoApply);
    ch |= ImGui::Checkbox("Сворачивать лаунчер после запуска игры (оверлей работает, пока он открыт)", &cfg.minAfter);
    ImGui::TextColored(CV(ACa()), "Пути (оставь пустыми для автопоиска; нужна папка version-xxxx)");
    pathRow("Папка Roblox Player", cfg.playerPath, sizeof(cfg.playerPath), true);
    pathRow("Папка Roblox Studio", cfg.studioPath, sizeof(cfg.studioPath), true);
    if (ch) cfgDirty = true;
    ImGui::EndChild();
}
static void drawOverlay(ImVec2 ds) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled({0, 0}, {ds.x, 50}, C(PANEL));
    textAt(dl, fBold, 18, {16, 14}, C(ACa()), "RBX · Небо и оптимизация");
    Hit hc = hit("ovclose", {ds.x - 46, 10}, {32, 30});
    dl->AddRectFilled({ds.x - 46, 10}, {ds.x - 14, 40}, C(MIX(PANEL2, ACa(), .4f * hc.hv)), 8);
    textCenter(dl, fBold, 16, {ds.x - 30, 25}, C(TXT), "X");
    if (hc.clicked) toggleOverlay();
    for (int i = 0; i < 2; i++) {
        ImVec2 p{16.f + i * ((ds.x - 40) / 2 + 8), 62}, s{(ds.x - 40) / 2, 36};
        bool on = (G.overlayTab ? 1 : 0) == i;
        Hit h = hit(i ? "ovt1" : "ovt0", p, s);
        dl->AddRectFilled(p, {p.x + s.x, p.y + s.y}, C(on ? ACb() : MIX(PANEL2, ACa(), .3f * h.hv)), 12);
        textCenter(dl, fBold, 15, {p.x + s.x / 2, p.y + s.y / 2}, C(0xffffff), i ? "Оптимизация" : "Небо");
        if (h.clicked) G.overlayTab = i == 1;
    }
    ImGui::SetCursorScreenPos({12, 108});
    ImGui::BeginChild("ovl", {ds.x - 24, ds.y - 108 - 70}, false);
    if (!G.overlayTab) {
        for (auto& n : mySkies()) if (ImGui::Button(("Моё: " + n).c_str(), {ImGui::GetContentRegionAvail().x, 36})) skyUse("mine", n);
        for (auto& [k, v] : G.sets) {
            std::string l = "Studio: " + k; std::replace(l.begin(), l.end(), '|', '/');
            if (ImGui::Button(l.c_str(), {ImGui::GetContentRegionAvail().x, 36})) skyUse("studio", k);
        }
        if (ImGui::Button("Оригинальное небо", {ImGui::GetContentRegionAvail().x, 36})) skyRestore();
    } else {
        for (int i = 0; i < 3; i++) if (ImGui::Button(PRESETS[i].name, {ImGui::GetContentRegionAvail().x, 36})) optQuick(i);
        if (ImGui::Button("Выключить оптимизацию", {ImGui::GetContentRegionAvail().x, 36})) optQuick(-1);
    }
    ImGui::EndChild();
    ImGui::SetCursorScreenPos({16, ds.y - 60});
    ImGui::PushStyleColor(ImGuiCol_Text, CV(MUTED));
    ImGui::PushTextWrapPos(ds.x - 16);
    ImGui::TextWrapped("%s", G.status.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

static void frame(float dt) {
    pollAsync();
    reloadCenter();
    updateBg();
    double now = ImGui::GetTime();
    if (now - G.lastWatch > 4) { G.lastWatch = now; watchVersions(); }
    if (cfgDirty && now - G.lastSave > 1 && !ImGui::IsAnyItemActive()) { G.lastSave = now; saveCfg(); }
    G.fade = std::min(1.f, G.fade + dt * 5);
    ga = G.fade;
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 ds = io.DisplaySize;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(ds);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::Begin("root", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                      ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (!cfg.onboarded) drawOnboarding(ds, dt);
    else if (G.overlayMode) { ga = 1; drawOverlay(ds); }
    else {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float NAV = 58, STAT = 26;
        dl->AddRectFilled({0, 0}, {ds.x, NAV}, IM_COL32(20, 24, 41, 255));
        ga = 1;
        textAt(dl, fBold, 22, {22, 15}, C(ACa()), "RBX LAUNCHER");
        const char* names[5] = {"Главная", "Небо", "Оптимизация", "Визуалы в игре", "Настройки"};
        float x = 250;
        for (int i = 0; i < 5; i++) {
            float w = textSize(fBold, 16, names[i]).x + 40;
            ImVec2 p{x, 11}, s{w, 36};
            Hit h = hit(("nav" + std::to_string(i)).c_str(), p, s);
            if (G.page == i || (i == 0 && G.page == 5)) dl->AddRectFilled(p, {p.x + s.x, p.y + s.y}, C(ACb()), 18);
            else if (h.hv > .01f) dl->AddRectFilled(p, {p.x + s.x, p.y + s.y}, C(PANEL2, h.hv), 18);
            textCenter(dl, fBold, 16, {p.x + s.x / 2, p.y + s.y / 2}, C(TXT), names[i]);
            if (h.clicked && G.page != i) goPage(i);
            x += w + 6;
        }
        ga = G.fade;
        ImVec2 o{0, NAV}, area{ds.x, ds.y - NAV - STAT};
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, std::max(.02f, ga));
        switch (G.page) {
            case 0: drawHome(o, area, dt); break;
            case 1: pageSky(o, area); break;
            case 2: pageOpt(o, area); break;
            case 3: pageMods(o, area); break;
            case 4: pageSettings(o, area); break;
            default: drawLibrary(o, area, dt); break;
        }
        ImGui::PopStyleVar();
        ga = 1;
        dl->AddRectFilled({0, ds.y - STAT}, {ds.x, ds.y}, C(BG));
        textAt(dl, fSmall, 14, {16, ds.y - STAT + 5}, C(MUTED), G.status.c_str());
    }
    if (G.askName) { ImGui::OpenPopup("Название неба"); G.askName = false; }
    ImGui::SetNextWindowPos({ds.x / 2, ds.y / 2}, ImGuiCond_Always, {.5f, .5f});
    if (ImGui::BeginPopupModal("Название неба", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::SetNextItemWidth(320);
        ImGui::InputText("##nm", G.nameBuf, sizeof(G.nameBuf));
        if (AccBtn("Сохранить", {150, 38}) && G.nameBuf[0]) {
            std::string n = saveSky(G.nameBuf, G.pending);
            G.selKind = 0; G.selKey = n; loadThumbs(n); say("Небо добавлено");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Отмена", {150, 38})) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::End();
}

// ===================== окно =====================
static LRESULT WINAPI WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (ImGui_ImplWin32_WndProcHandler(h, m, w, l)) return true;
    switch (m) {
        case WM_SIZE:
            if (g_dev && w != SIZE_MINIMIZED) {
                freeRTV();
                g_sc->ResizeBuffers(0, LOWORD(l), HIWORD(l), DXGI_FORMAT_UNKNOWN, 0);
                createRTV();
            }
            return 0;
        case WM_HOTKEY: if (w == 1) toggleOverlay(); return 0;
        case WM_SYSCOMMAND: if ((w & 0xfff0) == SC_KEYMENU) return 0; break;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int) {
    ImGui_ImplWin32_EnableDpiAwareness();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Gdiplus::GdiplusStartupInput gi;
    Gdiplus::GdiplusStartup(&gdipToken, &gi, nullptr);
    BASE = envPath(L"APPDATA") / "RbxLauncher";
    CFGF = BASE / "config.json"; BACKUP = BASE / "backup"; SKIES = BASE / "skies"; AVATARF = BASE / "avatar.png"; MODS = BASE / "Mods";
    std::error_code ec;
    fs::create_directories(SKIES, ec);
    fs::create_directories(MODS, ec);
    loadCfg();
    setStr(G.nickBuf, 64, cfg.nick);

    WNDCLASSEXW wc{sizeof(wc), CS_CLASSDC, WndProc, 0, 0, inst, LoadIconW(nullptr, MAKEINTRESOURCEW(32512)), LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)), nullptr, nullptr, L"RbxLauncherWnd", nullptr};
    RegisterClassExW(&wc);
    g_hwnd = CreateWindowW(wc.lpszClassName, L"RBX Launcher", WS_OVERLAPPEDWINDOW, 80, 40, 1280, 800, nullptr, nullptr, inst, nullptr);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_hwnd, 20, &dark, sizeof(dark));
    if (!createDevice(g_hwnd)) { MessageBoxW(nullptr, L"Не удалось запустить DirectX 11", L"RBX Launcher", MB_ICONERROR); return 1; }
    createRTV();
    ShowWindow(g_hwnd, SW_SHOWMAXIMIZED);
    UpdateWindow(g_hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    const ImWchar* rg = io.Fonts->GetGlyphRangesCyrillic();
    auto font = [&](const char* f, float sz) -> ImFont* {
        std::string p = std::string("C:\\Windows\\Fonts\\") + f;
        return fs::exists(p) ? io.Fonts->AddFontFromFileTTF(p.c_str(), sz, nullptr, rg) : nullptr;
    };
    fReg = font("segoeui.ttf", 18); fSmall = font("segoeui.ttf", 14); fBold = font("segoeuib.ttf", 18); fBig = font("segoeuib.ttf", 28);
    if (!fReg) { fReg = io.Fonts->AddFontDefault(); fSmall = fBold = fBig = fReg; }
    if (!fSmall) fSmall = fReg;
    if (!fBold) fBold = fReg;
    if (!fBig) fBig = fBold;
    io.FontDefault = fReg;
    applyStyle();
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);
    init3D();

    { Img im; if (loadImgFile(AVATARF, im)) G.avatar = makeTex(im); }
    registerHotkey();
    if (cfg.onboarded && cfg.nick[0]) startLogin();

    bool done = false;
    while (!done) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;
        if (IsIconic(g_hwnd)) { Sleep(60); continue; }
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        frame(io.DeltaTime);
        ImGui::Render();
        render3D();
        const float clear[4] = {11 / 255.f, 13 / 255.f, 23 / 255.f, 1};
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_sc->Present(1, 0);
    }
    if (cfgDirty) saveCfg();
    UnregisterHotKey(g_hwnd, 1);
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    freeRTV();
    if (g_sc) g_sc->Release();
    if (g_ctx) g_ctx->Release();
    if (g_dev) g_dev->Release();
    DestroyWindow(g_hwnd);
    UnregisterClassW(wc.lpszClassName, inst);
    Gdiplus::GdiplusShutdown(gdipToken);
    return 0;
}
