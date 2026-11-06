#include "micoultra/agent_runtime.hpp"
#include "micoultra/tool_context.hpp"
#include "weather.hpp"
#include "micoultra/knowledge_base.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <openssl/evp.h>
#include <boost/uuid/random_generator.hpp>
#include <boost/uuid/uuid_io.hpp>

namespace flexiv::micoultra {
namespace {
bool HanAt(const std::string& text, std::size_t pos) {
    if (pos + 2 >= text.size()) return false;
    const auto a = static_cast<unsigned char>(text[pos]);
    const auto b = static_cast<unsigned char>(text[pos + 1]);
    const auto c = static_cast<unsigned char>(text[pos + 2]);
    if ((a & 0xf0) != 0xe0 || (b & 0xc0) != 0x80 || (c & 0xc0) != 0x80) return false;
    const auto code = ((a & 0x0fU) << 12) | ((b & 0x3fU) << 6) | (c & 0x3fU);
    return (code >= 0x3400 && code <= 0x9fff) || (code >= 0xf900 && code <= 0xfaff);
}
std::string SpeechText(const std::string& text) {
    std::string result;
    for (std::size_t i = 0; i < text.size();) {
        if (text[i] != ' ' && text[i] != '\t') { result += text[i++]; continue; }
        auto end = i;
        while (end < text.size() && (text[end] == ' ' || text[end] == '\t')) ++end;
        auto previous = i == 0 ? 0 : i - 1;
        while (previous > 0 && (static_cast<unsigned char>(text[previous]) & 0xc0) == 0x80) --previous;
        // Trim sentence edges and gaps beside Han characters; keep English word boundaries.
        const bool remove = i == 0 || end == text.size() ||
            HanAt(text, previous) || HanAt(text, end);
        if (!remove) result.append(text, i, end - i);
        i = end;
    }
    return result;
}
bool Structured(const std::string& text) {
    return text.find_first_of("<>{}`") != std::string::npos || text.find("function=") != std::string::npos;
}
std::string Normalize(std::string text) {
    for (const auto& mark : {"，", "。", "！", "？", "、", "：", "；", "“", "”"}) {
        std::size_t pos;
        while ((pos = text.find(mark)) != std::string::npos) text.erase(pos, std::string(mark).size());
    }
    std::string result;
    for (unsigned char c : text) {
        if (c < 128 && (std::isspace(c) || std::ispunct(c))) continue;
        result += static_cast<char>(c < 128 ? std::tolower(c) : c);
    }
    return result;
}
}

AgentRuntime::AgentRuntime(boost::asio::io_context& io, const Config& config, AiuiClient& board,
                           ModelClient& model, Sink sink, RobotExecutor* robot, KnowledgeBase* knowledge, std::function<void(Presentation)> display)
    : display_(std::move(display)), io_(io), config_(config), board_(board), model_(model), sink_(std::move(sink)), robot_(robot), knowledge_(knowledge),
      wake_timer_(io), playback_timer_(io), turn_timer_(io), recovery_timer_(io), recovery_query_timer_(io), context_(config) {}

bool AgentRuntime::Wake(const std::string& text) const {
    const auto normalized = Normalize(text), name = Normalize(config_.agent_name);
    if (name.empty()) return false;
    auto names = config_.wake_aliases;
    names.push_back(name);
    for (const auto& candidate : names) {
        const auto alias = Normalize(candidate);
        if (alias.empty()) continue;
        for (const auto& prefix : {"你好", "hi", "hello"})
            if (normalized.find(std::string(prefix) + alias) != std::string::npos) return true;
    }
    return false;
}

void AgentRuntime::Emit(const std::string& phase, const std::string& reason) {
    phase_ = phase;
    UpdatePresentation(reason);
    sink_("agent.state", {{"turn_id", turn_}, {"phase", phase}, {"reason", reason},
        {"name", config_.agent_name}, {"wake_aliases", config_.wake_aliases}, {"enabled", config_.llm_enabled},
        {"model", config_.llm_model}, {"model_generating", generating_}, {"greeting", greeting_},
        {"playback", idle_ ? "idle" : submitted_ ? (began_ ? "playing" : "pending") : "unknown"},
        {"requires_idle_confirmation", fence_ && !AutoRecovery()}, {"playback_recovery", recovery_stage_},
        {"queued_sentences", queue_.size()}, {"wake_timeout_ms", config_.wake_timeout_ms}});
}

void AgentRuntime::UpdatePresentation(const std::string& reason) {
    std::string state = "idle";
    if (!connected_ || fence_ || phase_ == "error" || task_presentation_ == "error") state = "error";
    else if (task_presentation_ == "working") state = "working";
    else if (submitted_ && began_) state = "speaking";
    else if (generating_ || done_ || !queue_.empty() || submitted_) state = "thinking";
    else if (waiting_) state = "listening";
    Presentation value{state, !connected_ ? "control_unavailable" : fence_ ? "playback_unknown" : reason.substr(0, 128), std::to_string(turn_)};
    sink_("presentation.state", {{"state", value.state}, {"reason", value.reason}, {"turn_id", value.turn_id}});
    if (display_) display_(std::move(value));
}

void AgentRuntime::Cancel(bool stop_audio) {
    if (generating_ || done_ || submitted_ || !answer_.empty()) {
        sink_("model.cancelled", {{"turn_id", turn_}, {"text", answer_}});
    }
    context_.Finish(turn_, "", false);
    tool_lifetime_.reset(); tool_batch_.reset();
    ++turn_;
    waiting_ = generating_ = done_ = greeting_ = false;
    end_after_playback_ = false;
    pending_motion_.reset(); pending_robot_notice_ = nullptr;
    wake_timer_.cancel(); playback_timer_.cancel(); turn_timer_.cancel(); ++play_serial_;
    model_.Cancel(); queue_.clear(); buffer_.clear(); answer_.clear(); question_.clear();
    exchanges_.clear(); draft_.clear(); question_frame_.reset();
    // No wire request ID is available on EVENT_TTS. A cancelled playback cannot safely unlock a later turn.
    if (stop_audio && (submitted_ || !idle_)) {
        idle_ = false; fence_ = true;
        if (connected_) {
            try { board_.StopSpeech(); } catch (const std::exception&) {}
        }
    }
    submitted_ = began_ = false; replace_next_ = false;
}

void AgentRuntime::CancelForReply() {
    const bool replace = submitted_ || replace_next_;
    Cancel(true);
    if (replace && connected_) { replace_next_ = true; fence_ = false; }
}

void AgentRuntime::WaitForQuestion(const std::string& reason) {
    waiting_ = true;
    Emit("listening", reason);
    const auto turn = turn_;
    wake_timer_.expires_after(std::chrono::milliseconds(config_.wake_timeout_ms));
    wake_timer_.async_wait([this, turn](const boost::system::error_code& e) {
        if (!e && !stopped_ && turn == turn_ && waiting_) {
            waiting_ = false; Emit("idle", "wake_timeout");
        }
    });
}

void AgentRuntime::OnAsr(const AsrResult& event, std::shared_ptr<const ImageFrame> image) {
    if (stopped_ || !config_.llm_enabled || !connected_ || event.epoch != epoch_ || !event.final || event.text.empty()) return;
    if (AutoRecovery() && fence_) return;
    const auto input = [&](const char* kind) {
        sink_("agent.input", {{"epoch", event.epoch}, {"session_id", event.session_id},
            {"stream_id", event.stream_id}, {"text", event.text}, {"kind", kind}, {"turn_id", turn_}});
    };
    if (Wake(event.text)) {
        const bool interrupted = generating_ || done_ || submitted_ || !queue_.empty();
        // A new start replaces board audio; no stop-completed event is required.
        CancelForReply();
        input(interrupted ? "interrupt" : "wake");
        StartModel("你好，" + config_.agent_name + "。", true);
        return;
    }
    const auto normalized = Normalize(event.text);
    if (robot_ && (normalized == "停止机器人" || normalized == "停止任务")) {
        input("robot_stop");
        pending_motion_.reset();
        const auto result = robot_->RequestStop();
        CancelForReply();
        last_motion_result_ = result;
        StartModel(event.text, false, {}, true);
        return;
    }
    if (!waiting_) { input(generating_ || done_ || submitted_ ? "ignored_busy" : "ignored_asleep"); return; }
    if (robot_ && pending_motion_ && (normalized == "确认" || normalized == "确认执行" || normalized == "是的" || normalized == "执行" || normalized == "取消")) {
        input(normalized == "取消" ? "robot_cancel" : "robot_confirm");
        const auto pending = *pending_motion_;
        pending_motion_.reset();
        if (normalized == "取消") last_motion_result_ = {{"ok", true}, {"state", "confirmation_cancelled"}};
        else if (pending.control_epoch != epoch_ || std::chrono::steady_clock::now() >= pending.expires)
            last_motion_result_ = {{"ok", false}, {"error", "confirmation_expired"}};
        else {
            last_motion_result_ = robot_->Submit(pending.request);
            if (last_motion_result_.value("ok", false)) watched_task_ = pending.request.task_id;
        }
        sink_("robot.confirmation", {{"result", last_motion_result_}});
        StartModel(event.text, false, {}, true);
        return;
    }
    pending_motion_.reset();
    input("question");
    StartModel(event.text, false, std::move(image));
}

void AgentRuntime::StartModel(const std::string& question, bool greeting, std::shared_ptr<const ImageFrame> image, bool robot_reply) {
    tool_lifetime_.reset(); tool_batch_.reset();
    ++turn_;
    waiting_ = false; wake_timer_.cancel();
    greeting_ = greeting; robot_reply_ = robot_reply;
    if (!robot_reply) last_motion_result_ = nullptr;
    end_after_playback_ = false;
    question_ = question; answer_.clear(); buffer_.clear();
    tool_lifetime_ = std::make_shared<int>(0);
    generating_ = true; done_ = false;
    Emit("thinking", "model_requested");
    tool_calls_ = steps_ = tool_rounds_ = 0;
    tool_notice_ = repaired_ = false;
    exchanges_ = nlohmann::json::array();
    const auto turn = turn_;
    turn_timer_.expires_after(std::chrono::milliseconds(config_.llm_timeout_ms));
    turn_timer_.async_wait([this, turn](const boost::system::error_code& e) {
        if (!e && !stopped_ && turn == turn_ && generating_) ModelResult(turn, "error", "model_timeout");
    });
    try {
        question_vision_enabled_ = !greeting && config_.vision_enabled && config_.faces_enabled;
        question_frame_.reset();
        question_image_ = {{"available", false}, {"attached", false},
            {"reason", greeting ? "greeting" : "disabled"}};
        if (question_vision_enabled_) {
            question_image_["reason"] = "no_fresh_frame";
            if (image && video_connected_ && image->epoch == video_epoch_) {
                const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - image->received_at).count();
                question_image_["age_ms_at_question"] = age;
                if (age >= 0 && age <= config_.vision_max_frame_age_ms) {
                    question_frame_ = std::move(image);
                    question_image_.update({{"available", true}, {"reason", "awaiting_tool"}, {"epoch", question_frame_->epoch},
                        {"width", question_frame_->width}, {"height", question_frame_->height}, {"bytes", question_frame_->bytes.size()}});
                } else question_image_["reason"] = "stale_frame";
            }
        }
        sink_("vision.snapshot", {{"turn_id", turn}, {"enabled", config_.vision_enabled}, {"image", question_image_}});
        (void)context_.Begin(turn, question_, DeviceSnapshot());
        RequestStep(!greeting && !robot_reply_ && !AvailableTools().empty());
    } catch (const std::exception&) { ModelResult(turn, "error", "model_start_failed"); }
}

nlohmann::json AgentRuntime::DeviceSnapshot() const {
    return {{"control_connected", connected_}, {"control_epoch", epoch_},
        {"video_connected", video_connected_}, {"video_epoch", video_epoch_},
        {"playback", idle_ ? "idle" : submitted_ ? (began_ ? "playing" : "pending") : "unknown"},
        {"requires_idle_confirmation", fence_ && !AutoRecovery()}, {"playback_recovery", recovery_stage_}, {"question_image", question_image_},
        {"robot", robot_ ? robot_->Snapshot() : nlohmann::json(nullptr)}, {"last_motion_result", last_motion_result_}};
}

std::vector<std::string> AgentRuntime::AvailableTools() {
    return flexiv::micoultra::AvailableTools(config_.enabled_tools, MakeToolContext());
}

void AgentRuntime::RequestStep(bool planning) {
    planning_ = planning;
    draft_.clear();
    // Query rounds, one terminal response, and at most one malformed-output repair.
    if (++steps_ > config_.tool_max_rounds + 2) { ModelResult(turn_, "error", "model_step_limit"); return; }
    const auto turn = turn_;
    try {
        const auto messages = context_.Continue(turn, DeviceSnapshot(), exchanges_);
        sink_("context.snapshot", context_.Snapshot());
        sink_("agent.step", {{"turn_id", turn}, {"step", steps_}, {"planning", planning}, {"tool_rounds", tool_rounds_}});
        model_.Generate(messages, [this, turn](const std::string& phase, const std::string& text) {
            if (!stopped_ && turn == turn_) ModelResult(turn, phase, text);
        }, (greeting_ || robot_reply_) ? nlohmann::json::array() : ToolSchemas(AvailableTools()), planning);
    } catch (const std::exception&) { ModelResult(turn, "error", "model_start_failed"); }
}

nlohmann::json AgentRuntime::ToolFacts() {
    (void)context_.Continue(turn_, DeviceSnapshot(), exchanges_);
    auto facts = context_.Snapshot().at("runtime_facts");
    const auto now = std::chrono::steady_clock::now();
    facts["face_observation"] = FaceSnapshot(latest_faces_ ? &*latest_faces_ : nullptr,
        video_connected_, video_epoch_, now);
    facts["connection_statistics"] = board_.Statistics();
    facts["camera_image"] = question_image_;
    facts["robot"] = robot_ ? robot_->Snapshot() : nlohmann::json(nullptr);
    facts["agent"] = {{"phase", phase_}, {"model_generating", generating_},
        {"waiting_for_question", waiting_}, {"queued_sentences", queue_.size()},
        {"speech_submitted", submitted_}, {"turn_id", turn_}, {"model_step", steps_},
        {"tool_calls_attempted", tool_calls_}, {"tool_call_limit", config_.tool_max_calls},
        {"tool_rounds", tool_rounds_}, {"tool_round_limit", config_.tool_max_rounds},
        {"llm_enabled", config_.llm_enabled}, {"model", config_.llm_model},
        {"uptime_ms", std::chrono::duration_cast<std::chrono::milliseconds>(now - started_).count()}};
    return facts;
}

nlohmann::json AgentRuntime::RequestMotion(MotionKind kind, const std::string& target) {
    nlohmann::json result = {{"ok", true}};
    const auto snapshot = robot_->Snapshot();
    const auto action = kind == MotionKind::Plan ? "plan" : "navigation";
    const auto& targets = snapshot.at(kind == MotionKind::Plan ? "plans" : "stations");
    if (snapshot.at("motion_reserved").get<bool>()) result = {{"ok", false}, {"error", "motion_busy"}};
    else if (std::find(targets.begin(), targets.end(), target) == targets.end())
        result = {{"ok", false}, {"error", "target_not_allowed"}};
    else if (pending_motion_) result = {{"ok", false}, {"error", "confirmation_already_pending"}};
    else {
        MotionRequest request{"mico-" + boost::uuids::to_string(boost::uuids::random_generator()()), target,
            kind == MotionKind::Plan ? MotionKind::Plan : MotionKind::Navigation,
            snapshot.at("rdk").at("epoch").get<std::uint64_t>(), snapshot.at("amr").at("epoch").get<std::uint64_t>()};
        pending_motion_ = PendingMotion{request, epoch_, std::chrono::steady_clock::now() + std::chrono::milliseconds(config_.confirmation_ms)};
        result["data"] = {{"state", "pending_confirmation"}, {"task_id", request.task_id}, {"target", target},
            {"kind", action}, {"mode", config_.robot_mode}, {"expires_in_ms", config_.confirmation_ms}, {"confirmation_phrase", "确认执行"}};
        sink_("robot.confirmation", result.at("data"));
    }
    return result;
}

ToolResult AgentRuntime::CameraImage() {
    nlohmann::json result = {{"ok", true}, {"data", question_image_}, {"source", "host_runtime"},
        {"observed_at", ToolFacts().at("observed_at")}};
    nlohmann::json content;
    if (question_frame_) {
        if (!question_image_.value("attached", false)) {
            const auto& bytes = question_frame_->bytes;
            std::string encoded(4 * ((bytes.size() + 2) / 3) + 1, '\0');
            const auto count = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(encoded.data()), bytes.data(), static_cast<int>(bytes.size()));
            if (count < 0) throw std::runtime_error("image_encoding_failed");
            encoded.resize(static_cast<std::size_t>(count));
            question_image_.update({{"attached", true}, {"reason", "tool_requested"}});
            result["data"] = question_image_;
            content = nlohmann::json::array({{{"type", "text"}, {"text", result.dump()}},
                {{"type", "image_url"}, {"image_url", {{"url", "data:image/jpeg;base64," + encoded}}}}});
            sink_("vision.snapshot", {{"turn_id", turn_}, {"enabled", question_vision_enabled_}, {"image", question_image_}});
        } else result["data"]["already_provided"] = true;
    }
    return {std::move(result), std::move(content)};
}

ToolContext AgentRuntime::MakeToolContext() {
    ToolContext context;
    const std::weak_ptr<int> lifetime = tool_lifetime_;
    const auto turn = turn_;
    auto current = [this, lifetime, turn] { return !lifetime.expired() && !stopped_ && turn == turn_ && generating_; };
    context.current = current;
    if (knowledge_ && knowledge_->Size()) {
        context.search_knowledge = [this, current](const std::string& query, ToolCompletion complete) {
            knowledge_->SearchAsync(io_, query, current, std::move(complete));
        };
    }
    if (!config_.weather_api_key.empty()) {
        context.weather = [io = &io_, config = config_, current](const auto& args, ToolCompletion complete) {
            QueryWeather(*io, config, args, current, std::move(complete));
        };
    }
    context.observed_at = ToolFacts().at("observed_at").get<std::string>();
    context.snapshot = [this, current] { return current() ? ToolFacts() : nlohmann::json::object(); };
    context.before_query = [this, current] {
        if (!current() || tool_notice_) return;
        tool_notice_ = true;
        queue_.push_back("我看看。");
        sink_("agent.notice", {{"turn_id", turn_}, {"text", "我看看。"}});
        Pump();
    };
    if (question_vision_enabled_) context.camera_image = [this, current] {
        return current() ? CameraImage() : ToolResult{{{"ok", false}, {"error", "tool_cancelled"}}, {}};
    };
    context.end_conversation = [this, current] {
        if (!current()) return nlohmann::json::object();
        end_after_playback_ = true; pending_motion_.reset(); watched_task_.clear(); pending_robot_notice_ = nullptr;
        return nlohmann::json{{"status", "scheduled"}, {"after", "farewell_playback_completed"}};
    };
    if (robot_) {
        context.robot.snapshot = [this, current] { return current() ? robot_->Snapshot() : nlohmann::json::object(); };
        context.robot.request_motion = [this, current](MotionKind kind, const std::string& target) {
            return current() ? RequestMotion(kind, target) : nlohmann::json{{"ok", false}, {"error", "tool_cancelled"}};
        };
        context.robot.stop = [this, current] {
            if (!current()) return nlohmann::json{{"ok", false}, {"error", "tool_cancelled"}};
            pending_motion_.reset(); return robot_->RequestStop();
        };
    }
    return context;
}

struct AgentRuntime::ToolBatch {
    std::uint64_t turn;
    nlohmann::json calls, messages;
    std::size_t next = 0;
};

void AgentRuntime::RunTools(const nlohmann::json& calls) {
    if (!planning_ || tool_batch_ || tool_rounds_ >= config_.tool_max_rounds) {
        ModelResult(turn_, "error", "tool_round_limit"); return;
    }
    ++tool_rounds_;
    tool_batch_ = std::make_shared<ToolBatch>(ToolBatch{turn_, calls,
        nlohmann::json::array({{{"role", "assistant"}, {"content", ""}, {"tool_calls", calls}}}), 0});
    RunNextTool(tool_batch_);
}

void AgentRuntime::RunNextTool(std::shared_ptr<ToolBatch> batch) {
    if (stopped_ || !generating_ || batch != tool_batch_ || batch->turn != turn_) return;
    if (batch->next == batch->calls.size()) {
        for (const auto& message : batch->messages) exchanges_.push_back(message);
        tool_batch_.reset();
        RequestStep(!end_after_playback_ && tool_calls_ < config_.tool_max_calls && tool_rounds_ < config_.tool_max_rounds);
        return;
    }
    const auto& call = batch->calls.at(batch->next);
    const auto name = call.at("function").at("name").get<std::string>();
    const auto id = call.at("id").get<std::string>();
    const std::weak_ptr<int> lifetime = tool_lifetime_;
    auto complete = [this, executor = io_.get_executor(), lifetime, batch, name, id](ToolResult result) mutable {
        boost::asio::post(executor, [this, lifetime, batch, name, id, result = std::move(result)]() mutable {
            if (lifetime.expired() || stopped_ || !generating_ || batch != tool_batch_ || batch->turn != turn_) return;
            sink_("tool.result", {{"turn_id", turn_}, {"step", steps_}, {"call_id", id}, {"name", name}, {"result", result.result}});
            auto content = result.content.is_null() ? nlohmann::json(result.result.dump()) : std::move(result.content);
            batch->messages.push_back({{"role", "tool"}, {"tool_call_id", id}, {"content", std::move(content)}});
            ++batch->next;
            RunNextTool(batch);
        });
    };
    auto context = MakeToolContext();
    if (tool_calls_ >= config_.tool_max_calls) {
        complete({{{"ok", false}, {"error", "tool_budget_exhausted"}, {"source", "host_runtime"}, {"observed_at", context.observed_at}}, {}});
        return;
    }
    ++tool_calls_;
    sink_("tool.started", {{"turn_id", turn_}, {"step", steps_}, {"call_id", id}, {"name", name}});
    ExecuteTool(AvailableTools(), name, call.at("function").at("arguments").get<std::string>(), std::move(context), std::move(complete));
}

void AgentRuntime::ModelResult(std::uint64_t turn, const std::string& phase, const std::string& text) {
    if (turn != turn_ || !generating_) return;
    if (phase == "timing") {
        auto fields = nlohmann::json::parse(text);
        fields["turn_id"] = turn_; fields["step"] = steps_;
        sink_("model.timing", std::move(fields));
        return;
    }
    if (phase == "error") {
        Cancel(true); Emit("error", text); return;
    }
    if (phase == "tools") {
        try { RunTools(nlohmann::json::parse(text)); }
        catch (const std::exception&) { ModelResult(turn, "error", "tool_step_failed"); }
        return;
    }
    if (phase == "delta") {
        if (draft_.size() + text.size() > 32768) { ModelResult(turn, "error", "answer_limit"); return; }
        draft_ += text;
        if (Structured(draft_)) {
            // Withhold malformed output for repair only before any answer was published.
            if (!answer_.empty()) ModelResult(turn, "error", "unspoken_structured_output");
            return;
        }
        answer_ += text; buffer_ += text;
        Split(false);
        if (turn != turn_) return;
        sink_("model.delta", {{"turn_id", turn_}, {"text", text}});
    }
    if (phase == "done" && Structured(draft_)) {
        if (greeting_ || config_.enabled_tools.empty() || repaired_ || !answer_.empty()) {
            ModelResult(turn, "error", "unspoken_structured_output"); return;
        }
        repaired_ = true;
        exchanges_.push_back({{"role", "system"}, {"content",
            "The previous output was invalid. Use only native tool_calls for available functions when tools are allowed. "
            "Never write tool_call, function=, XML, JSON or tool names as a spoken answer. "
            "When tools are disabled, give a plain-language final answer based on actual results; say when a fact is unavailable."}});
        sink_("model.repair", {{"turn_id", turn_}, {"reason", "textual_tool_markup"}});
        RequestStep(planning_);
        return;
    }
    if (phase == "done") {
        if (Normalize(answer_).empty()) { Cancel(true); Emit("error", "model_empty_answer"); return; }
        generating_ = false; done_ = true;
        turn_timer_.cancel();
        Split(true);
        if (turn != turn_) return;
        sink_("model.done", {{"turn_id", turn_}, {"text", answer_}});
        Emit(phase_, "model_completed");
    }
    Pump();
}

void AgentRuntime::Split(bool final) {
    // Cut only at complete sentence punctuation; do not split decimals, names or code blocks.
    if (Structured(buffer_)) {
        Cancel(true); Emit("error", "unspoken_structured_output"); return;
    }
    for (;;) {
        std::size_t end = std::string::npos;
        for (const auto& mark : {"。", "！", "？", "\n", "! ", "? ", ". "}) {
            const auto pos = buffer_.find(mark);
            if (pos != std::string::npos && (end == std::string::npos || pos + std::string(mark).size() < end))
                end = pos + std::string(mark).size();
        }
        if (end == std::string::npos) {
            if (!final || buffer_.empty()) break;
            end = buffer_.size();
        }
        auto sentence = buffer_.substr(0, end); buffer_.erase(0, end);
        if (Normalize(sentence).empty()) continue;
        if (queue_.size() >= 32 || sentence.size() > 4000) { Cancel(true); Emit("error", "speech_queue_limit"); return; }
        queue_.push_back(std::move(sentence));
    }
}

void AgentRuntime::PlaybackUnknown(const std::string& reason) {
    tool_lifetime_.reset(); tool_batch_.reset();
    waiting_ = false;
    wake_timer_.cancel();
    context_.Finish(turn_, "", false);
    playback_timer_.cancel(); ++play_serial_;
    idle_ = submitted_ = began_ = false; fence_ = true; replace_next_ = false;
    queue_.clear(); buffer_.clear();
    model_.Cancel(); turn_timer_.cancel(); generating_ = done_ = false;
    Emit("error", reason);
    if (AutoRecovery() && connected_ && recovery_stage_ == "inactive") {
        recovery_attempt_ = 0;
        BeginRecovery();
    }
}

bool AgentRuntime::AutoRecovery() const {
    return config_.llm_enabled && config_.tts_recovery == "reset";
}

void AgentRuntime::BeginRecovery() {
    if (stopped_ || !connected_) return;
    Cancel(false);
    recovery_timer_.cancel(); recovery_query_timer_.cancel();
    latest_faces_.reset(); latest_image_.reset();
    idle_ = false; fence_ = true;
    recovery_stage_ = "reset_ack";
    ++recovery_attempt_;
    Emit("idle", "playback_recovering");
    try { recovery_command_ = board_.ResetSpeechEngine(); }
    catch (const std::exception&) { RecoveryFailed(); return; }
    const auto serial = play_serial_, epoch = epoch_;
    recovery_timer_.expires_after(std::chrono::seconds(10));
    recovery_timer_.async_wait([this, serial, epoch](const boost::system::error_code& error) {
        if (!error && !stopped_ && connected_ && serial == play_serial_ && epoch == epoch_ && recovery_stage_ != "inactive") RecoveryFailed();
    });
}

void AgentRuntime::RecoveryFailed() {
    ++play_serial_;
    recovery_timer_.cancel(); recovery_query_timer_.cancel();
    recovery_stage_ = "retrying";
    Emit("error", "playback_recovery_retrying");
    // At most three resets per batch; unavailable firmware is retried at a bounded rate.
    const auto delay = recovery_attempt_ < 3 ? 1 : 30;
    if (recovery_attempt_ >= 3) {
        recovery_stage_ = "failed"; recovery_attempt_ = 0;
        Emit("error", "playback_recovery_failed");
    }
    recovery_timer_.expires_after(std::chrono::seconds(delay));
    const auto serial = play_serial_, epoch = epoch_;
    recovery_timer_.async_wait([this, serial, epoch](const boost::system::error_code& error) {
        if (!error && !stopped_ && connected_ && serial == play_serial_ && epoch == epoch_ &&
            (recovery_stage_ == "retrying" || recovery_stage_ == "failed")) BeginRecovery();
    });
}

void AgentRuntime::QueryRecoveryState() {
    recovery_stage_ = "query_ack";
    try { recovery_command_ = board_.QueryEngineState(); }
    catch (const std::exception&) { RecoveryFailed(); }
}

void AgentRuntime::OnCommandAck(const CommandAckEvent& event) {
    if (stopped_ || !AutoRecovery() || !connected_ || event.epoch != epoch_ || event.command_id != recovery_command_) return;
    // ACK gates the next command only; engine READY, after recreation, gates readiness.
    if (recovery_stage_ == "reset_ack") QueryRecoveryState();
    else if (recovery_stage_ == "query_ack") recovery_stage_ = "state";
}

void AgentRuntime::OnEngineState(const EngineStateEvent& event) {
    if (stopped_ || !AutoRecovery() || !connected_ || event.epoch != epoch_ || recovery_stage_ != "state") return;
    if (event.state != 2 && event.state != 3) {
        recovery_stage_ = "query_wait";
        const auto serial = play_serial_, epoch = epoch_;
        recovery_query_timer_.expires_after(std::chrono::milliseconds(250));
        recovery_query_timer_.async_wait([this, serial, epoch](const boost::system::error_code& error) {
            if (!error && !stopped_ && connected_ && serial == play_serial_ && epoch == epoch_ &&
                recovery_stage_ == "query_wait") QueryRecoveryState();
        });
        return;
    }
    // Reset synchronously destroys the old SDK player on the supported vendor build.
    // Interaction READY is meaningful here only after reset and the ordered state query.
    recovery_stage_ = "draining";
    const auto serial = play_serial_, epoch = epoch_;
    recovery_query_timer_.expires_after(std::chrono::milliseconds(200));
    recovery_query_timer_.async_wait([this, serial, epoch](const boost::system::error_code& error) {
        if (error || stopped_ || !connected_ || serial != play_serial_ || epoch != epoch_ || recovery_stage_ != "draining") return;
        recovery_timer_.cancel();
        ++play_serial_;
        recovery_stage_ = "inactive"; recovery_attempt_ = 0;
        recovery_command_ = 0; idle_ = true; fence_ = false;
        Emit("idle", "playback_recovered");
    });
}

void AgentRuntime::Pump() {
    if (stopped_ || !connected_) return;
    if (!queue_.empty() && !submitted_) {
        if ((!idle_ && !replace_next_) || fence_) { Emit("thinking", "playback_unknown"); return; }
        auto sentence = std::move(queue_.front()); queue_.pop_front();
        submitted_ = true; idle_ = false; began_ = false;
        try {
            const auto spoken = SpeechText(sentence);
            const auto id = board_.Speak(spoken);
            sink_("speech.submitted", {{"turn_id", turn_}, {"command_id", id}, {"text", spoken}});
        }
        catch (const std::exception&) { PlaybackUnknown("speech_submit_failed"); return; }
        const auto serial = ++play_serial_;
        playback_timer_.expires_after(std::chrono::seconds(10));
        playback_timer_.async_wait([this, serial](const boost::system::error_code& e) {
            if (!e && !stopped_ && serial == play_serial_) PlaybackUnknown("playback_begin_timeout");
        });
        Emit("thinking", "speech_submitted");
    } else if (done_ && queue_.empty() && !submitted_) {
        context_.Finish(turn_, answer_, true);
        const bool was_greeting = greeting_;
        done_ = greeting_ = false;
        question_frame_.reset(); exchanges_.clear();
        answer_.clear(); question_.clear();
        if (end_after_playback_) {
            end_after_playback_ = false;
            waiting_ = false; wake_timer_.cancel();
            Emit("idle", "conversation_ended");
        } else if (!pending_robot_notice_.is_null()) {
            last_motion_result_ = pending_robot_notice_; pending_robot_notice_ = nullptr;
            StartModel("请简短说明刚才任务的真实结果。", false, {}, true);
        } else WaitForQuestion(was_greeting ? "greeting_completed" : "answer_completed");
    }
}

void AgentRuntime::OnConnection(const ConnectionEvent& event) {
    if (stopped_) return;
    if (event.channel == "faces") {
        if (!event.ready || video_epoch_ != event.epoch) latest_faces_.reset();
        if (latest_image_ && (latest_image_->epoch < event.epoch || (!event.ready && latest_image_->epoch == event.epoch)))
            latest_image_.reset();
        video_connected_ = event.ready; video_epoch_ = event.epoch; return;
    }
    if (event.channel != "control") return;
    if (epoch_ != event.epoch || !event.ready) {
        recovery_timer_.cancel(); recovery_query_timer_.cancel();
        recovery_stage_ = "inactive"; recovery_command_ = 0; recovery_attempt_ = 0;
        connected_ = false; Cancel(false); idle_ = false; fence_ = true; replace_next_ = false;
    }
    epoch_ = event.epoch; connected_ = event.ready;
    Emit("idle", connected_ ? "connected_playback_unknown" : "control_disconnected");
    if (connected_ && AutoRecovery()) BeginRecovery();
}

void AgentRuntime::OnImage(const ImageFrame& event) {
    if (stopped_ || !config_.vision_enabled || event.epoch < video_epoch_) return;
    // Do not reuse an older frame when the latest payload is unsupported or too large.
    latest_image_.reset();
    if (event.format != 1 || event.width <= 0 || event.height <= 0 || event.bytes.size() < 4 ||
        event.bytes.size() > static_cast<std::size_t>(config_.vision_max_image_bytes) ||
        event.bytes[0] != 0xff || event.bytes[1] != 0xd8 ||
        event.bytes[event.bytes.size() - 2] != 0xff || event.bytes.back() != 0xd9) return;
    latest_image_ = std::make_shared<ImageFrame>(event);
}

std::shared_ptr<const ImageFrame> AgentRuntime::QuestionImage() const {
    return config_.vision_enabled ? latest_image_ : nullptr;
}

void AgentRuntime::OnFaces(const FaceFrame& event) {
    if (!stopped_ && video_connected_ && event.epoch == video_epoch_ &&
        (!latest_faces_ || event.received_at >= latest_faces_->received_at)) latest_faces_ = event;
}

void AgentRuntime::OnPlayback(const PlaybackEvent& event) {
    if (stopped_ || event.epoch != epoch_ || !connected_) return;
    if (AutoRecovery() && recovery_stage_ != "inactive") {
        if (recovery_stage_ == "draining") RecoveryFailed();
        return;
    }
    // Cancelled playback may finish while the replacement model is still generating.
    // Only a BEGIN after replacement submission can activate its completion handling.
    if (replace_next_ && (!submitted_ || event.status != 1)) return;
    if (fence_) {
        Emit(phase_, "unattributed_playback_event");
        if (AutoRecovery() && event.status == 5) { recovery_attempt_ = 0; BeginRecovery(); }
        return;
    }
    if (!submitted_) { PlaybackUnknown("external_playback_event"); return; }
    if (event.status == 1) {
        if (began_) { PlaybackUnknown("overlapping_playback"); return; }
        began_ = true; replace_next_ = false;
        const auto serial = ++play_serial_;
        playback_timer_.expires_after(std::chrono::seconds(120));
        playback_timer_.async_wait([this, serial](const boost::system::error_code& e) {
            if (!e && !stopped_ && serial == play_serial_) PlaybackUnknown("playback_end_timeout");
        });
        Emit("speaking", "playback_begin");
    } else if (event.status == 5 && began_) {
        playback_timer_.cancel(); ++play_serial_;
        submitted_ = began_ = false; idle_ = true;
        if (generating_ && queue_.empty()) Emit("thinking", "waiting_for_model");
        // Defer the next submit until already queued board events have been consumed.
        const auto turn = turn_;
        boost::asio::post(io_, [this, turn] { if (!stopped_ && turn == turn_) Pump(); });
    } else if (event.status == 2 || event.status == 3 || event.status == 4) {
        if (!began_) PlaybackUnknown("playback_order_unknown");
    } else PlaybackUnknown("playback_order_unknown");
}

void AgentRuntime::OnRobotTask(const nlohmann::json& task) {
    if (stopped_) return;
    const auto actual = task.value("state", "");
    if (actual == "running" || actual == "paused") task_started_ = true;
    if (actual == "failed" || actual == "unknown") task_presentation_ = "error";
    else if (actual == "succeeded" || actual == "cancelled") {
        task_started_ = false; task_presentation_ = "idle";
    } else if (actual == "accepted" || actual == "preparing" || actual == "accepted_by_device") {
        task_started_ = false; task_presentation_ = "idle";
    } else if (task_started_ && task_presentation_ != "error") task_presentation_ = "working";
    UpdatePresentation();
    if (stopped_ || watched_task_.empty() || task.value("task_id", "") != watched_task_) return;
    const auto status = task.value("state", "");
    if (status != "succeeded" && status != "failed" && status != "cancelled" && status != "unknown") return;
    watched_task_.clear();
    if (generating_ || submitted_ || done_) pending_robot_notice_ = task;
    else if (waiting_) {
        last_motion_result_ = task;
        StartModel("请简短说明刚才任务的真实结果。", false, {}, true);
    }
}

void AgentRuntime::OnTts(const TtsEvent& event) {
    if (stopped_) return;
    if (AutoRecovery() && recovery_stage_ != "inactive") return;
    if (event.error != 0) PlaybackUnknown("synthesis_failed");
}

nlohmann::json AgentRuntime::Command(const std::string& action, const std::string& text) {
    if (action == "speak" && AutoRecovery() && recovery_stage_ != "inactive")
        throw std::invalid_argument("playback recovery is in progress");
    if (action == "confirm_idle") {
        if (AutoRecovery()) throw std::invalid_argument("automatic playback recovery is enabled");
        if (!connected_ || generating_ || submitted_) throw std::invalid_argument("cannot confirm idle while busy");
        context_.Finish(turn_, "", false);
        queue_.clear(); buffer_.clear(); done_ = false;
        idle_ = true; fence_ = false; Emit(waiting_ ? "listening" : "idle", "operator_confirmed_idle");
        return {{"command_id", 0}};
    }
    replace_next_ = false;
    const bool needed_stop = submitted_ || !idle_;
    Cancel(true);
    if (action == "stop") {
        if (!needed_stop) board_.StopSpeech();
        Emit("idle", "manual_stop");
        if (AutoRecovery() && fence_) { recovery_attempt_ = 0; BeginRecovery(); }
        return {{"command_id", 0}}; }
    if (action != "speak") throw std::invalid_argument("unknown command");
    const auto id = board_.Speak(text);
    idle_ = false; fence_ = true;
    Emit("idle", "manual_speech");
    return {{"command_id", id}};
}

void AgentRuntime::Stop() {
    if (stopped_) return;
    Cancel(false); stopped_ = true;
    recovery_timer_.cancel(); recovery_query_timer_.cancel();
}

}  // namespace flexiv::micoultra
