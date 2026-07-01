#pragma once
#include "Common.h"

// 1bit単位でデータを書き出すクラスです。
// Rice符号や算術符号の出力に使います。
class BitWriter {
public:
    void PutBit(int bit);
    void PutBits(uint32_t value, int count);
    Bytes Finish();

private:
    Bytes data_;
    Byte cur_ = 0;
    int bits_ = 0;
};

// 1bit単位でデータを読み込むクラスです。
class BitReader {
public:
    BitReader(const Byte* data, size_t size);
    int GetBit();
    uint32_t GetBits(int count);

private:
    const Byte* data_ = nullptr;
    size_t size_ = 0;
    size_t pos_ = 0;
    Byte cur_ = 0;
    int bitPos_ = 8;
};
