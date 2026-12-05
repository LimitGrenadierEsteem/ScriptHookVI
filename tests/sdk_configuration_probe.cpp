#include "sunward/sdk/configuration.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {
namespace fs = std::filesystem;
namespace config = sunward::sdk::configuration;
using Result = config::CreateResult;
unsigned checks = 0;
int module_anchor = 0;

#define REQUIRE(expression) do { ++checks; \
    if (!(expression)) throw std::runtime_error("FAIL SDK configuration: " #expression); \
} while (false)

struct Fixture {
    fs::path directory;
    Fixture() {
        static std::atomic<unsigned> sequence{0};
        directory = fs::temp_directory_path() / (L"SunwardSDK-config-"
            + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64())
            + L"-" + std::to_wstring(sequence.fetch_add(1)));
        REQUIRE(fs::create_directory(directory));
    }
    ~Fixture() {
        std::error_code ignored;
        fs::remove_all(directory, ignored);
    }
};

void write_file(const fs::path& path, const std::string& bytes) {
    std::ofstream output(path, std::ios::binary);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    REQUIRE(bool(output));
}

std::string read_file(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    REQUIRE(bool(input));
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void module_path_cases() {
    const auto path = config::adjacent_path(&module_anchor, L"ThirdParty.INI");
    REQUIRE(!path.empty() && path.is_absolute());
    REQUIRE(path.filename() == L"ThirdParty.INI");
    std::wstring executable(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, executable.data(),
        static_cast<DWORD>(executable.size()));
    REQUIRE(length > 0 && length < executable.size());
    executable.resize(length);
    REQUIRE(path.parent_path() == fs::path(executable).parent_path());
    REQUIRE(config::adjacent_path(nullptr, L"ThirdParty.ini").empty());
    int stack_anchor = 0;
    REQUIRE(config::adjacent_path(&stack_anchor, L"ThirdParty.ini").empty());

    for (const auto* invalid : {L"", L".ini", L".", L"..", L"../outside.ini",
            L"..\\outside.ini", L"nested/config.ini", L"C:\\outside.ini", L"C:outside.ini",
            L"alternate.ini:stream", L"wrong.txt", L"trailing.ini ", L"trailing.ini.",
            L"CON.ini", L"PRN.INI", L"AUX.ini", L"NUL.ini", L"COM1.ini", L"LPT9.ini"})
        REQUIRE(config::adjacent_path(&module_anchor, invalid).empty());
    const std::wstring embedded_null(L"prefix\0suffix.ini", 17);
    REQUIRE(config::adjacent_path(&module_anchor, embedded_null).empty());
    REQUIRE(config::adjacent_path(&module_anchor,
        std::wstring(config::maximum_name_length, L'x') + L".ini").empty());
    const auto sliced = config::adjacent_path(&module_anchor,
        std::wstring_view(L"Another.iniX", 11));
    REQUIRE(sliced.filename() == L"Another.ini");
    REQUIRE(config::adjacent_path(&module_anchor, L"\u041f\u043b\u0430\u0433\u0438\u043d.ini").is_absolute());
}

void generic_read_cases() {
    Fixture fixture;
    const auto path = fixture.directory / L"UnrelatedPlugin.INI";
    wchar_t value[32]{};
    REQUIRE(!config::read_value(path, L"View", L"Mode", value, std::size(value)));
    REQUIRE(value[0] == L'\0' && !fs::exists(path));
    const std::string initial = "; plugin-owned text\r\n[View]\r\nMode=compact\r\n"
        "Single=1\r\nOverflow=compacts\r\n"
        "Long=abcdefghijklmnopqrstuvwxyz\r\n[Another]\r\nMode=separate\r\n";
    REQUIRE(config::create_if_missing(path, initial) == Result::created);
    REQUIRE(read_file(path) == initial);
    const config::File file(path);
    REQUIRE(file.path()==path);
    REQUIRE(file.create_defaults("different")==Result::already_exists);
    REQUIRE(file.enabled(L"View",L"Single",false));
    REQUIRE(!file.enabled(L"Missing",L"Unknown",false));
    REQUIRE(file.number(L"View",L"Single",99)==1);
    REQUIRE(file.read(L"View",L"Mode",value));
    REQUIRE(std::wcscmp(value,L"compact")==0);
    REQUIRE(read_file(path)==initial);
    REQUIRE(config::read_value(path, L"view", L"MODE", value, std::size(value)));
    REQUIRE(std::wcscmp(value, L"compact") == 0);

    struct { wchar_t before = L'!'; wchar_t text[2]{}; wchar_t after = L'#'; } tiny;
    REQUIRE(config::read_value(path, L"View", L"Single", tiny.text, std::size(tiny.text)));
    REQUIRE(tiny.text[0] == L'1' && tiny.text[1] == L'\0');
    REQUIRE(tiny.before == L'!' && tiny.after == L'#');
    struct { wchar_t before = L'!'; wchar_t text[8]{}; wchar_t after = L'#'; } exact;
    REQUIRE(config::read_value(path, L"View", L"Mode", exact.text, std::size(exact.text)));
    REQUIRE(std::wcscmp(exact.text, L"compact") == 0);
    REQUIRE(exact.before == L'!' && exact.after == L'#');
    REQUIRE(!config::read_value(path, L"View", L"Overflow", exact.text, std::size(exact.text)));
    REQUIRE(exact.text[0] == L'\0');
    REQUIRE(exact.before == L'!' && exact.after == L'#');

    REQUIRE(config::read_value(path, L"Another", L"Mode", value, std::size(value)));
    REQUIRE(std::wcscmp(value, L"separate") == 0);

    // Neither view ends at a NUL in its backing storage.
    const wchar_t section[] = {L'V', L'i', L'e', L'w', L'X'};
    const wchar_t key[] = {L'M', L'o', L'd', L'e', L'X'};
    REQUIRE(config::read_value(path, {section, 4}, {key, 4}, value, std::size(value)));
    REQUIRE(std::wcscmp(value, L"compact") == 0);
    REQUIRE(!config::read_value(path, L"Missing", L"Mode", value, std::size(value)));
    REQUIRE(value[0] == L'\0');
    REQUIRE(!config::read_value(path, L"View", L"Missing", value, std::size(value)));
    REQUIRE(value[0] == L'\0');
    for (const auto* invalid : {L"", L"View\n", L"View\t"}) {
        REQUIRE(!config::read_value(path, invalid, L"Mode", value, std::size(value)));
        REQUIRE(!config::read_value(path, L"View", invalid, value, std::size(value)));
    }
    const std::wstring nul_name(L"View\0Other", 10);
    REQUIRE(!config::read_value(path, nul_name, L"Mode", value, std::size(value)));
    const auto long_name = std::wstring(config::maximum_name_length + 1, L'x');
    REQUIRE(!config::read_value(path, long_name, L"Mode", value, std::size(value)));
    REQUIRE(!config::read_value(path, L"View", long_name, value, std::size(value)));

    wchar_t bounded[] = {L'!', L'?', L'?', L'?', L'#'};
    REQUIRE(!config::read_value(path, L"View", L"Long", bounded, 4));
    REQUIRE(bounded[0] == L'\0' && bounded[4] == L'#');
    bounded[0] = L'!';
    REQUIRE(!config::read_value(path, L"View", L"Mode", bounded, 0));
    REQUIRE(bounded[0] == L'!');
    REQUIRE(!config::read_value(path, L"View", L"Mode", bounded, 1));
    REQUIRE(bounded[0] == L'\0' && bounded[4] == L'#');
    REQUIRE(!config::read_value(path, L"View", L"Mode", nullptr, 32));
    REQUIRE(!config::read_value(path, L"View", L"Mode", value,
        config::maximum_value_capacity + 1));
    REQUIRE(value[0] == L'\0');
    REQUIRE(read_file(path) == initial);
}

void typed_value_cases() {
    Fixture fixture;
    const auto path = fixture.directory / L"Typed.ini";
    write_file(path,
        "[Values]\r\n"
        "Zero=0\r\nMaximum=4294967295\r\nSpace= 42 \r\n"
        "Leading=0007\r\nPlus=+17\r\nNegative=-1\r\n"
        "Overflow=4294967296\r\nNonDigit=8x\r\n"
        "Empty=\r\nLong=1111111111111111111111111111111111111111111\r\n");
    REQUIRE(config::read_uint32(path, L"Values", L"Zero", 99) == 0);
    REQUIRE(config::read_uint32(path, L"Values", L"Maximum", 0) == 4294967295u);
    REQUIRE(config::read_uint32(path, L"Values", L"Space", 0) == 42);
    REQUIRE(config::read_uint32(path, L"Values", L"Leading", 0) == 7);
    REQUIRE(config::read_uint32(path, L"Values", L"Plus", 91) == 91);
    REQUIRE(config::read_uint32(path, L"Values", L"Negative", 91) == 91);
    REQUIRE(config::read_uint32(path, L"Values", L"Overflow", 91) == 91);
    REQUIRE(config::read_uint32(path, L"Values", L"NonDigit", 91) == 91);
    REQUIRE(config::read_uint32(path, L"Values", L"Empty", 91) == 91);
    REQUIRE(config::read_uint32(path, L"Values", L"Long", 91) == 91);
    REQUIRE(config::read_uint32(path, L"Values", L"Missing", 91) == 91);
    REQUIRE(config::read_uint32(L"relative.ini", L"Values", L"Space", 91) == 91);
    REQUIRE(config::read_uint32(path, L"Values", L"Space", 91, 40, 50) == 42);
    REQUIRE(config::read_uint32(path, L"Values", L"Space", 91, 43, 50) == 91);
    REQUIRE(config::read_uint32(path, L"Values", L"Space", 91, 0, 40) == 91);
    REQUIRE(config::read_uint32(path, L"Values", L"Space", 91, 50, 40) == 91);
    REQUIRE(config::equals_choice(L" BaSic \t", L"basic"));
    REQUIRE(config::equals_choice(L"\tRIGHT ", L"right"));
    REQUIRE(config::equals_choice(L"standard", L"STANDARD"));
    REQUIRE(!config::equals_choice(L"rightmore", L"right"));
    REQUIRE(!config::equals_choice(L"other", L"basic"));
    REQUIRE(!config::equals_choice(L" left", L"right"));
    REQUIRE(!config::equals_choice(L"l\u0435ft", L"left")); // Cyrillic letter is not ASCII e.
}

void create_and_bound_cases() {
    Fixture fixture;
    const auto path = fixture.directory / L"Existing.ini";
    const std::string custom = "; user comments\r\n[Custom]\r\nX=keep\r\n[Unknown]\r\nY=untouched\r\n";
    write_file(path, custom);
    REQUIRE(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_READONLY));
    const auto result = config::create_if_missing(path, "replacement");
    const auto preserved = read_file(path);
    REQUIRE(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL));
    REQUIRE(result == Result::already_exists && preserved == custom);

    const auto missing = fixture.directory / L"NoDirectory" / L"Config.ini";
    REQUIRE(config::create_if_missing(missing, "[X]\nY=1\n") == Result::unavailable);
    REQUIRE(!fs::exists(missing.parent_path()));
    REQUIRE(config::create_if_missing(L"Relative.ini", "[X]\nY=1\n") == Result::unavailable);
    const auto folder = fixture.directory / L"Directory.ini";
    REQUIRE(fs::create_directory(folder));
    REQUIRE(config::create_if_missing(folder, "[X]\nY=1\n") == Result::unavailable);
    wchar_t value[32]{};
    REQUIRE(!config::read_value(folder, L"X", L"Y", value, std::size(value)));
    REQUIRE(!config::read_value(L"Relative.ini", L"X", L"Y", value, std::size(value)));

    const auto empty = fixture.directory / L"Empty.ini";
    REQUIRE(config::create_if_missing(empty, {}) == Result::unavailable);
    REQUIRE(!fs::exists(empty));
    const auto excessive = fixture.directory / L"Excessive.ini";
    REQUIRE(config::create_if_missing(excessive,
        std::string(config::maximum_file_size + 1, 'x')) == Result::unavailable);
    REQUIRE(!fs::exists(excessive));
    const auto maximum = fixture.directory / L"Maximum.ini";
    std::string maximum_bytes = "[Limits]\nKey=accepted\n;";
    maximum_bytes.append(config::maximum_file_size - maximum_bytes.size(), 'x');
    REQUIRE(config::create_if_missing(maximum, maximum_bytes) == Result::created);
    REQUIRE(read_file(maximum) == maximum_bytes);
    REQUIRE(config::read_value(maximum, L"Limits", L"Key", value, std::size(value)));
    REQUIRE(std::wcscmp(value, L"accepted") == 0);
    write_file(excessive, maximum_bytes + "x");
    REQUIRE(!config::read_value(excessive, L"Limits", L"Key", value, std::size(value)));
    REQUIRE(value[0] == L'\0');
    REQUIRE(config::create_if_missing(excessive, "replacement") == Result::already_exists);
    REQUIRE(read_file(excessive) == maximum_bytes + "x");
}

void concurrent_creation_case() {
    Fixture fixture;
    const auto path = fixture.directory / L"Concurrent.ini";
    const std::string first_bytes = "[Plugin]\nValue=first\n";
    const std::string second_bytes = "[Plugin]\nValue=second\n";
    Result first = Result::unavailable, second = Result::unavailable;
    std::thread a([&] { first = config::create_if_missing(path, first_bytes); });
    std::thread b([&] { second = config::create_if_missing(path, second_bytes); });
    a.join(); b.join();
    REQUIRE((first == Result::created) != (second == Result::created));
    REQUIRE(first != Result::unavailable && second != Result::unavailable);
    const auto bytes = read_file(path);
    REQUIRE(bytes == first_bytes || bytes == second_bytes);
    unsigned files = 0;
    for (const auto& entry : fs::directory_iterator(fixture.directory)) {
        ++files;
        REQUIRE(entry.path() == path);
    }
    REQUIRE(files == 1); // No publication scratch files remain.
}

} // namespace

int main() {
    try {
        module_path_cases();
        generic_read_cases();
        typed_value_cases();
        create_and_bound_cases();
        concurrent_creation_case();
        std::cout << "SDK configuration probe: " << checks << " assertions passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
