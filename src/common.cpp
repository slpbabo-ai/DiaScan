#include "common.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <ctime>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <map>

std::wstring Utf8ToWide(const std::string& str) {
    if (str.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, str.data(), (int)str.size(), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.data(), (int)str.size(), &out[0], len);
    return out;
}

std::string WideToUtf8(const std::wstring& wstr) {
    if (wstr.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, wstr.data(), (int)wstr.size(), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr.data(), (int)wstr.size(), &out[0], len, nullptr, nullptr);
    return out;
}

std::string WideToAcp(const std::wstring& wstr) {
    if (wstr.empty()) return "";
    int len = WideCharToMultiByte(CP_ACP, 0, wstr.data(), (int)wstr.size(), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(len, '\0');
    WideCharToMultiByte(CP_ACP, 0, wstr.data(), (int)wstr.size(), &out[0], len, nullptr, nullptr);
    return out;
}

std::wstring GetExeDir() {
    wchar_t buf[MAX_PATH * 4] = {0};
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(wchar_t)));
    std::wstring full(buf, n);
    size_t pos = full.find_last_of(L"\\/");
    if (pos != std::wstring::npos) return full.substr(0, pos);
    return L".";
}

std::wstring GetConfigFilePath() {
    return GetExeDir() + L"\\DiaScan_config.json";
}

bool FileExistsW(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool DirExistsW(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool EnsureDirRecursiveW(const std::wstring& path) {
    if (path.empty()) return false;
    if (DirExistsW(path)) return true;
    for (size_t i = 0; i < path.size(); ++i) {
        if (path[i] == L'\\' || path[i] == L'/') {
            if (i > 0 && !(i == 2 && path[1] == L':')) {
                std::wstring sub = path.substr(0, i);
                if (!DirExistsW(sub)) {
                    CreateDirectoryW(sub.c_str(), nullptr);
                }
            }
        }
    }
    if (!DirExistsW(path)) {
        CreateDirectoryW(path.c_str(), nullptr);
    }
    return DirExistsW(path);
}

std::string TrimUtf8(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (unsigned char)s[a] <= 0x20) ++a;
    size_t b = s.size();
    while (b > a && (unsigned char)s[b - 1] <= 0x20) --b;
    return s.substr(a, b - a);
}

std::string NowTimeStr() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
    return buf;
}

int64_t NowUnixSeconds() {
    return static_cast<int64_t>(std::time(nullptr));
}

static int GcdInt(int a, int b) {
    a = std::abs(a);
    b = std::abs(b);
    while (b != 0) {
        int t = a % b;
        a = b;
        b = t;
    }
    return a == 0 ? 1 : a;
}

std::string ComputeAspectLabel(int w, int h) {
    if (w <= 0 || h <= 0) return "unknown";
    int hi = std::max(w, h);
    int lo = std::min(w, h);
    double r = (double)hi / (double)lo;
    struct KnownRatio { double ratio; const char* land; const char* port; };
    static const KnownRatio kKnown[] = {
        { 16.0 / 9.0,  "16:9",   "9:16"   },
        { 16.0 / 10.0, "16:10",  "10:16"  },
        { 18.0 / 9.0,  "18:9",   "9:18"   },
        { 18.5 / 9.0,  "18.5:9", "9:18.5" },
        { 19.0 / 9.0,  "19:9",   "9:19"   },
        { 19.5 / 9.0,  "19.5:9", "9:19.5" },
        { 20.0 / 9.0,  "20:9",   "9:20"   },
        { 20.5 / 9.0,  "20.5:9", "9:20.5" },
        { 21.0 / 9.0,  "21:9",   "9:21"   },
        { 4.0  / 3.0,  "4:3",    "3:4"    },
    };
    for (const auto& kr : kKnown) {
        if (std::fabs(r - kr.ratio) < 0.025) {
            return (w >= h) ? kr.land : kr.port;
        }
    }
    int g = GcdInt(w, h);
    return std::to_string(w / g) + ":" + std::to_string(h / g);
}

void ResolveActiveDiaRoi(
    const AppConfig& cfg,
    const std::string& serial,
    int imgW,
    int imgH,
    RectPct& outDia,
    std::string& outSourceLabel
) {
    if (!serial.empty()) {
        std::string skey = "serial:" + serial;
        for (const auto& p : cfg.res_profiles) {
            if (p.key == skey) {
                outDia = p.dia_roi;
                outSourceLabel = "이 기기 전용 (" + serial + ")";
                return;
            }
        }
    }
    if (imgW > 0 && imgH > 0) {
        std::string rkey = std::to_string(imgW) + "x" + std::to_string(imgH);
        for (const auto& p : cfg.res_profiles) {
            if (p.key == rkey) {
                outDia = p.dia_roi;
                outSourceLabel = "해상도 전용 (" + rkey + ")";
                return;
            }
        }
        std::string aspect = ComputeAspectLabel(imgW, imgH);
        std::string akey = "aspect:" + aspect;
        for (const auto& p : cfg.res_profiles) {
            if (p.key == akey) {
                outDia = p.dia_roi;
                outSourceLabel = "화면비 전용 (" + aspect + ")";
                return;
            }
        }
    }
    outDia = cfg.default_dia_roi;
    outSourceLabel = "전체 기기 기본값";
}

void UpsertDiaProfile(
    AppConfig& cfg,
    const std::string& key,
    const RectPct& dia
) {
    for (auto& p : cfg.res_profiles) {
        if (p.key == key) {
            p.dia_roi = dia;
            return;
        }
    }
    ResolutionRoiProfile np;
    np.key = key;
    np.dia_roi = dia;
    cfg.res_profiles.push_back(np);
}

bool RemoveDiaProfile(AppConfig& cfg, const std::string& key) {
    for (auto it = cfg.res_profiles.begin(); it != cfg.res_profiles.end(); ++it) {
        if (it->key == key) {
            cfg.res_profiles.erase(it);
            return true;
        }
    }
    return false;
}

// ---------------- Minimal Self-Contained JSON Parser & Writer ----------------
namespace {

struct JsonVal {
    enum Type { NUL, BOOL, NUM, STR, ARR, OBJ } type = NUL;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<JsonVal> arr;
    std::map<std::string, JsonVal> obj;

    const JsonVal* get(const char* k) const {
        if (type != OBJ) return nullptr;
        auto it = obj.find(k);
        return (it == obj.end()) ? nullptr : &it->second;
    }
    std::string strOr(const char* k, const std::string& def) const {
        const JsonVal* v = get(k);
        return (v && v->type == STR) ? v->s : def;
    }
    double numOr(const char* k, double def) const {
        const JsonVal* v = get(k);
        return (v && v->type == NUM) ? v->n : def;
    }
    int64_t i64Or(const char* k, int64_t def) const {
        const JsonVal* v = get(k);
        return (v && v->type == NUM) ? static_cast<int64_t>(std::llround(v->n)) : def;
    }
    int intOr(const char* k, int def) const {
        const JsonVal* v = get(k);
        return (v && v->type == NUM) ? static_cast<int>(std::llround(v->n)) : def;
    }
    bool boolOr(const char* k, bool def) const {
        const JsonVal* v = get(k);
        return (v && v->type == BOOL) ? v->b : def;
    }
};

class JsonParser {
    const std::string& src;
    size_t i = 0;

    void skipWs() {
        while (i < src.size() && (unsigned char)src[i] <= 0x20) ++i;
    }

    bool parseString(std::string& out) {
        if (i >= src.size() || src[i] != '"') return false;
        ++i;
        out.clear();
        while (i < src.size()) {
            char c = src[i++];
            if (c == '"') return true;
            if (c == '\\') {
                if (i >= src.size()) return false;
                char e = src[i++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (i + 4 > src.size()) return false;
                        unsigned int cp = 0;
                        for (int k = 0; k < 4; ++k) {
                            char hc = src[i++];
                            cp <<= 4;
                            if (hc >= '0' && hc <= '9') cp |= (hc - '0');
                            else if (hc >= 'a' && hc <= 'f') cp |= (hc - 'a' + 10);
                            else if (hc >= 'A' && hc <= 'F') cp |= (hc - 'A' + 10);
                        }
                        if (cp < 0x80) out.push_back((char)cp);
                        else if (cp < 0x800) {
                            out.push_back((char)(0xC0 | (cp >> 6)));
                            out.push_back((char)(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back((char)(0xE0 | (cp >> 12)));
                            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back((char)(0x80 | (cp & 0x3F)));
                        }
                        break;
                    }
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

public:
    explicit JsonParser(const std::string& s) : src(s) {}

    bool parseVal(JsonVal& v) {
        skipWs();
        if (i >= src.size()) return false;
        char c = src[i];
        if (c == '"') {
            v.type = JsonVal::STR;
            return parseString(v.s);
        } else if (c == '{') {
            v.type = JsonVal::OBJ;
            ++i;
            skipWs();
            if (i < src.size() && src[i] == '}') { ++i; return true; }
            while (i < src.size()) {
                skipWs();
                std::string key;
                if (!parseString(key)) return false;
                skipWs();
                if (i >= src.size() || src[i] != ':') return false;
                ++i;
                JsonVal child;
                if (!parseVal(child)) return false;
                v.obj[key] = std::move(child);
                skipWs();
                if (i < src.size() && src[i] == ',') { ++i; continue; }
                if (i < src.size() && src[i] == '}') { ++i; return true; }
                return false;
            }
            return false;
        } else if (c == '[') {
            v.type = JsonVal::ARR;
            ++i;
            skipWs();
            if (i < src.size() && src[i] == ']') { ++i; return true; }
            while (i < src.size()) {
                JsonVal elem;
                if (!parseVal(elem)) return false;
                v.arr.push_back(std::move(elem));
                skipWs();
                if (i < src.size() && src[i] == ',') { ++i; continue; }
                if (i < src.size() && src[i] == ']') { ++i; return true; }
                return false;
            }
            return false;
        } else if (src.compare(i, 4, "true") == 0) {
            v.type = JsonVal::BOOL; v.b = true; i += 4; return true;
        } else if (src.compare(i, 5, "false") == 0) {
            v.type = JsonVal::BOOL; v.b = false; i += 5; return true;
        } else if (src.compare(i, 4, "null") == 0) {
            v.type = JsonVal::NUL; i += 4; return true;
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            const char* start = src.c_str() + i;
            char* endp = nullptr;
            double d = std::strtod(start, &endp);
            if (endp == start) return false;
            v.type = JsonVal::NUM;
            v.n = d;
            i = (size_t)(endp - src.c_str());
            return true;
        }
        return false;
    }
};

std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", (unsigned int)c);
                    out += buf;
                } else {
                    out.push_back((char)c);
                }
                break;
        }
    }
    return out;
}

std::string FmtDouble(double d) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.2f", d);
    return buf;
}

void ParseRoiJson(const JsonVal* obj, RectPct& r) {
    if (!obj || obj->type != JsonVal::OBJ) return;
    r.x = std::clamp(obj->numOr("x", r.x), 0.0, 99.5);
    r.y = std::clamp(obj->numOr("y", r.y), 0.0, 99.5);
    r.w = std::clamp(obj->numOr("w", r.w), 0.2, 100.0 - r.x);
    r.h = std::clamp(obj->numOr("h", r.h), 0.2, 100.0 - r.y);
}

std::string RoiToJson(const RectPct& r) {
    return "{ \"x\": " + FmtDouble(r.x) + ", \"y\": " + FmtDouble(r.y) +
           ", \"w\": " + FmtDouble(r.w) + ", \"h\": " + FmtDouble(r.h) + " }";
}

} // namespace

bool LoadAppConfig(const std::wstring& path, AppConfig& cfg, std::string& errOut) {
    if (!FileExistsW(path)) return true;
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        errOut = "설정 파일을 열 수 없습니다.";
        return false;
    }
    DWORD sz = GetFileSize(hf, nullptr);
    std::string raw;
    if (sz > 0 && sz != INVALID_FILE_SIZE) {
        raw.resize(sz);
        DWORD rd = 0;
        ReadFile(hf, &raw[0], sz, &rd, nullptr);
        raw.resize(rd);
    }
    CloseHandle(hf);

    if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) {
        raw.erase(0, 3);
    }

    JsonParser parser(raw);
    JsonVal root;
    if (!parser.parseVal(root) || root.type != JsonVal::OBJ) {
        errOut = "설정 파일(JSON) 형식이 올바르지 않습니다.";
        return false;
    }

    cfg.adb_mode = root.strOr("adb_mode", cfg.adb_mode);
    cfg.custom_adb_path = root.strOr("custom_adb_path", cfg.custom_adb_path);
    cfg.auto_interval_sec = std::clamp(root.intOr("auto_interval_sec", cfg.auto_interval_sec), 5, 86400);
    cfg.highlight_on_select = root.boolOr("highlight_on_select", cfg.highlight_on_select);
    cfg.use_min_win_height = root.boolOr("use_min_win_height", cfg.use_min_win_height);
    cfg.scrcpy_min_height = std::clamp(root.intOr("scrcpy_min_height", cfg.scrcpy_min_height), 100, 8000);
    cfg.trim_black_bars = root.boolOr("trim_black_bars", cfg.trim_black_bars);

    cfg.upscale_factor = std::clamp(root.intOr("upscale_factor", cfg.upscale_factor), 2, 4);
    cfg.dia_preproc_mode = std::clamp(root.intOr("dia_preproc_mode", cfg.dia_preproc_mode), 0, 3);
    cfg.dia_threshold = std::clamp(root.intOr("dia_threshold", cfg.dia_threshold), 10, 250);
    cfg.dia_multipass = root.boolOr("dia_multipass", root.boolOr("name_multipass", cfg.dia_multipass));

    ParseRoiJson(root.get("default_dia_roi"), cfg.default_dia_roi);

    const JsonVal* profs = root.get("res_profiles");
    if (profs && profs->type == JsonVal::ARR) {
        cfg.res_profiles.clear();
        for (const auto& item : profs->arr) {
            if (item.type != JsonVal::OBJ) continue;
            ResolutionRoiProfile p;
            p.key = item.strOr("key", "");
            if (p.key.empty()) continue;
            p.dia_roi = cfg.default_dia_roi;
            ParseRoiJson(item.get("dia_roi"), p.dia_roi);
            cfg.res_profiles.push_back(p);
        }
    }

    const JsonVal* phonesArr = root.get("phones");
    if (phonesArr && phonesArr->type == JsonVal::ARR) {
        cfg.phones.clear();
        for (const auto& item : phonesArr->arr) {
            if (item.type != JsonVal::OBJ) continue;
            PhoneEntry pe;
    pe.serial = TrimUtf8(item.strOr("serial", ""));
    if (pe.serial.empty()) continue;
    pe.char_name = TrimUtf8(item.strOr("char_name", ""));
    pe.server_name = TrimUtf8(item.strOr("server_name", ""));
    pe.last_dia = item.i64Or("last_dia", -1);
    pe.last_dia_str = TrimUtf8(item.strOr("last_dia_str", ""));
    pe.last_ok_epoch = item.i64Or("last_ok_epoch", 0);
    cfg.phones.push_back(std::move(pe));
        }
    } else {
        // Migrate earlier device_memos if present
        const JsonVal* memos = root.get("device_memos");
        if (memos && memos->type == JsonVal::ARR) {
            cfg.phones.clear();
            for (const auto& item : memos->arr) {
                if (item.type != JsonVal::OBJ) continue;
                PhoneEntry pe;
                pe.serial = TrimUtf8(item.strOr("serial", ""));
                if (pe.serial.empty()) continue;
                pe.char_name = TrimUtf8(item.strOr("char_name", ""));
                cfg.phones.push_back(std::move(pe));
            }
        }
    }
    return true;
}

bool SaveAppConfig(const std::wstring& path, const AppConfig& cfg, std::string& errOut) {
    std::ostringstream ss;
    ss << "{\n";
    ss << "  \"adb_mode\": \"" << JsonEscape(cfg.adb_mode) << "\",\n";
    ss << "  \"custom_adb_path\": \"" << JsonEscape(cfg.custom_adb_path) << "\",\n";
    ss << "  \"auto_interval_sec\": " << cfg.auto_interval_sec << ",\n";
    ss << "  \"highlight_on_select\": " << (cfg.highlight_on_select ? "true" : "false") << ",\n";
    ss << "  \"use_min_win_height\": " << (cfg.use_min_win_height ? "true" : "false") << ",\n";
    ss << "  \"scrcpy_min_height\": " << cfg.scrcpy_min_height << ",\n";
    ss << "  \"trim_black_bars\": " << (cfg.trim_black_bars ? "true" : "false") << ",\n";
    ss << "  \"upscale_factor\": " << cfg.upscale_factor << ",\n";
    ss << "  \"dia_preproc_mode\": " << cfg.dia_preproc_mode << ",\n";
    ss << "  \"dia_threshold\": " << cfg.dia_threshold << ",\n";
    ss << "  \"dia_multipass\": " << (cfg.dia_multipass ? "true" : "false") << ",\n";
    ss << "  \"default_dia_roi\": " << RoiToJson(cfg.default_dia_roi) << ",\n";
    ss << "  \"res_profiles\": [\n";
    for (size_t i = 0; i < cfg.res_profiles.size(); ++i) {
        const auto& p = cfg.res_profiles[i];
        ss << "    { \"key\": \"" << JsonEscape(p.key) << "\", \"dia_roi\": " << RoiToJson(p.dia_roi) << " }"
           << (i + 1 < cfg.res_profiles.size() ? "," : "") << "\n";
    }
    ss << "  ],\n";
    ss << "  \"phones\": [\n";
    for (size_t i = 0; i < cfg.phones.size(); ++i) {
        const auto& pe = cfg.phones[i];
    ss << "    { \"serial\": \"" << JsonEscape(pe.serial)
       << "\", \"char_name\": \"" << JsonEscape(pe.char_name)
       << "\", \"server_name\": \"" << JsonEscape(pe.server_name)
       << "\", \"last_dia\": " << pe.last_dia
       << ", \"last_dia_str\": \"" << JsonEscape(pe.last_dia_str)
       << "\", \"last_ok_epoch\": " << pe.last_ok_epoch << " }"
       << (i + 1 < cfg.phones.size() ? "," : "") << "\n";
    }
    ss << "  ]\n";
    ss << "}\n";

    std::string data = ss.str();

    // 원자적 저장: 임시 파일에 쓰고, 원본을 .bak로 백업한 후 임시 파일을 원본으로 교체
    std::wstring tmpPath = path + L".tmp";
    std::wstring bakPath = path + L".bak";

    HANDLE hf = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        errOut = "설정 임시 파일을 저장할 수 없습니다 (쓰기 권한 확인).";
        return false;
    }
    DWORD wr = 0;
    BOOL ok = WriteFile(hf, data.data(), (DWORD)data.size(), &wr, nullptr);
    CloseHandle(hf);
    if (!ok || wr != data.size()) {
        DeleteFileW(tmpPath.c_str());
        errOut = "설정 파일 쓰기 중 오류가 발생했습니다.";
        return false;
    }

    // 기존 설정 파일을 .bak로 백업 (이미 존재하면 덮어씀)
    MoveFileExW(path.c_str(), bakPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);

    // 임시 파일을 원본 설정 파일 경로로 교체
    if (!MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        // 교체 실패 시 .bak에서 원본 복원 시도
        MoveFileExW(bakPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        DeleteFileW(tmpPath.c_str());
        errOut = "설정 파일 교체 중 오류가 발생했습니다.";
        return false;
    }

    return true;
}
