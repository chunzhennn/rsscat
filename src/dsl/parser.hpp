#pragma once

#include <common/error.hpp>
#include <dsl/ast.hpp>

#include <string_view>

namespace rsscat::dsl {

constexpr std::size_t kMaxExprLength = 16384;
constexpr std::size_t kMaxAstDepth = 64;

[[nodiscard]] Result<ExprPtr> parse_expression(std::string_view source);

}  // namespace rsscat::dsl
