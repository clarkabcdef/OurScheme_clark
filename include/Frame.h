#ifndef SCHEME_PRO_FRAME_H
#define SCHEME_PRO_FRAME_H

#include "Datum.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Frame {  // 编译期和运行时的环境帧
    struct CompileEnv {
        CompileEnv* parent;  // 父指针，裸指针。指向 外层作用域 的编译环境
        std::vector<std::string> local_vars;  // 名字槽位表
        std::unordered_map<std::string, std::string> introduced_aliases;  // 宏卫生用的别名表

        CompileEnv();  // 建全局环境
        CompileEnv(CompileEnv*, const std::vector<std::string>&);  // 传入父环境与初始槽位表的构造
        std::pair<int, int> resolve(const std::string&) const;  // 查询（深度，槽位）
        std::pair<int, int> add(const std::string&);  // 登记新名字，追加值 local_vars 末尾，返回其地址
        void remove_last();  // define 失败的回滚函数
        bool is_global() const;  // 判断是否是全局环境
        void add_alias(const std::string&, const std::string&);  // 存上面的宏的 map
    };

    struct Env : std::enable_shared_from_this<Env> {
        std::vector<Datum_Utility::Datum> slots;  // 当前帧的运行时槽位表
        std::shared_ptr<Env> parent;  // 闭包长期生存

        explicit Env(std::shared_ptr<Env> = {});
        Datum_Utility::Datum get(int depth, int index) const;
        void set(int depth, int index, Datum_Utility::Datum);
        void add(Datum_Utility::Datum);
    };
}

#endif
