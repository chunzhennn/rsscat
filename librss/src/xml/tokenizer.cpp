#include "xml/tokenizer.hpp"

#include "text_utils.hpp"
#include "xml/entities.hpp"

#include <format>

namespace librss::detail::xml {
namespace {

[[nodiscard]] constexpr bool is_xml_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

[[nodiscard]] constexpr bool is_name_start(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    return is_ascii_alpha(c) || c == '_' || c == ':' || u >= 0x80U;
}

[[nodiscard]] constexpr bool is_name_char(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    return is_ascii_alnum(c) || c == '_' || c == ':' || c == '-' || c == '.' || u >= 0x80U;
}

} // namespace

Tokenizer::Tokenizer(std::string_view utf8_input,
                     const ParseOptions& options,
                     const DiagnosticSink& diag) noexcept
    : input_(utf8_input), options_(options), diag_(diag) {}

char Tokenizer::advance() noexcept {
    const char c = input_[pos_++];
    loc_.offset = pos_;
    if (c == '\n') {
        ++loc_.line;
        loc_.column = 1;
    } else {
        ++loc_.column;
    }
    return c;
}

void Tokenizer::advance_by(std::size_t n) noexcept {
    for (std::size_t i = 0; i < n && pos_ < input_.size(); ++i) {
        (void)advance();
    }
}

void Tokenizer::skip_spaces() noexcept {
    while (!eof() && is_xml_space(peek())) {
        (void)advance();
    }
}

std::string_view Tokenizer::read_name() noexcept {
    const std::size_t start = pos_;
    if (!eof() && is_name_start(peek())) {
        (void)advance();
        while (!eof() && is_name_char(peek())) {
            (void)advance();
        }
    }
    return input_.substr(start, pos_ - start);
}

std::expected<void, Error> Tokenizer::skip_comment(SourceLocation start_loc) {
    advance_by(4U); // "<!--"
    while (!eof()) {
        if (starts_with("-->")) {
            advance_by(3U);
            return {};
        }
        if (options_.mode == ParseMode::Strict && starts_with("--")) {
            return std::unexpected(
                Error{ErrorCode::MalformedXml, "'--' is not permitted inside XML comments", loc_});
        }
        (void)advance();
    }
    return std::unexpected(Error{ErrorCode::MalformedXml, "Unterminated XML comment", start_loc});
}

std::expected<void, Error> Tokenizer::skip_doctype(SourceLocation start_loc) {
    // Safely skip <!DOCTYPE ...> including internal subset [...] without expanding any entities.
    advance_by(2U); // "<!"
    std::size_t bracket_depth = 0;
    char in_quote = '\0';
    while (!eof()) {
        const char c = peek();
        if (in_quote != '\0') {
            (void)advance();
            if (c == in_quote) {
                in_quote = '\0';
            }
            continue;
        }
        if (starts_with("<!--")) {
            if (auto res = skip_comment(loc_); !res) {
                return res;
            }
            continue;
        }
        if (c == '"' || c == '\'') {
            in_quote = c;
            (void)advance();
        } else if (c == '[') {
            ++bracket_depth;
            if (bracket_depth > options_.limits.max_nesting_depth) {
                return std::unexpected(
                    Error{ErrorCode::NestingTooDeep, "DOCTYPE internal subset too deep", loc_});
            }
            (void)advance();
        } else if (c == ']') {
            if (bracket_depth > 0) {
                --bracket_depth;
            }
            (void)advance();
        } else if (c == '>' && bracket_depth == 0) {
            (void)advance();
            return {};
        } else {
            (void)advance();
        }
    }
    return std::unexpected(
        Error{ErrorCode::MalformedXml, "Unterminated DOCTYPE declaration", start_loc});
}

std::expected<Token, Error> Tokenizer::read_cdata(SourceLocation start_loc) {
    advance_by(9U); // "<![CDATA["
    const std::size_t content_start = pos_;
    const auto end_pos = input_.find("]]>", pos_);
    if (end_pos == std::string_view::npos) {
        return std::unexpected(
            Error{ErrorCode::MalformedXml, "Unterminated CDATA section", start_loc});
    }
    const auto content = input_.substr(content_start, end_pos - content_start);
    advance_by((end_pos - pos_) + 3U);

    Token tok{};
    tok.kind = TokenKind::CData;
    tok.raw_text = content;
    tok.location = start_loc;
    return tok;
}

std::expected<Token, Error> Tokenizer::read_pi(SourceLocation start_loc) {
    advance_by(2U); // "<?"
    const auto target = read_name();
    if (target.empty()) {
        return std::unexpected(
            Error{ErrorCode::MalformedXml, "Missing processing instruction target", start_loc});
    }
    skip_spaces();
    const std::size_t data_start = pos_;
    const auto end_pos = input_.find("?>", pos_);
    if (end_pos == std::string_view::npos) {
        return std::unexpected(
            Error{ErrorCode::MalformedXml, "Unterminated processing instruction", start_loc});
    }
    const auto data = input_.substr(data_start, end_pos - data_start);
    advance_by((end_pos - pos_) + 2U);

    Token tok{};
    tok.kind = TokenKind::ProcessingInstruction;
    tok.name = target;
    tok.raw_text = data;
    tok.location = start_loc;
    return tok;
}

std::expected<Token, Error> Tokenizer::read_end_tag(SourceLocation start_loc) {
    advance_by(2U); // "</"
    const auto name = read_name();
    if (name.empty()) {
        return std::unexpected(
            Error{ErrorCode::MalformedXml, "Expected element name after '</'", start_loc});
    }
    skip_spaces();
    if (eof() || peek() != '>') {
        return std::unexpected(Error{
            ErrorCode::MalformedXml,
            std::format("Expected '>' to close end tag '</{}'", name),
            loc_});
    }
    (void)advance();

    Token tok{};
    tok.kind = TokenKind::EndTag;
    tok.name = name;
    tok.location = start_loc;
    return tok;
}

std::expected<Token, Error> Tokenizer::read_start_tag(SourceLocation start_loc) {
    (void)advance(); // '<'
    const auto name = read_name();
    if (name.empty()) {
        return std::unexpected(
            Error{ErrorCode::MalformedXml, "Expected element name after '<'", start_loc});
    }

    Token tok{};
    tok.kind = TokenKind::StartTag;
    tok.name = name;
    tok.location = start_loc;

    while (!eof()) {
        const bool had_space = !eof() && is_xml_space(peek());
        skip_spaces();
        if (eof()) {
            return std::unexpected(Error{
                ErrorCode::MalformedXml,
                std::format("Unterminated start tag '<{}'", name),
                start_loc});
        }
        if (peek() == '>') {
            (void)advance();
            return tok;
        }
        if (starts_with("/>")) {
            advance_by(2U);
            tok.self_closing = true;
            return tok;
        }

        if (!had_space && !tok.attributes.empty() && options_.mode == ParseMode::Strict) {
            return std::unexpected(
                Error{ErrorCode::MalformedXml, "Missing whitespace between XML attributes", loc_});
        }

        if (tok.attributes.size() >= options_.limits.max_attributes_per_element) {
            return std::unexpected(Error{
                ErrorCode::LimitExceeded,
                std::format("Element '<{}>' exceeds max_attributes_per_element ({})",
                            name,
                            options_.limits.max_attributes_per_element),
                loc_});
        }

        const SourceLocation attr_loc = loc_;
        const auto attr_name = read_name();
        if (attr_name.empty()) {
            return std::unexpected(Error{
                ErrorCode::MalformedXml,
                std::format("Invalid character '{}' inside start tag '<{}'", peek(), name),
                loc_});
        }

        skip_spaces();
        if (eof() || peek() != '=') {
            if (options_.mode == ParseMode::Lenient) {
                diag_.warn(std::format("Recovered boolean attribute '{}' on '<{}>'", attr_name, name),
                          attr_loc);
                tok.attributes.push_back(RawAttribute{attr_name, std::string{attr_name}, attr_loc});
                continue;
            }
            return std::unexpected(Error{
                ErrorCode::MalformedXml,
                std::format("Expected '=' after attribute '{}'", attr_name),
                loc_});
        }
        (void)advance(); // '='
        skip_spaces();

        if (eof()) {
            return std::unexpected(Error{
                ErrorCode::MalformedXml,
                std::format("Missing value for attribute '{}'", attr_name),
                loc_});
        }

        std::string_view raw_val;
        const char q = peek();
        if (q == '"' || q == '\'') {
            (void)advance();
            const std::size_t val_start = pos_;
            while (!eof() && peek() != q) {
                if (options_.mode == ParseMode::Strict && peek() == '<') {
                    return std::unexpected(Error{
                        ErrorCode::MalformedXml,
                        "Unescaped '<' inside XML attribute value",
                        loc_});
                }
                (void)advance();
            }
            if (eof()) {
                return std::unexpected(Error{
                    ErrorCode::MalformedXml,
                    std::format("Unterminated attribute value for '{}'", attr_name),
                    attr_loc});
            }
            raw_val = input_.substr(val_start, pos_ - val_start);
            (void)advance(); // closing quote
        } else if (options_.mode == ParseMode::Lenient) {
            diag_.warn(std::format("Recovered unquoted attribute '{}' on '<{}>'", attr_name, name),
                      attr_loc);
            const std::size_t val_start = pos_;
            while (!eof() && !is_xml_space(peek()) && peek() != '>' && !starts_with("/>")) {
                (void)advance();
            }
            raw_val = input_.substr(val_start, pos_ - val_start);
        } else {
            return std::unexpected(Error{
                ErrorCode::MalformedXml,
                std::format("Expected quote for attribute '{}' value", attr_name),
                loc_});
        }

        auto decoded = decode_entities(
            raw_val, options_.mode, attr_loc, options_.limits.max_text_bytes, diag_);
        if (!decoded) {
            return std::unexpected(decoded.error());
        }

        // Duplicate attribute check
        bool duplicate = false;
        for (auto& existing : tok.attributes) {
            if (existing.name == attr_name) {
                if (options_.mode == ParseMode::Strict) {
                    return std::unexpected(Error{
                        ErrorCode::MalformedXml,
                        std::format("Duplicate attribute '{}' on '<{}>'", attr_name, name),
                        attr_loc});
                }
                diag_.warn(std::format("Overwriting duplicate attribute '{}'", attr_name), attr_loc);
                existing.value = std::move(*decoded);
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            tok.attributes.push_back(RawAttribute{attr_name, std::move(*decoded), attr_loc});
        }
    }

    return std::unexpected(
        Error{ErrorCode::MalformedXml, std::format("Unterminated start tag '<{}'", name), start_loc});
}

std::expected<Token, Error> Tokenizer::next() {
    while (!eof()) {
        const SourceLocation start_loc = loc_;
        if (peek() == '<') {
            if (starts_with("<!--")) {
                if (auto res = skip_comment(start_loc); !res) {
                    return std::unexpected(res.error());
                }
                continue;
            }
            if (starts_with("<![CDATA[")) {
                return read_cdata(start_loc);
            }
            if (starts_with("<!")) {
                if (auto res = skip_doctype(start_loc); !res) {
                    return std::unexpected(res.error());
                }
                continue;
            }
            if (starts_with("<?")) {
                return read_pi(start_loc);
            }
            if (starts_with("</")) {
                return read_end_tag(start_loc);
            }
            if (pos_ + 1U < input_.size() && is_name_start(peek(1U))) {
                return read_start_tag(start_loc);
            }

            if (options_.mode == ParseMode::Lenient) {
                diag_.warn("Recovered stray '<' as literal text", start_loc);
                const std::size_t text_start = pos_;
                (void)advance();
                Token tok{};
                tok.kind = TokenKind::Text;
                tok.raw_text = input_.substr(text_start, 1U);
                tok.location = start_loc;
                return tok;
            }
            return std::unexpected(
                Error{ErrorCode::MalformedXml, "Unexpected '<' in character data", start_loc});
        }

        // Character data until next '<'
        const std::size_t text_start = pos_;
        const auto next_lt = input_.find('<', pos_);
        const std::size_t text_end = (next_lt == std::string_view::npos) ? input_.size() : next_lt;
        const auto slice = input_.substr(text_start, text_end - text_start);
        advance_by(text_end - text_start);

        if (options_.mode == ParseMode::Strict && slice.contains("]]>")) {
            return std::unexpected(
                Error{ErrorCode::MalformedXml, "']]>' is not allowed in character data", start_loc});
        }

        Token tok{};
        tok.kind = TokenKind::Text;
        tok.raw_text = slice;
        tok.location = start_loc;
        return tok;
    }

    Token end_tok{};
    end_tok.kind = TokenKind::EndOfInput;
    end_tok.location = loc_;
    return end_tok;
}

} // namespace librss::detail::xml
