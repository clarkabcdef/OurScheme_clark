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
            int depth;
            int index;
        public:
            VariableNode(int depth, int index) : depth(depth), index(index) {}

            EvalResult eval(Frame::Env& env, bool) const override
            {
                return EvalResult(env.get(depth, index));
            }
        };


        class IfNode : public AST::ASTNodeBase {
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
                if (is_true(Evaluator::evaluate(*test, env, false)))
                    return EvalResult(Evaluator::evaluate(*consequent, env, tail_position));
                if (alternative)
                    return EvalResult(Evaluator::evaluate(**alternative, env, tail_position));
                return EvalResult(Datum(new Datum_Utility::VoidDatum()));
            }
        };




        
    AST::ASTNode analyze(const Datum_Utility::Datum&, Frame::CompileEnv&)
    {
        // TODO Analyzer: design the AST and analyze the core language.
        throw SchemeException::Analyzer_Error("Analyzer implementation is incomplete");
    }
}
