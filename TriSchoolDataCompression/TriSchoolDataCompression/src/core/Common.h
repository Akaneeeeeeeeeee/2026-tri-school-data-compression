#pragma once

// 共通で使う型、定数、ファイル操作関数をまとめたヘッダーです。
// 外部ライブラリは使わず、C++17標準ライブラリだけを使います。

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

using Byte = uint8_t;
using Bytes = std::vector<Byte>;

// 対象ファイルは大会データ固定なので、ファイル名は圧縮データ内に保存しません。
extern const char* const kFileNames[5];

// 入力データを置くフォルダ名です。
// 圧縮時は「元データフォルダ」の中から5ファイルを読みます。
extern const std::filesystem::path kInputFolder;

// 復号したファイルを書き出すフォルダ名です。
// 解凍時は「解凍後フォルダ」の中へ5ファイルを書きます。
extern const std::filesystem::path kOutputFolder;

// リトルエンディアン読み書き用関数です。
// WAV / BMP / EXE はリトルエンディアン形式なので必要になります。
uint16_t ReadLE16(const Bytes& a, size_t p);
uint32_t ReadLE32(const Bytes& a, size_t p);
int32_t ReadLE32S(const Bytes& a, size_t p);
void WriteLE16(Bytes& out, uint16_t v);
void WriteLE32(Bytes& out, uint32_t v);
void StoreLE32(Bytes& a, size_t p, uint32_t v);

// 指定フォルダ内のファイルを丸ごと読みます。
bool ReadWholeFile(const std::filesystem::path& folder, const std::string& name, Bytes& out);

// 指定フォルダ内にファイルを丸ごと書きます。フォルダがなければ作ります。
bool WriteWholeFile(const std::filesystem::path& folder, const std::string& name, const Bytes& data);

// 圧縮ファイル compress.dat を読み書きするための補助関数です。
bool ReadFileByPath(const std::filesystem::path& path, Bytes& out);
