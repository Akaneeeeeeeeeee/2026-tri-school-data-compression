#include "Archive.h"

static Candidate PickBest(const std::string& name, const Bytes& original) {
    std::vector<Candidate> cands;

    // 圧縮して大きくなる場合に備えて、無圧縮も候補に入れます。
    cands.push_back({ M_RAW, original });

    // 汎用圧縮です。ほぼ全ファイルで候補にします。
    Bytes lz = LZCompress(original);
    cands.push_back({ M_LZ, std::move(lz) });

    // WAVなら、音声用の予測圧縮を試します。
    WavInfo wi = ParseWav(original);
    if (wi.ok) {
        Bytes wr = WavRiceCompress(original);
        if (!wr.empty()) {
            cands.push_back({ M_WAV_RICE, std::move(wr) });
        }
    }

    // BMPなら、PNG風フィルタをかけてからLZ圧縮します。
    BmpInfo bi = ParseBmp(original);
    if (bi.ok) {
        Bytes tf = BmpFilterTransform(original);
        if (!tf.empty()) {
            Bytes z = LZCompress(tf);
            cands.push_back({ M_BMP_FILTER_LZ, std::move(z) });
        }
    }

    // 拡張子に応じた追加処理です。
    if (name.size() >= 4) {
        std::string lowerName = name;
        std::transform(
            lowerName.begin(),
            lowerName.end(),
            lowerName.begin(),
            [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); }
        );

        // テキストはBWT + MTF後にLZ圧縮します。
        if (lowerName.find(".txt") != std::string::npos) {
            Bytes bt = BwtMtfTransform(original);
            Bytes z = LZCompress(bt);
            cands.push_back({ M_BWT_MTF_LZ, std::move(z) });
        }

        std::string ext = name.substr(name.size() - 4);
        std::transform(
            ext.begin(),
            ext.end(),
            ext.begin(),
            [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); }
        );

        // EXEはx86のCALL/JMP相対アドレスを変換してから圧縮します。
        if (ext == ".exe") {
            Bytes tx = X86Transform(original, false);
            Bytes z = LZCompress(tx);
            cands.push_back({ M_EXE_X86_LZ, std::move(z) });
        }
    }

    auto best = std::min_element(
        cands.begin(),
        cands.end(),
        [](const Candidate& a, const Candidate& b) {
            return a.payload.size() < b.payload.size();
        }
    );

    return std::move(*best);
}

static Bytes DecodePayload(Method method, const Bytes& payload) {
    switch (method) {
    case M_RAW:
        return payload;

    case M_LZ:
        return LZDecompress(payload);

    case M_WAV_RICE:
        return WavRiceDecompress(payload);

    case M_BMP_FILTER_LZ: {
        Bytes tf = LZDecompress(payload);
        return BmpFilterInverse(tf);
    }

    case M_EXE_X86_LZ: {
        Bytes tx = LZDecompress(payload);
        return X86Transform(tx, true);
    }

    case M_BWT_MTF_LZ: {
        Bytes bt = LZDecompress(payload);
        return BwtMtfInverse(bt);
    }

    default:
        return Bytes{};
    }
}

bool CompressArchive(const std::filesystem::path& archivePath) {
    std::ofstream ofs(archivePath, std::ios::binary);

    if (!ofs) {
        std::cerr << "圧縮ファイルを作成できません: " << archivePath << "\n";
        return false;
    }

    // 独自形式の識別子です。
    const char magic[4] = { 'K', 'Z', 'C', '2' };
    ofs.write(magic, 4);

    uint64_t totalOriginal = 0;
    uint64_t totalPacked = 4;

    std::filesystem::path inputFolder = kInputFolder;

    for (const char* fn : kFileNames) {
        Bytes input;

        if (!ReadWholeFile(inputFolder, fn, input)) {
            std::cerr << "読み込み失敗: " << (inputFolder / fn) << "\n";
            return false;
        }

        totalOriginal += input.size();

        Candidate best = PickBest(fn, input);
        Byte method = static_cast<Byte>(best.method);
        uint32_t size = static_cast<uint32_t>(best.payload.size());

        // 方式ID 1byte + 圧縮後サイズ 4byte + 本体、の順に保存します。
        ofs.put(static_cast<char>(method));

        char sz[4] = {
            static_cast<char>(size & 255),
            static_cast<char>((size >> 8) & 255),
            static_cast<char>((size >> 16) & 255),
            static_cast<char>((size >> 24) & 255)
        };

        ofs.write(sz, 4);

        if (!best.payload.empty()) {
            ofs.write(reinterpret_cast<const char*>(best.payload.data()), best.payload.size());
        }

        totalPacked += 1 + 4 + best.payload.size();

        std::cout << fn
                  << " : method=" << static_cast<int>(method)
                  << " 元=" << input.size()
                  << " 圧縮後=" << best.payload.size()
                  << " 圧縮率=" << (100.0 * best.payload.size() / std::max<size_t>(1, input.size()))
                  << "%\n";
    }

    std::cout << "----------------------------------------\n";
    std::cout << "合計 元サイズ=" << totalOriginal
              << " 圧縮後=" << totalPacked
              << " 圧縮率=" << (100.0 * totalPacked / std::max<uint64_t>(1, totalOriginal))
              << "%\n";

    return true;
}

bool DecompressArchive(const std::filesystem::path& archivePath) {
    Bytes archive;

    if (!ReadFileByPath(archivePath, archive)) {
        std::cerr << "圧縮ファイルを読み込めません: " << archivePath << "\n";
        return false;
    }

    if (archive.size() < 4 || std::memcmp(archive.data(), "KZC2", 4) != 0) {
        std::cerr << "圧縮ファイルの形式が違います。\n";
        return false;
    }

    std::filesystem::path outputFolder = kOutputFolder;

    size_t p = 4;

    for (const char* fn : kFileNames) {
        if (p + 5 > archive.size()) {
            std::cerr << "圧縮ファイルが途中で切れています。\n";
            return false;
        }

        Method method = static_cast<Method>(archive[p++]);
        uint32_t size = ReadLE32(archive, p);
        p += 4;

        if (p + size > archive.size()) {
            std::cerr << "圧縮データ本体が途中で切れています。\n";
            return false;
        }

        Bytes payload(archive.begin() + p, archive.begin() + p + size);
        p += size;

        Bytes restored = DecodePayload(method, payload);

        if (restored.empty()) {
            std::cerr << "復号失敗: " << fn << "\n";
            return false;
        }

        if (!WriteWholeFile(outputFolder, fn, restored)) {
            std::cerr << "書き込み失敗: " << (outputFolder / fn) << "\n";
            return false;
        }

        std::cout << "復元完了: " << (outputFolder / fn) << " size=" << restored.size() << "\n";
    }

    return true;
}
