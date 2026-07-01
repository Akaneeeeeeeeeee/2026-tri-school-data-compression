#pragma once
#include "Transforms.h"

// 圧縮方式IDです。復号時にこのIDを見て逆変換します。
enum Method : uint8_t {
    M_RAW = 0,
    M_LZ = 1,
    M_WAV_RICE = 2,
    M_BMP_FILTER_LZ = 3,
    M_EXE_X86_LZ = 4,
    M_BWT_MTF_LZ = 5
};

// 圧縮候補です。複数方式を試し、最小サイズのものを採用します。
struct Candidate {
    Method method;
    Bytes payload;
};

// 5ファイルを「元データフォルダ」から読み、compress.datを作ります。
bool CompressArchive(const std::filesystem::path& archivePath);

// compress.datを読み、「解凍後フォルダ」へ5ファイルを復元します。
bool DecompressArchive(const std::filesystem::path& archivePath);
