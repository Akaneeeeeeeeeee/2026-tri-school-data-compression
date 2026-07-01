#include "ArithmeticCoder.h"

void BitModel::Update(int bit) {
    if (bit == 0) {
        zero += (TOTAL - zero) >> 5;
    } else {
        zero -= zero >> 5;
    }

    if (zero < 1) zero = 1;
    if (zero > TOTAL - 1) zero = TOTAL - 1;
}

void ArithmeticEncoder::EncodeBit(BitModel& model, int bit) {
    const uint64_t range = static_cast<uint64_t>(high_) - low_ + 1;
    uint32_t split = low_ + static_cast<uint32_t>((range * model.zero) / BitModel::TOTAL) - 1;

    if (bit == 0) {
        high_ = split;
    } else {
        low_ = split + 1;
    }

    Renormalize();
    model.Update(bit);
}

Bytes ArithmeticEncoder::Finish() {
    ++pending_;

    if (low_ < FIRST_QTR) {
        OutputBitPlusPending(0);
    } else {
        OutputBitPlusPending(1);
    }

    return bw_.Finish();
}

void ArithmeticEncoder::OutputBitPlusPending(int bit) {
    bw_.PutBit(bit);

    while (pending_ > 0) {
        bw_.PutBit(bit ^ 1);
        --pending_;
    }
}

void ArithmeticEncoder::Renormalize() {
    for (;;) {
        if (high_ < HALF) {
            OutputBitPlusPending(0);
        } else if (low_ >= HALF) {
            OutputBitPlusPending(1);
            low_ -= HALF;
            high_ -= HALF;
        } else if (low_ >= FIRST_QTR && high_ < THIRD_QTR) {
            ++pending_;
            low_ -= FIRST_QTR;
            high_ -= FIRST_QTR;
        } else {
            break;
        }

        low_ <<= 1;
        high_ = (high_ << 1) | 1;
    }
}

ArithmeticDecoder::ArithmeticDecoder(const Byte* data, size_t size)
    : br_(data, size) {
    code_ = 0;

    for (int i = 0; i < 32; ++i) {
        code_ = (code_ << 1) | static_cast<uint32_t>(br_.GetBit());
    }
}

int ArithmeticDecoder::DecodeBit(BitModel& model) {
    const uint64_t range = static_cast<uint64_t>(high_) - low_ + 1;
    uint32_t split = low_ + static_cast<uint32_t>((range * model.zero) / BitModel::TOTAL) - 1;

    int bit;
    if (code_ <= split) {
        bit = 0;
        high_ = split;
    } else {
        bit = 1;
        low_ = split + 1;
    }

    Renormalize();
    model.Update(bit);
    return bit;
}

void ArithmeticDecoder::Renormalize() {
    for (;;) {
        if (high_ < HALF) {
            // 何もしない
        } else if (low_ >= HALF) {
            code_ -= HALF;
            low_ -= HALF;
            high_ -= HALF;
        } else if (low_ >= FIRST_QTR && high_ < THIRD_QTR) {
            code_ -= FIRST_QTR;
            low_ -= FIRST_QTR;
            high_ -= FIRST_QTR;
        } else {
            break;
        }

        low_ <<= 1;
        high_ = (high_ << 1) | 1;
        code_ = (code_ << 1) | static_cast<uint32_t>(br_.GetBit());
    }
}
