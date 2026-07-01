#include "Transforms.h"

WavInfo ParseWav(const Bytes& data) {
    WavInfo w;

    if (data.size() < 44) {
        return w;
    }

    if (std::memcmp(data.data(), "RIFF", 4) != 0 ||
        std::memcmp(data.data() + 8, "WAVE", 4) != 0) {
        return w;
    }

    size_t p = 12;
    bool foundFmt = false;
    bool foundData = false;
    uint16_t audioFormat = 0;

    while (p + 8 <= data.size()) {
        char id[5] = {};
        std::memcpy(id, data.data() + p, 4);
        uint32_t size = ReadLE32(data, p + 4);
        size_t chunkData = p + 8;

        if (std::memcmp(id, "data", 4) == 0) {
            w.dataOffset = static_cast<uint32_t>(chunkData);
            w.dataSize = size;
            foundData = true;
            break;
        }

        if (chunkData + size > data.size()) {
            break;
        }

        if (std::memcmp(id, "fmt ", 4) == 0 && size >= 16) {
            audioFormat = ReadLE16(data, chunkData + 0);
            w.channels = ReadLE16(data, chunkData + 2);
            w.sampleRate = ReadLE32(data, chunkData + 4);
            w.bitsPerSample = ReadLE16(data, chunkData + 14);
            foundFmt = true;
        }

        p = chunkData + size + (size & 1u);
    }

    w.ok = foundFmt &&
           foundData &&
           audioFormat == 1 &&
           w.bitsPerSample == 16 &&
           w.channels >= 1 &&
           w.channels <= 8;

    return w;
}

static int PredictFixed(const std::vector<int>& s, int i, int order) {
    switch (order) {
    case 0: return 0;
    case 1: return s[i - 1];
    case 2: return 2 * s[i - 1] - s[i - 2];
    case 3: return 3 * s[i - 1] - 3 * s[i - 2] + s[i - 3];
    case 4: return 4 * s[i - 1] - 6 * s[i - 2] + 4 * s[i - 3] - s[i - 4];
    default: return 0;
    }
}

static uint32_t MapSigned(int x) {
    return (x >= 0)
        ? static_cast<uint32_t>(x) * 2u
        : static_cast<uint32_t>(-x) * 2u - 1u;
}

static int UnmapSigned(uint32_t u) {
    return (u & 1u)
        ? -static_cast<int>((u + 1u) >> 1)
        : static_cast<int>(u >> 1);
}

static uint64_t RiceBitsFor(
    const std::vector<int>& channel,
    int start,
    int len,
    int order,
    int k
) {
    uint64_t bits = 3 + 5 + static_cast<uint64_t>(order) * 16;

    for (int i = order; i < len; ++i) {
        int pred = PredictFixed(channel, start + i, order);
        int residual = channel[start + i] - pred;
        uint32_t u = MapSigned(residual);
        bits += (u >> k) + 1u + static_cast<uint32_t>(k);
    }

    return bits;
}

static void RiceWrite(BitWriter& bw, uint32_t u, int k) {
    uint32_t q = u >> k;

    for (uint32_t i = 0; i < q; ++i) {
        bw.PutBit(1);
    }

    bw.PutBit(0);

    if (k > 0) {
        bw.PutBits(u & ((1u << k) - 1u), k);
    }
}

static uint32_t RiceRead(BitReader& br, int k) {
    uint32_t q = 0;

    while (br.GetBit() != 0) {
        ++q;
    }

    uint32_t r = (k > 0) ? br.GetBits(k) : 0;
    return (q << k) | r;
}

Bytes WavRiceCompress(const Bytes& data) {
    WavInfo w = ParseWav(data);

    if (!w.ok) {
        return Bytes{};
    }

    const uint32_t frameBytes = static_cast<uint32_t>(w.channels) * 2u;

    if (frameBytes == 0 || (w.dataSize % frameBytes) != 0) {
        return Bytes{};
    }

    const int frames = static_cast<int>(w.dataSize / frameBytes);

    if (frames <= 0) {
        return Bytes{};
    }

    std::vector<std::vector<int>> ch(w.channels, std::vector<int>(frames));

    size_t p = w.dataOffset;
    for (int i = 0; i < frames; ++i) {
        for (int c = 0; c < w.channels; ++c) {
            int16_t s = static_cast<int16_t>(ReadLE16(data, p));
            ch[c][i] = s;
            p += 2;
        }
    }

    Bytes out;
    WriteLE32(out, w.dataOffset);
    out.insert(out.end(), data.begin(), data.begin() + w.dataOffset);

    constexpr int BLOCK = 1024;
    BitWriter bw;

    for (int start = 0; start < frames; start += BLOCK) {
        int len = std::min(BLOCK, frames - start);

        for (int c = 0; c < w.channels; ++c) {
            int bestOrder = 0;
            int bestK = 0;
            uint64_t bestBits = std::numeric_limits<uint64_t>::max();

            for (int order = 0; order <= 4 && order <= len; ++order) {
                for (int k = 0; k <= 15; ++k) {
                    uint64_t bits = RiceBitsFor(ch[c], start, len, order, k);

                    if (bits < bestBits) {
                        bestBits = bits;
                        bestOrder = order;
                        bestK = k;
                    }
                }
            }

            bw.PutBits(static_cast<uint32_t>(bestOrder), 3);
            bw.PutBits(static_cast<uint32_t>(bestK), 5);

            for (int i = 0; i < bestOrder; ++i) {
                bw.PutBits(static_cast<uint16_t>(ch[c][start + i]), 16);
            }

            for (int i = bestOrder; i < len; ++i) {
                int pred = PredictFixed(ch[c], start + i, bestOrder);
                int residual = ch[c][start + i] - pred;
                RiceWrite(bw, MapSigned(residual), bestK);
            }
        }
    }

    Bytes bits = bw.Finish();
    out.insert(out.end(), bits.begin(), bits.end());
    return out;
}

Bytes WavRiceDecompress(const Bytes& packed) {
    if (packed.size() < 4) {
        return Bytes{};
    }

    uint32_t headerSize = ReadLE32(packed, 0);

    if (packed.size() < 4u + headerSize) {
        return Bytes{};
    }

    Bytes out;
    out.insert(out.end(), packed.begin() + 4, packed.begin() + 4 + headerSize);

    WavInfo w = ParseWav(out);

    if (!w.ok) {
        return Bytes{};
    }

    const uint32_t frameBytes = static_cast<uint32_t>(w.channels) * 2u;
    int frames = static_cast<int>(w.dataSize / frameBytes);

    std::vector<std::vector<int>> ch(w.channels, std::vector<int>(frames));

    BitReader br(packed.data() + 4 + headerSize, packed.size() - 4 - headerSize);
    constexpr int BLOCK = 1024;

    for (int start = 0; start < frames; start += BLOCK) {
        int len = std::min(BLOCK, frames - start);

        for (int c = 0; c < w.channels; ++c) {
            int order = static_cast<int>(br.GetBits(3));
            int k = static_cast<int>(br.GetBits(5));

            if (order > 4 || order > len || k > 15) {
                return Bytes{};
            }

            for (int i = 0; i < order; ++i) {
                ch[c][start + i] = static_cast<int16_t>(br.GetBits(16));
            }

            for (int i = order; i < len; ++i) {
                int pred = PredictFixed(ch[c], start + i, order);
                int residual = UnmapSigned(RiceRead(br, k));
                ch[c][start + i] = static_cast<int16_t>(pred + residual);
            }
        }
    }

    out.reserve(headerSize + w.dataSize);

    for (int i = 0; i < frames; ++i) {
        for (int c = 0; c < w.channels; ++c) {
            WriteLE16(out, static_cast<uint16_t>(static_cast<int16_t>(ch[c][i])));
        }
    }

    return out;
}

BmpInfo ParseBmp(const Bytes& data) {
    BmpInfo b;

    if (data.size() < 54) {
        return b;
    }

    if (data[0] != 'B' || data[1] != 'M') {
        return b;
    }

    b.offset = ReadLE32(data, 10);
    b.width = ReadLE32S(data, 18);
    b.height = ReadLE32S(data, 22);
    b.bpp = ReadLE16(data, 28);

    uint32_t compression = ReadLE32(data, 30);

    if (b.width <= 0 || b.height == 0 || compression != 0) {
        return b;
    }

    b.rows = static_cast<uint32_t>(b.height > 0 ? b.height : -b.height);
    b.stride = ((static_cast<uint32_t>(b.width) * b.bpp + 31u) / 32u) * 4u;

    if (b.offset + static_cast<uint64_t>(b.stride) * b.rows > data.size()) {
        return b;
    }

    b.ok = (b.bpp == 8 || b.bpp == 24 || b.bpp == 32);
    return b;
}

static int PaethPredictor(int a, int b, int c) {
    int p = a + b - c;
    int pa = std::abs(p - a);
    int pb = std::abs(p - b);
    int pc = std::abs(p - c);

    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

static int ResidualScore(Byte r) {
    return (r < 128) ? r : 256 - r;
}

static Byte FilterPredict(
    int type,
    const Bytes& row,
    const Bytes& prev,
    uint32_t x,
    uint32_t bppBytes,
    bool hasPrev
) {
    int left = (x >= bppBytes) ? row[x - bppBytes] : 0;
    int up = hasPrev ? prev[x] : 0;
    int upLeft = (hasPrev && x >= bppBytes) ? prev[x - bppBytes] : 0;

    switch (type) {
    case 0: return 0;
    case 1: return static_cast<Byte>(left);
    case 2: return static_cast<Byte>(up);
    case 3: return static_cast<Byte>((left + up) >> 1);
    case 4: return static_cast<Byte>(PaethPredictor(left, up, upLeft));
    default: return 0;
    }
}

Bytes BmpFilterTransform(const Bytes& data) {
    BmpInfo b = ParseBmp(data);

    if (!b.ok) {
        return Bytes{};
    }

    const uint32_t bppBytes = std::max<uint32_t>(1, b.bpp / 8);

    Bytes out;
    out.insert(out.end(), data.begin(), data.begin() + b.offset);

    Bytes prev(b.stride, 0);
    Bytes row(b.stride, 0);
    Bytes best(b.stride, 0);
    Bytes temp(b.stride, 0);

    for (uint32_t y = 0; y < b.rows; ++y) {
        size_t rowPos = b.offset + static_cast<size_t>(y) * b.stride;
        std::copy(data.begin() + rowPos, data.begin() + rowPos + b.stride, row.begin());

        int bestType = 0;
        uint64_t bestScore = std::numeric_limits<uint64_t>::max();

        for (int type = 0; type <= 4; ++type) {
            uint64_t score = 0;

            for (uint32_t x = 0; x < b.stride; ++x) {
                Byte pred = FilterPredict(type, row, prev, x, bppBytes, y != 0);
                Byte r = static_cast<Byte>(row[x] - pred);
                temp[x] = r;
                score += ResidualScore(r);
            }

            if (score < bestScore) {
                bestScore = score;
                bestType = type;
                best = temp;
            }
        }

        out.push_back(static_cast<Byte>(bestType));
        out.insert(out.end(), best.begin(), best.end());
        prev = row;
    }

    return out;
}

Bytes BmpFilterInverse(const Bytes& packed) {
    BmpInfo b = ParseBmp(packed);

    if (!b.ok) {
        return Bytes{};
    }

    const uint32_t bppBytes = std::max<uint32_t>(1, b.bpp / 8);
    size_t expected = static_cast<size_t>(b.offset) + static_cast<size_t>(b.rows) * (1u + b.stride);

    if (packed.size() < expected) {
        return Bytes{};
    }

    Bytes out;
    out.insert(out.end(), packed.begin(), packed.begin() + b.offset);
    out.resize(static_cast<size_t>(b.offset) + static_cast<size_t>(b.rows) * b.stride);

    Bytes prev(b.stride, 0);
    Bytes row(b.stride, 0);

    size_t src = b.offset;

    for (uint32_t y = 0; y < b.rows; ++y) {
        int type = packed[src++];

        for (uint32_t x = 0; x < b.stride; ++x) {
            Byte pred = FilterPredict(type, row, prev, x, bppBytes, y != 0);
            row[x] = static_cast<Byte>(packed[src++] + pred);
        }

        size_t dst = b.offset + static_cast<size_t>(y) * b.stride;
        std::copy(row.begin(), row.end(), out.begin() + dst);
        prev = row;
    }

    return out;
}

Bytes X86Transform(const Bytes& data, bool inverse) {
    Bytes out = data;

    for (size_t i = 0; i + 4 < out.size(); ++i) {
        Byte op = out[i];

        if (op == 0xE8 || op == 0xE9) {
            uint32_t v = ReadLE32(out, i + 1);
            uint32_t pos = static_cast<uint32_t>(i + 5);
            uint32_t nv = inverse ? (v - pos) : (v + pos);
            StoreLE32(out, i + 1, nv);
            i += 4;
        }
    }

    return out;
}

Bytes BwtMtfTransform(const Bytes& data) {
    Bytes out;
    const int n = static_cast<int>(data.size());

    WriteLE32(out, static_cast<uint32_t>(n));

    if (n == 0) {
        WriteLE32(out, 0);
        return out;
    }

    std::vector<int> sa(n);
    std::vector<int> rank(n);
    std::vector<int> newRank(n);

    for (int i = 0; i < n; ++i) {
        sa[i] = i;
        rank[i] = data[i];
    }

    for (int k = 1; k < n; k <<= 1) {
        std::sort(sa.begin(), sa.end(), [&](int a, int b) {
            if (rank[a] != rank[b]) {
                return rank[a] < rank[b];
            }

            return rank[(a + k) % n] < rank[(b + k) % n];
        });

        newRank[sa[0]] = 0;
        int classes = 0;

        for (int i = 1; i < n; ++i) {
            int a = sa[i - 1];
            int b = sa[i];

            if (rank[a] != rank[b] || rank[(a + k) % n] != rank[(b + k) % n]) {
                ++classes;
            }

            newRank[b] = classes;
        }

        rank.swap(newRank);

        if (classes == n - 1) {
            break;
        }
    }

    uint32_t primary = 0;
    Bytes bwt(n);

    for (int i = 0; i < n; ++i) {
        if (sa[i] == 0) {
            primary = static_cast<uint32_t>(i);
        }

        bwt[i] = data[(sa[i] + n - 1) % n];
    }

    WriteLE32(out, primary);

    std::array<Byte, 256> mtf{};

    for (int i = 0; i < 256; ++i) {
        mtf[i] = static_cast<Byte>(i);
    }

    for (int i = 0; i < n; ++i) {
        Byte c = bwt[i];
        int idx = 0;

        while (mtf[idx] != c) {
            ++idx;
        }

        out.push_back(static_cast<Byte>(idx));

        for (int j = idx; j > 0; --j) {
            mtf[j] = mtf[j - 1];
        }

        mtf[0] = c;
    }

    return out;
}

Bytes BwtMtfInverse(const Bytes& packed) {
    if (packed.size() < 8) {
        return Bytes{};
    }

    uint32_t n = ReadLE32(packed, 0);
    uint32_t primary = ReadLE32(packed, 4);

    if (packed.size() < 8ull + n || (n > 0 && primary >= n)) {
        return Bytes{};
    }

    if (n == 0) {
        return Bytes{};
    }

    Bytes bwt(n);
    std::array<Byte, 256> mtf{};

    for (int i = 0; i < 256; ++i) {
        mtf[i] = static_cast<Byte>(i);
    }

    for (uint32_t i = 0; i < n; ++i) {
        int idx = packed[8 + i];
        Byte c = mtf[idx];
        bwt[i] = c;

        for (int j = idx; j > 0; --j) {
            mtf[j] = mtf[j - 1];
        }

        mtf[0] = c;
    }

    uint32_t count[256] = {};

    for (Byte c : bwt) {
        ++count[c];
    }

    uint32_t start[256];
    uint32_t sum = 0;

    for (int c = 0; c < 256; ++c) {
        start[c] = sum;
        sum += count[c];
    }

    uint32_t occ[256] = {};
    std::vector<uint32_t> T(n);

    for (uint32_t i = 0; i < n; ++i) {
        Byte c = bwt[i];
        uint32_t fpos = start[c] + occ[c]++;
        T[fpos] = i;
    }

    Bytes out;
    out.resize(n);

    uint32_t idx = primary;

    for (uint32_t i = 0; i < n; ++i) {
        idx = T[idx];
        out[i] = bwt[idx];
    }

    return out;
}
