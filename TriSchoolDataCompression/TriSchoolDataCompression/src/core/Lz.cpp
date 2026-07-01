#include "Lz.h"

// LZ用の確率モデルです。
// 直前のバイトに応じてリテラルの確率を分けています。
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

// 小さい値ほど短い符号にするための簡易ガンマ符号です。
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

Bytes LZCompress(const Bytes& data) {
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
        } else if (best.dist > 4096) {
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
        } else {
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

Bytes LZDecompress(const Bytes& packed) {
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
        } else {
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
