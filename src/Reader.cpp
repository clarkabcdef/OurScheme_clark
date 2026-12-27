#include "Reader.h"
#include "Exception.h"

#include <stdexcept>
#include <cctype>
#include <limits>
#include <vector>

namespace Lexer {
    bool validSymbol(const std::string& symbol)  // 整个 token 是否是合法符号
    {
        if (symbol.empty()) return false;
        if (symbol == "+" || symbol == "-" || symbol == "...") return true;
        if (!CharSets::is_initial(symbol[0])) return false;
        for (size_t i = 1; i < symbol.size(); ++i) {
            const char ch = symbol[i];
            if (!CharSets::is_initial(ch) &&
                !CharSets::is_digit(ch) &&
                !CharSets::is_special_subsequent(ch))
                return false;
        }
        return true;
    }

    bool CharSets::is_digit(char ch)  // 十进制
    {
        return ch >= '0' && ch <= '9';
    }

    bool CharSets::is_hex_digit(char ch)  // 十六进制
    {
        return is_digit(ch) ||
            (ch >= 'a' && ch <= 'f') ||
            (ch >= 'A' && ch <= 'F');
    }

    bool CharSets::is_initial(char ch)  // 标识符的首字符：ASCII 字母或 !$%&*/:<=>?^_~
    {
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')) return true;
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')) return true;
        switch (ch) {
            case '!': case '$': case '%': case '&': case '*': case '/':
            case ':': case '<': case '=': case '>': case '?': case '^':
            case '_': case '~':
                return true;
            default:
                return false;
        }
    }
        

    bool CharSets::is_special_subsequent(char ch)  // 标识符的后续特殊字符
    {
        return ch == '+' || ch == '-' || ch == '.' || ch == '@';
    }

    bool CharSets::is_peculiar_identifier(char ch)  // 单字符标识符
    {
        return ch == '+' || ch == '-';
    }

    bool CharSets::is_delimiter(char ch)  // 分隔符
    {
        if (std::isspace(static_cast<unsigned char>(ch))) return true;
        return ch == '(' || ch == ')' || ch == '"' || ch == ';' || ch == '\'';
        // isspace 来自 <cctype>，是判断是否是空格、\t、\r、\n、\v、\f
    }

    bool digit_check(size_t radix, char ch)  // 按进制判数字
    {
        switch (radix) {
            case 2:  return ch == '0' || ch == '1';
            case 8:  return ch >= '0' && ch <= '7';
            case 10: return ch >= '0' && ch <= '9';
            case 16: return (ch >= '0' && ch <= '9') ||
                            (ch >= 'a' && ch <= 'f') ||
                            (ch >= 'A' && ch <= 'F');
            default: return false;
        }
    }

    std::optional<std::variant<int, std::pair<int, int>>>
    validNumber(const std::string& number)
    // 判断一个 token 是否是合法的 Scheme 数字，是则解析为整数或最简有理数，不是则返回
    {
        const size_t n = number.size();
        size_t i = 0;
        size_t radix = 10;

        // radix 前缀
        if (i < n && number[i] == '#') {
            if (i + 1 >= n) return std::nullopt;
            switch (number[i + 1]) {
                case 'b': radix = 2; break;
                case 'o': radix = 8; break;
                case 'd': radix = 10; break;
                case 'x': radix = 16; break;
                default: return std::nullopt;
            }
            i += 2;
        }

        // 符号位
        bool negative = false;
        if (i < n && (number[i] == '+' || number[i] == '-')) {
            negative = (number[i] == '-');
            ++i;
        }

        // 分子数字串
        const size_t numerator_begin = i;
        while (i < n && digit_check(radix, number[i])) ++i;
        if (i == numerator_begin) return std::nullopt;

        // 累加与越界检查
        constexpr long long k_int_max = std::numeric_limits<int>::max();  // 设定边界
        constexpr long long k_int_min = std::numeric_limits<int>::min();

        long long numerator = 0;
        for (size_t k = numerator_begin; k < i; ++k) {
            const char ch = number[k];
            int value;
            if (ch >= '0' && ch <= '9') value = ch - '0';
            else if (ch >= 'a' && ch <= 'f') value = ch - 'a' + 10;
            else value = ch - 'A' + 10;
            numerator = numerator * static_cast<long long>(radix) + value;
            if (numerator > k_int_max + 1) return std::nullopt;
        }
        if (negative) numerator = -numerator;
        if (numerator < k_int_min || numerator > k_int_max) return std::nullopt;

        // 整数则结束
        if (i == n)
            return std::variant<int, std::pair<int, int>>(static_cast<int>(numerator));  // 两次显式构造

        // 分母前提
        if (number[i] != '/') return std::nullopt;
        ++i;

        const size_t denominator_begin = i;
        while (i < n && digit_check(radix, number[i])) ++i;
        if (i == denominator_begin || i != n) return std::nullopt;  // 分母为空或者有杂字符

        // 分母数值
        long long denominator = 0;
        for (size_t k = denominator_begin; k < i; ++k) {
            const char ch = number[k];
            int value;
            if (ch >= '0' && ch <= '9') value = ch - '0';
            else if (ch >= 'a' && ch <= 'f') value = ch - 'a' + 10;
            else value = ch - 'A' + 10;
            denominator = denominator * static_cast<long long>(radix) + value;
            if (denominator > k_int_max) return std::nullopt;
        }
        if (denominator == 0) return std::nullopt;

        // 约分
        long long a = numerator < 0 ? -numerator : numerator;
        long long b = denominator;
        while (b != 0) {
            const long long remainder = a % b;
            a = b;
            b = remainder;
        }
        const long long divisor = a;

        // 构造最简分数返回
        return std::variant<int, std::pair<int, int>>(std::make_pair(
            static_cast<int>(numerator / divisor),
            static_cast<int>(denominator / divisor)));
        }
    }

namespace Reader {
    CharStream::CharStream(std::istream& input) : in_(input) {}

    // 偷看下一个字符但不消费，文件结束时返回 -1
    int CharStream::peek() const
    {
        return in_.peek();
    }

    // 消费并返回下一个字符，遇换行把行号加一
    int CharStream::get()
    {
        const int character = in_.get();
        if (character == '\n') ++line_;
        return character;
    }

    Datum read_datum(CharStream& stream)
    {
        // 跳过空白和注释
        while (true) {
            const int c = stream.peek();
            if (c == -1)  // EOF
                throw SchemeException::Reading_Error("unexpected end of input");
            if (std::isspace(static_cast<unsigned char>(c))) {
                stream.get();
                continue;
            }
            if (c == ';') {
                while (true) {
                    const int d = stream.get();
                    if (d == -1 || d == '\n') break;
                }
                continue;
            }
            break;
        }

        // ) 检查
        const int c = stream.peek();

        if (c == ')')
            throw SchemeException::Unexpected_Token("unexpected ')'");

        // quote 缩写
        if (c == '\'') {
            stream.get();
            const Datum quoted = read_datum(stream);
            const Datum rest(new PairDatum(std::make_pair(
                quoted, NilAccessor::nil_datum())));
            return Datum(new PairDatum(std::make_pair(
                Datum(new SymbolDatum("quote")), rest)));
        }

        // 字符串
        if (c == '"') {
            stream.get();
            std::string text;
            while (true) {
                const int ch = stream.get();
                if (ch == -1)
                    throw SchemeException::Reading_Error("unterminated string");
                if (ch == '"') break;
                if (ch != '\\') {
                    text.push_back(static_cast<char>(ch));
                    continue;
                }
                const int escaped = stream.get();
                if (escaped == -1)
                    throw SchemeException::Reading_Error("string ends right after an escape");
                switch (escaped) {
                    case 'n': text.push_back('\n'); break;
                    case 't': text.push_back('\t'); break;
                    case '\\': text.push_back('\\'); break;
                    case '"': text.push_back('"'); break;
                    default:
                        throw SchemeException::Invalid_Token("unsupported string escape");
                }
            }
            return Datum(new StringDatum(text));
        }

        // 处理所有 # 开头的字面量 ：布尔值、字符字面量和进制数字
        if (c == '#') {
            stream.get();
            const int kind = stream.get();
            if (kind == -1)
                throw SchemeException::Invalid_Token("lone '#' at end of input");

            if (kind == 't' || kind == 'f') {
                const int next = stream.peek();
                if (next != -1 && !Lexer::CharSets::is_delimiter(static_cast<char>(next)))
                    throw SchemeException::Invalid_Token(
                        "boolean literal must end at a delimiter");
                return Datum(new BooleanDatum(kind == 't'));
            }

            if (kind == '\\') {
                const int character = stream.get();
                if (character == -1)
                    throw SchemeException::Invalid_Token("'#\\' at end of input");
                return Datum(new CharacterDatum(static_cast<char>(character)));
            }

            std::string token = "#";
            token.push_back(static_cast<char>(kind));
            while (true) {
                const int next = stream.peek();
                if (next == -1 || Lexer::CharSets::is_delimiter(static_cast<char>(next))) break;
                token.push_back(static_cast<char>(stream.get()));
            }
            if (auto number = Lexer::validNumber(token)) {
                if (const auto* integer = std::get_if<int>(&*number))
                    return Datum(new IntegerDatum(*integer));
                return Datum(new RationalNumberDatum(
                    std::get<std::pair<int, int>>(*number)));
            }
            throw SchemeException::Invalid_Token("invalid token: " + token);
        }

        // 括号列表
        if (c == '(') {
            stream.get();
            std::vector<Datum> elements;
            Datum tail = NilAccessor::nil_datum();

            while (true) {
                while (true) {
                    const int ch = stream.peek();
                    if (ch == -1) break;
                    if (std::isspace(static_cast<unsigned char>(ch))) {
                        stream.get();
                        continue;
                    }
                    if (ch == ';') {
                        while (true) {
                            const int d = stream.get();
                            if (d == -1 || d == '\n') break;
                        }
                        continue;
                    }
                    break;
                }

                const int ch = stream.peek();
                if (ch == -1)
                    throw SchemeException::Reading_Error("unclosed list");
                if (ch == ')') {
                    stream.get();
                    break;
                }

                               if (ch == '.') {
                    stream.get();
                    std::string dots = ".";
                    while (true) {
                        const int next = stream.peek();
                        if (next == -1 ||
                            Lexer::CharSets::is_delimiter(static_cast<char>(next)))
                            break;
                        dots.push_back(static_cast<char>(stream.get()));
                    }
                    if (dots == "...") {          // 列表内的 ellipsis 是一个符号元素
                        elements.push_back(Datum(new SymbolDatum("...")));
                        continue;
                    }
                    if (dots != ".")              // 形如 .a、..、.+ 都是非法 token
                        throw SchemeException::Invalid_Token(
                            "invalid token beginning with '.'");
                    if (elements.empty())
                        throw SchemeException::Reading_Error(
                            "'.' before any list element");

                    tail = read_datum(stream);

                    while (true) {
                        const int d = stream.peek();
                        if (d == -1) break;
                        if (std::isspace(static_cast<unsigned char>(d))) {
                            stream.get();
                            continue;
                        }
                        if (d == ';') {
                            while (true) {
                                const int e = stream.get();
                                if (e == -1 || e == '\n') break;
                            }
                            continue;
                        }
                        break;
                    }
                    if (stream.peek() != ')')
                        throw SchemeException::Reading_Error(
                            "extra datum after dotted tail");
                    stream.get();
                    break;
                }

                elements.push_back(read_datum(stream));
            }

            Datum result = tail;
            for (auto it = elements.rbegin(); it != elements.rend(); ++it)
                result = Datum(new PairDatum(std::make_pair(*it, result)));
            return result;
        }

        // 读整个 token ，先是数字，再是符号，不行就报错
        std::string token;
        while (true) {
            const int ch = stream.peek();
            if (ch == -1 || Lexer::CharSets::is_delimiter(static_cast<char>(ch))) break;
            token.push_back(static_cast<char>(stream.get()));
        }
        if (token.empty())
            throw SchemeException::Invalid_Token("empty token");

        if (auto number = Lexer::validNumber(token)) {
            if (const auto* integer = std::get_if<int>(&*number))
                return Datum(new IntegerDatum(*integer));
            return Datum(new RationalNumberDatum(
                std::get<std::pair<int, int>>(*number)));
        }
        if (Lexer::validSymbol(token))
            return Datum(new SymbolDatum(token));
        throw SchemeException::Invalid_Token("invalid token: " + token);
    }
}