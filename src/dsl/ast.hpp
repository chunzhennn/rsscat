#pragma once

#include <dsl/value.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace rsscat::dsl {

struct SourceLoc {
  std::size_t line = 1;
  std::size_t col = 1;
  std::size_t offset = 0;
};

struct Expr;
using ExprPtr = std::unique_ptr<Expr>;

enum class UnaryOp {
  Not,
  Neg,
};

enum class BinaryOp {
  Or,
  And,
  Coalesce,
  Eq,
  Ne,
  Lt,
  Le,
  Gt,
  Ge,
  In,
  NotIn,
  Add,
  Sub,
  Mul,
  Div,
  Mod,
};

struct LiteralExpr {
  Value value;
};

struct IdentExpr {
  std::string name;
};

struct ListExpr {
  std::vector<ExprPtr> elements;
};

struct TemplateStringExpr {
  struct Part {
    bool is_expr = false;
    std::string literal;
    ExprPtr expr;
  };
  std::vector<Part> parts;
};

struct MemberExpr {
  ExprPtr object;
  std::string field;
};

struct IndexExpr {
  ExprPtr object;
  ExprPtr index;
};

struct UnaryExpr {
  UnaryOp op;
  ExprPtr operand;
};

struct BinaryExpr {
  BinaryOp op;
  ExprPtr left;
  ExprPtr right;
};

struct TernaryExpr {
  ExprPtr condition;
  ExprPtr then_branch;
  ExprPtr else_branch;
};

struct CallExpr {
  std::string callee;
  std::vector<ExprPtr> args;
};

struct MethodCallExpr {
  ExprPtr receiver;
  std::string method;
  std::vector<ExprPtr> args;
};

using ExprVariant = std::variant<LiteralExpr, IdentExpr, ListExpr, TemplateStringExpr, MemberExpr,
                                 IndexExpr, UnaryExpr, BinaryExpr, TernaryExpr, CallExpr,
                                 MethodCallExpr>;

struct Expr {
  SourceLoc loc;
  ExprVariant node;
};

}  // namespace rsscat::dsl
