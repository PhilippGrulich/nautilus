// title: Expression evaluator: compiling a runtime AST
// description: A tiny interpreter for +, -, *, / expressions parsed at runtime — tracing the interpreter compiles away
// the tree walk and leaves just the arithmetic.
#include <cctype>
#include <memory>
#include <nautilus/Engine.hpp>
#include <nautilus/val.hpp>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace nautilus;

namespace {

// ---------------------------------------------------------------------------
// The expression tree: plain C++, never traced. It only exists at runtime —
// here it is parsed from a string, but it could just as well come from a
// query plan, a config file, or user input.
// ---------------------------------------------------------------------------
struct Expr {
	enum class Kind { Constant, X, Y, Add, Sub, Mul, Div };
	Kind kind;
	int32_t value = 0; // only used by Constant
	std::unique_ptr<Expr> lhs;
	std::unique_ptr<Expr> rhs;
};

// Recursive-descent parser for
//   expr   := term   (('+' | '-') term)*
//   term   := factor (('*' | '/') factor)*
//   factor := number | 'x' | 'y' | '(' expr ')'
class Parser {
public:
	explicit Parser(std::string_view input) : input_(input) {
	}

	std::unique_ptr<Expr> Parse() {
		auto result = ParseExpr();
		SkipSpaces();
		if (pos_ != input_.size()) {
			Fail("unexpected character");
		}
		return result;
	}

private:
	std::unique_ptr<Expr> ParseExpr() {
		auto lhs = ParseTerm();
		while (Peek() == '+' || Peek() == '-') {
			auto kind = Next() == '+' ? Expr::Kind::Add : Expr::Kind::Sub;
			lhs = MakeBinary(kind, std::move(lhs), ParseTerm());
		}
		return lhs;
	}

	std::unique_ptr<Expr> ParseTerm() {
		auto lhs = ParseFactor();
		while (Peek() == '*' || Peek() == '/') {
			auto kind = Next() == '*' ? Expr::Kind::Mul : Expr::Kind::Div;
			lhs = MakeBinary(kind, std::move(lhs), ParseFactor());
		}
		return lhs;
	}

	std::unique_ptr<Expr> ParseFactor() {
		const char c = Peek();
		if (c == '(') {
			Next();
			auto inner = ParseExpr();
			if (Next() != ')') {
				Fail("expected ')'");
			}
			return inner;
		}
		if (c == 'x' || c == 'y') {
			Next();
			return std::make_unique<Expr>(Expr {c == 'x' ? Expr::Kind::X : Expr::Kind::Y});
		}
		if (std::isdigit(static_cast<unsigned char>(c))) {
			int32_t number = 0;
			while (pos_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
				number = number * 10 + (input_[pos_++] - '0');
			}
			return std::make_unique<Expr>(Expr {Expr::Kind::Constant, number});
		}
		Fail("expected a number, 'x', 'y' or '('");
	}

	static std::unique_ptr<Expr> MakeBinary(Expr::Kind kind, std::unique_ptr<Expr> lhs, std::unique_ptr<Expr> rhs) {
		return std::make_unique<Expr>(Expr {kind, 0, std::move(lhs), std::move(rhs)});
	}

	void SkipSpaces() {
		while (pos_ < input_.size() && std::isspace(static_cast<unsigned char>(input_[pos_]))) {
			++pos_;
		}
	}

	char Peek() {
		SkipSpaces();
		return pos_ < input_.size() ? input_[pos_] : '\0';
	}

	char Next() {
		const char c = Peek();
		if (pos_ < input_.size()) {
			++pos_;
		}
		return c;
	}

	[[noreturn]] void Fail(const char* message) const {
		throw std::runtime_error(std::string("parse error at offset ") + std::to_string(pos_) + ": " + message);
	}

	std::string_view input_;
	size_t pos_ = 0;
};

// ---------------------------------------------------------------------------
// The interpreter. The tree is plain C++ data, so the switch and the
// recursion run *during tracing* only — exactly like a static_val loop. What
// the tracer records are the val<> operations, i.e. the expression itself:
// the compiled code contains no tree, no switch and no recursion.
// ---------------------------------------------------------------------------
val<int32_t> Eval(const Expr& e, val<int32_t> x, val<int32_t> y) {
	switch (e.kind) {
	case Expr::Kind::Constant:
		return e.value;
	case Expr::Kind::X:
		return x;
	case Expr::Kind::Y:
		return y;
	case Expr::Kind::Add:
		return Eval(*e.lhs, x, y) + Eval(*e.rhs, x, y);
	case Expr::Kind::Sub:
		return Eval(*e.lhs, x, y) - Eval(*e.rhs, x, y);
	case Expr::Kind::Mul:
		return Eval(*e.lhs, x, y) * Eval(*e.rhs, x, y);
	case Expr::Kind::Div:
		return Eval(*e.lhs, x, y) / Eval(*e.rhs, x, y);
	}
	throw std::logic_error("unknown expression kind");
}

// Parse `source` and register a compiled function `name(x, y)` for it. The
// tree is shared with the traced lambda so it outlives registration.
void RegisterExpression(engine::NautilusModule& m, const std::string& name, std::string_view source) {
	std::shared_ptr<const Expr> tree = Parser(source).Parse();
	m.registerFunction<val<int32_t>(val<int32_t>, val<int32_t>)>(
	    name, [tree](val<int32_t> x, val<int32_t> y) { return Eval(*tree, x, y); });
}

} // namespace

void playground_register(engine::NautilusModule& m) {
	// Edit the expressions and recompile: the trace and IR change shape with
	// the tree, while the interpreter code above stays the same.
	RegisterExpression(m, "expression", "(x + 3) * (y - 2) / 4");

	// Constant subtrees are folded away: the "after constant folding" and
	// "after algebraic simplification" stages reduce this to plain x + y.
	RegisterExpression(m, "foldable", "x * (8 / 2 - 3) + y - 0");
}
