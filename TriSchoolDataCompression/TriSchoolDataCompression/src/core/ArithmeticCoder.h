#pragma once
#include "BitStream.h"

// 0と1の出やすさを持つモデルです。
// データを読みながら確率を少しずつ更新します。
struct BitModel {
    static constexpr uint32_t TOTAL = 4096;
    uint32_t zero = TOTAL / 2;

    void Update(int bit);
};

// 2値算術符号のエンコーダです。
// Huffmanより細かく確率を使えるため、圧縮率を上げやすいです。
class ArithmeticEncoder {
public:
    void EncodeBit(BitModel& model, int bit);
    Bytes Finish();

private:
    static constexpr uint32_t HALF = 0x80000000u;
    static constexpr uint32_t FIRST_QTR = 0x40000000u;
    static constexpr uint32_t THIRD_QTR = 0xC0000000u;

    void OutputBitPlusPending(int bit);
    void Renormalize();

    BitWriter bw_;
    uint32_t low_ = 0;
    uint32_t high_ = 0xFFFFFFFFu;
    uint32_t pending_ = 0;
};

// 2値算術符号のデコーダです。
class ArithmeticDecoder {
public:
    ArithmeticDecoder(const Byte* data, size_t size);
    int DecodeBit(BitModel& model);

private:
    static constexpr uint32_t HALF = 0x80000000u;
    static constexpr uint32_t FIRST_QTR = 0x40000000u;
    static constexpr uint32_t THIRD_QTR = 0xC0000000u;

    void Renormalize();

    BitReader br_;
    uint32_t low_ = 0;
    uint32_t high_ = 0xFFFFFFFFu;
    uint32_t code_ = 0;
};
