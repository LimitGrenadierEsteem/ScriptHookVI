#pragma once
#include <string>
#include <string_view>
namespace sunward::console {
enum class Command { Empty, Help, Clear, Status, Scripts, Api, Input, Memory, Uptime, Version, History, Close, Unknown };
inline Command parse(std::wstring_view input) {
    auto first = input.find_first_not_of(L" \t\r\n");
    if (first == input.npos) return Command::Empty;
    input = input.substr(first, input.find_last_not_of(L" \t\r\n") - first + 1);
    std::wstring name(input);
    for (auto& ch : name) if (ch >= L'A' && ch <= L'Z') ch += L'a' - L'A';
    if (name == L"help" || name == L"?") return Command::Help;
    if (name == L"clear" || name == L"cls") return Command::Clear;
    if (name == L"status") return Command::Status;
    if (name == L"scripts") return Command::Scripts;
    if (name == L"api") return Command::Api;
    if (name == L"input") return Command::Input;
    if (name == L"memory" || name == L"mem") return Command::Memory;
    if (name == L"uptime") return Command::Uptime;
    if (name == L"version") return Command::Version;
    if (name == L"history" || name == L"hist") return Command::History;
    if (name == L"close" || name == L"exit") return Command::Close;
    return Command::Unknown;
}
}
