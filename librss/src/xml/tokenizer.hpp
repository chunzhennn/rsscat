#pragma once

#include <librss/error.hpp>
#include <librss/options.hpp>

#include "diagnostic_sink.hpp"

#include <cstddef>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace librss::detail::xml {

struct RawAttribute {
    std::string_view name;
    std::string value; // entity-decoded
    SourceLocation location;
};

enum class TokenKind {
    StartTag,
    EndTag,
    Text,
    CData,
    ProcessingInstruction,
    EndOfInput,
};

struct Token {
    TokenKind kind = TokenKind::EndOfInput;
    std::string_view name;     // tag name or PI target
    std::string_view raw_text; // raw slice for Text / CData / PI data
    std::vector<RawAttribute> attributes;
    bool self_closing = false;
    SourceLocation location;
};

class Tokenizer {
public:
    Tokenizer(std::string_view utf8_input,
              const ParseOptions& options,
              const DiagnosticSink& diag) noexcept;

    [[nodiscard]] std::expected<Token, Error> next();
    [[nodiscard]] SourceLocation location() const noexcept { return loc_; }

private:
    [[nodiscard]] bool eof() const noexcept { return pos_ >= input_.size(); }
    [[nodiscard]] char peek(std::size_t ahead = 0) const noexcept {
        return (pos_ + ahead < input_.size()) ? input_[pos_ + ahead] : '\0';
    }
    [[nodiscard]] bool starts_with(std::string_view prefix) const noexcept {
        return input_.substr(pos_).starts_with(prefix);
    }

    char advance() noexcept;
    void advance_by(std::size_t n) noexcept;
    void skip_spaces() noexcept;

    [[nodiscard]] std::string_view read_name() noexcept;
    [[nodiscard]] std::expected<void, Error> skip_comment(SourceLocation start_loc);
    [[nodiscard]] std::expected<void, Error> skip_doctype(SourceLocation start_loc);
    [[nodiscard]] std::expected<Token, Error> read_cdata(SourceLocation start_loc);
    [[nodiscard]] std::expected<Token, Error> read_pi(SourceLocation start_loc);
    [[nodiscard]] std::expected<Token, Error> read_end_tag(SourceLocation start_loc);
    [[nodiscard]] std::expected<Token, Error> read_start_tag(SourceLocation start_loc);

    std::string_view input_;
    const ParseOptions& options_;
    const DiagnosticSink& diag_;
    std::size_t pos_ = 0;
    SourceLocation loc_{1, 1, 0};
};

} // namespace librss::detail::xml
