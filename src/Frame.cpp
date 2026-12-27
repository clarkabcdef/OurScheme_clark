#include "Frame.h"
#include "Exception.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace Frame {
    namespace {
        int depth_to_root(const CompileEnv* environment)  // 从当前环境数到根共有几层
        {
            int depth = 0;
            while (environment->parent) {
                environment = environment->parent;
                ++depth;
            }
            return depth;
        }
    }

    CompileEnv::CompileEnv() : parent(nullptr) {}

    CompileEnv::CompileEnv(CompileEnv* parent, const std::vector<std::string>& local)
        : parent(parent), local_vars(local) {}

    std::pair<int, int> CompileEnv::resolve(const std::string& name) const
    {  // 从当前帧出发逐层向上找位置
        int depth = 0;
        const CompileEnv* environment = this;
        while (environment) {
            const auto found = std::find(environment->local_vars.begin(),
                                         environment->local_vars.end(), name);
            if (found != environment->local_vars.end())
                return {depth, static_cast<int>(found - environment->local_vars.begin())};
            environment = environment->parent;
            ++depth;
        }

        // 宏别名表 ：当正常查找找不到时
        const int root_depth = depth_to_root(this);
        const CompileEnv* root = this;
        while (root->parent) root = root->parent;
        const auto alias = root->introduced_aliases.find(name);
        if (alias != root->introduced_aliases.end()) {
            const auto found = std::find(root->local_vars.begin(), root->local_vars.end(),
                                         alias->second);
            if (found != root->local_vars.end())
                return {root_depth, static_cast<int>(found - root->local_vars.begin())};
        }
        return {-1, -1};
    }

    std::pair<int, int> CompileEnv::add(const std::string& name)
    {
        const int index = static_cast<int>(local_vars.size());
        local_vars.push_back(name);
        return {0, index};
    }

    void CompileEnv::remove_last()  // define 失败时的回滚
    {
        if (local_vars.empty())
            throw std::logic_error("Cannot remove an empty compile-time frame");
        local_vars.pop_back();
    }

    bool CompileEnv::is_global() const
    {
        return parent == nullptr;
    }

    void CompileEnv::add_alias(const std::string& introduced, const std::string& original)
    {
        CompileEnv* root = this;
        while (root->parent) root = root->parent;  // 走到根
        root->introduced_aliases.insert_or_assign(introduced, original);
    }

    // 构造一个运行时帧，父环境为传入的外层环境
    Env::Env(std::shared_ptr<Env> enclosing)
        : parent(std::move(enclosing)) {}

    // 按词法地址（深度、槽位）取值
    Datum_Utility::Datum Env::get(int depth, int index) const
    {
        const Env* environment = this;
        for (int level = 0; level < depth; ++level) {
            if (!environment->parent)  // depth 不够
                throw SchemeException::Evaluator_Error("invalid lexical address");
            environment = environment->parent.get();
        }
        if (index < 0 || static_cast<size_t>(index) >= environment->slots.size())  // 槽位下标越界
            throw SchemeException::Evaluator_Error("invalid lexical address");
        return environment->slots[static_cast<size_t>(index)];
    }

    // 按词法地址（深度、槽位）改写绑定
    void Env::set(int depth, int index, Datum_Utility::Datum value)
    {
        Env* environment = this;
        for (int level = 0; level < depth; ++level) {
            if (!environment->parent)
                throw SchemeException::Evaluator_Error("invalid lexical address");
            environment = environment->parent.get();
        }
        if (index < 0 || static_cast<size_t>(index) >= environment->slots.size())
            throw SchemeException::Evaluator_Error("invalid lexical address");
        environment->slots[static_cast<size_t>(index)] = std::move(value);
    }

    // 在当前帧末尾追加一个绑定
    void Env::add(Datum_Utility::Datum value)
    {
        slots.push_back(std::move(value));
    }
}
