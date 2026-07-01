#pragma once
#include "ArithmeticCoder.h"

// LZSS + 算術符号による汎用圧縮です。
// 過去に出た同じ並びを「距離」と「長さ」で表します。
Bytes LZCompress(const Bytes& data);
Bytes LZDecompress(const Bytes& packed);
