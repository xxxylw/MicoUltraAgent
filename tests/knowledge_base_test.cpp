#include "micoultra/knowledge_base.hpp"
#include "micoultra/tool_context.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <unistd.h>
using namespace flexiv::micoultra;
void Check(bool value) { if (!value) throw std::runtime_error("knowledge check failed"); }
int main(int argc, char** argv) {
    if (argc < 2) return 1;
    KnowledgeBase kb(argv[1]);
    if (argc > 2) { std::cout << kb.Search(argv[2]).dump(2) << '\n'; return 0; }
    Check(kb.Size() >= 5);
    auto company = kb.Search("非夕是什么公司");
    Check(company.at("status") == "matched");
    Check(company.at("passages")[0].at("source") == "非夕官方公司介绍");
    Check(company.dump().find("2016") != std::string::npos);
    Check(kb.Search("ENLIGHT arm").dump().find("752") != std::string::npos);
    auto robot = kb.Search("Mico Ultra 双臂轮式结构");
    Check(robot.at("passages")[0].at("authority") == "project");
    Check(robot.dump().find("两只 Enlight") != std::string::npos);
    Check(robot.at("passages").size() <= 3);
    Check(robot.dump().size() <= 7000);
    Check(kb.Search("Mico Ultra 续航载重").dump().find("尚未确认") != std::string::npos);
    Check(kb.Search("木星卫星轨道周期").at("status") == "no_match");
    Check(kb.Search("今天天气如何").at("passages").empty());

    boost::asio::io_context io;
    ToolContext context;
    context.current = [] { return true; };
    context.search_knowledge = [&](const auto& query, ToolCompletion done) { kb.SearchAsync(io, query, context.current, std::move(done)); };
    bool completed = false;
    ExecuteTool({"search_knowledge"}, "search_knowledge", R"({"query":"非夕公司"})", context, [&](auto result) {
        Check(result.result.at("ok")); Check(result.result.at("data").at("status") == "matched"); completed = true;
    });
    io.run(); Check(completed);
    for (auto args : {R"({"query":" "})", R"({"query":1})", R"({"query":"非夕","path":"/etc/passwd"})"})
        ExecuteTool({"search_knowledge"}, "search_knowledge", args, context, [](auto r) { Check(r.result.at("error") == "invalid_arguments"); });
    Check(AvailableTools({"search_knowledge"}, ToolContext{}).empty());

    io.restart();
    bool valid = true;
    unsigned cancelled = 0, busy = 0;
    for (int i = 0; i < 5; ++i)
        kb.SearchAsync(io, "非夕", [&] { return valid; }, [&](auto r) {
            if (r.result.value("error", "") == "tool_cancelled") ++cancelled;
            if (r.result.value("error", "") == "knowledge_busy") ++busy;
        });
    valid = false;
    io.run(); Check(cancelled == 4 && busy == 1);

    auto folder = std::filesystem::temp_directory_path() / ("mico-knowledge-" + std::to_string(getpid()));
    std::filesystem::create_directory(folder);
    struct Cleanup { std::filesystem::path path; ~Cleanup() { std::filesystem::remove_all(path); } } cleanup{folder};
    for (const auto& [name, text] : {std::pair{"a.md", "测试载重是 3kg。"}, {"b.md", "测试载重是 4kg。"}}) {
        std::ofstream file(folder / name);
        file << "# 冲突测试\nsource: project:test\nrevision: fixture\nauthority: project\nkeywords: 测试载重\n\n" << text;
    }
    KnowledgeBase conflict(folder.string());
    Check(conflict.Search("测试载重").at("passages").size() == 2);
    std::filesystem::create_directories(folder / "nested");
    std::filesystem::copy_file(folder / "a.md", folder / "nested/a.md");
    KnowledgeBase nested(folder.string());
    Check(nested.Size() == 3);
    Check(nested.Search("测试载重").dump().find("nested/a.md") != std::string::npos);
    std::filesystem::create_directory_symlink(folder / "nested", folder / "linked-dir");
    bool directory_rejected = false;
    try { KnowledgeBase invalid(folder.string()); } catch (const std::exception&) { directory_rejected = true; }
    Check(directory_rejected);
    std::filesystem::remove(folder / "linked-dir");
    std::ofstream(folder / "bad.md") << "# Missing metadata\n\ntext";
    bool rejected = false;
    try { KnowledgeBase invalid(folder.string()); } catch (const std::exception&) { rejected = true; }
    Check(rejected);
    std::filesystem::remove(folder / "bad.md");
    std::filesystem::create_symlink(folder / "a.md", folder / "linked.md");
    rejected = false;
    try { KnowledgeBase invalid(folder.string()); } catch (const std::exception&) { rejected = true; }
    Check(rejected);
    std::filesystem::remove(folder / "linked.md");
    std::ofstream(folder / "oversize.md") << std::string(8193, 'x');
    rejected = false;
    try { KnowledgeBase invalid(folder.string()); } catch (const std::exception&) { rejected = true; }
    Check(rejected);
    std::filesystem::create_directories(folder / "content/project");
    std::filesystem::copy_file(folder / "a.md", folder / "content/project/a.md");
    std::ofstream(folder / "README.md") << "# Maintenance only\n";
    KnowledgeBase structured(folder.string());
    Check(structured.Size() == 1);
    Check(structured.Search("测试载重").at("passages")[0].at("id") == "project/a.md");
}
