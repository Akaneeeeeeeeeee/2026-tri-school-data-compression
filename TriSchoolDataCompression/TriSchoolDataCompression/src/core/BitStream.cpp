#include "BitStream.h"

void BitWriter::PutBit(int bit) {
    cur_ = static_cast<Byte>((cur_ << 1) | (bit & 1));
    ++bits_;

    if (bits_ == 8) {
        data_.push_back(cur_);
        cur_ = 0;
        bits_ = 0;
    }
}

void BitWriter::PutBits(uint32_t value, int count) {
    for (int i = count - 1; i >= 0; --i) {
        PutBit(static_cast<int>((value >> i) & 1));
    }
}

Bytes BitWriter::Finish() {
    if (bits_ != 0) {
        cur_ <<= (8 - bits_);
        data_.push_back(cur_);
        cur_ = 0;
        bits_ = 0;
    }
    return data_;
}

BitReader::BitReader(const Byte* data, size_t size)
    : data_(data), size_(size) {
}

int BitReader::GetBit() {
    if (bitPos_ == 8) {
        cur_ = (pos_ < size_) ? data_[pos_++] : 0;
        bitPos_ = 0;
    }

    int bit = (cur_ >> (7 - bitPos_)) & 1;
    ++bitPos_;
    return bit;
}

uint32_t BitReader::GetBits(int count) {
    uint32_t v = 0;
    for (int i = 0; i < count; ++i) {
        v = (v << 1) | static_cast<uint32_t>(GetBit());
    }
    return v;
}
