#include <librss/librss.hpp>

#include <fstream>
#include <iostream>
#include <iterator>
#include <print>
#include <string>
#include <string_view>

namespace {

std::string read_stream(std::istream& in) {
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

} // namespace

int main(int argc, char* argv[]) {
    std::string payload;
    librss::ParseOptions options{};

    if (argc >= 2 && std::string_view(argv[1]) != "-") {
        std::ifstream file(argv[1], std::ios::binary);
        if (!file) {
            std::println(stderr, "error: cannot open file '{}'", argv[1]);
            return 1;
        }
        payload = read_stream(file);
    } else {
        payload = read_stream(std::cin);
    }

    if (argc >= 3) {
        options.base_url = argv[2];
    }

    auto result = librss::parse_with_diagnostics(payload, options);
    if (!result) {
        std::println(stderr, "parse failed: {}", result.error());
        return 2;
    }

    const auto& [feed, diagnostics] = *result;
    std::println("Format   : {}", feed.format);
    std::println("Title    : {}", feed.title ? feed.title->value : "(untitled)");
    if (const auto link = feed.primary_link(); link) {
        std::println("Link     : {}", *link);
    }
    if (feed.self_link) {
        std::println("Self     : {}", *feed.self_link);
    }
    if (feed.updated) {
        std::println("Updated  : {}", librss::format_timestamp_rfc3339(*feed.updated));
    }
    std::println("Items    : {}", feed.items.size());

    if (!diagnostics.empty()) {
        std::println("Warnings : {}", diagnostics.size());
        for (const auto& d : diagnostics) {
            std::println("  - {}", d);
        }
    }

    const std::size_t preview_count = std::min<std::size_t>(feed.items.size(), 10U);
    for (std::size_t i = 0; i < preview_count; ++i) {
        const auto& item = feed.items[i];
        const std::string title = item.title ? item.title->value : "(no title)";
        const std::string date = item.latest_timestamp()
                                     ? librss::format_timestamp_rfc3339(*item.latest_timestamp())
                                     : "-";
        const std::string link =
            item.primary_link() ? std::string{*item.primary_link()} : std::string{"-"};
        std::println("[{}] {} | {} | {}", i + 1U, date, title, link);
    }

    return 0;
}
