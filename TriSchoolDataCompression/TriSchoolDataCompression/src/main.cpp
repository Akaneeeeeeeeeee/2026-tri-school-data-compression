#include "core/Archive.h"

#include <iostream>
#include <string>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#endif

// 実行時に圧縮か解凍かを入力してもらう形式です。
// 入力は文字化け対策のため、1/2 のみ受け付けます。
int main()
{
#ifdef _WIN32
    // WindowsコンソールでUTF-8の日本語を表示しやすくします。
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif

    // 圧縮ファイルは output フォルダ内に作成します。
    const std::filesystem::path archivePath = kOutputFolder / "compress.dat";

    std::cout << "処理を選んでください\n";
    std::cout << "  1: 圧縮\n";
    std::cout << "  2: 解凍\n";
    std::cout << "入力例: 1 / 2\n";
    std::cout << "> " << std::flush;

    std::string mode;
    std::getline(std::cin, mode);

    if (mode == "1")
    {
        std::cout << "\n圧縮を開始します。\n";
        std::cout << "入力フォルダ: " << kInputFolder.string() << "\n";
        std::cout << "出力ファイル: " << archivePath.string() << "\n";

        // output フォルダが存在しない場合に作成します。
        std::filesystem::create_directories(kOutputFolder);

        const bool ok = CompressArchive(archivePath);

        std::cout << (ok ? "圧縮完了\n" : "圧縮失敗\n");
        return ok ? 0 : 1;
    }

    if (mode == "2")
    {
        std::cout << "\n解凍を開始します。\n";
        std::cout << "入力ファイル: " << archivePath.string() << "\n";
        std::cout << "出力フォルダ: " << kOutputFolder.string() << "\n";

        // output フォルダが存在しない場合に作成します。
        std::filesystem::create_directories(kOutputFolder);

        const bool ok = DecompressArchive(archivePath);

        std::cout << (ok ? "解凍完了\n" : "解凍失敗\n");
        return ok ? 0 : 1;
    }

    std::cerr << "入力が不正です。1 または 2 を入力してください。\n";
    return 1;
}