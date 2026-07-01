#pragma once
#include "Lz.h"

// WAV解析結果です。
struct WavInfo {
    bool ok = false;
    uint16_t channels = 0;
    uint16_t bitsPerSample = 0;
    uint32_t sampleRate = 0;
    uint32_t dataOffset = 0;
    uint32_t dataSize = 0;
};

// BMP解析結果です。
struct BmpInfo {
    bool ok = false;
    uint32_t offset = 0;
    int32_t width = 0;
    int32_t height = 0;
    uint16_t bpp = 0;
    uint32_t stride = 0;
    uint32_t rows = 0;
};

WavInfo ParseWav(const Bytes& data);
BmpInfo ParseBmp(const Bytes& data);

// WAVを固定予測 + Rice符号で圧縮します。
Bytes WavRiceCompress(const Bytes& data);
Bytes WavRiceDecompress(const Bytes& packed);

// BMPをPNG風の行フィルタに変換します。
Bytes BmpFilterTransform(const Bytes& data);
Bytes BmpFilterInverse(const Bytes& packed);

// x86のE8/E9相対アドレスを変換します。
Bytes X86Transform(const Bytes& data, bool inverse);

// テキスト用のBWT + MTF変換です。
Bytes BwtMtfTransform(const Bytes& data);
Bytes BwtMtfInverse(const Bytes& packed);
