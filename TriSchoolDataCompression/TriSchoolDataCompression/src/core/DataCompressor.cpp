// ContestCompressor.cpp
// C++17 / external libraries not required
// Usage:
//   ContestCompressor.exe c   -> creates compress.dat from fixed 5 files
//   ContestCompressor.exe d   -> restores the fixed 5 files from compress.dat
//
// Fixed input/output files:
//   explosion.wav
//   hal.bmp
//   TeraPad.exe
//   wagahaiwa_nekodearu.txt
//   yuuki_256.bmp
//
// Strategy:
//   - Archive header is tiny and file names are not stored.
//   - For each file, several reversible methods are tried.
//   - The smallest result is written.
//   - Generic method is LZSS + adaptive binary arithmetic coding.
//   - WAV has a FLAC-like fixed predictor + Rice coding candidate.
//   - BMP has a PNG-like row filter + LZSS candidate.
//   - EXE has an x86 E8/E9 relative-address transform + LZSS candidate.

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

using Byte = uint8_t;
using Bytes = std::vector<Byte>;

static const char* kFileNames[5] = {
    "explosion.wav",
    "hal.bmp",
    "TeraPad.exe",
    "wagahaiwa_nekodearu.txt",
    "yuuki_256.bmp"
};

static uint16_t ReadLE16(const Bytes& a, size_t p) {
    return static_cast<uint16_t>(a[p] | (a[p + 1] << 8));
}

static uint32_t ReadLE32(const Bytes& a, size_t p) {
    return static_cast<uint32_t>(a[p]) |
        (static_cast<uint32_t>(a[p + 1]) << 8) |
        (static_cast<uint32_t>(a[p + 2]) << 16) |
        (static_cast<uint32_t>(a[p + 3]) << 24);
}

static int32_t ReadLE32S(const Bytes& a, size_t p) {
    return static_cast<int32_t>(ReadLE32(a, p));
}

static void WriteLE16(Bytes& out, uint16_t v) {
    out.push_back(static_cast<Byte>(v & 255));
    out.push_back(static_cast<Byte>((v >> 8) & 255));
}

static void WriteLE32(Bytes& out, uint32_t v) {
    out.push_back(static_cast<Byte>(v & 255));
    out.push_back(static_cast<Byte>((v >> 8) & 255));
    out.push_back(static_cast<Byte>((v >> 16) & 255));
    out.push_back(static_cast<Byte>((v >> 24) & 255));
}

static void StoreLE32(Bytes& a, size_t p, uint32_t v) {
    a[p + 0] = static_cast<Byte>(v & 255);
    a[p + 1] = static_cast<Byte>((v >> 8) & 255);
    a[p + 2] = static_cast<Byte>((v >> 16) & 255);
    a[p + 3] = static_cast<Byte>((v >> 24) & 255);
}

static bool ReadWholeFile(const std::string& name, Bytes& out) {
    std::ifstream ifs(name, std::ios::binary);
    if (!ifs) {
        ifs.open(std::string("data/") + name, std::ios::binary);
    }
    if (!ifs) return false;

    ifs.seekg(0, std::ios::end);
    std::streamoff sz = ifs.tellg();
    ifs.seekg(0, std::ios::beg);
    if (sz < 0) return false;

    out.resize(static_cast<size_t>(sz));
    if (!out.empty()) {
        ifs.read(reinterpret_cast<char*>(out.data()), out.size());
    }
    return true;
}

static bool WriteWholeFile(const std::string& name, const Bytes& data) {
    std::ofstream ofs(name, std::ios::binary);
    if (!ofs) return false;

    if (!data.empty()) {
        ofs.write(reinterpret_cast<const char*>(data.data()), data.size());
    }
    return static_cast<bool>(ofs);
}

// ------------------------------------------------------------
// Simple bit writer/reader
// ------------------------------------------------------------
class BitWriter {
public:
    void PutBit(int bit) {
        cur_ = static_cast<Byte>((cur_ << 1) | (bit & 1));
        ++bits_;

        if (bits_ == 8) {
            data_.push_back(cur_);
            cur_ = 0;
            bits_ = 0;
        }
    }

    void PutBits(uint32_t value, int count) {
        for (int i = count - 1; i >= 0; --i) {
            PutBit(static_cast<int>((value >> i) & 1));
        }
    }

    Bytes Finish() {
        if (bits_ != 0) {
            cur_ <<= (8 - bits_);
            data_.push_back(cur_);
            cur_ = 0;
            bits_ = 0;
        }
        return data_;
    }

private:
    Bytes data_;
    Byte cur_ = 0;
    int bits_ = 0;
};

class BitReader {
public:
    BitReader(const Byte* data, size_t size)
        : data_(data), size_(size) {
    }

    int GetBit() {
        if (bitPos_ == 8) {
            cur_ = (pos_ < size_) ? data_[pos_++] : 0;
            bitPos_ = 0;
        }

        int bit = (cur_ >> (7 - bitPos_)) & 1;
        ++bitPos_;
        return bit;
    }

    uint32_t GetBits(int count) {
        uint32_t v = 0;
        for (int i = 0; i < count; ++i) {
            v = (v << 1) | static_cast<uint32_t>(GetBit());
        }
        return v;
    }

private:
    const Byte* data_ = nullptr;
    size_t size_ = 0;
    size_t pos_ = 0;
    Byte cur_ = 0;
    int bitPos_ = 8;
};

// ------------------------------------------------------------
// Adaptive binary arithmetic coder
// ------------------------------------------------------------
struct BitModel {
    static constexpr uint32_t TOTAL = 4096;
    uint32_t zero = TOTAL / 2;

    void Update(int bit) {
        if (bit == 0) {
            zero += (TOTAL - zero) >> 5;
        }
        else {
            zero -= zero >> 5;
        }

        if (zero < 1) zero = 1;
        if (zero > TOTAL - 1) zero = TOTAL - 1;
    }
};

class ArithmeticEncoder {
public:
    void EncodeBit(BitModel& model, int bit) {
        const uint64_t range = static_cast<uint64_t>(high_) - low_ + 1;
        uint32_t split = low_ + static_cast<uint32_t>((range * model.zero) / BitModel::TOTAL) - 1;

        if (bit == 0) {
            high_ = split;
        }
        else {
            low_ = split + 1;
        }

        Renormalize();
        model.Update(bit);
    }

    Bytes Finish() {
        ++pending_;

        if (low_ < FIRST_QTR) {
            OutputBitPlusPending(0);
        }
        else {
            OutputBitPlusPending(1);
        }

        return bw_.Finish();
    }

private:
    static constexpr uint32_t HALF = 0x80000000u;
    static constexpr uint32_t FIRST_QTR = 0x40000000u;
    static constexpr uint32_t THIRD_QTR = 0xC0000000u;

    void OutputBitPlusPending(int bit) {
        bw_.PutBit(bit);

        while (pending_ > 0) {
            bw_.PutBit(bit ^ 1);
            --pending_;
        }
    }

    void Renormalize() {
        for (;;) {
            if (high_ < HALF) {
                OutputBitPlusPending(0);
            }
            else if (low_ >= HALF) {
                OutputBitPlusPending(1);
                low_ -= HALF;
                high_ -= HALF;
            }
            else if (low_ >= FIRST_QTR && high_ < THIRD_QTR) {
                ++pending_;
                low_ -= FIRST_QTR;
                high_ -= FIRST_QTR;
            }
            else {
                break;
            }

            low_ <<= 1;
            high_ = (high_ << 1) | 1;
        }
    }

    BitWriter bw_;
    uint32_t low_ = 0;
    uint32_t high_ = 0xFFFFFFFFu;
    uint32_t pending_ = 0;
};

class ArithmeticDecoder {
public:
    ArithmeticDecoder(const Byte* data, size_t size)
        : br_(data, size) {
        code_ = 0;

        for (int i = 0; i < 32; ++i) {
            code_ = (code_ << 1) | static_cast<uint32_t>(br_.GetBit());
        }
    }

    int DecodeBit(BitModel& model) {
        const uint64_t range = static_cast<uint64_t>(high_) - low_ + 1;
        uint32_t split = low_ + static_cast<uint32_t>((range * model.zero) / BitModel::TOTAL) - 1;

        int bit;
        if (code_ <= split) {
            bit = 0;
            high_ = split;
        }
        else {
            bit = 1;
            low_ = split + 1;
        }

        Renormalize();
        model.Update(bit);
        return bit;
    }

private:
    static constexpr uint32_t HALF = 0x80000000u;
    static constexpr uint32_t FIRST_QTR = 0x40000000u;
    static constexpr uint32_t THIRD_QTR = 0xC0000000u;

    void Renormalize() {
        for (;;) {
            if (high_ < HALF) {
                // no offset
            }
            else if (low_ >= HALF) {
                code_ -= HALF;
                low_ -= HALF;
                high_ -= HALF;
            }
            else if (low_ >= FIRST_QTR && high_ < THIRD_QTR) {
                code_ -= FIRST_QTR;
                low_ -= FIRST_QTR;
                high_ -= FIRST_QTR;
            }
            else {
                break;
            }

            low_ <<= 1;
            high_ = (high_ << 1) | 1;
            code_ = (code_ << 1) | static_cast<uint32_t>(br_.GetBit());
        }
    }

    BitReader br_;
    uint32_t low_ = 0;
    uint32_t high_ = 0xFFFFFFFFu;
    uint32_t code_ = 0;
};

// ------------------------------------------------------------
// LZSS + arithmetic coding
// ------------------------------------------------------------
struct LZModels {
    std::array<BitModel, 16> flag;
    std::vector<BitModel> literal;
    std::array<BitModel, 32> lenUnary;
    std::array<BitModel, 32> lenBits;
    std::array<BitModel, 32> distUnary;
    std::array<BitModel, 32> distBits;

    LZModels()
        : literal(256 * 512) {
    }
};

static void EncodeByte(ArithmeticEncoder& enc, LZModels& m, Byte prev, Byte value) {
    int node = 1;
    const size_t base = static_cast<size_t>(prev) * 512;

    for (int i = 7; i >= 0; --i) {
        int bit = (value >> i) & 1;
        enc.EncodeBit(m.literal[base + node], bit);
        node = (node << 1) | bit;
    }
}

static Byte DecodeByte(ArithmeticDecoder& dec, LZModels& m, Byte prev) {
    int node = 1;
    const size_t base = static_cast<size_t>(prev) * 512;
    Byte value = 0;

    for (int i = 7; i >= 0; --i) {
        int bit = dec.DecodeBit(m.literal[base + node]);
        value = static_cast<Byte>((value << 1) | bit);
        node = (node << 1) | bit;
    }

    return value;
}

static void EncodeGamma(
    ArithmeticEncoder& enc,
    std::array<BitModel, 32>& unary,
    std::array<BitModel, 32>& bits,
    uint32_t value
) {
    uint32_t x = value + 1;
    int n = 0;

    while ((1u << (n + 1)) <= x && n < 31) {
        ++n;
    }

    for (int i = 0; i < n; ++i) {
        enc.EncodeBit(unary[std::min(i, 31)], 1);
    }

    enc.EncodeBit(unary[std::min(n, 31)], 0);

    for (int i = n - 1; i >= 0; --i) {
        enc.EncodeBit(bits[std::min(i, 31)], static_cast<int>((x >> i) & 1));
    }
}

static uint32_t DecodeGamma(
    ArithmeticDecoder& dec,
    std::array<BitModel, 32>& unary,
    std::array<BitModel, 32>& bits
) {
    int n = 0;

    while (n < 31 && dec.DecodeBit(unary[std::min(n, 31)]) != 0) {
        ++n;
    }

    uint32_t x = 1u << n;

    for (int i = n - 1; i >= 0; --i) {
        int bit = dec.DecodeBit(bits[std::min(i, 31)]);
        x |= static_cast<uint32_t>(bit) << i;
    }

    return x - 1;
}

static uint32_t Hash4(const Bytes& data, size_t p) {
    uint32_t h = data[p];
    h = h * 257u + data[p + 1];
    h = h * 257u + data[p + 2];
    h = h * 257u + data[p + 3];
    h ^= h >> 15;
    return h & ((1u << 21) - 1);
}

struct Match {
    int len = 0;
    int dist = 0;
};

static Bytes LZCompress(const Bytes& data) {
    constexpr int MIN_MATCH = 4;
    constexpr int MAX_MATCH = 258;
    constexpr int WINDOW = 1 << 22;
    constexpr int HASH_SIZE = 1 << 21;
    constexpr int MAX_CHAIN = 512;

    Bytes result;
    WriteLE32(result, static_cast<uint32_t>(data.size()));

    if (data.empty()) {
        return result;
    }

    std::vector<int> head(HASH_SIZE, -1);
    std::vector<int> prev(data.size(), -1);

    auto insert = [&](size_t pos) {
        if (pos + MIN_MATCH > data.size()) {
            return;
        }

        uint32_t h = Hash4(data, pos);
        prev[pos] = head[h];
        head[h] = static_cast<int>(pos);
        };

    auto findMatch = [&](size_t pos) -> Match {
        Match best;

        if (pos + MIN_MATCH > data.size()) {
            return best;
        }

        uint32_t h = Hash4(data, pos);
        int p = head[h];
        int chain = 0;
        const int maxLen = static_cast<int>(std::min<size_t>(MAX_MATCH, data.size() - pos));

        while (p >= 0 && chain < MAX_CHAIN) {
            int dist = static_cast<int>(pos) - p;

            if (dist <= 0) {
                break;
            }

            if (dist > WINDOW) {
                break;
            }

            int len = 0;
            while (len < maxLen && data[p + len] == data[pos + len]) {
                ++len;
            }

            if (len > best.len) {
                best.len = len;
                best.dist = dist;

                if (len == maxLen) {
                    break;
                }
            }

            p = prev[p];
            ++chain;
        }

        int required = MIN_MATCH;

        if (best.dist > 65536) {
            required += 2;
        }
        else if (best.dist > 4096) {
            required += 1;
        }

        if (best.len < required) {
            best = Match{};
        }

        return best;
        };

    ArithmeticEncoder enc;
    LZModels models;
    Byte prevByte = 0;

    size_t i = 0;
    while (i < data.size()) {
        Match m = findMatch(i);
        BitModel& flag = models.flag[prevByte >> 4];

        if (m.len > 0) {
            enc.EncodeBit(flag, 1);
            EncodeGamma(enc, models.lenUnary, models.lenBits, static_cast<uint32_t>(m.len - MIN_MATCH));
            EncodeGamma(enc, models.distUnary, models.distBits, static_cast<uint32_t>(m.dist - 1));

            size_t consumed = static_cast<size_t>(m.len);

            for (size_t k = 0; k < consumed; ++k) {
                insert(i + k);
            }

            prevByte = data[i + consumed - 1];
            i += consumed;
        }
        else {
            enc.EncodeBit(flag, 0);
            EncodeByte(enc, models, prevByte, data[i]);
            prevByte = data[i];
            insert(i);
            ++i;
        }
    }

    Bytes bits = enc.Finish();
    result.insert(result.end(), bits.begin(), bits.end());
    return result;
}

static Bytes LZDecompress(const Bytes& packed) {
    Bytes out;

    if (packed.size() < 4) {
        return out;
    }

    uint32_t outSize = ReadLE32(packed, 0);
    out.reserve(outSize);

    if (outSize == 0) {
        return out;
    }

    ArithmeticDecoder dec(packed.data() + 4, packed.size() - 4);
    LZModels models;
    Byte prevByte = 0;
    constexpr int MIN_MATCH = 4;

    while (out.size() < outSize) {
        BitModel& flag = models.flag[prevByte >> 4];
        int isMatch = dec.DecodeBit(flag);

        if (!isMatch) {
            Byte b = DecodeByte(dec, models, prevByte);
            out.push_back(b);
            prevByte = b;
        }
        else {
            uint32_t len = DecodeGamma(dec, models.lenUnary, models.lenBits) + MIN_MATCH;
            uint32_t dist = DecodeGamma(dec, models.distUnary, models.distBits) + 1;

            if (dist == 0 || dist > out.size()) {
                std::cerr << "LZ decode error: invalid distance\n";
                return Bytes{};
            }

            for (uint32_t k = 0; k < len && out.size() < outSize; ++k) {
                Byte b = out[out.size() - dist];
                out.push_back(b);
                prevByte = b;
            }
        }
    }

    return out;
}

// ------------------------------------------------------------
// WAV predictor + Rice coding
// ------------------------------------------------------------
struct WavInfo {
    bool ok = false;
    uint16_t channels = 0;
    uint16_t bitsPerSample = 0;
    uint32_t sampleRate = 0;
    uint32_t dataOffset = 0;
    uint32_t dataSize = 0;
};

static WavInfo ParseWav(const Bytes& data) {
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
    case 0:
        return 0;
    case 1:
        return s[i - 1];
    case 2:
        return 2 * s[i - 1] - s[i - 2];
    case 3:
        return 3 * s[i - 1] - 3 * s[i - 2] + s[i - 3];
    case 4:
        return 4 * s[i - 1] - 6 * s[i - 2] + 4 * s[i - 3] - s[i - 4];
    default:
        return 0;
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

static Bytes WavRiceCompress(const Bytes& data) {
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

static Bytes WavRiceDecompress(const Bytes& packed) {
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

// ------------------------------------------------------------
// BMP PNG-like row filter
// ------------------------------------------------------------
struct BmpInfo {
    bool ok = false;
    uint32_t offset = 0;
    int32_t width = 0;
    int32_t height = 0;
    uint16_t bpp = 0;
    uint32_t stride = 0;
    uint32_t rows = 0;
};

static BmpInfo ParseBmp(const Bytes& data) {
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

    if (pa <= pb && pa <= pc) {
        return a;
    }

    if (pb <= pc) {
        return b;
    }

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
    case 0:
        return 0;
    case 1:
        return static_cast<Byte>(left);
    case 2:
        return static_cast<Byte>(up);
    case 3:
        return static_cast<Byte>((left + up) >> 1);
    case 4:
        return static_cast<Byte>(PaethPredictor(left, up, upLeft));
    default:
        return 0;
    }
}

static Bytes BmpFilterTransform(const Bytes& data) {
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

static Bytes BmpFilterInverse(const Bytes& packed) {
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

// ------------------------------------------------------------
// x86 E8/E9 transform for EXE
// Reversible because every E8/E9 occurrence is transformed.
// ------------------------------------------------------------
static Bytes X86Transform(const Bytes& data, bool inverse) {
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

// ------------------------------------------------------------
// BWT + MTF transform for text-like data
// ------------------------------------------------------------
static Bytes BwtMtfTransform(const Bytes& data) {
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

static Bytes BwtMtfInverse(const Bytes& packed) {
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

// ------------------------------------------------------------
// Archive methods
// ------------------------------------------------------------
enum Method : uint8_t {
    M_RAW = 0,
    M_LZ = 1,
    M_WAV_RICE = 2,
    M_BMP_FILTER_LZ = 3,
    M_EXE_X86_LZ = 4,
    M_BWT_MTF_LZ = 5
};

struct Candidate {
    Method method;
    Bytes payload;
};

static Candidate PickBest(const std::string& name, const Bytes& original) {
    std::vector<Candidate> cands;

    cands.push_back({ M_RAW, original });

    Bytes lz = LZCompress(original);
    cands.push_back({ M_LZ, std::move(lz) });

    WavInfo wi = ParseWav(original);
    if (wi.ok) {
        Bytes wr = WavRiceCompress(original);

        if (!wr.empty()) {
            cands.push_back({ M_WAV_RICE, std::move(wr) });
        }
    }

    BmpInfo bi = ParseBmp(original);
    if (bi.ok) {
        Bytes tf = BmpFilterTransform(original);

        if (!tf.empty()) {
            Bytes z = LZCompress(tf);
            cands.push_back({ M_BMP_FILTER_LZ, std::move(z) });
        }
    }

    if (name.size() >= 4) {
        std::string lowerName = name;

        std::transform(
            lowerName.begin(),
            lowerName.end(),
            lowerName.begin(),
            [](unsigned char ch) {
                return static_cast<char>(std::tolower(ch));
            }
        );

        if (lowerName.find(".txt") != std::string::npos) {
            Bytes bt = BwtMtfTransform(original);
            Bytes z = LZCompress(bt);
            cands.push_back({ M_BWT_MTF_LZ, std::move(z) });
        }

        std::string ext = name.substr(name.size() - 4);

        std::transform(
            ext.begin(),
            ext.end(),
            ext.begin(),
            [](unsigned char ch) {
                return static_cast<char>(std::tolower(ch));
            }
        );

        if (ext == ".exe") {
            Bytes tx = X86Transform(original, false);
            Bytes z = LZCompress(tx);
            cands.push_back({ M_EXE_X86_LZ, std::move(z) });
        }
    }

    auto best = std::min_element(
        cands.begin(),
        cands.end(),
        [](const Candidate& a, const Candidate& b) {
            return a.payload.size() < b.payload.size();
        }
    );

    return std::move(*best);
}

static Bytes DecodePayload(Method method, const Bytes& payload) {
    switch (method) {
    case M_RAW:
        return payload;

    case M_LZ:
        return LZDecompress(payload);

    case M_WAV_RICE:
        return WavRiceDecompress(payload);

    case M_BMP_FILTER_LZ: {
        Bytes tf = LZDecompress(payload);
        return BmpFilterInverse(tf);
    }

    case M_EXE_X86_LZ: {
        Bytes tx = LZDecompress(payload);
        return X86Transform(tx, true);
    }

    case M_BWT_MTF_LZ: {
        Bytes bt = LZDecompress(payload);
        return BwtMtfInverse(bt);
    }

    default:
        return Bytes{};
    }
}

static bool CompressArchive(const char* outName) {
    std::ofstream ofs(outName, std::ios::binary);

    if (!ofs) {
        std::cerr << "cannot create " << outName << "\n";
        return false;
    }

    const char magic[4] = { 'K', 'Z', 'C', '2' };
    ofs.write(magic, 4);

    uint64_t totalOriginal = 0;
    uint64_t totalPacked = 4;

    for (const char* fn : kFileNames) {
        Bytes input;

        if (!ReadWholeFile(fn, input)) {
            std::cerr << "cannot read " << fn << "\n";
            return false;
        }

        totalOriginal += input.size();

        Candidate best = PickBest(fn, input);
        Byte method = static_cast<Byte>(best.method);
        uint32_t size = static_cast<uint32_t>(best.payload.size());

        ofs.put(static_cast<char>(method));

        char sz[4] = {
            static_cast<char>(size & 255),
            static_cast<char>((size >> 8) & 255),
            static_cast<char>((size >> 16) & 255),
            static_cast<char>((size >> 24) & 255)
        };

        ofs.write(sz, 4);

        if (!best.payload.empty()) {
            ofs.write(reinterpret_cast<const char*>(best.payload.data()), best.payload.size());
        }

        totalPacked += 1 + 4 + best.payload.size();

        std::cout << fn
            << ": method=" << static_cast<int>(method)
            << " original=" << input.size()
            << " packed=" << best.payload.size()
            << " ratio=" << (100.0 * best.payload.size() / std::max<size_t>(1, input.size()))
            << "%\n";
    }

    std::cout << "TOTAL original=" << totalOriginal
        << " packed=" << totalPacked
        << " ratio=" << (100.0 * totalPacked / std::max<uint64_t>(1, totalOriginal))
        << "%\n";

    return true;
}

static bool DecompressArchive(const char* inName) {
    Bytes archive;

    if (!ReadWholeFile(inName, archive)) {
        std::cerr << "cannot read " << inName << "\n";
        return false;
    }

    if (archive.size() < 4 || std::memcmp(archive.data(), "KZC2", 4) != 0) {
        std::cerr << "bad archive\n";
        return false;
    }

    size_t p = 4;

    for (const char* fn : kFileNames) {
        if (p + 5 > archive.size()) {
            std::cerr << "truncated archive\n";
            return false;
        }

        Method method = static_cast<Method>(archive[p++]);
        uint32_t size = ReadLE32(archive, p);
        p += 4;

        if (p + size > archive.size()) {
            std::cerr << "truncated payload\n";
            return false;
        }

        Bytes payload(archive.begin() + p, archive.begin() + p + size);
        p += size;

        Bytes restored = DecodePayload(method, payload);

        if (restored.empty()) {
            std::cerr << "decode failed: " << fn << "\n";
            return false;
        }

        if (!WriteWholeFile(fn, restored)) {
            std::cerr << "cannot write " << fn << "\n";
            return false;
        }

        std::cout << "restored " << fn << " size=" << restored.size() << "\n";
    }

    return true;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cout << "Usage:\n"
            << "  " << argv[0] << " c [compress.dat]\n"
            << "  " << argv[0] << " d [compress.dat]\n";
        return 0;
    }

    const char* archiveName = (argc >= 3) ? argv[2] : "compress.dat";

    if (argv[1][0] == 'c') {
        return CompressArchive(archiveName) ? 0 : 1;
    }

    if (argv[1][0] == 'd') {
        return DecompressArchive(archiveName) ? 0 : 1;
    }

    std::cerr << "unknown mode\n";
    return 1;
}