#include "installer_common.h"

#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

template <typename T>
bool writeVal(std::ofstream &out, const T &val)
{
    out.write(reinterpret_cast<const char *>(&val), sizeof(T));
    return out.good();
}

} // namespace

int main(int argc, char **argv)
{
    if (argc != 3) {
        std::cerr << "Usage: pack_payload <stage_dir> <output_payload.bin>\n";
        return 1;
    }

    const fs::path stageRoot = fs::u8path(argv[1]);
    const fs::path outPath = fs::u8path(argv[2]);

    if (!fs::exists(stageRoot) || !fs::is_directory(stageRoot)) {
        std::cerr << "Stage directory does not exist: " << argv[1] << "\n";
        return 2;
    }

    struct Item {
        std::string relUtf8;
        fs::path absPath;
        uint64_t rawSize = 0;
    };
    std::vector<Item> items;
    uint64_t totalRawBytes = 0;

    std::error_code ec;
    for (fs::recursive_directory_iterator it(stageRoot, ec), end; it != end && !ec; it.increment(ec)) {
        if (!it->is_regular_file(ec))
            continue;
        fs::path rel = fs::relative(it->path(), stageRoot, ec);
        if (ec) {
            std::cerr << "Failed to compute relative path.\n";
            return 3;
        }
        std::string relUtf8 = rel.generic_u8string();
        if (!pninst::isSafeRelativePath(pninst::utf8ToWide(relUtf8))) {
            std::cerr << "Unsafe relative path: " << relUtf8 << "\n";
            return 4;
        }
        const uint64_t fsz = it->file_size(ec);
        if (ec) {
            std::cerr << "Failed to stat file: " << relUtf8 << "\n";
            return 5;
        }
        items.push_back(Item{std::move(relUtf8), it->path(), fsz});
        totalRawBytes += fsz;
    }

    if (items.empty()) {
        std::cerr << "No files found in stage directory.\n";
        return 6;
    }

    std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
        return a.relUtf8 < b.relUtf8;
    });

    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        std::cerr << "Failed to open output file: " << argv[2] << "\n";
        return 7;
    }

    const uint32_t magic = pninst::kPayloadMagic;
    const uint32_t ver = pninst::kPayloadVersion;
    const uint32_t count = static_cast<uint32_t>(items.size());
    if (!writeVal(out, magic) || !writeVal(out, ver) || !writeVal(out, count) || !writeVal(out, totalRawBytes)) {
        std::cerr << "Failed writing payload header.\n";
        return 8;
    }

    uint64_t totalCompBytes = 0;
    for (const Item &item : items) {
        std::vector<uint8_t> raw(static_cast<size_t>(item.rawSize));
        if (item.rawSize > 0) {
            std::ifstream in(item.absPath, std::ios::binary);
            if (!in.is_open()) {
                std::cerr << "Failed to read file: " << item.relUtf8 << "\n";
                return 9;
            }
            in.read(reinterpret_cast<char *>(raw.data()), static_cast<std::streamsize>(raw.size()));
            if (!in.good()) {
                std::cerr << "Short read for file: " << item.relUtf8 << "\n";
                return 10;
            }
        }

        const uint32_t crc = static_cast<uint32_t>(crc32(0L, raw.empty() ? nullptr : raw.data(),
                                                         static_cast<uInt>(raw.size())));
        uLongf compBound = compressBound(static_cast<uLong>(raw.size()));
        std::vector<uint8_t> comp(compBound);
        const int zrc = compress2(comp.data(), &compBound,
                                  raw.empty() ? reinterpret_cast<const Bytef *>("") : raw.data(),
                                  static_cast<uLong>(raw.size()),
                                  Z_BEST_COMPRESSION);
        if (zrc != Z_OK) {
            std::cerr << "zlib compress2 failed (" << zrc << ") for " << item.relUtf8 << "\n";
            return 11;
        }

        const uint32_t pathLen = static_cast<uint32_t>(item.relUtf8.size());
        const uint64_t compSize = static_cast<uint64_t>(compBound);
        if (!writeVal(out, pathLen)
            || !out.write(item.relUtf8.data(), static_cast<std::streamsize>(pathLen)).good()
            || !writeVal(out, item.rawSize)
            || !writeVal(out, compSize)
            || !writeVal(out, crc)) {
            std::cerr << "Failed writing entry metadata: " << item.relUtf8 << "\n";
            return 12;
        }
        if (compSize > 0 && !out.write(reinterpret_cast<const char *>(comp.data()),
                                       static_cast<std::streamsize>(compSize)).good()) {
            std::cerr << "Failed writing compressed bytes: " << item.relUtf8 << "\n";
            return 13;
        }
        totalCompBytes += compSize;
    }

    out.flush();
    if (!out.good()) {
        std::cerr << "Failed flushing payload output.\n";
        return 14;
    }

    std::cout << "Packed " << items.size() << " files: " << totalRawBytes
              << " bytes -> " << totalCompBytes << " compressed bytes.\n";
    return 0;
}
