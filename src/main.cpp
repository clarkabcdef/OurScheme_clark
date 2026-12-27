#include "Analyzer.h"
#include "Evaluator.h"
#include "Exception.h"
#include "Frame.h"
#include "Reader.h"
#include "Expander.h"

#include <iostream>
#include <cctype>  // std::isspace
#include <memory>  // std::shared_ptr
#include <unistd.h>  // isatty
int main()
{
    // Bonus: A（proper tail recursion）+ D（git 历史组织）

    
    // 准备编译期与运行时的全局环境
    Frame::CompileEnv compile_environment;
    std::shared_ptr<Frame::Env> environment;
    try {
        environment = Evaluator::make_global_environment(compile_environment);
    } catch (const std::exception& error) {
        std::cerr << "startup error: " << error.what() << '\n';
        return 1;
    }


    // 标准输入连着终端时才打印提示符（管道/重定向模式保持纯输出）
    const bool interactive = isatty(STDIN_FILENO) != 0;

    Expander::Expander expander; 

    Reader::CharStream input(std::cin);  // 包装为 Reader 的字符流

    while (true) {
        if (interactive) {
            std::cout << "scheme> " << std::flush;
        }

        // 跳过空白和注释；遇到输入结束（EOF）正常退出
        while (true) {
            const int c = input.peek();
            if (c == -1) return 0;
            if (std::isspace(static_cast<unsigned char>(c))) {
                input.get();
                continue;
            }
            if (c == ';') {
                while (true) {
                    const int d = input.get();
                    if (d == -1 || d == '\n') break;
                }
                continue;
            }
            break;
        }

        try {
            const Datum_Utility::Datum datum = Reader::read_datum(input);
            const auto expanded = expander.expand_top_level(datum);
            if (!expanded) continue;                          // 宏定义本身不分析、不打印
            expander.register_aliases(compile_environment);
            const AST::ASTNode ast = Analyzer::analyze(*expanded, compile_environment);
            const Datum_Utility::Datum value =
                Evaluator::evaluate(*ast, *environment, true);
            if (value.getType() != Datum_Utility::Datum_Type::D_Void) {
                value.base->write(std::cout);
                std::cout << '\n';
            }
        } catch (const std::exception& error) {
            std::cerr << "error: " << error.what() << '\n';
        }
    }
}

