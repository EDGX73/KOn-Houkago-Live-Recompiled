#include "native_save_unlock.hpp"
#include "test_directory.hpp"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {
using namespace kon;

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <class Function>
void rejects(Function&& function, const char* message) {
    try {
        function();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message);
}

void put_u32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value) {
    for (unsigned n = 0; n < 4; ++n) bytes[offset + n] = static_cast<std::uint8_t>(value >> (n * 8u));
}

std::vector<std::uint8_t> make_block(std::uint32_t flags, unsigned seed) {
    std::vector<std::uint8_t> block(NativeSaveUnlock::kSlotSize, 0);
    put_u32(block, 0, flags);
    put_u32(block, 4 + 20 + 4, static_cast<std::uint32_t>(12345 + seed));
    for (unsigned n = 0; n < 8; ++n) block[0x22F0 + n] = static_cast<std::uint8_t>(n + 1);
    block[0x2700] = 0x72;
    block[0x2701] = 0x7F;
    block[0x2702] = 0xEB;
    block[0x2703] = 0x3F;
    for (unsigned n = 0; n < 12; ++n) block[2200 + n] = static_cast<std::uint8_t>(0x40 + seed);
    return block;
}

std::vector<std::uint8_t> make_section0(const std::array<std::vector<std::uint8_t>, 3>& blocks) {
    std::vector<std::uint8_t> section(NativeSaveUnlock::kSection0Header.begin(),
        NativeSaveUnlock::kSection0Header.end());
    for (const auto& block : blocks) {
        check(block.size() == NativeSaveUnlock::kSlotSize, "Synthetic block size");
        section.insert(section.end(), block.begin(), block.end());
    }
    return section;
}

std::vector<std::uint8_t> make_container(const std::array<std::vector<std::uint8_t>, 3>& blocks,
                                         const std::string& game = NativeSaveUnlock::kExpectedGame,
                                         const std::string& slot = NativeSaveUnlock::kExpectedSlot,
                                         const std::string& file = NativeSaveUnlock::kExpectedFile) {
    NativeSaveContainer container;
    container.game = game;
    container.slot = slot;
    container.file = file;
    container.metadata.fill(0x11);
    for (unsigned n = 0; n < 16; ++n) container.key[n] = static_cast<std::uint8_t>(n);
    container.secure_version = 7;
    container.sections[0] = make_section0(blocks);
    const auto text = [](const char* value) {
        return std::vector<std::uint8_t>(value, value + std::char_traits<char>::length(value));
    };
    container.sections[1] = text("icon0");
    container.sections[2] = text("pic1");
    container.sections[3] = text("snd0");
    container.sections[4] = text("extra");
    return container.encode();
}

struct Golden {
    std::vector<std::uint8_t> raw;
    std::vector<std::uint8_t> unlocked;
    std::array<std::vector<std::uint8_t>, 3> blocks;
};

Golden golden() {
    Golden g;
    g.blocks[0] = make_block(0x0C, 0);
    put_u32(g.blocks[0], NativeSaveUnlock::kUnlockBase + 196, 1u | (1u << 4) | (1u << 8));
    g.blocks[1] = make_block(0x09, 1);
    put_u32(g.blocks[1], NativeSaveUnlock::kUnlockBase + 24, 0x0007FFFFu);
    g.blocks[2] = make_block(0x0A, 2);
    put_u32(g.blocks[2], NativeSaveUnlock::kUnlockBase + 232, 0xFFFFFFFFu);
    g.raw = make_container(g.blocks);
    g.unlocked = NativeSaveUnlock::unlock_bytes(g.raw).encoded;
    return g;
}

std::vector<std::uint8_t> read_bytes(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) throw std::runtime_error("Cannot open test fixture");
    const auto size = input.tellg();
    if (size < 0) throw std::runtime_error("Invalid test fixture size");
    std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!data.empty() && !input.read(reinterpret_cast<char*>(data.data()),
            static_cast<std::streamsize>(data.size())))
        throw std::runtime_error("Cannot read test fixture");
    return data;
}

void write_bytes(const std::filesystem::path& path, const std::vector<std::uint8_t>& data) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!output) throw std::runtime_error("Cannot write test fixture");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) throw std::runtime_error("Project root required");
        const std::filesystem::path root = argv[1];
        const std::wstring python = argc >= 3 ? std::filesystem::path(argv[2]).wstring() : std::wstring{};
        const kon::test::TestDirectory fixture(root / "work/tests");
        const auto g = golden();

        // Synthetic vector identical to tools/tests/test_unlock_save.py plus an
        // explicit reserved bit inside a counted marker word.
        auto outcome = NativeSaveUnlock::unlock_bytes(g.raw);
        check(outcome.encoded == g.unlocked, "Golden unlocked bytes");
        check(outcome.modified, "Used slot should report modified");
        check(outcome.slots.size() == 3, "Three slot reports");
        check(outcome.slots[0].slot == 1 && outcome.slots[0].used && outcome.slots[0].modified,
            "Slot 1 report");
        check(outcome.slots[0].markersBefore == 2 && outcome.slots[0].markersAfter == 924,
            "Slot 1 marker counts");
        check(outcome.slots[0].percentBefore == 0 && outcome.slots[0].percentAfter == 100,
            "Slot 1 displayed percentages");
        check(outcome.slots[1].slot == 2 && outcome.slots[1].flags == 0x09 && !outcome.slots[1].used
                && !outcome.slots[1].modified,
            "Slot 2 empty report");
        check(outcome.slots[2].slot == 3 && outcome.slots[2].flags == 0x0A && !outcome.slots[2].used
                && !outcome.slots[2].modified,
            "Slot 3 empty report");

        const auto parsed = NativeSaveContainer::decode(outcome.encoded);
        check(parsed.game == NativeSaveUnlock::kExpectedGame && parsed.slot == NativeSaveUnlock::kExpectedSlot
                && parsed.file == NativeSaveUnlock::kExpectedFile,
            "Identity preserved");
        check(parsed.metadata == NativeSaveContainer::decode(g.raw).metadata,
            "Metadata preserved");
        check(parsed.key == NativeSaveContainer::decode(g.raw).key, "Key preserved");
        check(parsed.secure_version == 7, "Secure version preserved");
        check(parsed.sections[1] == std::vector<std::uint8_t>{'i', 'c', 'o', 'n', '0'},
            "ICON0 preserved");
        check(parsed.sections[2] == std::vector<std::uint8_t>{'p', 'i', 'c', '1'}, "PIC1 preserved");
        check(parsed.sections[3] == std::vector<std::uint8_t>{'s', 'n', 'd', '0'}, "SND0 preserved");
        check(parsed.sections[4] == std::vector<std::uint8_t>{'e', 'x', 't', 'r', 'a'}, "Extra preserved");

        const auto before_section0 = NativeSaveContainer::decode(g.raw).sections[0];
        const auto& after_section0 = parsed.sections[0];
        check(before_section0.size() == after_section0.size(), "Section size preserved");
        std::vector<bool> marker_bytes(before_section0.size(), false);
        for (const auto& marker : NativeSaveUnlock::kMarkerMasks) {
            const std::size_t absolute = 16 + NativeSaveUnlock::kUnlockBase + marker.offset;
            for (unsigned n = 0; n < 4; ++n) marker_bytes[absolute + n] = true;
        }
        for (std::size_t i = 0; i < before_section0.size(); ++i) {
            if (i >= 16 + NativeSaveUnlock::kSlotSize) {
                check(before_section0[i] == after_section0[i], "Unused slot bytes changed");
            } else if (i >= 16 && !marker_bytes[i]) {
                check(before_section0[i] == after_section0[i], "Byte outside marker words changed");
            }
        }
        const auto reserved_after = NativeSaveUnlock::read_word(after_section0,
            16 + NativeSaveUnlock::kUnlockBase + 196);
        check(reserved_after == 0x1F9u, "Reserved bit inside marker word was not preserved");
        check(NativeSaveUnlock::marker_count(std::span<const std::uint8_t>(after_section0)
                .subspan(16, NativeSaveUnlock::kSlotSize)) == 924,
            "Slot 1 marker count after unlock");
        check(NativeSaveUnlock::displayed_percent(std::span<const std::uint8_t>(after_section0)
                .subspan(16, NativeSaveUnlock::kSlotSize)) == 100,
            "Slot 1 displayed percent after unlock");

        // Idempotence.
        auto twice = NativeSaveUnlock::unlock_bytes(outcome.encoded);
        check(!twice.modified, "Second pass must not modify");
        check(twice.encoded == outcome.encoded, "Second pass changed bytes");
        check(twice.slots[0].markersBefore == 924 && twice.slots[0].markersAfter == 924
                && twice.slots[0].percentBefore == 100 && twice.slots[0].percentAfter == 100,
            "Second pass report");

        // Inspect container rows.
        const auto inspected = NativeSaveUnlock::inspect_bytes(outcome.encoded);
        check(inspected.size() == 3 && inspected[0].used && inspected[0].markersAfter == 924
                && inspected[0].percentAfter == 100, "Inspect unlocked slot");
        check(inspected[0].baselinePercent > 1.8398f && inspected[0].baselinePercent < 1.8399f,
            "Baseline float preserved");
        check(!inspected[1].used && !inspected[2].used, "Inspect empty slots");

        // Slot selection: only slot 2 changes among three used slots.
        const std::array<std::vector<std::uint8_t>, 3> select_blocks{
            make_block(0x0C, 0), make_block(0x0D, 1), make_block(0x0E, 2)};
        const auto select_raw = make_container(select_blocks);
        const std::array<unsigned, 1> slot2{2};
        const auto selected = NativeSaveUnlock::unlock_bytes(select_raw, slot2);
        check(!selected.slots[0].modified && selected.slots[1].modified && !selected.slots[2].modified,
            "Slot selection report");
        const auto selected_section = NativeSaveContainer::decode(selected.encoded).sections[0];
        for (unsigned index = 0; index < 3; ++index) {
            const auto count = NativeSaveUnlock::marker_count(std::span<const std::uint8_t>(selected_section)
                .subspan(16 + std::size_t(index) * NativeSaveUnlock::kSlotSize, NativeSaveUnlock::kSlotSize));
            check(count == (index == 1 ? 924u : 0u), "Slot selection left wrong markers");
        }

        // Rejection of unknown or broken containers, slots and identities.
        {
            auto bad = g.raw;
            bad[0] = 'X';
            rejects([&] { NativeSaveUnlock::unlock_bytes(bad); }, "Bad magic accepted");
        }
        {
            auto bad = g.raw;
            bad.back() ^= 1;
            rejects([&] { NativeSaveUnlock::unlock_bytes(bad); }, "Bad CRC accepted");
        }
        {
            auto bad = g.raw;
            bad[20 + 12] = 1; // Non-zero padding after the game name.
            NativeSaveUnlock::write_word(bad, 16,
                NativeSaveContainer::checksum(std::span<const std::uint8_t>(bad).subspan(20)));
            rejects([&] { NativeSaveUnlock::unlock_bytes(bad); }, "Trailing name bytes accepted");
        }
        {
            auto bad = g.raw;
            put_u32(bad, 8, 2);
            rejects([&] { NativeSaveUnlock::unlock_bytes(bad); }, "Bad version accepted");
        }
        {
            auto bad = g.raw;
            bad.pop_back();
            rejects([&] { NativeSaveUnlock::unlock_bytes(bad); }, "Truncated container accepted");
        }
        rejects([&] {
            NativeSaveUnlock::unlock_bytes(make_container(g.blocks, "ULJM00000"));
        }, "Wrong game identity accepted");
        rejects([&] {
            NativeSaveUnlock::unlock_bytes(make_container(g.blocks, NativeSaveUnlock::kExpectedGame,
                "SYSTEM01"));
        }, "Wrong slot identity accepted");
        {
            NativeSaveContainer container = NativeSaveContainer::decode(g.raw);
            container.sections[0][0] ^= 1;
            rejects([&] {
                NativeSaveUnlock::unlock_bytes(container.encode());
            }, "Unknown section 0 header accepted");
        }
        {
            NativeSaveContainer container = NativeSaveContainer::decode(g.raw);
            container.sections[0].pop_back();
            rejects([&] {
                NativeSaveUnlock::unlock_bytes(container.encode());
            }, "Unknown section 0 size accepted");
        }

        const auto bad_flags = [&](std::uint32_t flags) {
            auto blocks = g.blocks;
            put_u32(blocks[0], 0, flags);
            return make_container(blocks);
        };
        rejects([&] { NativeSaveUnlock::unlock_bytes(bad_flags(0x0D)); }, "Mismatched slot id accepted");
        rejects([&] { NativeSaveUnlock::unlock_bytes(bad_flags(0x04)); }, "Missing fixed bit accepted");
        rejects([&] { NativeSaveUnlock::unlock_bytes(bad_flags(0x1C)); }, "Unknown high flag bit accepted");

        const std::array<std::vector<std::uint8_t>, 3> empty_blocks{
            make_block(0x08, 0), make_block(0x09, 1), make_block(0x0A, 2)};
        const auto empty_raw = make_container(empty_blocks);
        bool no_used = false;
        try {
            NativeSaveUnlock::unlock_bytes(empty_raw);
        } catch (const NoUsedSlotError&) {
            no_used = true;
        }
        check(no_used, "Empty save accepted or wrong exception");

        // File workflow: read, transform, atomic write, reload, idempotence and
        // protection of an existing damaged file.
        const auto save_path = fixture.path() / "SYSTEM.DAT.konpc";
        write_bytes(save_path, g.raw);
        const auto file_outcome = NativeSaveUnlock::unlock_file(save_path);
        check(file_outcome.modified && file_outcome.encoded == g.unlocked, "File unlock mismatch");
        NativeSaveUnlock::write_file(save_path, file_outcome);
        check(read_bytes(save_path) == g.unlocked, "Atomic write bytes mismatch");
        const auto reloaded = NativeSaveUnlock::unlock_file(save_path);
        check(!reloaded.modified && reloaded.encoded == g.unlocked, "Reloaded save not idempotent");
        check(NativeSaveUnlock::inspect_file(save_path)[0].percentAfter == 100, "Inspect file failed");

        const auto damaged_path = fixture.path() / "damaged.konpc";
        write_bytes(damaged_path, std::vector<std::uint8_t>{1, 2, 3, 4});
        rejects([&] { NativeSaveUnlock::write_file(damaged_path, file_outcome); },
            "Damaged existing file was overwritten");
        check(read_bytes(damaged_path) == std::vector<std::uint8_t>({1, 2, 3, 4}),
            "Damaged existing file changed");

        // Live cross-check against tools/unlock_save.py on the same vector.
        if (!python.empty()) {
            const auto script = root / "tools" / "unlock_save.py";
            const auto python_in = fixture.path() / "python_in.konpc";
            const auto python_out = fixture.path() / "python_out.konpc";
            write_bytes(python_in, g.raw);
#ifdef _WIN32
            const std::wstring command_line = L"\"" + python + L"\" -B \"" + script.wstring()
                + L"\" \"" + python_in.wstring() + L"\" \"" + python_out.wstring() + L"\"";
            std::vector<wchar_t> mutable_command(command_line.begin(), command_line.end());
            mutable_command.push_back(L'\0');
            STARTUPINFOW si{};
            si.cb = sizeof si;
            PROCESS_INFORMATION pi{};
            if (!CreateProcessW(python.c_str(), mutable_command.data(), nullptr, nullptr, FALSE,
                    CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
                throw std::runtime_error("Could not start Python for the cross-check");
            WaitForSingleObject(pi.hProcess, INFINITE);
            DWORD exit_code = 1;
            GetExitCodeProcess(pi.hProcess, &exit_code);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            check(exit_code == 0, "tools/unlock_save.py failed");
#else
            const std::string command = "\"" + std::filesystem::path(python).string() + "\" -B \""
                + script.string() + "\" \"" + python_in.string() + "\" \"" + python_out.string() + "\"";
            check(std::system(command.c_str()) == 0, "tools/unlock_save.py failed");
#endif
            check(read_bytes(python_out) == outcome.encoded,
                "C++ and Python unlocked container bytes differ");
        }

        std::cout << "PASS: native save unlock (924 markers/100%, exact masks, idempotence, slot selection, "
                     "rejections, atomic write"
                  << (python.empty() ? ", Python cross-check skipped)" : ", Python byte-for-byte cross-check)")
                  << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
