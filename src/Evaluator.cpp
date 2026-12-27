#include "Evaluator.h"
#include "Analyzer.h"
#include "Exception.h"

#include <stdexcept>
#include <cstddef>       // std::ptrdiff_t（rest 参数切片）
#include <iostream>
#include <limits>        // numeric_limits（范围检查）
#include <memory>        // make_shared、static_pointer_cast
#include <ostream>       // ProcedureDatum::write 的 ostream
#include <string>
#include <utility>       // std::move、std::make_pair
#include <vector>

namespace Evaluator {
    namespace {
        using Datum_Type = Datum_Utility::Datum_Type;

        // 判断值在条件位置是否为真（只有 #f 为假）
        bool is_truthy(const Datum& value)
        {
            if (value.getType() != Datum_Type::D_Boolean) return true;
            return std::static_pointer_cast<Datum_Utility::BooleanDatum>(value.base)->value;
        }


        // 判断类型是否是数字（整数或有理数）
        bool is_number(const Datum& value)
        {
            return value.getType() == Datum_Type::D_Integer ||
                   value.getType() == Datum_Type::D_Rational;
        }


        // 把数字转换成"分子/分母"的 128 位整数对（分母由 Reader 保证为正）
        std::pair<__int128, __int128> to_fraction(const Datum& value)
        {
            if (value.getType() == Datum_Type::D_Integer) {
                const auto integer =
                    std::static_pointer_cast<Datum_Utility::IntegerDatum>(value.base);
                return {integer->value, 1};
            }
            const auto rational =
                std::static_pointer_cast<Datum_Utility::RationalNumberDatum>(value.base);
            return {rational->value.first, rational->value.second};
        }


        // 求 128 位整数的绝对值
        __int128 abs128(__int128 value)
        {
            return value < 0 ? -value : value;
        }


        // 求 128 位整数的最大公约数
        __int128 gcd128(__int128 a, __int128 b)
        {
            a = abs128(a);
            b = abs128(b);
            while (b != 0) {
                const __int128 rem = a % b;
                a = b;
                b = rem;
            }
            return a;
        }


        // 由分子分母构造最简数字 Datum，超出 int 可表示范围时报错
        Datum make_number(__int128 numerator, __int128 denominator)
        {
            if (denominator < 0) {  // 分母恒正、符号留分子
                numerator = -numerator;
                denominator = -denominator;
            }
            const __int128 divisor = gcd128(numerator, denominator);  // 约分
            if (divisor != 0) {
                numerator /= divisor;
                denominator /= divisor;
            }
            constexpr __int128 k_int_max = std::numeric_limits<int>::max();
            constexpr __int128 k_int_min = std::numeric_limits<int>::min();
            if (numerator < k_int_min || numerator > k_int_max || denominator > k_int_max)
                throw SchemeException::Evaluator_Error(
                    "number out of implementation range");  // 范围检查
            if (denominator == 1)  // 降型,分母为 1 输出整数
                return Datum(new Datum_Utility::IntegerDatum(static_cast<int>(numerator)));
            return Datum(new Datum_Utility::RationalNumberDatum(std::make_pair(
                static_cast<int>(numerator), static_cast<int>(denominator))));
        }


        // 检查实参个数是否恰好为 count(cons、car、cdr、谓词、eq?、equal?、write、newline)
        void expect_exact(const std::vector<Datum>& arguments, size_t count,
                          const char* name)
        {
            if (arguments.size() != count)
                throw SchemeException::Evaluator_Error(
                    std::string(name) + ": wrong number of arguments");
        }


        // 检查实参个数是否至少为 count(-、/、五个比较)
        void expect_at_least(const std::vector<Datum>& arguments, size_t count,
                             const char* name)
        {
            if (arguments.size() < count)
                throw SchemeException::Evaluator_Error(
                    std::string(name) + ": wrong number of arguments");
        }


        // 检查一个实参是数字并转成分数表示
        std::pair<__int128, __int128> expect_number(const Datum& value,
                                                    const char* name)
        {
            if (!is_number(value))
                throw SchemeException::Evaluator_Error(
                    std::string(name) + ": expected a number");
            return to_fraction(value);
        }


        // 把元素数组折叠成以空表结尾的 Scheme 列表
        Datum make_list(const std::vector<Datum>& elements)
        {
            Datum result = Datum_Utility::NilAccessor::nil_datum();
            for (auto it = elements.rbegin(); it != elements.rend(); ++it)
                result = Datum(new Datum_Utility::PairDatum(std::make_pair(*it, result)));
            return result;
        }


        // 判断是否是以空表结尾的 proper list
        bool is_proper_list(const Datum& value)
        {
            Datum current = value;
            while (current.getType() == Datum_Type::D_Pair) {
                const auto pair =
                    std::static_pointer_cast<Datum_Utility::PairDatum>(current.base);
                current = pair->value.second;
            }
            return current.getType() == Datum_Type::D_NIL;
        }


        // 按内容递归比较两个值（equal? 的语义）
        bool equal_values(const Datum& left, const Datum& right)
        {
            const bool left_number = is_number(left);
            const bool right_number = is_number(right);
            if (left_number || right_number) {  // 数字
                if (!(left_number && right_number)) return false;
                const auto l = to_fraction(left);
                const auto r = to_fraction(right);
                return l.first * r.second == r.first * l.second;
            }
            if (left.getType() != right.getType()) return false;  // 非数字首先类型相同
            switch (left.getType()) {
                case Datum_Type::D_Boolean:
                    return std::static_pointer_cast<Datum_Utility::BooleanDatum>(left.base)->value ==
                           std::static_pointer_cast<Datum_Utility::BooleanDatum>(right.base)->value;
                case Datum_Type::D_Character:
                    return std::static_pointer_cast<Datum_Utility::CharacterDatum>(left.base)->value ==
                           std::static_pointer_cast<Datum_Utility::CharacterDatum>(right.base)->value;
                case Datum_Type::D_String:
                    return std::static_pointer_cast<Datum_Utility::StringDatum>(left.base)->value ==
                           std::static_pointer_cast<Datum_Utility::StringDatum>(right.base)->value;
                case Datum_Type::D_Symbol:
                    return std::static_pointer_cast<Datum_Utility::SymbolDatum>(left.base)->value ==
                           std::static_pointer_cast<Datum_Utility::SymbolDatum>(right.base)->value;
                case Datum_Type::D_NIL:
                    return true;
                case Datum_Type::D_Pair: {
                    const auto l = std::static_pointer_cast<Datum_Utility::PairDatum>(left.base);
                    const auto r = std::static_pointer_cast<Datum_Utility::PairDatum>(right.base);
                    return equal_values(l->value.first, r->value.first) &&
                           equal_values(l->value.second, r->value.second);  // 递归调用自己
                }
                default:
                    return left.base == right.base;
            }
        }


        // 按*身份*比较两个值（eq? 的语义：整数、布尔、符号按值，其余按对象）
        bool same_object(const Datum& left, const Datum& right)
        {
            if (left.getType() != right.getType()) return false;  //整数和有理数不能比较
            switch (left.getType()) {
                case Datum_Type::D_Integer:
                    return std::static_pointer_cast<Datum_Utility::IntegerDatum>(left.base)->value ==
                           std::static_pointer_cast<Datum_Utility::IntegerDatum>(right.base)->value;
                case Datum_Type::D_Boolean:
                    return std::static_pointer_cast<Datum_Utility::BooleanDatum>(left.base)->value ==
                           std::static_pointer_cast<Datum_Utility::BooleanDatum>(right.base)->value;
                case Datum_Type::D_Symbol:
                    return std::static_pointer_cast<Datum_Utility::SymbolDatum>(left.base)->value ==
                           std::static_pointer_cast<Datum_Utility::SymbolDatum>(right.base)->value;
                default:
                    return left.base == right.base;
            }
        }


        // 将布尔值转换成 Datum
        Datum make_boolean(bool value)
        {
            return Datum(new Datum_Utility::BooleanDatum(value));
        }


        // 按名字创建对应的原语过程
        Datum make_primitive(const std::string& name)
        {
            using Arguments = const std::vector<Datum>&;
            std::function<Datum(Arguments)> function;

            if (name == "+") {
                function = [](Arguments arguments) {
                    __int128 sum_num = 0;
                    __int128 sum_den = 1;
                    for (const Datum& argument : arguments) {
                        const auto value = expect_number(argument, "+");
                        sum_num = sum_num * value.second + value.first * sum_den;
                        sum_den *= value.second;
                        const __int128 divisor = gcd128(sum_num, sum_den);  // 每步约分
                        if (divisor != 0) {
                            sum_num /= divisor;
                            sum_den /= divisor;
                        }
                    }
                    return make_number(sum_num, sum_den);
                };
            } else if (name == "-") {
                function = [](Arguments arguments) {
                    expect_at_least(arguments, 1, "-");  // 参数至少一个
                    __int128 diff_num = expect_number(arguments[0], "-").first;
                    __int128 diff_den = expect_number(arguments[0], "-").second;
                    if (arguments.size() == 1) return make_number(-diff_num, diff_den);  // 一元取负
                    for (size_t i = 1; i < arguments.size(); ++i) {
                        const auto value = expect_number(arguments[i], "-");
                        diff_num = diff_num * value.second - value.first * diff_den;
                        diff_den *= value.second;
                        const __int128 divisor = gcd128(diff_num, diff_den);
                        if (divisor != 0) {  // 除 0 保护
                            diff_num /= divisor;
                            diff_den /= divisor;
                        }
                    }
                    return make_number(diff_num, diff_den);
                };
            } else if (name == "*") {
                function = [](Arguments arguments) {
                    __int128 product_num = 1;
                    __int128 product_den = 1;
                    for (const Datum& argument : arguments) {
                        const auto value = expect_number(argument, "*");
                        product_num *= value.first;
                        product_den *= value.second;
                        const __int128 divisor = gcd128(product_num, product_den);
                        if (divisor != 0) {
                            product_num /= divisor;
                            product_den /= divisor;
                        }
                    }
                    return make_number(product_num, product_den);
                };
            } else if (name == "/") {
                function = [](Arguments arguments) {
                    expect_at_least(arguments, 1, "/");  // 至少一个参数
                    __int128 quotient_num = expect_number(arguments[0], "/").first;
                    __int128 quotient_den = expect_number(arguments[0], "/").second;
                    if (arguments.size() == 1) {  // 一元取倒数
                        if (quotient_num == 0)
                            throw SchemeException::Evaluator_Error("division by zero");
                        return make_number(quotient_den, quotient_num);
                    }
                    for (size_t i = 1; i < arguments.size(); ++i) {
                        const auto value = expect_number(arguments[i], "/");
                        if (value.first == 0)
                            throw SchemeException::Evaluator_Error("division by zero");
                        quotient_num *= value.second;
                        quotient_den *= value.first;
                        if (quotient_den < 0) {  // 防止分母为负
                            quotient_num = -quotient_num;
                            quotient_den = -quotient_den;
                        }
                        const __int128 divisor = gcd128(quotient_num, quotient_den);
                        if (divisor != 0) {
                            quotient_num /= divisor;
                            quotient_den /= divisor;
                        }
                    }
                    return make_number(quotient_num, quotient_den);
                };
            } else if (name == "=" || name == "<" || name == ">" ||
                       name == "<=" || name == ">=") {
                function = [name](Arguments arguments) {
                    expect_at_least(arguments, 2, name.c_str());
                    std::vector<std::pair<__int128, __int128>> fractions;
                    fractions.reserve(arguments.size());
                    for (const Datum& argument : arguments)
                        fractions.push_back(expect_number(argument, name.c_str()));
                    for (size_t i = 0; i + 1 < fractions.size(); ++i) {  // 遍历所有相邻对，交叉相乘比较
                        const __int128 left = fractions[i].first * fractions[i + 1].second;
                        const __int128 right = fractions[i + 1].first * fractions[i].second;
                        bool holds = false;
                        if (name == "=") holds = left == right;
                        else if (name == "<") holds = left < right;
                        else if (name == ">") holds = left > right;
                        else if (name == "<=") holds = left <= right;
                        else holds = left >= right;
                        if (!holds) return make_boolean(false);
                    }
                    return make_boolean(true);
                };
            } else if (name == "cons") {  // 构造序对
                function = [](Arguments arguments) {
                    expect_exact(arguments, 2, "cons");
                    return Datum(new Datum_Utility::PairDatum(
                        std::make_pair(arguments[0], arguments[1])));
                };
            } else if (name == "car") {  // 取序对第一个元素
                function = [](Arguments arguments) {
                    expect_exact(arguments, 1, "car");
                    if (arguments[0].getType() != Datum_Type::D_Pair)
                        throw SchemeException::Evaluator_Error("car: expected a pair");
                    return std::static_pointer_cast<Datum_Utility::PairDatum>(
                        arguments[0].base)->value.first;
                };
            } else if (name == "cdr") {  // 取序对第二个元素
                function = [](Arguments arguments) {
                    expect_exact(arguments, 1, "cdr");
                    if (arguments[0].getType() != Datum_Type::D_Pair)
                        throw SchemeException::Evaluator_Error("cdr: expected a pair");
                    return std::static_pointer_cast<Datum_Utility::PairDatum>(
                        arguments[0].base)->value.second;
                };
            } else if (name == "list") {  // 生成 proper_list
                function = [](Arguments arguments) { return make_list(arguments); };
            } else if (name == "pair?") {  // 是否是序对
                function = [](Arguments arguments) {
                    expect_exact(arguments, 1, "pair?");
                    return make_boolean(arguments[0].getType() == Datum_Type::D_Pair);
                };
            } else if (name == "null?") {  // 是否是空表
                function = [](Arguments arguments) {
                    expect_exact(arguments, 1, "null?");
                    return make_boolean(arguments[0].getType() == Datum_Type::D_NIL);
                };
            } else if (name == "list?") {  // 是不是proper_list
                function = [](Arguments arguments) {
                    expect_exact(arguments, 1, "list?");
                    return make_boolean(is_proper_list(arguments[0]));
                };
            } else if (name == "not") {  // 逻辑取反
                function = [](Arguments arguments) {
                    expect_exact(arguments, 1, "not");
                    return make_boolean(!is_truthy(arguments[0]));
                };
            } else if (name == "boolean?") {
                function = [](Arguments arguments) {
                    expect_exact(arguments, 1, "boolean?");
                    return make_boolean(arguments[0].getType() == Datum_Type::D_Boolean);
                };
            } else if (name == "number?") {
                function = [](Arguments arguments) {
                    expect_exact(arguments, 1, "number?");
                    return make_boolean(is_number(arguments[0]));
                };
            } else if (name == "symbol?") {
                function = [](Arguments arguments) {
                    expect_exact(arguments, 1, "symbol?");
                    return make_boolean(arguments[0].getType() == Datum_Type::D_Symbol);
                };
            } else if (name == "eq?") {
                function = [](Arguments arguments) {
                    expect_exact(arguments, 2, "eq?");
                    return make_boolean(same_object(arguments[0], arguments[1]));
                };
            } else if (name == "equal?") {
                function = [](Arguments arguments) {
                    expect_exact(arguments, 2, "equal?");
                    return make_boolean(equal_values(arguments[0], arguments[1]));
                };
            } else if (name == "write") {  // 打印值
                function = [](Arguments arguments) {
                    expect_exact(arguments, 1, "write");
                    arguments[0].base->write(std::cout);
                    return Datum(new Datum_Utility::VoidDatum());
                };
            } else if (name == "newline") {  // 换行
                function = [](Arguments arguments) {
                    expect_exact(arguments, 0, "newline");
                    std::cout << '\n';
                    return Datum(new Datum_Utility::VoidDatum());
                };
            } else {
                throw SchemeException::Evaluator_Error("unknown primitive: " + name);
            }

            return Datum(new PrimitiveProcedure(name, function));
        }

        // 真正调用一个过程并保留尾调用标记（不做栈展开，交给 trampoline）
        EvalResult dispatch_call(const Datum& procedure,
                                 const std::vector<Datum>& arguments, Env& environment)
        {
            if (procedure.getType() != Datum_Type::D_Primitive &&
                procedure.getType() != Datum_Type::D_Closure)
                throw SchemeException::Evaluator_Error("attempt to call a non-procedure");
            const auto target = std::static_pointer_cast<ProcedureDatum>(procedure.base);
            return target->apply(arguments, environment);
        }

    }

    EvalResult::EvalResult(Datum value) : result(std::move(value)) {}
    EvalResult::EvalResult(TailCall call) : result(std::move(call)) {}
    EvalResult EvalResult::tail_call(Datum procedure, std::vector<Datum> arguments,
                                     std::shared_ptr<Env> environment)
    {
        return TailCall{std::move(procedure), std::move(arguments), std::move(environment)};
    }

    ProcedureDatum::ProcedureDatum(Datum_Type type) : DatumBase(type) {}
    void ProcedureDatum::write(std::ostream& output) const { output << "#<procedure>"; }

    PrimitiveProcedure::PrimitiveProcedure(
        std::string name, std::function<Datum(const std::vector<Datum>&)> function)
        : ProcedureDatum(Datum_Type::D_Primitive), name(std::move(name)),
          function(std::move(function)) {}
    // 执行内置原语
    EvalResult PrimitiveProcedure::apply(const std::vector<Datum>& arguments, Env& ) const
    {
        return EvalResult(function(arguments));
    }

    ClosureProcedure::ClosureProcedure(std::vector<std::string> parameters,
                                       std::optional<std::string> rest_parameter,
                                       std::vector<ASTNode> body,
                                       std::shared_ptr<Env> captured_environment)
        : ProcedureDatum(Datum_Type::D_Closure), parameters(std::move(parameters)),
          rest_parameter(std::move(rest_parameter)), body(std::move(body)),
          captured_environment(std::move(captured_environment)) {}

    // 执行用户新建的过程
    EvalResult ClosureProcedure::apply(const std::vector<Datum>& arguments, Env&) const
    {
        const auto frame = std::make_shared<Env>(captured_environment);
        if (!rest_parameter && arguments.size() != parameters.size())
            throw SchemeException::Evaluator_Error("wrong number of arguments");
        if (rest_parameter && arguments.size() < parameters.size())
            throw SchemeException::Evaluator_Error("wrong number of arguments");
        for (size_t i = 0; i < parameters.size(); ++i)
            frame->add(arguments[i]);
        if (rest_parameter) {
            std::vector<Datum> rest(arguments.begin() + static_cast<std::ptrdiff_t>(parameters.size()),
                                    arguments.end());
            frame->add(make_list(rest));
        }
        for (size_t i = 0; i + 1 < body.size(); ++i)
            (void)evaluate(*body[i], *frame, false);   // 非尾位置：完整求值
        return body.back()->eval(*frame, true);        // 尾位置：可能返回 TailCall
    }

    // 单步求值入口：节点返回的尾调用在这里循环展开，不增长 C++ 栈
    Datum evaluate(const ASTNodeBase& node, Env& environment, bool tail_position)
    {
        EvalResult result = node.eval(environment, tail_position);
        while (true) {  // trampoline
            if (const auto* datum = std::get_if<Datum>(&result.result)) return *datum;
            const TailCall& call = std::get<TailCall>(result.result);
            result = dispatch_call(call.procedure, call.arguments, *call.environment);
        }
    }

    // 调用一个过程；返回结果可能带尾调用标记，由调用方的循环继续展开
    Datum apply(const Datum& procedure, const std::vector<Datum>& arguments,
                Env& environment)
    {
        EvalResult result = dispatch_call(procedure, arguments, environment);
        while (true) {  // trampoline：尾调用换帧不换栈
            if (const auto* datum = std::get_if<Datum>(&result.result)) return *datum;
            const TailCall& call = std::get<TailCall>(result.result);
            result = dispatch_call(call.procedure, call.arguments, *call.environment);
        }
    }

    // 创建全局运行环境：把原语名字登记进编译期环境，同时把对应的值装进运行帧
    std::shared_ptr<Env> make_global_environment(CompileEnv& environment)
    {
        const auto global = std::make_shared<Env>();
        const std::vector<std::string> primitives = {
            "+", "-", "*", "/", "=", "<", ">", "<=", ">=",
            "cons", "car", "cdr", "list", "null?", "pair?", "list?",
            "not", "boolean?", "number?", "symbol?", "eq?", "equal?",
            "write", "newline"};
        for (const std::string& name : primitives) {
            environment.add(name);              // 编译期：登记名字（占一个槽位）
            global->add(make_primitive(name));  // 运行期：同序装值（对齐槽位）
        }
        return global;
    }
}

