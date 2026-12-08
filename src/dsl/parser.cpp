#include <dsl/parser.hpp>

#include <cctype>
#include <charconv>
#include <cstdlib>
#include <vector>

namespace rsscat::dsl {

namespace {

enum class TokenKind {
  Eof,
  Ident,
  Int,
  Double,
  String,
  TemplateString,
  True,
  False,
  Null,
  And,
  Or,
  Not,
  In,
  LParen,
  RParen,
  LBracket,
  RBracket,
  Comma,
  Dot,
  Question,
  Colon,
  Coalesce,
  Eq,
  Ne,
  Lt,
  Le,
  Gt,
  Ge,
  Plus,
  Minus,
  Star,
  Slash,
  Percent,
};

struct Token {
  TokenKind kind = TokenKind::Eof;
  std::string text;
  SourceLoc loc;
};

Result<Error> syntax_err(SourceLoc loc, std::string msg) {
  return Error{
      ErrorCode::DslSyntaxError,
      std::move(msg),
      nlohmann::json{{"line", loc.line}, {"column", loc.col}, {"offset", loc.offset}},
  };
}

class Lexer {
 public:
  explicit Lexer(std::string_view src) : src_(src) {}

  Result<std::vector<Token>> tokenize() {
    std::vector<Token> tokens;
    while (!eof()) {
      skip_ws_and_comments();
      if (eof()) break;

      const SourceLoc loc = current_loc();
      const char c = peek();

      if (c == '"' || c == '\'') {
        auto s = read_quoted_string(c, loc);
        if (!s) return std::unexpected(s.error());
        tokens.push_back(Token{TokenKind::String, std::move(*s), loc});
        continue;
      }

      if (c == '`') {
        auto s = read_template_raw(loc);
        if (!s) return std::unexpected(s.error());
        tokens.push_back(Token{TokenKind::TemplateString, std::move(*s), loc});
        continue;
      }

      if (std::isdigit(static_cast<unsigned char>(c))) {
        auto tok = read_number(loc);
        if (!tok) return std::unexpected(tok.error());
        tokens.push_back(std::move(*tok));
        continue;
      }

      if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
        tokens.push_back(read_ident_or_keyword(loc));
        continue;
      }

      // Two-char operators
      if (pos_ + 1 < src_.size()) {
        const std::string_view two = src_.substr(pos_, 2);
        if (two == "&&") { advance(2); tokens.push_back({TokenKind::And, "&&", loc}); continue; }
        if (two == "||") { advance(2); tokens.push_back({TokenKind::Or, "||", loc}); continue; }
        if (two == "==") { advance(2); tokens.push_back({TokenKind::Eq, "==", loc}); continue; }
        if (two == "!=") { advance(2); tokens.push_back({TokenKind::Ne, "!=", loc}); continue; }
        if (two == "<=") { advance(2); tokens.push_back({TokenKind::Le, "<=", loc}); continue; }
        if (two == ">=") { advance(2); tokens.push_back({TokenKind::Ge, ">=", loc}); continue; }
        if (two == "??") { advance(2); tokens.push_back({TokenKind::Coalesce, "??", loc}); continue; }
      }

      advance(1);
      switch (c) {
        case '(': tokens.push_back({TokenKind::LParen, "(", loc}); break;
        case ')': tokens.push_back({TokenKind::RParen, ")", loc}); break;
        case '[': tokens.push_back({TokenKind::LBracket, "[", loc}); break;
        case ']': tokens.push_back({TokenKind::RBracket, "]", loc}); break;
        case ',': tokens.push_back({TokenKind::Comma, ",", loc}); break;
        case '.': tokens.push_back({TokenKind::Dot, ".", loc}); break;
        case '?': tokens.push_back({TokenKind::Question, "?", loc}); break;
        case ':': tokens.push_back({TokenKind::Colon, ":", loc}); break;
        case '!': tokens.push_back({TokenKind::Not, "!", loc}); break;
        case '<': tokens.push_back({TokenKind::Lt, "<", loc}); break;
        case '>': tokens.push_back({TokenKind::Gt, ">", loc}); break;
        case '+': tokens.push_back({TokenKind::Plus, "+", loc}); break;
        case '-': tokens.push_back({TokenKind::Minus, "-", loc}); break;
        case '*': tokens.push_back({TokenKind::Star, "*", loc}); break;
        case '/': tokens.push_back({TokenKind::Slash, "/", loc}); break;
        case '%': tokens.push_back({TokenKind::Percent, "%", loc}); break;
        default:
          return std::unexpected(*syntax_err(loc, std::string("unexpected character '") + c + "'"));
      }
    }
    tokens.push_back(Token{TokenKind::Eof, "", current_loc()});
    return tokens;
  }

 private:
  bool eof() const noexcept { return pos_ >= src_.size(); }
  char peek(std::size_t ahead = 0) const noexcept {
    return (pos_ + ahead < src_.size()) ? src_[pos_ + ahead] : '\0';
  }
  SourceLoc current_loc() const noexcept { return {line_, col_, pos_}; }

  void advance(std::size_t n = 1) noexcept {
    for (std::size_t i = 0; i < n && pos_ < src_.size(); ++i) {
      if (src_[pos_] == '\n') {
        ++line_;
        col_ = 1;
      } else {
        ++col_;
      }
      ++pos_;
    }
  }

  void skip_ws_and_comments() noexcept {
    while (!eof()) {
      const char c = peek();
      if (std::isspace(static_cast<unsigned char>(c))) {
        advance();
      } else if (c == '/' && peek(1) == '/') {
        while (!eof() && peek() != '\n') advance();
      } else if (c == '#') {
        while (!eof() && peek() != '\n') advance();
      } else {
        break;
      }
    }
  }

  Result<std::string> read_quoted_string(char quote, SourceLoc start_loc) {
    advance();  // opening quote
    std::string out;
    while (!eof()) {
      const char c = peek();
      if (c == quote) {
        advance();
        return out;
      }
      if (c == '\\') {
        advance();
        if (eof()) {
          return std::unexpected(*syntax_err(start_loc, "unterminated string escape"));
        }
        const char esc = peek();
        advance();
        switch (esc) {
          case 'n': out.push_back('\n'); break;
          case 'r': out.push_back('\r'); break;
          case 't': out.push_back('\t'); break;
          case '\\': out.push_back('\\'); break;
          case '"': out.push_back('"'); break;
          case '\'': out.push_back('\''); break;
          default: out.push_back(esc); break;
        }
      } else {
        out.push_back(c);
        advance();
      }
    }
    return std::unexpected(*syntax_err(start_loc, "unterminated string literal"));
  }

  Result<std::string> read_template_raw(SourceLoc start_loc) {
    advance();  // opening `
    std::string out;
    int brace_depth = 0;
    while (!eof()) {
      const char c = peek();
      if (brace_depth == 0 && c == '`') {
        advance();
        return out;
      }
      if (brace_depth == 0 && c == '\\') {
        if (pos_ + 1 >= src_.size()) {
          return std::unexpected(*syntax_err(start_loc, "unterminated escape in template string"));
        }
        // Preserve escape for template parser
        out.push_back(c);
        out.push_back(peek(1));
        advance(2);
        continue;
      }
      if (brace_depth == 0 && c == '$' && peek(1) == '{') {
        out += "${";
        advance(2);
        brace_depth = 1;
        continue;
      }
      if (brace_depth > 0) {
        if (c == '"' || c == '\'') {
          // Consume nested string literal verbatim so braces inside quotes don't confuse depth
          const char q = c;
          out.push_back(c);
          advance();
          while (!eof()) {
            char sc = peek();
            out.push_back(sc);
            advance();
            if (sc == '\\' && !eof()) {
              out.push_back(peek());
              advance();
            } else if (sc == q) {
              break;
            }
          }
          continue;
        }
        if (c == '{') ++brace_depth;
        else if (c == '}') --brace_depth;
      }
      out.push_back(c);
      advance();
    }
    return std::unexpected(*syntax_err(start_loc, "unterminated template string"));
  }

  Result<Token> read_number(SourceLoc start_loc) {
    const std::size_t start = pos_;
    bool is_float = false;
    while (!eof() && std::isdigit(static_cast<unsigned char>(peek()))) advance();
    if (!eof() && peek() == '.' && std::isdigit(static_cast<unsigned char>(peek(1)))) {
      is_float = true;
      advance();
      while (!eof() && std::isdigit(static_cast<unsigned char>(peek()))) advance();
    }
    return Token{
        is_float ? TokenKind::Double : TokenKind::Int,
        std::string(src_.substr(start, pos_ - start)),
        start_loc,
    };
  }

  Token read_ident_or_keyword(SourceLoc start_loc) {
    const std::size_t start = pos_;
    while (!eof() && (std::isalnum(static_cast<unsigned char>(peek())) || peek() == '_')) {
      advance();
    }
    std::string word(src_.substr(start, pos_ - start));
    if (word == "true") return {TokenKind::True, std::move(word), start_loc};
    if (word == "false") return {TokenKind::False, std::move(word), start_loc};
    if (word == "null") return {TokenKind::Null, std::move(word), start_loc};
    if (word == "and") return {TokenKind::And, std::move(word), start_loc};
    if (word == "or") return {TokenKind::Or, std::move(word), start_loc};
    if (word == "not") return {TokenKind::Not, std::move(word), start_loc};
    if (word == "in") return {TokenKind::In, std::move(word), start_loc};
    return {TokenKind::Ident, std::move(word), start_loc};
  }

  std::string_view src_;
  std::size_t pos_ = 0;
  std::size_t line_ = 1;
  std::size_t col_ = 1;
};

class Parser {
 public:
  explicit Parser(std::vector<Token> tokens, std::size_t initial_depth = 0)
      : tokens_(std::move(tokens)), depth_(initial_depth) {}

  Result<ExprPtr> parse_full() {
    auto expr = parse_ternary();
    if (!expr) return std::unexpected(expr.error());
    if (cur().kind != TokenKind::Eof) {
      return std::unexpected(
          *syntax_err(cur().loc, "unexpected token '" + cur().text + "'"));
    }
    return expr;
  }

 private:
  const Token& cur() const noexcept { return tokens_[idx_]; }
  const Token& peek(std::size_t ahead = 1) const noexcept {
    return (idx_ + ahead < tokens_.size()) ? tokens_[idx_ + ahead] : tokens_.back();
  }
  const Token& consume() noexcept { return tokens_[idx_++]; }

  bool match(TokenKind k) noexcept {
    if (cur().kind == k) {
      ++idx_;
      return true;
    }
    return false;
  }

  Result<void> enter_depth(SourceLoc loc) {
    if (++depth_ > kMaxAstDepth) {
      return std::unexpected(*syntax_err(loc, "expression nesting depth exceeds limit"));
    }
    return {};
  }
  void leave_depth() noexcept { --depth_; }

  Result<ExprPtr> parse_ternary() {
    const auto loc = cur().loc;
    if (auto d = enter_depth(loc); !d) return std::unexpected(d.error());
    struct Guard {
      Parser* p;
      ~Guard() { p->leave_depth(); }
    } g{this};

    auto cond = parse_coalesce();
    if (!cond) return std::unexpected(cond.error());
    if (match(TokenKind::Question)) {
      auto then_e = parse_ternary();
      if (!then_e) return std::unexpected(then_e.error());
      if (!match(TokenKind::Colon)) {
        return std::unexpected(*syntax_err(cur().loc, "expected ':' in ternary expression"));
      }
      auto else_e = parse_ternary();
      if (!else_e) return std::unexpected(else_e.error());
      return std::make_unique<Expr>(
          Expr{loc, TernaryExpr{std::move(*cond), std::move(*then_e), std::move(*else_e)}});
    }
    return cond;
  }

  Result<ExprPtr> parse_coalesce() {
    auto left = parse_or();
    if (!left) return std::unexpected(left.error());
    while (cur().kind == TokenKind::Coalesce) {
      const auto loc = consume().loc;
      auto right = parse_or();
      if (!right) return std::unexpected(right.error());
      left = std::make_unique<Expr>(
          Expr{loc, BinaryExpr{BinaryOp::Coalesce, std::move(*left), std::move(*right)}});
    }
    return left;
  }

  Result<ExprPtr> parse_or() {
    auto left = parse_and();
    if (!left) return std::unexpected(left.error());
    while (cur().kind == TokenKind::Or) {
      const auto loc = consume().loc;
      auto right = parse_and();
      if (!right) return std::unexpected(right.error());
      left = std::make_unique<Expr>(
          Expr{loc, BinaryExpr{BinaryOp::Or, std::move(*left), std::move(*right)}});
    }
    return left;
  }

  Result<ExprPtr> parse_and() {
    auto left = parse_equality();
    if (!left) return std::unexpected(left.error());
    while (cur().kind == TokenKind::And) {
      const auto loc = consume().loc;
      auto right = parse_equality();
      if (!right) return std::unexpected(right.error());
      left = std::make_unique<Expr>(
          Expr{loc, BinaryExpr{BinaryOp::And, std::move(*left), std::move(*right)}});
    }
    return left;
  }

  Result<ExprPtr> parse_equality() {
    auto left = parse_comparison();
    if (!left) return std::unexpected(left.error());
    while (true) {
      if (cur().kind == TokenKind::Eq || cur().kind == TokenKind::Ne || cur().kind == TokenKind::In) {
        const auto tok = consume();
        BinaryOp op = (tok.kind == TokenKind::Eq)
                          ? BinaryOp::Eq
                          : (tok.kind == TokenKind::Ne ? BinaryOp::Ne : BinaryOp::In);
        auto right = parse_comparison();
        if (!right) return std::unexpected(right.error());
        left = std::make_unique<Expr>(
            Expr{tok.loc, BinaryExpr{op, std::move(*left), std::move(*right)}});
      } else if (cur().kind == TokenKind::Not && peek().kind == TokenKind::In) {
        const auto loc = consume().loc;
        consume();  // 'in'
        auto right = parse_comparison();
        if (!right) return std::unexpected(right.error());
        left = std::make_unique<Expr>(
            Expr{loc, BinaryExpr{BinaryOp::NotIn, std::move(*left), std::move(*right)}});
      } else {
        break;
      }
    }
    return left;
  }

  Result<ExprPtr> parse_comparison() {
    auto left = parse_additive();
    if (!left) return std::unexpected(left.error());
    while (cur().kind == TokenKind::Lt || cur().kind == TokenKind::Le ||
           cur().kind == TokenKind::Gt || cur().kind == TokenKind::Ge) {
      const auto tok = consume();
      BinaryOp op = BinaryOp::Lt;
      if (tok.kind == TokenKind::Le) op = BinaryOp::Le;
      else if (tok.kind == TokenKind::Gt) op = BinaryOp::Gt;
      else if (tok.kind == TokenKind::Ge) op = BinaryOp::Ge;
      auto right = parse_additive();
      if (!right) return std::unexpected(right.error());
      left = std::make_unique<Expr>(
          Expr{tok.loc, BinaryExpr{op, std::move(*left), std::move(*right)}});
    }
    return left;
  }

  Result<ExprPtr> parse_additive() {
    auto left = parse_multiplicative();
    if (!left) return std::unexpected(left.error());
    while (cur().kind == TokenKind::Plus || cur().kind == TokenKind::Minus) {
      const auto tok = consume();
      const BinaryOp op = (tok.kind == TokenKind::Plus) ? BinaryOp::Add : BinaryOp::Sub;
      auto right = parse_multiplicative();
      if (!right) return std::unexpected(right.error());
      left = std::make_unique<Expr>(
          Expr{tok.loc, BinaryExpr{op, std::move(*left), std::move(*right)}});
    }
    return left;
  }

  Result<ExprPtr> parse_multiplicative() {
    auto left = parse_unary();
    if (!left) return std::unexpected(left.error());
    while (cur().kind == TokenKind::Star || cur().kind == TokenKind::Slash ||
           cur().kind == TokenKind::Percent) {
      const auto tok = consume();
      BinaryOp op = BinaryOp::Mul;
      if (tok.kind == TokenKind::Slash) op = BinaryOp::Div;
      else if (tok.kind == TokenKind::Percent) op = BinaryOp::Mod;
      auto right = parse_unary();
      if (!right) return std::unexpected(right.error());
      left = std::make_unique<Expr>(
          Expr{tok.loc, BinaryExpr{op, std::move(*left), std::move(*right)}});
    }
    return left;
  }

  Result<ExprPtr> parse_unary() {
    if (cur().kind == TokenKind::Not || cur().kind == TokenKind::Minus) {
      const auto tok = consume();
      if (auto d = enter_depth(tok.loc); !d) return std::unexpected(d.error());
      struct Guard {
        Parser* p;
        ~Guard() { p->leave_depth(); }
      } g{this};
      auto operand = parse_unary();
      if (!operand) return std::unexpected(operand.error());
      const UnaryOp op = (tok.kind == TokenKind::Not) ? UnaryOp::Not : UnaryOp::Neg;
      return std::make_unique<Expr>(Expr{tok.loc, UnaryExpr{op, std::move(*operand)}});
    }
    return parse_postfix();
  }

  Result<std::vector<ExprPtr>> parse_arg_list() {
    std::vector<ExprPtr> args;
    if (match(TokenKind::RParen)) {
      return args;
    }
    while (true) {
      auto arg = parse_ternary();
      if (!arg) return std::unexpected(arg.error());
      args.push_back(std::move(*arg));
      if (match(TokenKind::Comma)) {
        if (cur().kind == TokenKind::RParen) {
          consume();
          break;
        }
        continue;
      }
      if (!match(TokenKind::RParen)) {
        return std::unexpected(*syntax_err(cur().loc, "expected ',' or ')' in argument list"));
      }
      break;
    }
    return args;
  }

  Result<ExprPtr> parse_postfix() {
    auto expr = parse_primary();
    if (!expr) return std::unexpected(expr.error());

    while (true) {
      if (match(TokenKind::Dot)) {
        if (cur().kind != TokenKind::Ident) {
          return std::unexpected(*syntax_err(cur().loc, "expected identifier after '.'"));
        }
        const auto name_tok = consume();
        if (match(TokenKind::LParen)) {
          auto args = parse_arg_list();
          if (!args) return std::unexpected(args.error());
          expr = std::make_unique<Expr>(
              Expr{name_tok.loc,
                   MethodCallExpr{std::move(*expr), name_tok.text, std::move(*args)}});
        } else {
          expr = std::make_unique<Expr>(
              Expr{name_tok.loc, MemberExpr{std::move(*expr), name_tok.text}});
        }
      } else if (match(TokenKind::LBracket)) {
        const auto loc = cur().loc;
        auto idx = parse_ternary();
        if (!idx) return std::unexpected(idx.error());
        if (!match(TokenKind::RBracket)) {
          return std::unexpected(*syntax_err(cur().loc, "expected ']'"));
        }
        expr = std::make_unique<Expr>(Expr{loc, IndexExpr{std::move(*expr), std::move(*idx)}});
      } else {
        break;
      }
    }
    return expr;
  }

  Result<ExprPtr> parse_template_string(const Token& tok) {
    TemplateStringExpr tmpl;
    const std::string_view raw = tok.text;
    std::string lit;
    std::size_t i = 0;

    while (i < raw.size()) {
      if (raw[i] == '\\' && i + 1 < raw.size()) {
        const char esc = raw[i + 1];
        switch (esc) {
          case 'n': lit.push_back('\n'); break;
          case 'r': lit.push_back('\r'); break;
          case 't': lit.push_back('\t'); break;
          case '\\': lit.push_back('\\'); break;
          case '`': lit.push_back('`'); break;
          case '$': lit.push_back('$'); break;
          default: lit.push_back(esc); break;
        }
        i += 2;
        continue;
      }
      if (raw[i] == '$' && i + 1 < raw.size() && raw[i + 1] == '{') {
        if (!lit.empty()) {
          tmpl.parts.push_back({false, std::move(lit), nullptr});
          lit.clear();
        }
        std::size_t j = i + 2;
        int bdepth = 1;
        while (j < raw.size() && bdepth > 0) {
          if (raw[j] == '"' || raw[j] == '\'') {
            const char q = raw[j++];
            while (j < raw.size()) {
              if (raw[j] == '\\' && j + 1 < raw.size()) {
                j += 2;
              } else if (raw[j++] == q) {
                break;
              }
            }
            continue;
          }
          if (raw[j] == '{') ++bdepth;
          else if (raw[j] == '}') --bdepth;
          if (bdepth > 0) ++j;
        }
        if (bdepth != 0) {
          return std::unexpected(*syntax_err(tok.loc, "unterminated ${...} in template string"));
        }
        const std::string_view inner_src = raw.substr(i + 2, j - (i + 2));
        Lexer inner_lex(inner_src);
        auto inner_toks = inner_lex.tokenize();
        if (!inner_toks) return std::unexpected(inner_toks.error());
        Parser inner_parser(std::move(*inner_toks), depth_ + 1);
        auto inner_expr = inner_parser.parse_full();
        if (!inner_expr) return std::unexpected(inner_expr.error());
        tmpl.parts.push_back({true, "", std::move(*inner_expr)});
        i = j + 1;
        continue;
      }
      lit.push_back(raw[i++]);
    }
    if (!lit.empty() || tmpl.parts.empty()) {
      tmpl.parts.push_back({false, std::move(lit), nullptr});
    }
    return std::make_unique<Expr>(Expr{tok.loc, std::move(tmpl)});
  }

  Result<ExprPtr> parse_primary() {
    const auto tok = cur();
    switch (tok.kind) {
      case TokenKind::True:
        consume();
        return std::make_unique<Expr>(Expr{tok.loc, LiteralExpr{Value(true)}});
      case TokenKind::False:
        consume();
        return std::make_unique<Expr>(Expr{tok.loc, LiteralExpr{Value(false)}});
      case TokenKind::Null:
        consume();
        return std::make_unique<Expr>(Expr{tok.loc, LiteralExpr{Value(nullptr)}});
      case TokenKind::String:
        consume();
        return std::make_unique<Expr>(Expr{tok.loc, LiteralExpr{Value(tok.text)}});
      case TokenKind::TemplateString:
        consume();
        return parse_template_string(tok);
      case TokenKind::Int: {
        consume();
        std::int64_t val = 0;
        auto [ptr, ec] =
            std::from_chars(tok.text.data(), tok.text.data() + tok.text.size(), val);
        if (ec != std::errc{} || ptr != tok.text.data() + tok.text.size()) {
          return std::unexpected(*syntax_err(tok.loc, "invalid integer literal: " + tok.text));
        }
        return std::make_unique<Expr>(Expr{tok.loc, LiteralExpr{Value(val)}});
      }
      case TokenKind::Double: {
        consume();
        char* end = nullptr;
        const double val = std::strtod(tok.text.c_str(), &end);
        if (end != tok.text.c_str() + tok.text.size()) {
          return std::unexpected(*syntax_err(tok.loc, "invalid number literal: " + tok.text));
        }
        return std::make_unique<Expr>(Expr{tok.loc, LiteralExpr{Value(val)}});
      }
      case TokenKind::Ident: {
        consume();
        if (match(TokenKind::LParen)) {
          auto args = parse_arg_list();
          if (!args) return std::unexpected(args.error());
          return std::make_unique<Expr>(Expr{tok.loc, CallExpr{tok.text, std::move(*args)}});
        }
        return std::make_unique<Expr>(Expr{tok.loc, IdentExpr{tok.text}});
      }
      case TokenKind::LParen: {
        consume();
        auto inner = parse_ternary();
        if (!inner) return std::unexpected(inner.error());
        if (!match(TokenKind::RParen)) {
          return std::unexpected(*syntax_err(cur().loc, "expected ')'"));
        }
        return inner;
      }
      case TokenKind::LBracket: {
        consume();
        std::vector<ExprPtr> elems;
        if (!match(TokenKind::RBracket)) {
          while (true) {
            auto e = parse_ternary();
            if (!e) return std::unexpected(e.error());
            elems.push_back(std::move(*e));
            if (match(TokenKind::Comma)) {
              if (cur().kind == TokenKind::RBracket) {
                consume();
                break;
              }
              continue;
            }
            if (!match(TokenKind::RBracket)) {
              return std::unexpected(*syntax_err(cur().loc, "expected ',' or ']' in list literal"));
            }
            break;
          }
        }
        return std::make_unique<Expr>(Expr{tok.loc, ListExpr{std::move(elems)}});
      }
      default:
        return std::unexpected(
            *syntax_err(tok.loc, tok.kind == TokenKind::Eof
                                     ? "unexpected end of expression"
                                     : "unexpected token '" + tok.text + "'"));
    }
  }

  std::vector<Token> tokens_;
  std::size_t idx_ = 0;
  std::size_t depth_ = 0;
};

}  // namespace

Result<ExprPtr> parse_expression(std::string_view source) {
  if (source.size() > kMaxExprLength) {
    return make_error(ErrorCode::DslSyntaxError, "expression exceeds maximum length (16 KiB)");
  }
  Lexer lex(source);
  auto tokens = lex.tokenize();
  if (!tokens) return std::unexpected(tokens.error());
  if (tokens->size() == 1 && (*tokens)[0].kind == TokenKind::Eof) {
    return make_error(ErrorCode::DslSyntaxError, "expression is empty");
  }
  Parser parser(std::move(*tokens));
  return parser.parse_full();
}

}  // namespace rsscat::dsl
