// [pes2009] A small CRI ADX decoder (standard ADX ADPCM, encoding type 3) for the game's own menu music
// (pes2009_boot_screen.cpp). The file is read at run time from the player's own game files; nothing of it is
// shipped. Header (big-endian): 80 00, u16 copyright offset, u8 encoding (3), u8 block size (18), u8 bit depth (4),
// u8 channels, u32 sample rate, u32 samples per channel, u16 high-pass cut-off; "(c)CRI" ends at copyright offset + 4.
// Data: per 32 samples, one 18-byte frame per channel (BE u16 scale + 16 bytes of 4-bit signed samples, high nibble
// first), the channels one after the other. Predictor: two taps from the cut-off, shifted by 12 bits. Checked
// sample for sample against ffmpeg's ADX decoder on the track (identical output).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

struct Pes2009Adx
{
    int channels = 0;
    int sampleRate = 0;
    std::vector<int16_t> pcm; // interleaved, channels x frames
    size_t frames() const { return channels ? pcm.size() / size_t(channels) : 0; }
};

// False when `d` is not a plain, unencrypted ADX we can decode (the caller then falls back).
inline bool Pes2009DecodeAdx(const uint8_t* d, size_t n, Pes2009Adx& out)
{
    auto be16 = [&](size_t o) { return uint32_t(d[o]) << 8 | d[o + 1]; };
    auto be32 = [&](size_t o) { return be16(o) << 16 | be16(o + 2); };
    out = Pes2009Adx{};
    if (n < 0x30 || d[0] != 0x80 || d[1] != 0x00)
        return false;
    const size_t copy = be16(2);
    if (copy < 0x14 || copy + 4 > n || std::memcmp(d + copy - 2, "(c)CRI", 6) != 0)
        return false;
    const size_t dataStart = copy + 4;
    const int enc = d[4], block = d[5], bits = d[6], ch = d[7];
    const uint32_t rate = be32(8), total = be32(12), cutoff = be16(16);
    if (enc != 3 || block != 18 || bits != 4 || ch < 1 || ch > 2 || rate < 8000 || rate > 192000 || total == 0 ||
        total > 48000u * 60 * 20)
        return false;
    if (d[0x13] & 0x08) // encrypted: not decoded (needs a key)
        return false;
    // prediction coefficients from the cut-off
    const double z = std::cos(2.0 * 3.14159265358979323846 * double(cutoff) / double(rate));
    const double a = 1.41421356237309504880 - z, b = 1.41421356237309504880 - 1.0;
    const double c = (a - std::sqrt((a + b) * (a - b))) / b;
    const int c1 = int(std::floor(c * 8192.0)), c2 = int(std::floor(c * c * -4096.0));

    const size_t frameBytes = 18 * size_t(ch);
    const size_t avail = (n - dataStart) / frameBytes;
    const size_t want = (size_t(total) + 31) / 32;
    const size_t blocks = std::min(avail, want);
    if (blocks < 16)
        return false;
    out.channels = ch;
    out.sampleRate = int(rate);
    out.pcm.assign(blocks * 32 * size_t(ch), 0);
    int h1[2] = {}, h2[2] = {};
    size_t done = 0;
    for (size_t bk = 0; bk < blocks; bk++, done++)
    {
        const uint8_t* p = d + dataStart + bk * frameBytes;
        if (p[0] == 0x80 && p[1] <= 0x01) // end-of-data marker (0x8001)
            break;
        for (int k = 0; k < ch; k++)
        {
            const uint8_t* f = p + size_t(k) * 18;
            const int scale = int((uint32_t(f[0]) << 8 | f[1]) & 0x1FFF);
            for (int i = 0; i < 32; i++)
            {
                int v = (i & 1) ? (f[2 + i / 2] & 0x0F) : (f[2 + i / 2] >> 4);
                if (v >= 8)
                    v -= 16;
                const int s = std::clamp(v * scale + ((c1 * h1[k] + c2 * h2[k]) >> 12), -32768, 32767);
                h2[k] = h1[k];
                h1[k] = s;
                out.pcm[(bk * 32 + size_t(i)) * size_t(ch) + size_t(k)] = int16_t(s);
            }
        }
    }
    out.pcm.resize(std::min(done * 32, size_t(total)) * size_t(ch));
    return done >= 16;
}
