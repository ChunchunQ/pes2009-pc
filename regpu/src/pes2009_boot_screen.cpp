// PES 2009 boot screen ([mk9...] markers: the history of the code, [pes2009]: what changed for PES 2009): the screen ReGPU
// shows while it compiles the shaders on the first start (Host::bootScreen): 1280x720 RGBA8, drawn with GDI in the
// port's own look (the pre-game window's colours and fonts: Barlow Condensed ExtraBold and Cinzel ExtraBold from
// <pes2009.exe folder>\resources\fonts, OFL).
// [mk9bootsharp] Drawn at the output's 16:9 size through Host::bootScreenSized:
// the layout below is written for 1280x720 and scaled (S()), fonts at the real pixel size.
// [mk9bootart] With the player's game files at hand: a frame of the game's title movie behind the progress, and the movie's sound as music, looped, fading
// out when the work is done (Host::bootScreenEnd). Both are read at run time through Media Foundation; nothing of
// the game is shipped.
// [pes2009] The movie is pes09title.wmv at the game's root (PES 2009 has no Movies\ folder): from the game folder,
// or for a disc image copied out once to <exe>\userdata\cache\boot_title.wmv (on a thread of its own, one try per
// image). The frame is taken at PES2009_BOOT_ART_AT seconds (default kTitleAt; not checked against the movie
// yet), the music is the whole sound track (English stream if the movie has several), looped.
// Without the file (no game yet, an unreadable image, a missing codec) the plain screen is shown, silently.
// [pes2009] The MUSIC is no longer the movie's sound: it is the game's own menu track "Echoes In My Head" (BG_JUKE_006,
// entry 101 of Game\cs0d.img, a CRI ADX), read at run time from the player's own files (the folder's cs0d.img, or its
// bytes inside a disc image) and decoded in memory (pes2009_adx.h); nothing is written to disk. When that is not
// possible (no cs0d.img, another entry layout, not an ADX) the movie's sound plays as before.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <thread>
#include <cmath>
#include <cstdint>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <xaudio2.h>
#undef small // rpcndr.h (through the Media Foundation headers) defines it

std::wstring Pes2009GameFolder(); // regpu_graphics_system.cpp
std::wstring Pes2009GameImage();  // the same, when the game is a disc image (.iso)
std::wstring Pes2009ExePath();    // the same file: pes2009.exe's path (no MAX_PATH limit)
#include "pes2009_iso.h"
#include "pes2009_adx.h"

void Log(const char* fmt, ...);  // ReGPU's regpu.log (log.h)

namespace
{
// [mk9bootsharp] The size this frame is drawn at: 1280x720, or the output's 16:9 size (Host::bootScreenSized), and
// the layout scale (the layout below is written for 1280x720).
int kW = 1280, kH = 720;
float kS = 1.0f;
int S(float v)
{
    return int(v * kS + 0.5f);
}

void LoadFonts()
{
    static std::once_flag once;
    std::call_once(once, [] {
        const std::filesystem::path exe = Pes2009ExePath();
        std::filesystem::path dir = exe.parent_path() / "resources" / "fonts";
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec)) dir = exe.parent_path() / "fonts";  // older layout
        for (const wchar_t* f : { L"BarlowCondensed-ExtraBold.ttf", L"Cinzel-ExtraBold.ttf" })
            AddFontResourceExW((dir / f).c_str(), FR_PRIVATE, nullptr);
    });
}

HFONT Font(int px, const wchar_t* face)
{
    return CreateFontW(-px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                       ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
}

int TextWidth(HDC dc, const std::wstring& s)
{
    SIZE sz{};
    GetTextExtentPoint32W(dc, s.c_str(), int(s.size()), &sz);
    return sz.cx;
}

void Text(HDC dc, int x, int y, const std::wstring& s, COLORREF c)
{
    SetTextColor(dc, c);
    TextOutW(dc, x, y, s.c_str(), int(s.size()));
}

void Centered(HDC dc, int y, const std::wstring& s, COLORREF c)
{
    Text(dc, (kW - TextWidth(dc, s)) / 2, y, s, c);
}

struct Px
{
    uint8_t* bits; // BGRA, top-down
    void Blend(int x, int y, int r, int g, int b, float a)
    {
        if (x < 0 || y < 0 || x >= kW || y >= kH || a <= 0)
            return;
        a = std::min(a, 1.0f);
        uint8_t* p = bits + (size_t(y) * kW + x) * 4;
        p[0] = uint8_t(p[0] + (b - p[0]) * a);
        p[1] = uint8_t(p[1] + (g - p[1]) * a);
        p[2] = uint8_t(p[2] + (r - p[2]) * a);
    }
    void Circle(float cx, float cy, float rad, int r, int g, int b)
    {
        for (int y = int(cy - rad - 1); y <= int(cy + rad + 1); y++)
            for (int x = int(cx - rad - 1); x <= int(cx + rad + 1); x++)
                Blend(x, y, r, g, b, rad + 0.5f - std::hypot(x + 0.5f - cx, y + 0.5f - cy));
    }
    void Rect(int x0, int y0, int x1, int y1, int r, int g, int b, float a = 1.0f)
    {
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++)
                Blend(x, y, r, g, b, a);
    }
};

// The dark red glow of the pre-game window, behind everything.
const std::vector<uint8_t>& Background()
{
    static std::vector<uint8_t> bg;
    static int bw = 0, bh = 0;
    if (bg.empty() || bw != kW || bh != kH)
    {
        bw = kW;
        bh = kH;
        bg.resize(size_t(kW) * kH * 4);
        for (int y = 0; y < kH; y++)
            for (int x = 0; x < kW; x++)
            {
                const float dx = (x - kW * 0.5f) / (kW * 0.62f), dy = (y - kH * 0.44f) / (kH * 0.72f);
                const float g = std::clamp(1.0f - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
                const float glow = g * g;
                uint8_t* p = &bg[(size_t(y) * kW + x) * 4];
                p[2] = uint8_t(10 + 78 * glow); // red
                p[1] = uint8_t(6 + 10 * glow);
                p[0] = uint8_t(6 + 8 * glow);
                p[3] = 255;
            }
    }
    return bg;
}

// ---- [mk9bootart] the game's picture and music ----------------------------------------------------------------
// [pes2009] the title movie, at the game's root (folder) / the image's root directory (.iso, name in lower case)
constexpr const wchar_t* kMovie = L"pes09title.wmv";
constexpr const char* kMovieInIso = "pes09title.wmv";
constexpr const wchar_t* kMovieCache = L"boot_title.wmv"; // in <exe>\userdata\cache
constexpr LONGLONG kTitleAt = 200000000;   // [pes2009] 0:20 (100 ns units); PES2009_BOOT_ART_AT=<seconds> overrides
constexpr LONGLONG kTitleFallbackAt = 50000000; // 0:05, when the movie is shorter than the moment above
constexpr LONGLONG kMusicEnd = 6000000000; // [pes2009] at most 10 min: the whole track (it loops at its end)
constexpr float kMusicVolume = 0.55f;

// [pes2009] the frame's moment: PES2009_BOOT_ART_AT (seconds, for tuning without a rebuild), else kTitleAt
LONGLONG TitleAt()
{
    char v[32] = {};
    const DWORD n = GetEnvironmentVariableA("PES2009_BOOT_ART_AT", v, DWORD(sizeof(v)));
    if (n && n < sizeof(v))
    {
        const double s = std::atof(v);
        if (s > 0.0 && s < 3600.0)
            return LONGLONG(s * 1e7);
    }
    return kTitleAt;
}

} // namespace

namespace
{
// Reads through a network share can come back short now and then: a few tries.
bool ReadAt(FILE* f, uint64_t off, void* dst, size_t n)
{
    for (int tries = 0; tries < 3; tries++)
        if (_fseeki64(f, int64_t(off), SEEK_SET) == 0 && fread(dst, 1, n, f) == n)
            return true;
    return false;
}

std::string Lower(std::string x)
{
    for (char& c : x)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return x;
}

// The XDVDFS volume of an image: its offset in the image (the game partition: 0xFD90000 on XGD2 discs such as PES
// 2009; the others for XGD1 / XGD3 / a bare partition) and the root directory's sector and size.
bool IsoVolume(FILE* f, uint64_t& base, uint32_t& rootSector, uint32_t& rootSize)
{
    for (uint64_t off : { 0xFD90000ull, 0ull, 0x2080000ull, 0x18300000ull })
    {
        char magic[20];
        if (ReadAt(f, off + 0x10000, magic, 20) && std::memcmp(magic, "MICROSOFT*XBOX*MEDIA", 20) == 0)
        {
            base = off;
            return ReadAt(f, off + 0x10000 + 20, &rootSector, 4) && ReadAt(f, off + 0x10000 + 24, &rootSize, 4);
        }
    }
    return false;
}
} // namespace

// [mk9isoshaders] Every file in a game given as a disc image (.iso, XDVDFS; Redump images have the game partition
// at one of the offsets in IsoVolume): lower-case path ("pes09title.wmv"), byte offset in the image, size.
// Used for the title movie below (and for PES 2009's shader finder, once there is one: pes2009_static_shaders.cpp).
bool Pes2009IsoFiles(const std::wstring& iso, std::vector<Pes2009IsoFile>& files)
{
    files.clear();
    FILE* f = _wfopen(iso.c_str(), L"rb");
    if (!f)
        return false;
    auto readAt = [&](uint64_t off, void* dst, size_t n) { return ReadAt(f, off, dst, n); };
    uint64_t base = 0;
    uint32_t rootSector = 0, rootSize = 0;
    if (!IsoVolume(f, base, rootSector, rootSize))
    {
        fclose(f);
        return false;
    }
    auto lower = [](std::string x) { return Lower(std::move(x)); };
    // Each directory is a binary tree of entries (left, right, sector, size, attributes, name).
    std::vector<std::pair<std::string, std::pair<uint32_t, uint32_t>>> dirs{ { "", { rootSector, rootSize } } };
    for (size_t di = 0; di < dirs.size() && di < 4096; di++)
    {
        const auto [prefix, ds] = dirs[di];
        if (ds.second == 0 || ds.second > (16u << 20))
            continue;
        std::vector<uint8_t> d(ds.second);
        if (!readAt(base + uint64_t(ds.first) * 2048, d.data(), d.size()))
            continue;
        std::vector<size_t> stack{ 0 }, seen;
        while (!stack.empty())
        {
            const size_t o = stack.back();
            stack.pop_back();
            if (o + 14 > d.size() || std::find(seen.begin(), seen.end(), o) != seen.end())
                continue;
            seen.push_back(o);
            uint16_t l, r;
            uint32_t sec, sz;
            std::memcpy(&l, &d[o], 2);
            std::memcpy(&r, &d[o + 2], 2);
            std::memcpy(&sec, &d[o + 4], 4);
            std::memcpy(&sz, &d[o + 8], 4);
            const uint8_t attr = d[o + 12], nl = d[o + 13];
            if (l == 0xFFFF || o + 14 + nl > d.size())
                continue;
            if (l)
                stack.push_back(size_t(l) * 4);
            if (r)
                stack.push_back(size_t(r) * 4);
            const std::string name = prefix + lower(std::string(reinterpret_cast<const char*>(&d[o + 14]), nl));
            if (attr & 0x10)
                dirs.push_back({ name + "/", { sec, sz } });
            else
                files.push_back({ name, base + uint64_t(sec) * 2048, sz });
        }
    }
    fclose(f);
    return !files.empty();
}

// [pes2009] The root directory read entry after entry (4-byte aligned; 0xFF fills the rest of a sector), not as a
// tree: finds a root file even where the tree's links cannot be followed. Names compared in lower case.
bool Pes2009IsoRootFile(const std::wstring& iso, const std::string& name, Pes2009IsoFile& file)
{
    FILE* f = _wfopen(iso.c_str(), L"rb");
    if (!f)
        return false;
    uint64_t base = 0;
    uint32_t rootSector = 0, rootSize = 0;
    std::vector<uint8_t> d;
    if (IsoVolume(f, base, rootSector, rootSize) && rootSize && rootSize <= (16u << 20))
    {
        d.resize(rootSize);
        if (!ReadAt(f, base + uint64_t(rootSector) * 2048, d.data(), d.size()))
            d.clear();
    }
    fclose(f);
    const std::string want = Lower(name);
    for (size_t o = 0; o + 14 <= d.size();)
    {
        uint16_t l, r;
        uint32_t sec, sz;
        std::memcpy(&l, &d[o], 2);
        std::memcpy(&r, &d[o + 2], 2);
        std::memcpy(&sec, &d[o + 4], 4);
        std::memcpy(&sz, &d[o + 8], 4);
        const uint8_t attr = d[o + 12], nl = d[o + 13];
        if ((l == 0xFFFF && r == 0xFFFF) || nl == 0 || o + 14 + nl > d.size())
        {
            o = (o / 2048 + 1) * 2048; // padding: the next sector
            continue;
        }
        if (!(attr & 0x10) && sz && Lower(std::string(reinterpret_cast<const char*>(&d[o + 14]), nl)) == want)
        {
            file = { want, base + uint64_t(sec) * 2048, sz };
            return true;
        }
        o = (o + 14 + nl + 3) & ~size_t(3);
    }
    return false;
}

namespace
{
// [mk9bootart] The title movie of a disc image, copied once to <exe>\userdata\cache\boot_title.wmv (the
// player's own data, never shipped), so Media Foundation can read it like a file.
bool ExtractFromIso(const std::wstring& iso, const std::string& want, const std::filesystem::path& out)
{
    std::vector<Pes2009IsoFile> files;
    Pes2009IsoFile found{};
    Pes2009IsoFiles(iso, files);
    const auto it = std::find_if(files.begin(), files.end(), [&](const Pes2009IsoFile& x) { return x.name == want; });
    if (it != files.end())
        found = *it;
    else if (!Pes2009IsoRootFile(iso, want, found)) // [pes2009] the root scanned linearly
        return false;
    if (!found.size || found.size > (1u << 30)) // (a broken entry: not a 1 GB copy)
        return false;
    const Pes2009IsoFile* const hit = &found;
    FILE* f = _wfopen(iso.c_str(), L"rb");
    if (!f)
        return false;
    bool ok = false;
    std::error_code ec;
    std::filesystem::create_directories(out.parent_path(), ec);
    const std::filesystem::path tmp = out.wstring() + L".part";
    if (FILE* o = _wfopen(tmp.c_str(), L"wb"))
    {
        std::vector<uint8_t> buf(4 << 20);
        uint64_t left = hit->size, off = hit->offset;
        ok = true;
        while (left && ok)
        {
            const size_t n = size_t(std::min<uint64_t>(left, buf.size()));
            ok = false;
            for (int tries = 0; tries < 3 && !ok; tries++)
                ok = _fseeki64(f, int64_t(off), SEEK_SET) == 0 && fread(buf.data(), 1, n, f) == n;
            ok = ok && fwrite(buf.data(), 1, n, o) == n;
            off += n;
            left -= n;
        }
        fclose(o);
        if (ok)
        {
            std::filesystem::rename(tmp, out, ec);
            ok = !ec;
        }
        if (!ok)
            std::filesystem::remove(tmp, ec);
    }
    fclose(f);
    return ok;
}

// [mk9prebootart] tried again (every 2 s) until found: the pre-game window asks before the player has picked the game.
// [pes2009] A disc image's movie is copied on a thread of its own (70 MB: the pre-game window must not stop while it
// is read), once per image: an image it fails on (unreadable, no such file) is not read again in this run.
std::wstring MoviePath()
{
    static std::mutex mutex;
    static std::wstring path;
    static ULONGLONG lastTry = 0;
    static std::wstring triedImage;                // the image a copy was started for
    static std::atomic<int> copyState{ 0 };        // 0 none, 1 copying, 2 done, 3 failed
    static std::filesystem::path cached;
    std::lock_guard<std::mutex> lock(mutex);
    if (!path.empty())
        return path;
    if (copyState == 2)
    {
        path = cached.wstring();
        return path;
    }
    if (lastTry && GetTickCount64() - lastTry < 2000)
        return path;
    lastTry = GetTickCount64();
    std::error_code ec;
    const std::wstring game = Pes2009GameFolder();
    if (!game.empty())
    {
        const std::filesystem::path p = std::filesystem::path(game) / kMovie;
        if (std::filesystem::is_regular_file(p, ec))
        {
            path = p.wstring();
            return path;
        }
    }
    const std::wstring image = Pes2009GameImage();
    if (image.empty() || copyState == 1 || image == triedImage)
        return path;
    const std::wstring exe = Pes2009ExePath();
    if (exe.empty())
        return path;
    cached = std::filesystem::path(exe).parent_path() / L"userdata" / L"cache" / kMovieCache;
    // (a copy from an earlier start: used as it is; the .part of a broken copy is never taken for it)
    if (std::filesystem::is_regular_file(cached, ec) && std::filesystem::file_size(cached, ec) > 0 && !ec)
    {
        path = cached.wstring();
        return path;
    }
    triedImage = image;
    copyState = 1;
    const std::filesystem::path out = cached;
    try
    {
        std::thread([image, out] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            copyState = ExtractFromIso(image, kMovieInIso, out) ? 2 : 3;
        }).detach();
    }
    catch (...)
    {
        copyState = 3;
    }
    return path;
}

void MediaStartup()
{
    static std::once_flag once;
    std::call_once(once, [] { MFStartup(MF_VERSION, MFSTARTUP_LITE); });
}

template <class T> void SafeRelease(T*& p)
{
    if (p)
        p->Release();
    p = nullptr;
}

// One video frame at `at`, BGRA at the movie's own size.
bool DecodeFrame(const std::wstring& file, LONGLONG at, std::vector<uint8_t>& out, int& outW, int& outH)
{
    MediaStartup();
    IMFAttributes* attrs = nullptr;
    IMFSourceReader* reader = nullptr;
    IMFMediaType* type = nullptr;
    bool ok = false;
    if (SUCCEEDED(MFCreateAttributes(&attrs, 1)))
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    if (FAILED(MFCreateSourceReaderFromURL(file.c_str(), attrs, &reader)))
    {
        SafeRelease(attrs);
        return false;
    }
    SafeRelease(attrs);
    reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    reader->SetStreamSelection(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), TRUE);
    if (SUCCEEDED(MFCreateMediaType(&type)))
    {
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        if (FAILED(reader->SetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, type)))
        {
            SafeRelease(type);
            SafeRelease(reader);
            return false;
        }
        SafeRelease(type);
    }
    UINT32 w = 0, h = 0;
    LONG stride = 0;
    if (SUCCEEDED(reader->GetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &type)))
    {
        MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &w, &h);
        stride = LONG(MFGetAttributeUINT32(type, MF_MT_DEFAULT_STRIDE, w * 4));
        SafeRelease(type);
    }
    PROPVARIANT pos;
    PropVariantInit(&pos);
    pos.vt = VT_I8;
    pos.hVal.QuadPart = at;
    reader->SetCurrentPosition(GUID_NULL, pos);
    PropVariantClear(&pos);
    for (int i = 0; i < 600 && w && h && !ok; i++)
    {
        DWORD index = 0, flags = 0;
        LONGLONG ts = 0;
        IMFSample* sample = nullptr;
        if (FAILED(reader->ReadSample(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &index, &flags, &ts, &sample)) ||
            (flags & MF_SOURCE_READERF_ENDOFSTREAM))
        {
            SafeRelease(sample);
            break;
        }
        if (!sample)
            continue;
        if (ts + 200000 < at) // before the wanted moment (the seek lands on a key frame)
        {
            SafeRelease(sample);
            continue;
        }
        IMFMediaBuffer* buffer = nullptr;
        BYTE* data = nullptr;
        DWORD length = 0;
        if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)) && SUCCEEDED(buffer->Lock(&data, nullptr, &length)))
        {
            const LONG pitch = stride ? std::abs(stride) : LONG(w * 4);
            if (DWORD(pitch) * h <= length)
            {
                out.resize(size_t(w) * h * 4); // the movie's own size (720p); scaled per screen size later
                outW = int(w);
                outH = int(h);
                for (UINT32 y = 0; y < h; y++)
                {
                    const BYTE* row = data + size_t(stride < 0 ? h - 1 - y : y) * pitch;
                    for (UINT32 x = 0; x < w; x++)
                    {
                        const BYTE* q = row + size_t(x) * 4;
                        uint8_t* o = &out[(size_t(y) * w + x) * 4];
                        o[0] = q[0];
                        o[1] = q[1];
                        o[2] = q[2];
                        o[3] = 255;
                    }
                }
                ok = true;
            }
            buffer->Unlock();
        }
        SafeRelease(buffer);
        SafeRelease(sample);
    }
    SafeRelease(reader);
    return ok;
}

// Bilinear resize of a BGRA picture (the 720p movie frame to the screen's size: smooth, not blocky).
std::vector<uint8_t> Resize(const std::vector<uint8_t>& src, int sw, int sh, int dw, int dh)
{
    std::vector<uint8_t> dst(size_t(dw) * dh * 4);
    for (int y = 0; y < dh; y++)
    {
        const float fy = std::clamp((y + 0.5f) * sh / dh - 0.5f, 0.0f, float(sh - 1));
        const int y0 = int(fy), y1 = std::min(sh - 1, y0 + 1);
        const float ty = fy - y0;
        for (int x = 0; x < dw; x++)
        {
            const float fx = std::clamp((x + 0.5f) * sw / dw - 0.5f, 0.0f, float(sw - 1));
            const int x0 = int(fx), x1 = std::min(sw - 1, x0 + 1);
            const float tx = fx - x0;
            const uint8_t* a = &src[(size_t(y0) * sw + x0) * 4];
            const uint8_t* b = &src[(size_t(y0) * sw + x1) * 4];
            const uint8_t* c = &src[(size_t(y1) * sw + x0) * 4];
            const uint8_t* d = &src[(size_t(y1) * sw + x1) * 4];
            uint8_t* o = &dst[(size_t(y) * dw + x) * 4];
            for (int k = 0; k < 3; k++)
                o[k] = uint8_t((a[k] * (1 - tx) + b[k] * tx) * (1 - ty) + (c[k] * (1 - tx) + d[k] * tx) * ty + 0.5f);
            o[3] = 255;
        }
    }
    return dst;
}

// The title shot at this frame's size, darkened at the edges and towards the bottom (where the progress goes).
// Empty: not available.
// [mk9prebootart] the title shot at the movie's own size (BGRA), decoded once the movie is known (shared with the
// pre-game window through pes2009_regpu_boot_art).
// [pes2009] Decoded on a thread of its own (COM MTA there), never on the caller's: the pre-game window asks every
// frame on its UI thread. The mutex only guards the hand-over; the pixels, once published, never change (the
// pointer returned stays valid). False until they are there.
bool MovieFrame(const std::vector<uint8_t>** frame, int* w, int* h)
{
    static std::mutex mutex;
    static std::vector<uint8_t> f;
    static int fw = 0, fh = 0;
    static std::wstring tried;
    static bool decoding = false;
    std::lock_guard<std::mutex> lock(mutex);
    if (f.empty() && !decoding)
    {
        const std::wstring movie = MoviePath();
        if (!movie.empty() && movie != tried)
        {
            tried = movie;
            decoding = true;
            try
            {
                std::thread([movie] {
                    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                    std::vector<uint8_t> px;
                    int pw = 0, ph = 0;
                    // [pes2009] a movie shorter than the wanted moment: an earlier frame instead
                    bool ok = DecodeFrame(movie, TitleAt(), px, pw, ph);
                    if (!ok)
                    {
                        px.clear();
                        ok = DecodeFrame(movie, kTitleFallbackAt, px, pw, ph);
                    }
                    if (SUCCEEDED(co))
                        CoUninitialize();
                    std::lock_guard<std::mutex> publish(mutex);
                    if (ok && !px.empty() && pw > 0 && ph > 0)
                    {
                        f = std::move(px);
                        fw = pw;
                        fh = ph;
                    }
                    decoding = false;
                }).detach();
            }
            catch (...)
            {
                decoding = false;
            }
        }
    }
    if (f.empty())
        return false;
    *frame = &f;
    *w = fw;
    *h = fh;
    return true;
}

const std::vector<uint8_t>& ArtBackground()
{
    static std::vector<uint8_t> art;
    static int aw = 0, ah = 0;
    const std::vector<uint8_t>* movieFrame = nullptr;
    int mw = 0, mh = 0;
    if (!MovieFrame(&movieFrame, &mw, &mh))
        return art;
    if (aw != kW || ah != kH)
    {
        std::vector<uint8_t> frame = Resize(*movieFrame, mw, mh, kW, kH);
        const float fold = 430.0f * kH / 720.0f;
        for (int y = 0; y < kH; y++)
            for (int x = 0; x < kW; x++)
            {
                const float dx = (x - kW * 0.5f) / (kW * 0.5f * 1.15f), dy = (y - kH * 0.5f) / (kH * 0.5f * 1.25f);
                const float edge = std::clamp((std::sqrt(dx * dx + dy * dy) - 0.55f) / 0.6f, 0.0f, 1.0f) * 0.47f;
                const float bottom = y > fold ? 0.92f * float(y - fold) / float(kH - fold) : 0.0f;
                const float keep = (1.0f - edge) * (1.0f - bottom);
                uint8_t* p = &frame[(size_t(y) * kW + x) * 4];
                p[0] = uint8_t(p[0] * keep + 4 * (1.0f - keep));
                p[1] = uint8_t(p[1] * keep + 4 * (1.0f - keep));
                p[2] = uint8_t(p[2] * keep + 8 * (1.0f - keep));
            }
        art = std::move(frame);
        aw = kW;
        ah = kH;
    }
    return art;
}

// The music: the movie's English sound (first audio stream otherwise) as float PCM into XAudio2, [pes2009] the whole
// track (at most kMusicEnd), looped with a fade, until Pes2009BootScreenEnd (or 12 s without a boot screen / pre-game
// window frame), then a 1.5 s fade out.
std::atomic<bool> g_musicStop{ false };
std::atomic<bool> g_musicPlaying{ false };
std::atomic<int64_t> g_lastFrameMs{ 0 };

int64_t NowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// ---- [pes2009] the game's own menu track, "Echoes In My Head" ---------------------------------------------------
// cs0d.img is an AFS archive: "AFS\0", u32 LE count, count x { u32 offset, u32 size } (LE); entry 101 = BG_JUKE_006
// (the jukebox tracks BG_JUKE_001.. are entries 96..163). The entry is found through the table, and checked: ADX
// magic and the AINF name "BG_JUKE_006" at +0x2C (another layout: the jukebox entries are searched for that name).
constexpr int kMenuEntry = 101;
constexpr const char* kMenuName = "BG_JUKE_006";

std::atomic<int> g_adxState{ 0 }; // 0 not tried, 1 loading, 2 ready, 3 failed
std::shared_ptr<Pes2009Adx> g_adx;
std::wstring g_adxTried; // the game source a failed try was made for (a different one is tried again)
std::atomic<bool> g_musicIsAdx{ false };

bool AfsEntryHasName(FILE* f, uint64_t base, uint64_t fileSize, uint32_t count, uint32_t index)
{
    uint32_t e[2];
    uint8_t head[0x40] = {};
    if (index >= count || !ReadAt(f, base + 8 + uint64_t(index) * 8, e, 8) || e[1] < 0x100 || base + e[0] + e[1] > fileSize)
        return false;
    return ReadAt(f, base + e[0], head, sizeof(head)) && head[0] == 0x80 && head[1] == 0x00 &&
           std::memcmp(head + 0x24, "AINF", 4) == 0 &&
           std::strncmp(reinterpret_cast<const char*>(head + 0x2C), kMenuName, std::strlen(kMenuName)) == 0;
}

// The archive at `base` in `f` (`size` bytes): the menu track's entry, whole, in `out`.
bool ReadAfsMenuEntry(FILE* f, uint64_t base, uint64_t size, std::vector<uint8_t>& out)
{
    uint32_t hdr[2];
    if (size < 16 || !ReadAt(f, base, hdr, 8) || std::memcmp(&hdr[0], "AFS\0", 4) != 0)
        return false;
    const uint32_t count = hdr[1];
    if (count < 2 || count > 100000 || base + 8 + uint64_t(count) * 8 > base + size)
        return false;
    int index = -1;
    if (AfsEntryHasName(f, base, base + size, count, kMenuEntry))
        index = kMenuEntry;
    else
        for (uint32_t i = 90; i < 175 && index < 0; i++)
            if (AfsEntryHasName(f, base, base + size, count, i))
                index = int(i);
    if (index < 0)
        return false;
    uint32_t e[2];
    if (!ReadAt(f, base + 8 + uint64_t(index) * 8, e, 8) || e[1] < 0x100 || e[1] > (64u << 20) || uint64_t(e[0]) + e[1] > size)
        return false;
    out.resize(e[1]);
    return ReadAt(f, base + e[0], out.data(), out.size());
}

// The menu track from the player's game files: a folder (cs0d.img in it, or in its Game\ folder), else the disc image
// (cs0d.img located through its XDVDFS directory; only the ~6.5 MB entry is read, never the whole image).
bool LoadMenuTrackBytes(std::vector<uint8_t>& bytes)
{
    std::error_code ec;
    const std::wstring folder = Pes2009GameFolder();
    if (!folder.empty())
        for (const wchar_t* sub : { L"", L"Game" })
        {
            const std::filesystem::path p = std::filesystem::path(folder) / sub / L"cs0d.img";
            if (!std::filesystem::is_regular_file(p, ec))
                continue;
            const uint64_t size = std::filesystem::file_size(p, ec);
            if (FILE* f = _wfopen(p.c_str(), L"rb"))
            {
                const bool ok = !ec && ReadAfsMenuEntry(f, 0, size, bytes);
                fclose(f);
                if (ok)
                    return true;
            }
        }
    const std::wstring image = Pes2009GameImage();
    if (image.empty())
        return false;
    std::vector<Pes2009IsoFile> files;
    Pes2009IsoFile found{};
    bool have = false;
    if (Pes2009IsoFiles(image, files))
        for (const Pes2009IsoFile& x : files)
            if (x.name == "cs0d.img" || (x.name.size() > 9 && x.name.compare(x.name.size() - 9, 9, "/cs0d.img") == 0))
            {
                found = x;
                have = true;
                break;
            }
    if (!have)
        have = Pes2009IsoRootFile(image, "cs0d.img", found);
    if (!have || !found.size)
        return false;
    FILE* f = _wfopen(image.c_str(), L"rb");
    if (!f)
        return false;
    const bool ok = ReadAfsMenuEntry(f, found.offset, found.size, bytes);
    fclose(f);
    return ok;
}

// On a thread of its own: reads and decodes the track (a ~6.5 MB read, 23 MB of PCM, a fraction of a second).
void AdxLoader(std::wstring source)
{
    std::vector<uint8_t> bytes;
    auto adx = std::make_shared<Pes2009Adx>();
    if (LoadMenuTrackBytes(bytes) && Pes2009DecodeAdx(bytes.data(), bytes.size(), *adx))
    {
        g_adx = adx;
        g_adxState = 2;
        Log("pes2009 music: \"Echoes In My Head\" from the game's cs0d.img (%zu bytes of ADX)", bytes.size());
    }
    else
    {
        g_adxTried = source;
        g_adxState = 3;
        Log("pes2009 music: menu track not found or not decodable, using the title movie's sound");
    }
}

std::wstring AdxSource()
{
    return Pes2009GameFolder() + L"|" + Pes2009GameImage();
}

void AdxMusicThread(std::shared_ptr<Pes2009Adx> adx)
{
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IXAudio2* xa = nullptr;
    IXAudio2MasteringVoice* master = nullptr;
    IXAudio2SourceVoice* voice = nullptr;
    const int ch = adx->channels, rate = adx->sampleRate;
    WAVEFORMATEX wf{};
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = WORD(ch);
    wf.nSamplesPerSec = DWORD(rate);
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = WORD(ch * 2);
    wf.nAvgBytesPerSec = DWORD(rate * ch * 2);
    if (FAILED(XAudio2Create(&xa, 0, XAUDIO2_DEFAULT_PROCESSOR)) || FAILED(xa->CreateMasteringVoice(&master)) ||
        FAILED(xa->CreateSourceVoice(&voice, &wf)))
    {
        if (master)
            master->DestroyVoice();
        SafeRelease(xa);
        if (SUCCEEDED(co))
            CoUninitialize();
        return;
    }
    voice->SetVolume(0.0f);
    voice->Start();
    g_musicIsAdx = true;
    g_musicPlaying = true;
    const size_t total = adx->frames(), chunk = size_t(rate) / 10; // 0.1 s per buffer, read in place (no copy)
    const float length = float(total) / float(rate);
    float fadeOut = 1.0f; // 1 until the end, then down to 0 over 1.5 s
    bool ending = false;
    for (int loop = 0; !ending || fadeOut > 0.0f; loop++)
    {
        for (size_t pos = 0; pos < total; pos += chunk)
        {
            const size_t n = std::min(chunk, total - pos);
            XAUDIO2_BUFFER xb{};
            xb.AudioBytes = UINT32(n * size_t(ch) * 2);
            xb.pAudioData = reinterpret_cast<const BYTE*>(adx->pcm.data() + pos * size_t(ch));
            voice->SubmitSourceBuffer(&xb);
            // volume: 3 s in at the start (2 s after a loop), 3 s out before the end of the track, then the end fade
            const float t = float(pos) / float(rate);
            const float in = std::clamp(t / (loop == 0 ? 3.0f : 2.0f), 0.0f, 1.0f);
            const float out = std::clamp((length - t) / 3.0f, 0.0f, 1.0f);
            if (!ending && (g_musicStop || NowMs() - g_lastFrameMs > 12000))
                ending = true;
            for (;;) // stay a few buffers ahead of the voice; the end fade runs here
            {
                XAUDIO2_VOICE_STATE st{};
                voice->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
                if (ending)
                    fadeOut = std::max(0.0f, fadeOut - 0.02f / 1.5f);
                voice->SetVolume(kMusicVolume * in * out * fadeOut);
                if (st.BuffersQueued < 6 || (ending && fadeOut <= 0.0f))
                    break;
                Sleep(20);
            }
            if (ending && fadeOut <= 0.0f)
                break;
        }
    }
    voice->Stop();
    voice->FlushSourceBuffers();
    voice->DestroyVoice();
    master->DestroyVoice();
    SafeRelease(xa);
    g_musicPlaying = false;
    if (SUCCEEDED(co))
        CoUninitialize();
}

DWORD EnglishAudioStream(IMFSourceReader* reader)
{
    DWORD first = DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
    for (DWORD i = 0; i < 32; i++)
    {
        IMFMediaType* native = nullptr;
        if (FAILED(reader->GetNativeMediaType(i, 0, &native)))
            break;
        GUID major{};
        native->GetGUID(MF_MT_MAJOR_TYPE, &major);
        SafeRelease(native);
        if (major != MFMediaType_Audio)
            continue;
        if (first == DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM))
            first = i;
        PROPVARIANT lang;
        PropVariantInit(&lang);
        const bool eng = SUCCEEDED(reader->GetPresentationAttribute(i, MF_SD_LANGUAGE, &lang)) && lang.vt == VT_LPWSTR &&
                         lang.pwszVal && _wcsnicmp(lang.pwszVal, L"en", 2) == 0;
        PropVariantClear(&lang);
        if (eng)
            return i;
    }
    return first;
}

void MusicThread(std::wstring file)
{
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MediaStartup();
    IXAudio2* xa = nullptr;
    IXAudio2MasteringVoice* master = nullptr;
    IXAudio2SourceVoice* voice = nullptr;
    WAVEFORMATEX wf{};
    wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    wf.nChannels = 2;
    wf.nSamplesPerSec = 48000;
    wf.wBitsPerSample = 32;
    wf.nBlockAlign = 8;
    wf.nAvgBytesPerSec = 48000 * 8;
    if (FAILED(XAudio2Create(&xa, 0, XAUDIO2_DEFAULT_PROCESSOR)) || FAILED(xa->CreateMasteringVoice(&master)) ||
        FAILED(xa->CreateSourceVoice(&voice, &wf)))
    {
        if (master)
            master->DestroyVoice();
        SafeRelease(xa);
        if (SUCCEEDED(co))
            CoUninitialize();
        return;
    }
    voice->SetVolume(0.0f);
    voice->Start();
    g_musicPlaying = true;
    std::deque<std::vector<float>> queued; // kept alive while XAudio2 plays them
    float fadeOut = 1.0f;                  // 1 until the end, then down to 0 over 1.5 s
    bool ending = false;
    for (int loop = 0; !ending || fadeOut > 0.0f; loop++)
    {
        IMFSourceReader* reader = nullptr;
        if (FAILED(MFCreateSourceReaderFromURL(file.c_str(), nullptr, &reader)))
            break;
        const DWORD stream = EnglishAudioStream(reader);
        // [pes2009] the pass ends at the movie's end (its duration), or at kMusicEnd: the fade out lands there
        LONGLONG passEnd = kMusicEnd;
        {
            PROPVARIANT dur;
            PropVariantInit(&dur);
            if (SUCCEEDED(reader->GetPresentationAttribute(DWORD(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &dur)) &&
                dur.vt == VT_UI8 && dur.uhVal.QuadPart > 50000000 && LONGLONG(dur.uhVal.QuadPart) < passEnd)
                passEnd = LONGLONG(dur.uhVal.QuadPart);
            PropVariantClear(&dur);
        }
        reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
        reader->SetStreamSelection(stream, TRUE);
        IMFMediaType* type = nullptr;
        bool typed = false;
        if (SUCCEEDED(MFCreateMediaType(&type)))
        {
            type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
            type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
            type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
            type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 32);
            type->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 8);
            type->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 48000 * 8);
            typed = SUCCEEDED(reader->SetCurrentMediaType(stream, nullptr, type));
            SafeRelease(type);
        }
        if (!typed)
        {
            SafeRelease(reader);
            break;
        }
        size_t samples = 0; // [pes2009] a pass without any sound ends the music (no endless reopening)
        for (;;)
        {
            DWORD index = 0, flags = 0;
            LONGLONG ts = 0;
            IMFSample* sample = nullptr;
            if (FAILED(reader->ReadSample(stream, 0, &index, &flags, &ts, &sample)) || (flags & MF_SOURCE_READERF_ENDOFSTREAM) ||
                ts >= passEnd)
            {
                SafeRelease(sample);
                break;
            }
            if (!sample)
                continue;
            samples++;
            IMFMediaBuffer* buffer = nullptr;
            BYTE* data = nullptr;
            DWORD length = 0;
            if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)) && SUCCEEDED(buffer->Lock(&data, nullptr, &length)))
            {
                queued.emplace_back(reinterpret_cast<const float*>(data), reinterpret_cast<const float*>(data) + length / 4);
                buffer->Unlock();
                XAUDIO2_BUFFER xb{};
                xb.AudioBytes = UINT32(queued.back().size() * 4);
                xb.pAudioData = reinterpret_cast<const BYTE*>(queued.back().data());
                voice->SubmitSourceBuffer(&xb);
            }
            SafeRelease(buffer);
            SafeRelease(sample);
            // volume: 2 s in at the start of each pass (3 s for the first), 3 s out before the pass ends, then the end fade
            const float t = float(ts) / 1e7f, end = float(passEnd) / 1e7f;
            const float in = std::clamp(t / (loop == 0 ? 3.0f : 2.0f), 0.0f, 1.0f);
            const float out = std::clamp((end - t) / 3.0f, 0.0f, 1.0f);
            if (!ending && (g_musicStop || NowMs() - g_lastFrameMs > 12000))
                ending = true;
            for (;;) // stay a few buffers ahead of the voice; the end fade runs here
            {
                XAUDIO2_VOICE_STATE st{};
                voice->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
                while (queued.size() > st.BuffersQueued)
                    queued.pop_front();
                if (ending)
                    fadeOut = std::max(0.0f, fadeOut - 0.02f / 1.5f);
                voice->SetVolume(kMusicVolume * in * out * fadeOut);
                if (st.BuffersQueued < 6 || (ending && fadeOut <= 0.0f))
                    break;
                Sleep(20);
            }
            if (ending && fadeOut <= 0.0f)
                break;
        }
        SafeRelease(reader);
        if (!samples)
            break;
    }
    voice->Stop();
    voice->FlushSourceBuffers();
    voice->DestroyVoice();
    master->DestroyVoice();
    SafeRelease(xa);
    g_musicPlaying = false;
    if (SUCCEEDED(co))
        CoUninitialize();
}

void StartMusic()
{
    static std::atomic<bool> started{ false };
    if (started || g_musicStop)
        return;
    // [pes2009] first the game's own menu track (loaded on a thread of its own); the movie's sound only when that fails
    static ULONGLONG lastCheck = 0;
    int state = g_adxState;
    if (state == 0 || state == 3)
    {
        if (lastCheck && GetTickCount64() - lastCheck < 2000)
            return; // (the game is looked for every 2 s: the pre-game window asks before the player has picked it)
        lastCheck = GetTickCount64();
        const std::wstring source = AdxSource();
        if (state == 3 && source != g_adxTried)
            state = 0; // another game folder / image: tried again
        if (state == 0)
        {
            if (source == L"|")
                return;
            g_adxState = 1;
            try
            {
                std::thread(AdxLoader, source).detach();
            }
            catch (...)
            {
                g_adxTried = source;
                g_adxState = 3;
            }
            return;
        }
    }
    if (state == 1)
        return;
    if (state == 2)
    {
        if (!started.exchange(true))
            std::thread(AdxMusicThread, g_adx).detach();
        return;
    }
    const std::wstring movie = MoviePath(); // (empty until the game is known: asked again later)
    if (!movie.empty() && !started.exchange(true))
        std::thread(MusicThread, movie).detach();
}

void CopyOut(const void* bits, std::vector<uint8_t>& rgba)
{
    rgba.resize(size_t(kW) * kH * 4);
    const uint8_t* s = static_cast<const uint8_t*>(bits);
    for (size_t i = 0; i < size_t(kW) * kH; i++)
    {
        rgba[i * 4 + 0] = s[i * 4 + 2];
        rgba[i * 4 + 1] = s[i * 4 + 1];
        rgba[i * 4 + 2] = s[i * 4 + 0];
        rgba[i * 4 + 3] = 255;
    }
}

// Concept A: the title shot, the work's title and progress in its lower part, the small
// PES 2009 wordmark top left, what plays top right. [pes2009] PES 2009's own concepts (pes2009-work/design)
// are not chosen yet: the [mk9bootart] layout over PES 2009's frame meanwhile.
bool DrawArtScreen(HDC dc, void* bits, const std::vector<uint8_t>& art, const wchar_t* title, uint32_t done, uint32_t total)
{
    std::memcpy(bits, art.data(), art.size());
    Px px{ static_cast<uint8_t*>(bits) };
    SetBkMode(dc, TRANSPARENT);
    HFONT brand = Font(S(30), L"Barlow Condensed ExtraBold");
    HGDIOBJ oldFont = SelectObject(dc, brand);
    const int w1 = TextWidth(dc, L"PES"), gap = S(16);
    Text(dc, S(40), S(28), L"PES", RGB(245, 240, 232));
    Text(dc, S(40) + w1 + gap, S(28), L"2009", RGB(245, 240, 232));
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    HFONT tag = Font(S(19), L"Barlow Condensed ExtraBold");
    SelectObject(dc, tag);
    if (g_musicPlaying)
    {
        const std::wstring m = g_musicIsAdx ? L"MUSIC: ECHOES IN MY HEAD" : L"MUSIC: PES 2009 TITLE MOVIE";
        Text(dc, kW - S(40) - TextWidth(dc, m), S(34), m, RGB(206, 192, 178));
    }

    std::wstring head = title ? title : L"";
    std::wstring sub = L"Only on the first start, and once after an update. The next starts skip this.";
    if (head == L"PREPARING SHADERS")
    {
        head = L"PREPARING THE GAME";
        sub = L"Looking for the shaders in your game files. This takes a few seconds.";
    }
    HFONT cinzel = Font(S(36), L"Cinzel ExtraBold");
    SelectObject(dc, cinzel);
    Centered(dc, S(556), head, RGB(232, 178, 96));
    HFONT small = Font(S(23), L"Barlow Condensed ExtraBold");
    SelectObject(dc, small);
    Centered(dc, S(600), sub, RGB(204, 190, 176));

    const int x0 = S(390), x1 = S(890), y0 = S(640), y1 = S(652), b = std::max(1, S(2));
    GdiFlush();
    px.Circle(S(40) + w1 + gap * 0.5f, S(28) + tm.tmAscent * 0.55f + S(1), 3.5f * kS, 226, 36, 48);
    px.Rect(x0 - b, y0 - b, x1 + b, y1 + b, 120, 70, 40);
    px.Rect(x0, y0, x1, y1, 28, 8, 8);
    if (total)
    {
        const float f = std::clamp(float(done) / float(total), 0.0f, 1.0f);
        const int xe = x0 + int((x1 - x0) * f);
        for (int x = x0; x < xe; x++)
        {
            const float t = float(x - x0) / float(x1 - x0);
            px.Rect(x, y0, x + 1, y1, int(214 + 33 * t), int(146 + 54 * t), int(82 + 58 * t));
        }
        px.Rect(x0, y0, xe, y0 + S(3), 255, 236, 200, 0.35f);
        wchar_t line[96];
        swprintf(line, std::size(line), L"%u / %u   ·   %u%%", done, total, unsigned(f * 100.0f + 0.5f));
        SelectObject(dc, small);
        Centered(dc, S(662), line, RGB(226, 214, 202));
    }
    else
        px.Rect(x0, y0, x1, y1, 232, 178, 96, 0.28f);
    GdiFlush();
    SelectObject(dc, oldFont);
    for (HFONT f : { brand, tag, cinzel, small })
        DeleteObject(f);
    return true;
}
} // namespace

void Pes2009BootScreenEnd()
{
    g_musicStop = true;
}

// [mk9prebootart] The pre-game window (pes2009.exe, before the runtime starts) shows the same title shot and plays the
// same music. keep = 1 every frame of the
// window; 0 when it closes: the music then ends ~6 s later unless the shader screen comes and keeps it going.
// [pes2009] names looked up by offline_setup.cpp (DrawBootArt, RunPreboot).
extern "C" __declspec(dllexport) bool pes2009_regpu_boot_art(const uint8_t** bgra, int* w, int* h)
{
    const std::vector<uint8_t>* frame = nullptr;
    if (!bgra || !w || !h || !MovieFrame(&frame, w, h))
        return false;
    *bgra = frame->data();
    return true;
}
extern "C" __declspec(dllexport) int pes2009_regpu_boot_music(int keep)
{
    if (keep)
    {
        g_lastFrameMs = NowMs();
        StartMusic();
    }
    else
        g_lastFrameMs = NowMs() - 6000;
    // 0 silent, 1 the title movie's sound, 2 the game's own menu track ("Echoes In My Head")
    return g_musicPlaying ? (g_musicIsAdx ? 2 : 1) : 0;
}

static bool DrawBootScreen(const wchar_t* title, uint32_t done, uint32_t total, std::vector<uint8_t>& rgba)
{
    LoadFonts();
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = kW;
    bi.bmiHeader.biHeight = -kH; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (!bmp || !bits)
    {
        if (dc)
            DeleteDC(dc);
        return false;
    }
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    g_lastFrameMs = NowMs();
    const std::vector<uint8_t>& art = ArtBackground();
    if (!art.empty())
    {
        StartMusic();
        const bool ok = DrawArtScreen(dc, bits, art, title, done, total);
        SelectObject(dc, oldBmp);
        if (ok)
            CopyOut(bits, rgba);
        DeleteObject(bmp);
        DeleteDC(dc);
        return ok;
    }
    std::memcpy(bits, Background().data(), Background().size());
    Px px{ static_cast<uint8_t*>(bits) };
    SetBkMode(dc, TRANSPARENT);

    // PES 2009: white words, a red dot between them
    HFONT brand = Font(S(76), L"Barlow Condensed ExtraBold");
    HGDIOBJ oldFont = SelectObject(dc, brand);
    const int w1 = TextWidth(dc, L"PES"), w2 = TextWidth(dc, L"2009"), gap = S(34);
    const int bx = (kW - (w1 + gap + w2)) / 2, by = S(150);
    Text(dc, bx, by, L"PES", RGB(245, 240, 232));
    Text(dc, bx + w1 + gap, by, L"2009", RGB(245, 240, 232));
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    GdiFlush();
    px.Circle(bx + w1 + gap * 0.5f, by + tm.tmAscent * 0.55f + S(2), 7.5f * kS, 226, 36, 48);

    // what is being done, in the game's gold
    std::wstring head = title ? title : L"";
    std::wstring sub = L"Only on the first start, and once after an update. The next starts skip this.";
    if (head == L"PREPARING SHADERS")
    {
        head = L"PREPARING THE GAME";
        sub = L"Looking for the shaders in your game files. This takes a few seconds.";
    }
    HFONT cinzel = Font(S(46), L"Cinzel ExtraBold");
    SelectObject(dc, cinzel);
    Centered(dc, S(318), head, RGB(232, 178, 96));
    HFONT small = Font(S(26), L"Barlow Condensed ExtraBold");
    SelectObject(dc, small);
    Centered(dc, S(384), sub, RGB(190, 172, 160));

    // the progress bar: gold on a dark track; sliding while the total is not known yet
    const int x0 = S(340), x1 = S(940), y0 = S(444), y1 = S(460), bd = std::max(1, S(2));
    GdiFlush();
    px.Rect(x0 - bd, y0 - bd, x1 + bd, y1 + bd, 120, 70, 40);
    px.Rect(x0, y0, x1, y1, 28, 8, 8);
    if (total)
    {
        const float f = std::clamp(float(done) / float(total), 0.0f, 1.0f);
        const int xe = x0 + int((x1 - x0) * f);
        for (int x = x0; x < xe; x++)
        {
            const float t = float(x - x0) / float(x1 - x0);
            px.Rect(x, y0, x + 1, y1, int(214 + 33 * t), int(146 + 54 * t), int(82 + 58 * t));
        }
        px.Rect(x0, y0, xe, y0 + S(4), 255, 236, 200, 0.35f);
        wchar_t line[96];
        swprintf(line, std::size(line), L"%u / %u   ·   %u%%", done, total, unsigned(f * 100.0f + 0.5f));
        SelectObject(dc, small);
        Centered(dc, S(478), line, RGB(222, 210, 198));
    }
    else // searching: no count yet (one frame stays up meanwhile, so no animation)
        px.Rect(x0, y0, x1, y1, 232, 178, 96, 0.28f);
    HFONT foot = Font(S(22), L"Barlow Condensed ExtraBold");
    SelectObject(dc, foot);
    Centered(dc, S(660), L"github.com/ChunchunQ/pes2009-pc", RGB(120, 96, 90));
    GdiFlush();

    rgba.resize(size_t(kW) * kH * 4);
    const uint8_t* s = static_cast<const uint8_t*>(bits);
    for (size_t i = 0; i < size_t(kW) * kH; i++)
    {
        rgba[i * 4 + 0] = s[i * 4 + 2];
        rgba[i * 4 + 1] = s[i * 4 + 1];
        rgba[i * 4 + 2] = s[i * 4 + 0];
        rgba[i * 4 + 3] = 255;
    }
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    for (HFONT f : { brand, cinzel, small, foot })
        DeleteObject(f);
    DeleteObject(bmp);
    DeleteDC(dc);
    return true;
}

bool Pes2009BootScreen(const wchar_t* title, uint32_t done, uint32_t total, std::vector<uint8_t>& rgba)
{
    kW = 1280;
    kH = 720;
    kS = 1.0f;
    return DrawBootScreen(title, done, total, rgba);
}

// [mk9bootsharp] Host::bootScreenSized: drawn at the output's 16:9 size (2560x1440 on a 1440p screen), text and
// bars sharp, the 720p movie frame scaled smoothly.
bool Pes2009BootScreenSized(const wchar_t* title, uint32_t done, uint32_t total, uint32_t width, uint32_t height,
                        std::vector<uint8_t>& rgba)
{
    if (width < 640 || height < 360 || width > 7680 || height > 4320)
        return false;
    kW = int(width);
    kH = int(height);
    kS = float(height) / 720.0f;
    return DrawBootScreen(title, done, total, rgba);
}
