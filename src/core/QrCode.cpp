#include "QrCode.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <cstdlib>

namespace core::qr {
namespace {
using Bytes = std::vector<uint8_t>;

constexpr int kMaxVersion = 20;
// Medium error correction, by version: correction bytes in each block, and how many blocks.
constexpr std::array<int, kMaxVersion + 1> kCorrection{0, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26};
constexpr std::array<int, kMaxVersion + 1> kBlocks{0, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16};

int sideOf(int version) { return version * 4 + 17; }

// All bytes (data and correction) a version holds: its modules without the fixed patterns.
int allBytes(int version)
{
    int bits = (16 * version + 128) * version + 64;
    if (version >= 2) {
        const int n = version / 7 + 2;
        bits -= (25 * n - 10) * n - 55;
        if (version >= 7) bits -= 36;
    }
    return bits / 8;
}

int dataBytes(int version) { return allBytes(version) - kCorrection[size_t(version)] * kBlocks[size_t(version)]; }

// Multiplication in the field the correction bytes are worked out in (GF(2^8), polynomial 0x11D).
uint8_t times(uint8_t a, uint8_t b)
{
    int r = 0;
    for (int i = 7; i >= 0; --i) {
        r = (r << 1) ^ ((r >> 7) * 0x11D);
        r ^= ((b >> i) & 1) * a;
    }
    return uint8_t(r);
}

Bytes divisor(int degree)
{
    Bytes d(size_t(degree), 0);
    d.back() = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; ++i) {
        for (size_t j = 0; j < d.size(); ++j) {
            d[j] = times(d[j], root);
            if (j + 1 < d.size()) d[j] ^= d[j + 1];
        }
        root = times(root, 2);
    }
    return d;
}

Bytes correctionOf(const Bytes& data, const Bytes& div)
{
    Bytes r(div.size(), 0);
    for (uint8_t b : data) {
        const uint8_t factor = b ^ r.front();
        r.erase(r.begin());
        r.push_back(0);
        for (size_t i = 0; i < r.size(); ++i) r[i] ^= times(div[i], factor);
    }
    return r;
}

// The data split into blocks, each with its correction bytes, all interleaved.
Bytes withCorrection(const Bytes& data, int version)
{
    const int blocks = kBlocks[size_t(version)], corr = kCorrection[size_t(version)], all = allBytes(version);
    const int shortBlocks = blocks - all % blocks, shortData = all / blocks - corr;
    const Bytes div = divisor(corr);
    std::vector<Bytes> parts, corrections;
    size_t at = 0;
    for (int i = 0; i < blocks; ++i) {
        const size_t n = size_t(shortData + (i < shortBlocks ? 0 : 1));
        parts.emplace_back(data.begin() + long(at), data.begin() + long(at + n));
        corrections.push_back(correctionOf(parts.back(), div));
        at += n;
    }
    Bytes out;
    for (size_t i = 0; i < size_t(shortData + 1); ++i)
        for (const Bytes& p : parts)
            if (i < p.size()) out.push_back(p[i]);
    for (size_t i = 0; i < size_t(corr); ++i)
        for (const Bytes& c : corrections) out.push_back(c[i]);
    return out;
}

class Drawing {
public:
    explicit Drawing(int version) : m_version(version), m_size(sideOf(version)), m_dark(cells(), false), m_fixed(cells(), false) { fixedPatterns(); }

    void data(const Bytes& bytes)
    {
        size_t bit = 0;
        for (int right = m_size - 1; right >= 1; right -= 2) {   // two columns at a time, up and down in turn
            if (right == 6) right = 5;
            for (int step = 0; step < m_size; ++step)
                for (int j = 0; j < 2; ++j) {
                    const int x = right - j;
                    const bool up = ((right + 1) & 2) == 0;
                    const int y = up ? m_size - 1 - step : step;
                    if (m_fixed[index(x, y)] || bit >= bytes.size() * 8) continue;
                    m_dark[index(x, y)] = (bytes[bit >> 3] >> (7 - (bit & 7))) & 1;
                    ++bit;
                }
        }
    }

    // Eight masks can be laid over the data; doing it twice takes the mask away again.
    void mask(int m)
    {
        for (int y = 0; y < m_size; ++y)
            for (int x = 0; x < m_size; ++x) {
                if (m_fixed[index(x, y)]) continue;
                bool flip = false;
                switch (m) {
                case 0: flip = (x + y) % 2 == 0; break;
                case 1: flip = y % 2 == 0; break;
                case 2: flip = x % 3 == 0; break;
                case 3: flip = (x + y) % 3 == 0; break;
                case 4: flip = (x / 3 + y / 2) % 2 == 0; break;
                case 5: flip = x * y % 2 + x * y % 3 == 0; break;
                case 6: flip = (x * y % 2 + x * y % 3) % 2 == 0; break;
                default: flip = ((x + y) % 2 + x * y % 3) % 2 == 0; break;
                }
                if (flip) m_dark[index(x, y)] = !m_dark[index(x, y)];
            }
    }

    // Which mask and which correction level, beside the corner squares.
    void format(int m)
    {
        const int value = m;   // medium correction is 00
        int rest = value;
        for (int i = 0; i < 10; ++i) rest = (rest << 1) ^ ((rest >> 9) * 0x537);
        const int bits = ((value << 10) | rest) ^ 0x5412;
        auto bit = [bits](int i) { return ((bits >> i) & 1) != 0; };
        for (int i = 0; i <= 5; ++i) set(8, i, bit(i));
        set(8, 7, bit(6));
        set(8, 8, bit(7));
        set(7, 8, bit(8));
        for (int i = 9; i < 15; ++i) set(14 - i, 8, bit(i));
        for (int i = 0; i < 8; ++i) set(m_size - 1 - i, 8, bit(i));
        for (int i = 8; i < 15; ++i) set(8, m_size - 15 + i, bit(i));
        set(8, m_size - 8, true);
    }

    // How hard the result is to read (long runs, blocks of one color, look-alikes of the corner squares, too dark).
    int penalty() const
    {
        int sum = 0, dark = 0;
        for (int turn = 0; turn < 2; ++turn)
            for (int a = 0; a < m_size; ++a) {
                int run = 0;
                unsigned last = 0;
                for (int b = 0; b < m_size; ++b) {
                    const bool d = turn ? get(a, b) : get(b, a);
                    const bool before = b > 0 && (turn ? get(a, b - 1) : get(b - 1, a));
                    run = b > 0 && d == before ? run + 1 : 1;
                    if (run == 5) sum += 3;
                    else if (run > 5) ++sum;
                    last = ((last << 1) | unsigned(d)) & 0x7FF;
                    if (b >= 10 && (last == 0x05D || last == 0x5D0)) sum += 40;
                }
            }
        for (int y = 0; y < m_size; ++y)
            for (int x = 0; x < m_size; ++x) {
                const bool d = get(x, y);
                dark += d;
                if (x + 1 < m_size && y + 1 < m_size && d == get(x + 1, y) && d == get(x, y + 1) && d == get(x + 1, y + 1)) sum += 3;
            }
        const int all = m_size * m_size;
        return sum + std::abs(dark * 20 - all * 10) / all * 10;
    }

    Code code() const { return {m_size, m_dark}; }

private:
    size_t cells() const { return size_t(m_size) * size_t(m_size); }
    size_t index(int x, int y) const { return size_t(y) * size_t(m_size) + size_t(x); }
    bool get(int x, int y) const { return m_dark[index(x, y)]; }
    void set(int x, int y, bool dark)
    {
        m_dark[index(x, y)] = dark;
        m_fixed[index(x, y)] = true;
    }

    void fixedPatterns()
    {
        for (int i = 0; i < m_size; ++i) {   // the two dotted lines
            set(6, i, i % 2 == 0);
            set(i, 6, i % 2 == 0);
        }
        for (const auto& [cx, cy] : {std::pair{3, 3}, {m_size - 4, 3}, {3, m_size - 4}})   // the corner squares
            for (int dy = -4; dy <= 4; ++dy)
                for (int dx = -4; dx <= 4; ++dx) {
                    const int x = cx + dx, y = cy + dy, away = std::max(std::abs(dx), std::abs(dy));
                    if (x >= 0 && x < m_size && y >= 0 && y < m_size) set(x, y, away != 2 && away != 4);
                }
        if (m_version >= 2) {   // the small squares
            const int n = m_version / 7 + 2;
            const int step = (m_version * 8 + n * 3 + 5) / (n * 4 - 4) * 2;
            std::vector<int> at{6};
            for (int i = n - 2; i >= 0; --i) at.push_back(m_size - 7 - i * step);
            for (int i = 0; i < n; ++i)
                for (int j = 0; j < n; ++j) {
                    if ((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0)) continue;   // a corner square is there
                    for (int dy = -2; dy <= 2; ++dy)
                        for (int dx = -2; dx <= 2; ++dx) set(at[size_t(i)] + dx, at[size_t(j)] + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
                }
        }
        format(0);   // keeps its place; the right one is drawn with the mask
        if (m_version >= 7) {
            int rest = m_version;
            for (int i = 0; i < 12; ++i) rest = (rest << 1) ^ ((rest >> 11) * 0x1F25);
            const long bits = (long(m_version) << 12) | rest;
            for (int i = 0; i < 18; ++i) {
                const bool d = ((bits >> i) & 1) != 0;
                set(m_size - 11 + i % 3, i / 3, d);
                set(i / 3, m_size - 11 + i % 3, d);
            }
        }
    }

    int m_version, m_size;
    std::vector<bool> m_dark, m_fixed;
};
}  // namespace

Code encode(const QByteArray& text)
{
    int version = 1;
    auto header = [](int v) { return v < 10 ? 12 : 20; };   // the mode and the length, in bits
    while (version <= kMaxVersion && header(version) + text.size() * 8 > dataBytes(version) * 8) ++version;
    if (version > kMaxVersion) return {};

    std::vector<bool> bits;
    auto put = [&bits](unsigned value, int count) {
        for (int i = count - 1; i >= 0; --i) bits.push_back((value >> i) & 1);
    };
    put(4, 4);   // bytes
    put(unsigned(text.size()), version < 10 ? 8 : 16);
    for (char c : text) put(uint8_t(c), 8);
    const size_t room = size_t(dataBytes(version)) * 8;
    put(0, int(std::min<size_t>(4, room - bits.size())));
    while (bits.size() % 8) bits.push_back(false);
    for (unsigned pad = 0xEC; bits.size() < room; pad ^= 0xEC ^ 0x11) put(pad, 8);
    Bytes data(bits.size() / 8, 0);
    for (size_t i = 0; i < bits.size(); ++i) data[i >> 3] |= uint8_t(bits[i] << (7 - (i & 7)));

    Drawing d(version);
    d.data(withCorrection(data, version));
    int best = 0, least = INT_MAX;
    for (int m = 0; m < 8; ++m) {
        d.mask(m);
        d.format(m);
        const int p = d.penalty();
        if (p < least) {
            least = p;
            best = m;
        }
        d.mask(m);
    }
    d.mask(best);
    d.format(best);
    return d.code();
}

}  // namespace core::qr
