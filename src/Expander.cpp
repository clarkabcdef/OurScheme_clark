#include "Expander.h"
#include "Exception.h"

#include <iostream>
#include <functional>  // std::function（repetition_count 的递归收集）
#include <memory>  // make_unique、static_pointer_cast
#include <optional>  // std::optional（expand_top_level 返回）
#include <string>
#include <unordered_map>  // 宏表、别名表、捕获表
#include <unordered_set>  // 字面量、查重、关键字表
#include <utility>  // 新增：std::move、make_pair
#include <vector>

namespace Expander {
    using namespace Datum_Utility;

    namespace {
        // 判断 datum 是否为符号
        bool is_symbol(const Datum& datum)
        {
            return datum.getType() == Datum_Type::D_Symbol;
        }


        // 取出符号的名字
        const std::string& symbol_name(const Datum& datum)
        {
            return std::static_pointer_cast<Datum_Utility::SymbolDatum>(datum.base)->value;
        }


        // 构造一个符号 datum
        Datum make_symbol(const std::string& name)
        {
            return Datum(new Datum_Utility::SymbolDatum(name));
        }


        // 构造一个布尔 datum
        Datum make_boolean(bool value)
        {
            return Datum(new Datum_Utility::BooleanDatum(value));
        }
        

        // 把 proper list 摊平成元素数组，非 proper 返回 false
        bool to_list(const Datum& datum, std::vector<Datum>& elements)
        {
            Datum current = datum;
            while (current.getType() == Datum_Type::D_Pair) {
                const auto pair = std::static_pointer_cast<Datum_Utility::PairDatum>(current.base);
                elements.push_back(pair->value.first);
                current = pair->value.second;
            }
            return current.getType() == Datum_Type::D_NIL;
        }


        // 把元素数组折叠成以空表结尾的列表
        Datum make_list(const std::vector<Datum>& elements)
        {
            Datum result = NilAccessor::nil_datum();
            for (auto it = elements.rbegin(); it != elements.rend(); ++it)
                result = Datum(new Datum_Utility::PairDatum(std::make_pair(*it, result)));
            return result;
        }


        // 把元素数组折叠成指定尾部的列表（点对用）
        Datum make_list_with_tail(const std::vector<Datum>& elements, const Datum& tail)
        {
            Datum result = tail;
            for (auto it = elements.rbegin(); it != elements.rend(); ++it)
                result = Datum(new Datum_Utility::PairDatum(std::make_pair(*it, result)));
            return result;
        }


        // 结构比较两个 datum（宏定义中模式变量的重复时用）
        bool datum_equal(const Datum& left, const Datum& right)
        {
            if (left.getType() != right.getType()) return false;
            switch (left.getType()) {
                case Datum_Type::D_Boolean:
                    return std::static_pointer_cast<Datum_Utility::BooleanDatum>(left.base)->value ==
                           std::static_pointer_cast<Datum_Utility::BooleanDatum>(right.base)->value;
                case Datum_Type::D_Integer:
                    return std::static_pointer_cast<Datum_Utility::IntegerDatum>(left.base)->value ==
                           std::static_pointer_cast<Datum_Utility::IntegerDatum>(right.base)->value;
                case Datum_Type::D_Rational:
                    return std::static_pointer_cast<Datum_Utility::RationalNumberDatum>(left.base)->value ==
                           std::static_pointer_cast<Datum_Utility::RationalNumberDatum>(right.base)->value;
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
                    return datum_equal(l->value.first, r->value.first) &&
                           datum_equal(l->value.second, r->value.second);
                }
                default:
                    return left.base == right.base;
            }
        }


        // 判断一个名字是否是模板中保持原样的关键字
        bool is_keyword(const std::string& name)
        {
            static const std::unordered_set<std::string> keywords = {
                "if", "quote", "lambda", "define", "set!", "begin",
                "let", "let*", "letrec", "cond", "and", "or", "do",
                "else", "=>", "define-syntax", "syntax-rules",
                "quasiquote", "unquote", "unquote-splicing"};
            return keywords.count(name) != 0;
        }


        // 一次模式捕获：单个语法片段或 ellipsis 收集出的序列
        struct Match {
            Datum value = NilAccessor::nil_datum();   // 默认用空表占位;
            std::vector<Match> items;
            bool is_sequence = false;  // false 单个片段，true 序列
        };


        using Bindings = std::unordered_map<std::string, Match>;  // 模式变量名到捕获值的映射

        // 一条 syntax-rules 规则
        struct MacroRule {  // 模式 模版
            Datum pattern;
            Datum templ;
        };


        // 一个用户宏：字面标识符集合与规则序列
        struct MacroDef {
            std::unordered_set<std::string> literals;
            std::vector<MacroRule> rules;
        };
    }




    struct Expander::Impl {
        std::unordered_map<std::string, MacroDef> macros;  // 用户宏表
        std::unordered_map<std::string, std::string> aliases;  // 卫生别名表
        bool definition_section = true;  // 是否还在定义区的标志（跨顶层 datum 持续）
        long long counter = 0;  // 新名计数器

        // 成员函数声明
        std::optional<Datum> expand_top_level(const Datum& datum);
        Datum expand(const Datum& datum);
        void define_macro(const Datum& datum);
        Datum expand_macro_call(const Datum& call);
        Datum expand_let(const std::vector<Datum>& elements);
        Datum expand_letrec(const std::vector<Datum>& elements);
        Datum expand_cond(const std::vector<Datum>& elements);
        Datum cond_clause(const std::vector<Datum>& clauses, size_t index);
        Datum expand_and(const std::vector<Datum>& elements);
        Datum expand_or(const std::vector<Datum>& elements);
        bool match(const Datum& pattern, const Datum& input,
                   const std::unordered_set<std::string>& literals, Bindings& bindings);
        Datum transcribe(const Datum& templ, const Bindings& bindings,
                         const std::unordered_set<std::string>& literals,
                         std::unordered_map<std::string, std::string>& renames,
                         const std::vector<int>& indices);
        int repetition_count(const Datum& subtemplate, const Bindings& bindings,
                             const std::vector<int>& indices);
        std::string fresh(const std::string& base);
    };

    // 生成一个带计数的全新名字（如 tmp%3、+%4）
    std::string Expander::Impl::fresh(const std::string& base)
    {
        return base + "%" + std::to_string(counter++);
    }

    // 展开一个顶层 datum：宏定义返回空，其余返回展开后的核心语法
    std::optional<Datum> Expander::Impl::expand_top_level(const Datum& datum)
    {
        if (datum.getType() == Datum_Type::D_Pair) {
            const auto pair = std::static_pointer_cast<Datum_Utility::PairDatum>(datum.base);
            if (is_symbol(pair->value.first)) {  // 列表头是符号
                const std::string& name = symbol_name(pair->value.first);
                if (name == "define-syntax") {
                    if (!definition_section)  // 离开定义区
                        throw SchemeException::Expander_Error(
                            "define-syntax is only allowed before the first expression");
                    define_macro(datum);
                    return std::nullopt;
                }
                if (name != "define") definition_section = false;
            } else {
                definition_section = false;
            }
        } else {
            definition_section = false;
        }
        return expand(datum);
    }

    // 递归展开表达式：派生形式改写成核心语法，宏调用按规则转写：
    // quote 直接原样返回；
    // 嵌套在表达式里的 define-syntax 报错；
    // 五个派生形式交给对应展开器；
    // 命中宏名就 expand_macro_call 转写、再递归 expand 结果
    Datum Expander::Impl::expand(const Datum& node)
    {
        if (node.getType() != Datum_Type::D_Pair) return node;
        std::vector<Datum> elements;
        if (!to_list(node, elements)) {
            const auto pair = std::static_pointer_cast<Datum_Utility::PairDatum>(node.base);
            return Datum(new Datum_Utility::PairDatum(
                std::make_pair(expand(pair->value.first), expand(pair->value.second))));
        }
        if (elements.empty()) return node;
        const Datum& head = elements[0];
        if (is_symbol(head)) {
            const std::string& name = symbol_name(head);
            if (name == "quote") return node;
            if (name == "define-syntax")
                throw SchemeException::Expander_Error(
                    "define-syntax is only allowed at top level");
            if (name == "let") return expand_let(elements);
            if (name == "letrec") return expand_letrec(elements);
            if (name == "cond") return expand_cond(elements);
            if (name == "and") return expand_and(elements);
            if (name == "or") return expand_or(elements);
            if (macros.count(name) != 0) return expand(expand_macro_call(node));
        }
        std::vector<Datum> rebuilt;
        rebuilt.reserve(elements.size());
        for (const Datum& element : elements) rebuilt.push_back(expand(element));
        return make_list(rebuilt);
    }


    // 记录一条 define-syntax：解析 syntax-rules 的字面量与规则
    void Expander::Impl::define_macro(const Datum& datum)
    {
        std::vector<Datum> elements;
        if (!to_list(datum, elements) || elements.size() != 3)
            throw SchemeException::Expander_Error("malformed define-syntax");
        if (!is_symbol(elements[1]))
            throw SchemeException::Expander_Error("macro name must be a symbol");
        const std::string name = symbol_name(elements[1]);

        std::vector<Datum> spec;
        if (!to_list(elements[2], spec) || spec.size() < 2)
            throw SchemeException::Expander_Error("malformed syntax-rules");
        if (!is_symbol(spec[0]) || symbol_name(spec[0]) != "syntax-rules")
            throw SchemeException::Expander_Error("expected syntax-rules");

        MacroDef macro;
        std::vector<Datum> literal_items;
        if (!to_list(spec[1], literal_items))
            throw SchemeException::Expander_Error("malformed literal list");
        for (const Datum& literal : literal_items) {
            if (!is_symbol(literal))
                throw SchemeException::Expander_Error("literal must be a symbol");
            macro.literals.insert(symbol_name(literal));
        }
        for (size_t i = 2; i < spec.size(); ++i) {
            std::vector<Datum> rule;
            if (!to_list(spec[i], rule) || rule.size() != 2)
                throw SchemeException::Expander_Error("malformed syntax rule");
            if (rule[0].getType() != Datum_Type::D_Pair)
                throw SchemeException::Expander_Error("rule pattern must be a list");
            macro.rules.push_back(MacroRule{rule[0], rule[1]});
        }
        macros.insert_or_assign(name, std::move(macro));
    }


    // 规则按序尝试、第一条匹配即转写；全不匹配报错
    Datum Expander::Impl::expand_macro_call(const Datum& call)
    {
        const auto call_pair = std::static_pointer_cast<Datum_Utility::PairDatum>(call.base);
        const std::string name = symbol_name(call_pair->value.first);
        const MacroDef& macro = macros.at(name);
        for (const MacroRule& rule : macro.rules) {
            Bindings bindings;
            if (match(rule.pattern, call, macro.literals, bindings)) {
                std::unordered_map<std::string, std::string> renames;
                return transcribe(rule.templ, bindings, macro.literals, renames, {});
            }
        }
        throw SchemeException::Expander_Error("no matching syntax rule for macro: " + name);
    }


    // 把一个 datum 与模式匹配，捕获模式变量
    bool Expander::Impl::match(const Datum& pattern, const Datum& input,
                               const std::unordered_set<std::string>& literals,
                               Bindings& bindings)
    {
        // 符号模式和非 Pair 模式
        if (is_symbol(pattern)) {
            const std::string& name = symbol_name(pattern);
            if (name == "_") return true;
            if (literals.count(name) != 0)
                return is_symbol(input) && symbol_name(input) == name;
            const auto found = bindings.find(name);
            if (found == bindings.end()) {
                Match capture;
                capture.value = input;
                bindings.emplace(name, std::move(capture));
                return true;
            }
            if (found->second.is_sequence) return false;
            return datum_equal(found->second.value, input);
        }
        if (pattern.getType() != Datum_Type::D_Pair)
            return datum_equal(pattern, input);

        // X ... 后续模式的处理（先于 pair 检查：ellipsis 可以匹配零个元素）
        const auto pattern_pair = std::static_pointer_cast<Datum_Utility::PairDatum>(pattern.base);
        const Datum& rest_pattern = pattern_pair->value.second;

        if (rest_pattern.getType() == Datum_Type::D_Pair) {
            const auto rest_pair = std::static_pointer_cast<Datum_Utility::PairDatum>(rest_pattern.base);
            if (is_symbol(rest_pair->value.first) && symbol_name(rest_pair->value.first) == "...") {
                const Datum& after = rest_pair->value.second;
                std::vector<Datum> items;
                Datum tail = input;
                while (tail.getType() == Datum_Type::D_Pair) {
                    const auto pair = std::static_pointer_cast<Datum_Utility::PairDatum>(tail.base);
                    items.push_back(pair->value.first);
                    tail = pair->value.second;
                }
                for (size_t count = items.size() + 1; count-- > 0;) {
                    Bindings trial = bindings;
                    bool ok = true;
                    for (size_t i = 0; i < count && ok; ++i) {
                        Bindings captured;
                        if (!match(pattern_pair->value.first, items[i], literals, captured)) {
                            ok = false;
                            break;
                        }
                        for (const auto& entry : captured) {
                            Match& slot = trial[entry.first];
                            if (!slot.is_sequence) {
                                slot.is_sequence = true;
                                slot.items.clear();
                            }
                            slot.items.push_back(entry.second);
                        }
                    }
                    if (!ok) continue;
                    std::vector<Datum> remaining_items(
                        items.begin() + static_cast<std::ptrdiff_t>(count), items.end());
                    const Datum remaining = make_list_with_tail(remaining_items, tail);
                    if (match(after, remaining, literals, trial)) {
                        bindings = std::move(trial);
                        return true;
                    }
                }
                return false;
            }
        }

        if (input.getType() != Datum_Type::D_Pair) return false;

        // 普通 pair 递归
        const auto input_pair = std::static_pointer_cast<Datum_Utility::PairDatum>(input.base);
        return match(pattern_pair->value.first, input_pair->value.first, literals, bindings) &&
               match(rest_pattern, input_pair->value.second, literals, bindings);
    }


    // 统计子模板在当前 ellipsis 深度下的重复次数
    int Expander::Impl::repetition_count(const Datum& subtemplate, const Bindings& bindings,
                                         const std::vector<int>& indices)
    {
        std::vector<std::string> names;
        std::function<void(const Datum&)> collect = [&](const Datum& node) {
            if (is_symbol(node)) {
                names.push_back(symbol_name(node));
                return;
            }
            if (node.getType() != Datum_Type::D_Pair) return;
            const auto pair = std::static_pointer_cast<Datum_Utility::PairDatum>(node.base);
            collect(pair->value.first);
            collect(pair->value.second);
        };
        collect(subtemplate);

        int count = -1;
        for (const std::string& name : names) {
            const auto bound = bindings.find(name);
            if (bound == bindings.end()) continue;
            const Match* current = &bound->second;   // 用指针下钻，避免自赋值
            bool reachable = true;
            for (const int index : indices) {
                if (!current->is_sequence ||
                    static_cast<size_t>(index) >= current->items.size()) {
                    reachable = false;
                    break;
                }
                current = &current->items[static_cast<size_t>(index)];
            }
            if (!reachable || !current->is_sequence) continue;
            const int length = static_cast<int>(current->items.size());
            if (count != -1 && count != length)
                throw SchemeException::Expander_Error("inconsistent ellipsis lengths");
            count = length;
        }
        return count < 0 ? 0 : count;
    }


    // 按模板生成展开结果：代入模式变量、重复 ellipsis、重命名模板引入的符号
    Datum Expander::Impl::transcribe(const Datum& templ, const Bindings& bindings,
                                     const std::unordered_set<std::string>& literals,
                                     std::unordered_map<std::string, std::string>& renames,
                                     const std::vector<int>& indices)
    {
        (void)literals;
        if (is_symbol(templ)) {
            const std::string& name = symbol_name(templ);
            if (name == "...")
                throw SchemeException::Expander_Error("misplaced ellipsis in template");
            const auto bound = bindings.find(name);
            if (bound != bindings.end()) {
                const Match* current = &bound->second;   // 用指针下钻，避免自赋值
                for (const int index : indices) {
                    if (!current->is_sequence ||
                        static_cast<size_t>(index) >= current->items.size())
                        throw SchemeException::Expander_Error(
                            "ellipsis depth mismatch in template");
                    current = &current->items[static_cast<size_t>(index)];
                }
                if (current->is_sequence)
                    throw SchemeException::Expander_Error(
                        "pattern variable used at wrong ellipsis depth");
                return current->value;
            }
            if (is_keyword(name)) return templ;
            const auto renamed = renames.find(name);
            if (renamed != renames.end()) return make_symbol(renamed->second);
            const std::string fresh_name = fresh(name);
            renames.emplace(name, fresh_name);
            aliases.insert_or_assign(fresh_name, name);
            return make_symbol(fresh_name);
        }
        if (templ.getType() != Datum_Type::D_Pair) return templ;

        const auto pair = std::static_pointer_cast<Datum_Utility::PairDatum>(templ.base);
        const Datum& head = pair->value.first;
        const Datum& rest = pair->value.second;

        if (rest.getType() == Datum_Type::D_Pair) {
            const auto rest_pair = std::static_pointer_cast<Datum_Utility::PairDatum>(rest.base);
            if (is_symbol(rest_pair->value.first) && symbol_name(rest_pair->value.first) == "...") {
                const Datum& after = rest_pair->value.second;
                const int count = repetition_count(head, bindings, indices);
                Datum result = transcribe(after, bindings, literals, renames, indices);
                for (int i = count - 1; i >= 0; --i) {
                    std::vector<int> next = indices;
                    next.push_back(i);
                    result = Datum(new Datum_Utility::PairDatum(std::make_pair(
                        transcribe(head, bindings, literals, renames, next), result)));
                }
                return result;
            }
        }
        return Datum(new Datum_Utility::PairDatum(std::make_pair(
            transcribe(head, bindings, literals, renames, indices),
            transcribe(rest, bindings, literals, renames, indices))));
    }


    // 把 let 改写为匿名过程调用
    // 校验（绑定表 proper、每绑定恰两元、名字是符号、组内不重名）
    Datum Expander::Impl::expand_let(const std::vector<Datum>& elements)
    {
        if (elements.size() < 3)
            throw SchemeException::Expander_Error("let requires bindings and a body");
        std::vector<Datum> binding_list;
        if (!to_list(elements[1], binding_list))
            throw SchemeException::Expander_Error("malformed let bindings");

        std::vector<std::string> names;
        std::unordered_set<std::string> seen;
        std::vector<Datum> inits;
        for (const Datum& binding : binding_list) {
            std::vector<Datum> parts;
            if (!to_list(binding, parts) || parts.size() != 2)
                throw SchemeException::Expander_Error("malformed let binding");
            if (!is_symbol(parts[0]))
                throw SchemeException::Expander_Error("let binding name must be a symbol");
            const std::string& variable = symbol_name(parts[0]);
            if (!seen.insert(variable).second)
                throw SchemeException::Expander_Error("duplicate let binding: " + variable);
            names.push_back(variable);
            inits.push_back(expand(parts[1]));
        }

        std::vector<Datum> formals;
        for (const std::string& variable : names) formals.push_back(make_symbol(variable));

        std::vector<Datum> lambda;
        lambda.push_back(make_symbol("lambda"));
        lambda.push_back(make_list(formals));
        for (size_t i = 2; i < elements.size(); ++i) lambda.push_back(expand(elements[i]));

        std::vector<Datum> call;
        call.push_back(make_list(lambda));
        for (const Datum& init : inits) call.push_back(init);
        return make_list(call);
    }
    
    
    // 把 letrec 改写为占位 let + 一串 set!
    Datum Expander::Impl::expand_letrec(const std::vector<Datum>& elements)
    {
        if (elements.size() < 3)
            throw SchemeException::Expander_Error("letrec requires bindings and a body");
        std::vector<Datum> binding_list;
        if (!to_list(elements[1], binding_list))
            throw SchemeException::Expander_Error("malformed letrec bindings");

        std::vector<std::string> names;
        std::unordered_set<std::string> seen;
        std::vector<Datum> inits;
        for (const Datum& binding : binding_list) {
            std::vector<Datum> parts;
            if (!to_list(binding, parts) || parts.size() != 2)
                throw SchemeException::Expander_Error("malformed letrec binding");
            if (!is_symbol(parts[0]))
                throw SchemeException::Expander_Error("letrec binding name must be a symbol");
            const std::string& variable = symbol_name(parts[0]);
            if (!seen.insert(variable).second)
                throw SchemeException::Expander_Error("duplicate letrec binding: " + variable);
            names.push_back(variable);
            inits.push_back(parts[1]);
        }

        std::vector<Datum> placeholders;
        for (const std::string& variable : names)
            placeholders.push_back(make_list({make_symbol(variable), make_boolean(false)}));

        std::vector<Datum> let_form;
        let_form.push_back(make_symbol("let"));
        let_form.push_back(make_list(placeholders));
        for (size_t i = 0; i < names.size(); ++i)
            let_form.push_back(make_list(
                {make_symbol("set!"), make_symbol(names[i]), inits[i]}));
        for (size_t i = 2; i < elements.size(); ++i) let_form.push_back(elements[i]);
        return expand(make_list(let_form));
    }


    // 展开 cond：逐分支改写成嵌套 if，test-only 与 => 分支保证测试只求值一次
    Datum Expander::Impl::expand_cond(const std::vector<Datum>& elements)
    {
        std::vector<Datum> clauses(elements.begin() + 1, elements.end());
        return cond_clause(clauses, 0);
    }

    // 展开第 index 条 cond 分支（递归处理剩余分支）
    Datum Expander::Impl::cond_clause(const std::vector<Datum>& clauses, size_t index)
    {
        if (index == clauses.size())
            return make_list({make_symbol("if"), make_boolean(false), make_boolean(false)});
        // else 分支
        std::vector<Datum> clause;
        if (!to_list(clauses[index], clause) || clause.empty())
            throw SchemeException::Expander_Error("malformed cond clause");
        const Datum& test = clause[0];

        if (is_symbol(test) && symbol_name(test) == "else") {
            if (index + 1 != clauses.size())
                throw SchemeException::Expander_Error("else clause must be last");
            if (clause.size() < 2)
                throw SchemeException::Expander_Error("else clause needs a body");
            std::vector<Datum> begin_form{make_symbol("begin")};
            for (size_t i = 1; i < clause.size(); ++i) begin_form.push_back(expand(clause[i]));
            return make_list(begin_form);
        }
        // => 分支
        if (clause.size() >= 2 && is_symbol(clause[1]) && symbol_name(clause[1]) == "=>") {
            if (clause.size() != 3)
                throw SchemeException::Expander_Error("=> clause needs exactly one receiver");
            const Datum tmp = make_symbol(fresh("tmp"));
            std::vector<Datum> let_form;
            let_form.push_back(make_symbol("let"));
            let_form.push_back(make_list({make_list({tmp, expand(test)})}));
            let_form.push_back(make_list({make_symbol("if"), tmp,
                make_list({expand(clause[2]), tmp}), cond_clause(clauses, index + 1)}));
            return expand(make_list(let_form));
        }
        // test-only 与普通分支
        if (clause.size() == 1) {
            const Datum tmp = make_symbol(fresh("tmp"));
            std::vector<Datum> let_form;
            let_form.push_back(make_symbol("let"));
            let_form.push_back(make_list({make_list({tmp, expand(test)})}));
            let_form.push_back(make_list({make_symbol("if"), tmp, tmp,
                                          cond_clause(clauses, index + 1)}));
            return expand(make_list(let_form));
        }

        std::vector<Datum> begin_form{make_symbol("begin")};
        for (size_t i = 1; i < clause.size(); ++i) begin_form.push_back(expand(clause[i]));
        return make_list({make_symbol("if"), expand(test), make_list(begin_form),
                          cond_clause(clauses, index + 1)});
    }


    // 展开 and：逐项改写为嵌套 if，天然短路
    Datum Expander::Impl::expand_and(const std::vector<Datum>& elements)
    {
        if (elements.size() == 1) return make_boolean(true);
        Datum result = expand(elements[elements.size() - 1]);
        for (size_t i = elements.size() - 1; i-- > 1;) {
            result = make_list({make_symbol("if"), expand(elements[i]), result,
                                make_boolean(false)});
        }
        return result;
    }


    // 展开 or：逐项改写为"先求值进临时变量、真则返回"的嵌套形式
    Datum Expander::Impl::expand_or(const std::vector<Datum>& elements)
    {
        if (elements.size() == 1) return make_boolean(false);
        Datum result = expand(elements[elements.size() - 1]);
        for (size_t i = elements.size() - 1; i-- > 1;) {
            const Datum tmp = make_symbol(fresh("tmp"));
            std::vector<Datum> if_form{make_symbol("if"), tmp, tmp, result};
            std::vector<Datum> call{
                make_list({make_symbol("lambda"), make_list({tmp}),
                           make_list(if_form)}),
                expand(elements[i])};
            result = make_list(call);
        }
        return result;
    }


    Expander::Expander() : impl_(std::make_unique<Impl>()) {}
    Expander::~Expander() = default;
    Expander::Expander(Expander&&) noexcept = default;
    Expander& Expander::operator=(Expander&&) noexcept = default;

    // 展开一个顶层 datum；宏定义本身返回空，其余返回可分析的表达式
    std::optional<Datum> Expander::expand_top_level(const Datum& datum)
    {
        return impl_->expand_top_level(datum);
    }

    // 把宏展开产生的"引入名 → 原名"别名交给分析器的编译期环境
    void Expander::register_aliases(Frame::CompileEnv& environment) const
    {
        for (const auto& entry : impl_->aliases)
            environment.add_alias(entry.first, entry.second);
    }
}