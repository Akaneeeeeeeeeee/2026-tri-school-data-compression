#include "Common.h"

const char* const kFileNames[5] = {
    "explosion.wav",
    "hal.bmp",
    "TeraPad.exe",
    "wagahaiwa_nekodearu.txt",
    "yuuki_256.bmp"
};

const std::filesystem::path kInputFolder = std::filesystem::path(L"input");
const std::filesystem::path kOutputFolder = std::filesystem::path(L"output");

uint16_t ReadLE16(const Bytes& a, size_t p) {
    return static_cast<uint16_t>(a[p] | (a[p + 1] << 8));
}

uint32_t ReadLE32(const Bytes& a, size_t p) {
    return static_cast<uint32_t>(a[p]) |
           (static_cast<uint32_t>(a[p + 1]) << 8) |
           (static_cast<uint32_t>(a[p + 2]) << 16) |
           (static_cast<uint32_t>(a[p + 3]) << 24);
}

int32_t ReadLE32S(const Bytes& a, size_t p) {
    return static_cast<int32_t>(ReadLE32(a, p));
}

void WriteLE16(Bytes& out, uint16_t v) {
    out.push_back(static_cast<Byte>(v & 255));
    out.push_back(static_cast<Byte>((v >> 8) & 255));
}

void WriteLE32(Bytes& out, uint32_t v) {
    out.push_back(static_cast<Byte>(v & 255));
    out.push_back(static_cast<Byte>((v >> 8) & 255));
    out.push_back(static_cast<Byte>((v >> 16) & 255));
    out.push_back(static_cast<Byte>((v >> 24) & 255));
}

void StoreLE32(Bytes& a, size_t p, uint32_t v) {
    a[p + 0] = static_cast<Byte>(v & 255);
    a[p + 1] = static_cast<Byte>((v >> 8) & 255);
    a[p + 2] = static_cast<Byte>((v >> 16) & 255);
    a[p + 3] = static_cast<Byte>((v >> 24) & 255);
}

bool ReadFileByPath(const std::filesystem::path& path, Bytes& out) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;

    ifs.seekg(0, std::ios::end);
    std::streamoff sz = ifs.tellg();
    ifs.seekg(0, std::ios::beg);
    if (sz < 0) return false;

    out.resize(static_cast<size_t>(sz));
    if (!out.empty()) {
        ifs.read(reinterpret_cast<char*>(out.data()), out.size());
    }
    return static_cast<bool>(ifs) || ifs.eof();
}

bool ReadWholeFile(const std::filesystem::path& folder, const std::string& name, Bytes& out) {
    return ReadFileByPath(folder / name, out);
}

bool WriteWholeFile(const std::filesystem::path& folder, const std::string& name, const Bytes& data) {
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) return false;

    std::ofstream ofs(folder / name, std::ios::binary);
    if (!ofs) return false;

    if (!data.empty()) {
        ofs.write(reinterpret_cast<const char*>(data.data()), data.size());
    }
    return static_cast<bool>(ofs);
}
