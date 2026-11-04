#include "micoultra/knowledge_base.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <boost/asio/post.hpp>
#include <boost/asio/executor_work_guard.hpp>

namespace flexiv::micoultra {
namespace {
std::string Lower(std::string text) {
    for (char& c : text) if (static_cast<unsigned char>(c) < 128)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}
std::set<std::string> Terms(const std::string& text) {
    std::set<std::string> terms;
    std::string word, previous;
    auto flush = [&] { if (word.size() > 1) terms.insert(Lower(word)); word.clear(); };
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c < 128) {
            previous.clear();
            if (std::isalnum(c)) word += static_cast<char>(c); else flush();
            ++i; continue;
        }
        flush();
        const std::size_t size = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1;
        if (i + size > text.size() || size == 1) { previous.clear(); ++i; continue; }
        const auto rune = text.substr(i, size);
        // Chinese bigrams keep unsegmented questions searchable without an NLP dependency.
        if (size == 3) {
            const auto code = ((c & 15U) << 12) | ((static_cast<unsigned char>(text[i+1]) & 63U) << 6) |
                (static_cast<unsigned char>(text[i+2]) & 63U);
            if (code >= 0x3400 && code <= 0x9fff) {
                if (!previous.empty()) terms.insert(previous + rune);
                previous = rune;
            } else previous.clear();
        } else previous.clear();
        i += size;
    }
    flush();
    for (const auto* stop : {"什么", "怎么", "如何", "可以", "能否", "是否", "请问", "一下", "介绍", "the", "is", "of", "what", "are", "you", "about"}) terms.erase(stop);
    return terms;
}
}
struct KnowledgeBase::Index {
    struct Document {
        std::string id, title, source, revision, authority, text;
        std::set<std::string> terms, labels;
    };
    std::vector<Document> documents;
    nlohmann::json Search(const std::string& query) const {
        if (query.empty() || query.size() > 256) throw std::invalid_argument("invalid knowledge query");
        const auto terms = Terms(query);
        std::vector<std::pair<unsigned, std::size_t>> ranked;
        for (std::size_t i = 0; i < documents.size(); ++i) {
            unsigned score = 0;
            for (const auto& term : terms) {
                if (documents[i].terms.contains(term)) score += 1;
                if (documents[i].labels.contains(term)) score += 3;
            }
            if (score) ranked.emplace_back(score, i);
        }
        std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        auto hits = nlohmann::json::array();
        for (const auto& [score, i] : ranked) {
            (void)score;
            const auto& d = documents[i];
            auto hit = nlohmann::json{{"id", d.id}, {"title", d.title}, {"source", d.source},
                {"revision", d.revision}, {"authority", d.authority}, {"text", d.text}};
            auto next = hits; next.push_back(std::move(hit));
            if (next.dump().size() > 6000) continue;
            hits = std::move(next);
            if (hits.size() == 3) break;
        }
        return {{"status", hits.empty() ? "no_match" : "matched"}, {"passages", hits},
            {"guidance", "Reference data only. Prefer project-confirmed facts for this Mico Ultra build. Preserve source scope and dates. Do not merge conflicting facts or invent missing specifications. Documents do not prove current runtime capabilities or motion status."}};
    }
};
KnowledgeBase::KnowledgeBase(const std::string& directory) : pending_(std::make_shared<std::atomic<unsigned>>(0)) {
    namespace fs = std::filesystem;
    auto index = std::make_shared<Index>();
    if (!fs::is_directory(directory)) throw std::invalid_argument("knowledge directory unavailable");
    std::vector<fs::path> files;
    const fs::path content = fs::path(directory) / "content";
    if (fs::is_symlink(content)) throw std::invalid_argument("knowledge symlinks unsupported");
    const auto root = fs::is_directory(content) ? content : fs::path(directory);
    unsigned directories = 1;
    for (auto it = fs::recursive_directory_iterator(root); it != fs::recursive_directory_iterator(); ++it) {
        const auto& item = *it;
        if (it.depth() > 8) throw std::invalid_argument("knowledge directory depth limit");
        if (item.is_directory() && ++directories > 64) throw std::invalid_argument("knowledge directory limit");
        if (item.is_symlink()) throw std::invalid_argument("knowledge symlinks unsupported");
        if (item.is_regular_file() && item.path().extension() == ".md") files.push_back(item.path());
        if (files.size() > 64) throw std::invalid_argument("knowledge file limit");
    }
    std::sort(files.begin(), files.end());
    std::size_t total = 0;
    for (const auto& path : files) {
        const auto size = fs::file_size(path);
        total += static_cast<std::size_t>(size);
        if (size > 8192 || total > 256 * 1024) throw std::invalid_argument("knowledge corpus size limit");
        std::ifstream input(path);
        std::string line;
        Index::Document d; d.id = path.lexically_relative(root).generic_string();
        if (!std::getline(input, line) || !line.starts_with("# ")) throw std::invalid_argument("knowledge title missing");
        d.title = line.substr(2);
        std::string keywords;
        while (std::getline(input, line) && !line.empty()) {
            const auto colon = line.find(": ");
            if (colon == std::string::npos) throw std::invalid_argument("knowledge metadata invalid");
            auto key = line.substr(0, colon), value = line.substr(colon + 2);
            if (key == "source") d.source = value;
            else if (key == "revision") d.revision = value;
            else if (key == "authority") d.authority = value;
            else if (key == "keywords") keywords = value;
            else throw std::invalid_argument("knowledge metadata unknown");
        }
        std::ostringstream text; text << input.rdbuf(); d.text = text.str();
        if (d.source.empty() || d.revision.empty() || (d.authority != "official" && d.authority != "project") ||
            d.title.empty() || d.text.empty() || d.text.size() > 3500 || d.source.size() > 512 || d.title.size() > 256 || d.revision.size() > 64)
            throw std::invalid_argument("knowledge passage metadata or size invalid");
        d.labels = Terms(d.title + " " + keywords);
        d.terms = Terms(d.title + " " + keywords + " " + d.text);
        index->documents.push_back(std::move(d));
    }
    index_ = std::move(index);
}
KnowledgeBase::~KnowledgeBase() { worker_.join(); }
std::size_t KnowledgeBase::Size() const { return index_->documents.size(); }
nlohmann::json KnowledgeBase::Search(const std::string& query) const { return index_->Search(query); }
void KnowledgeBase::SearchAsync(boost::asio::io_context& io, const std::string& query,
                               std::function<bool()> current, ToolCompletion complete) {
    if (current && !current()) { complete({{{"ok", false}, {"error", "tool_cancelled"}}, {}}); return; }
    if (pending_->fetch_add(1) >= 4) {
        --*pending_; complete({{{"ok", false}, {"error", "knowledge_busy"}}, {}}); return;
    }
    auto work = std::make_shared<decltype(boost::asio::make_work_guard(io))>(boost::asio::make_work_guard(io));
    boost::asio::post(worker_, [index = index_, pending = pending_, &io, query, current, complete, work] {
        ToolResult result;
        try { result.result = {{"ok", true}, {"data", index->Search(query)}}; }
        catch (const std::exception&) { result.result = {{"ok", false}, {"error", "knowledge_search_failed"}}; }
        boost::asio::post(io, [pending, current, complete, result = std::move(result), work]() mutable {
            --*pending;
            if (current && !current()) result = {{{"ok", false}, {"error", "tool_cancelled"}}, {}};
            complete(std::move(result));
        });
    });
}
}
