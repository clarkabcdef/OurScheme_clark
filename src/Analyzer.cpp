#include "Analyzer.h"
#include "Exception.h"

#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace AST {
    ASTNode::ASTNode(ASTNodeBase* value) : root(value) {}  // 接管裸指针所有权
    ASTNode::ASTNode(std::shared_ptr<ASTNodeBase> value) : root(std::move(value)) {}  // 接收现成共享指针、move 进成员,不加引用计数
    ASTNodeBase* ASTNode::operator->() const { return root.get(); }  // 箭头重载
    ASTNodeBase& ASTNode::operator*() const { return *root; }  // 解引用重载
    ASTNodeBase* ASTNode::get() const { return root.get(); }  //显式取裸指针
}

namespace Analyzer {
    namespace {  // 匿名命名空间
        using Datum_Utility::Datum;
        using Datum_Utility::Datum_Type;
        using Evaluator::EvalResult;

        // 判断一个值在条件位置是否视为真（只有 #f 为假）
        bool is_true(const Datum& value)
        {
            if (value.getType() != Datum_Type::D_Boolean) return true;
            return std::static_pointer_cast<Datum_Utility::BooleanDatum>(value.base)->value;
        }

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
        
        // 把 proper list 摊平成元素数组，不是 proper list 时返回 false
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
        
        // 解析函数/lambda的形参表（列表、点对或单个符号），拒绝非符号与重复形参
        bool parse_formals(const Datum& formals,
            std::vector<std::string>& parameters,
            std::optional<std::string>& rest)
        {
            if (is_symbol(formals)) {  // 单个符号
                rest = symbol_name(formals);
                return true;
            }
            std::unordered_set<std::string> seen;  // 去重集合
            Datum current = formals;  // 遍历游标
            while (current.getType() == Datum_Type::D_Pair) {
                const auto pair = std::static_pointer_cast<Datum_Utility::PairDatum>(current.base);
                if (!is_symbol(pair->value.first)) return false;  // 必须是数字和符号
                const std::string& name = symbol_name(pair->value.first);
                if (!seen.insert(name).second) return false;  // 重复返回 false
                parameters.push_back(name);
                current = pair->value.second;
            }
            if (current.getType() == Datum_Type::D_NIL) return true;  // 空表结尾
            if (!is_symbol(current)) return false;
            const std::string& name = symbol_name(current);
            if (!seen.insert(name).second) return false;
            rest = name;
            return true;  // 点对
        }

        
        class LiteralNode : public AST::ASTNodeBase {  // 字面量(以及quote)节点
            Datum value;
        public:
            explicit LiteralNode(Datum value) : value(std::move(value)) {}
            EvalResult eval(Frame::Env&, bool) const override { return EvalResult(value); }
        };


        class VariableNode : public AST::ASTNodeBase {  // 对变量的引用
            int depth;  // env深度，0是当前，1是父帧
            int index;  // 目标帧的槽位下标
        public:
            VariableNode(int depth, int index) : depth(depth), index(index) {}

            EvalResult eval(Frame::Env& env, bool) const override
            {
                return EvalResult(env.get(depth, index));
            }
        };


        class IfNode : public AST::ASTNodeBase {  // if语法
            AST::ASTNode test;
            AST::ASTNode consequent;
            std::optional<AST::ASTNode> alternative;
        public:
            IfNode(AST::ASTNode test, AST::ASTNode consequent,
                   std::optional<AST::ASTNode> alternative)
                : test(std::move(test)), consequent(std::move(consequent)),
                  alternative(std::move(alternative)) {}

            EvalResult eval(Frame::Env& env, bool tail_position) const override
            {
                if (is_true(Evaluator::evaluate(*test, env, false)))  // 不是尾位置
                    return EvalResult(Evaluator::evaluate(*consequent, env, tail_position));
                if (alternative)
                    return EvalResult(Evaluator::evaluate(**alternative, env, tail_position));  // **分别解optional和ASTNode
                return EvalResult(Datum(new Datum_Utility::VoidDatum()));
            }
        };


        class BeginNode : public AST::ASTNodeBase {
            std::vector<AST::ASTNode> expressions;
        public:
            explicit BeginNode(std::vector<AST::ASTNode> expressions)
                : expressions(std::move(expressions)) {}

            EvalResult eval(Frame::Env& env, bool tail_position) const override
            {
                Datum result(new Datum_Utility::VoidDatum());  // analyze保证非空
                for (size_t i = 0; i < expressions.size(); ++i) {
                    const bool last = i + 1 == expressions.size();
                    result = Evaluator::evaluate(*expressions[i], env, tail_position && last);
                }
                return EvalResult(result);
            }
        };


        class DefineNode : public AST::ASTNodeBase {  // define
            AST::ASTNode init;
        public:
            explicit DefineNode(AST::ASTNode init) : init(std::move(init)) {}
            // 求值初始化式后 env.add（Frame.h）追加到当前帧；返回 Void。与 CompileEnv::add（src/Frame.cpp）顺序对齐。
            EvalResult eval(Frame::Env& env, bool) const override
            {
                env.add(Evaluator::evaluate(*init, env, false));
                return EvalResult(Datum(new Datum_Utility::VoidDatum()));
            }
        };


        class SetNode : public AST::ASTNodeBase {  // set!,按地址改写旧绑定
            int depth;
            int index;
            AST::ASTNode init;  // 新值的表达式子树
        public:
            SetNode(int depth, int index, AST::ASTNode init)
                : depth(depth), index(index), init(std::move(init)) {}

            EvalResult eval(Frame::Env& env, bool) const override
            {
                env.set(depth, index, Evaluator::evaluate(*init, env, false));  // 求值后按地址改写旧绑定
                return EvalResult(Datum(new Datum_Utility::VoidDatum()));
            }
        };


        class LambdaNode : public AST::ASTNodeBase {  // lambda 闭包
            std::vector<std::string> parameters;  // 固定形参名字列表
            std::optional<std::string> rest_parameter;  // 可选的不定长剩余形参名
            std::vector<AST::ASTNode> body;
        public:
            LambdaNode(std::vector<std::string> parameters,
                       std::optional<std::string> rest_parameter,
                       std::vector<AST::ASTNode> body)
                : parameters(std::move(parameters)),
                  rest_parameter(std::move(rest_parameter)), body(std::move(body)) {}

            EvalResult eval(Frame::Env& env, bool) const override  // 创建闭包
            {
                return EvalResult(Datum(new Evaluator::ClosureProcedure(
                    parameters, rest_parameter, body, env.shared_from_this())));
            }  // 把环境转成shared_ptr
        };
        

        class CallNode : public AST::ASTNodeBase {  // 过程调用表达式
            AST::ASTNode operater;  // 操作符子节点
            std::vector<AST::ASTNode> operands;  // 参数表达式子节点列表
        public:
            CallNode(AST::ASTNode operater, std::vector<AST::ASTNode> operands)
                : operater(std::move(operater)), operands(std::move(operands)) {}

            EvalResult eval(Frame::Env& env, bool tail_position) const override
            {
                const Datum procedure = Evaluator::evaluate(*operater, env, false);
                // 得到闭包或者 primitive
                std::vector<Datum> arguments;
                arguments.reserve(operands.size());
                for (const AST::ASTNode& operand : operands)
                    arguments.push_back(Evaluator::evaluate(*operand, env, false));
                return EvalResult(Evaluator::apply(procedure, arguments, env));
            }
        };


        std::shared_ptr<AST::ASTNodeBase> analyze_node(const Datum& datum, Frame::CompileEnv& env);
        // analyze_node 声明

        // 分析一个 lambda（形参 + 过程体），在子环境里解析过程体内的名字
        std::shared_ptr<AST::ASTNodeBase> analyze_lambda(
            const Datum& formals, const std::vector<Datum>& body,
            Frame::CompileEnv& env)
        {
            std::vector<std::string> parameters;
            std::optional<std::string> rest;
            if (!parse_formals(formals, parameters, rest))  // 单符号、正规表和点对
                throw SchemeException::Analyzer_Error("malformed parameter list");
            if (body.empty())  // 过程体非空
                throw SchemeException::Analyzer_Error("procedure body is missing");

            std::vector<std::string> local_vars = parameters;
            if (rest) local_vars.push_back(*rest);

            Frame::CompileEnv child(&env, local_vars);  // 创建子编译环境
            std::vector<AST::ASTNode> analyzed;
            analyzed.reserve(body.size());
            for (const Datum& expression : body)
                analyzed.push_back(AST::ASTNode(analyze_node(expression, child)));
            return std::make_shared<LambdaNode>(std::move(parameters),
                                                std::move(rest), std::move(analyzed));
        }

        
        // 把程序语境下的 datum 分析成 AST，负责核心形式分派与形状检查
        std::shared_ptr<AST::ASTNodeBase> analyze_node(const Datum& datum,
                                                       Frame::CompileEnv& env)
        {
            // 变量 / 空表 / 字面量
            const Datum_Type type = datum.getType();

            if (type == Datum_Type::D_Symbol) {
                const std::string& name = symbol_name(datum);
                const auto address = env.resolve(name);
                if (address.first < 0)  // 查不到绑定
                    throw SchemeException::Analyzer_Error("unbound variable: " + name);
                return std::make_shared<VariableNode>(address.first, address.second);
            }

            if (type == Datum_Type::D_NIL)  // 空表 ：报错
                throw SchemeException::Analyzer_Error("empty list is not an expression");

            if (type != Datum_Type::D_Pair)  // 剩下为字面量
                return std::make_shared<LiteralNode>(datum);

            // 序对
            std::vector<Datum> elements;
            if (!to_list(datum, elements))  // 用to_list摊平，不是正规表就报错
                throw SchemeException::Analyzer_Error("improper list in expression");

            // keyword = 符号 or nullptr
            const Datum& head = elements[0];
            const std::string* keyword = is_symbol(head) ? &symbol_name(head) : nullptr;
            
            // quote
            if (keyword && *keyword == "quote") {  // 注意 keyword 要非空
                if (elements.size() != 2)  // quote 和后面的 datum ，size 为 2
                    throw SchemeException::Analyzer_Error("quote expects exactly one datum");
                return std::make_shared<LiteralNode>(elements[1]);
            }

            // if
            if (keyword && *keyword == "if") {
                if (elements.size() < 3 || elements.size() > 4)
                    throw SchemeException::Analyzer_Error("if expects two or three operands");
                AST::ASTNode test(analyze_node(elements[1], env));
                AST::ASTNode consequent(analyze_node(elements[2], env));
                if (elements.size() == 4) {
                    return std::make_shared<IfNode>(
                        std::move(test), std::move(consequent),
                        AST::ASTNode(analyze_node(elements[3], env)));
                }
                return std::make_shared<IfNode>(std::move(test),
                                                std::move(consequent), std::nullopt);
            }

            // begin
            if (keyword && *keyword == "begin") {
                if (elements.size() < 2)
                    throw SchemeException::Analyzer_Error(
                        "begin expects at least one expression");
                std::vector<AST::ASTNode> expressions;
                for (size_t i = 1; i < elements.size(); ++i)
                    expressions.emplace_back(analyze_node(elements[i], env));
                return std::make_shared<BeginNode>(std::move(expressions));
            }

            // define
            if (keyword && *keyword == "define") {
                if (!env.is_global())  // 只许顶层 define
                    throw SchemeException::Analyzer_Error("define is only allowed at top level");
                if (elements.size() < 2)  // define 至少要有名字
                    throw SchemeException::Analyzer_Error("malformed define");

                std::string name;
                bool procedure_form = false;
                Datum formals = Datum_Utility::NilAccessor::nil_datum();
                std::vector<Datum> body;
                Datum value_expression = Datum_Utility::NilAccessor::nil_datum();

                if (is_symbol(elements[1])) {  // 变量定义 (define x expr)
                    if (elements.size() != 3)
                        throw SchemeException::Analyzer_Error(
                            "define expects a name and one value");
                    name = symbol_name(elements[1]);
                    value_expression = elements[2];
                } else if (elements[1].getType() == Datum_Type::D_Pair) {  // 函数定义简写(define (name x) body...)
                    const auto signature =
                        std::static_pointer_cast<Datum_Utility::PairDatum>(elements[1].base);
                    if (!is_symbol(signature->value.first))  // 函数名
                        throw SchemeException::Analyzer_Error("malformed define target");
                    name = symbol_name(signature->value.first);
                    if (elements.size() < 3)
                        throw SchemeException::Analyzer_Error("procedure body is missing");
                    procedure_form = true;
                    formals = signature->value.second;  // 形参表
                    body.assign(elements.begin() + 2, elements.end());
                } else {
                    throw SchemeException::Analyzer_Error("malformed define target");
                }

                for (const std::string& existing : env.local_vars)  // 重复检查
                    if (existing == name)
                        throw SchemeException::Analyzer_Error("duplicate definition: " + name);

                env.add(name);
                std::shared_ptr<AST::ASTNodeBase> init;  // 不重复但是定义失败
                try {
                    init = procedure_form ? analyze_lambda(formals, body, env)
                                          : analyze_node(value_expression, env);
                } catch (...) {
                    env.remove_last();
                    throw;
                }
                return std::make_shared<DefineNode>(AST::ASTNode(init));
            }

            // set!
            if (keyword && *keyword == "set!") {
                if (elements.size() != 3)
                    throw SchemeException::Analyzer_Error(
                        "set! expects a variable and one value");
                if (!is_symbol(elements[1]))  // 必须是变量名符号
                    throw SchemeException::Analyzer_Error("set! target must be a variable");
                // 查找已有绑定地址
                const std::string& name = symbol_name(elements[1]);
                const auto address = env.resolve(name);
                if (address.first < 0)
                    throw SchemeException::Analyzer_Error("set! of unbound variable: " + name);
                AST::ASTNode value(analyze_node(elements[2], env));  // 递归分析右侧值表达式
                return std::make_shared<SetNode>(address.first, address.second, std::move(value));
            }

            if (keyword && *keyword == "lambda") {
                if (elements.size() < 3)
                    throw SchemeException::Analyzer_Error(
                        "lambda expects a parameter list and a body");
                const std::vector<Datum> body(elements.begin() + 2, elements.end());  // 取出函数体
                return analyze_lambda(elements[1], body, env);
            }

            // 最后走普通调用
            AST::ASTNode operater(analyze_node(elements[0], env));
            std::vector<AST::ASTNode> operands;
            operands.reserve(elements.size() - 1);
            for (size_t i = 1; i < elements.size(); ++i)
                operands.emplace_back(analyze_node(elements[i], env));
            return std::make_shared<CallNode>(std::move(operater), std::move(operands));
        }
    }



    AST::ASTNode analyze(const Datum_Utility::Datum& datum, Frame::CompileEnv& env)
    {
        // TODO Analyzer: design the AST and analyze the core language.
        return AST::ASTNode(analyze_node(datum, env));
    }
}
