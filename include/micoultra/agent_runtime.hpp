#pragma once

#include <deque>
#include <functional>
#include <utility>
#include <boost/asio.hpp>
#include "micoultra/aiui_client.hpp"
#include "micoultra/model_client.hpp"
#include "micoultra/conversation_context.hpp"
#include "micoultra/robot_executor.hpp"
#include "micoultra/display_client.hpp"

namespace flexiv::micoultra {

class KnowledgeBase;
struct ToolContext;
struct ToolResult;

/// Dialogue and sentence playback on the shared I/O executor, never on the web server.
class AgentRuntime {
  public:
    using Sink = std::function<void(const char*, nlohmann::json)>;
    AgentRuntime(boost::asio::io_context& io, const Config& config, AiuiClient& board,
                 ModelClient& model, Sink sink, RobotExecutor* robot = nullptr, KnowledgeBase* knowledge = nullptr,
                 std::function<void(Presentation)> display = {});
    /// Accept copied events after dispatcher delivery, not inside a nested dispatch.
    void OnAsr(const AsrResult& event, std::shared_ptr<const ImageFrame> image = {});
    void OnConnection(const ConnectionEvent& event);
    void OnPlayback(const PlaybackEvent& event);
    void OnCommandAck(const CommandAckEvent& event);
    void OnEngineState(const EngineStateEvent& event);
    void OnTts(const TtsEvent& event);
    /// Observe executor results independently of cancelled dialogue turns.
    void OnRobotTask(const nlohmann::json& task);
    /// Keep only the latest metadata from the current video connection.
    void OnFaces(const FaceFrame& event);
    /// Copy at most one bounded JPEG on the I/O thread; emits no events during dispatcher delivery.
    void OnImage(const ImageFrame& event);
    /// Freeze the latest image pointer at ASR receipt, before posting dialogue work.
    std::shared_ptr<const ImageFrame> QuestionImage() const;
    /// Manual speech cancels dialogue; confirm_idle is an operator observation, not an ACK.
    nlohmann::json Command(const std::string& action, const std::string& text);
    /// Cancel timers, model and old turns before releasing the I/O work guard.
    void Stop();
  private:
    void UpdatePresentation(const std::string& reason = "agent_facts");
    std::function<void(Presentation)> display_;
    std::string task_presentation_ = "idle";
    bool task_started_ = false;
    void Cancel(bool stop_audio);
    void CancelForReply();
    void Emit(const std::string& phase, const std::string& reason = "");
    void ModelResult(std::uint64_t turn, const std::string& phase, const std::string& text);
    void Split(bool final);
    void Pump();
    void PlaybackUnknown(const std::string& reason);
    bool AutoRecovery() const;
    void BeginRecovery();
    void QueryRecoveryState();
    void RecoveryFailed();
    void WaitForQuestion(const std::string& reason = "wake_detected");
    void StartModel(const std::string& question, bool greeting, std::shared_ptr<const ImageFrame> image = {}, bool robot_reply = false);
    bool Wake(const std::string& text) const;
    nlohmann::json DeviceSnapshot() const;
    void RequestStep(bool planning);
    void RunTools(const nlohmann::json& calls);
    std::vector<std::string> AvailableTools();
    ToolContext MakeToolContext();
    nlohmann::json ToolFacts();
    nlohmann::json RequestMotion(MotionKind kind, const std::string& target);
    ToolResult CameraImage();
    struct ToolBatch;
    void RunNextTool(std::shared_ptr<ToolBatch> batch);
    std::shared_ptr<ToolBatch> tool_batch_;
    std::shared_ptr<int> tool_lifetime_;


    boost::asio::io_context& io_;
    Config config_;
    AiuiClient& board_;
    ModelClient& model_;
    Sink sink_;
    RobotExecutor* robot_ = nullptr;
    KnowledgeBase* knowledge_ = nullptr;
    struct PendingMotion {
        MotionRequest request;
        std::uint64_t control_epoch;
        std::chrono::steady_clock::time_point expires;
    };
    std::optional<PendingMotion> pending_motion_;
    bool robot_reply_ = false;
    nlohmann::json last_motion_result_ = nullptr;
    std::string watched_task_;
    nlohmann::json pending_robot_notice_ = nullptr;
    boost::asio::steady_timer wake_timer_, playback_timer_, turn_timer_, recovery_timer_, recovery_query_timer_;
    std::string recovery_stage_ = "inactive";
    std::uint16_t recovery_command_ = 0;
    unsigned recovery_attempt_ = 0;
    std::uint64_t turn_ = 0, epoch_ = 0, play_serial_ = 0;
    bool connected_ = false, stopped_ = false, waiting_ = false, generating_ = false;
    bool idle_ = false, submitted_ = false, began_ = false, done_ = false;
    bool fence_ = false, greeting_ = false;
    bool replace_next_ = false;
    bool end_after_playback_ = false;
    std::string buffer_, answer_, question_, phase_ = "idle";
    std::deque<std::string> queue_;
    ConversationContext context_;
    nlohmann::json exchanges_ = nlohmann::json::array();
    bool planning_ = false, video_connected_ = false;
    std::uint64_t video_epoch_ = 0;
    int tool_calls_ = 0, steps_ = 0, tool_rounds_ = 0;
    bool tool_notice_ = false, repaired_ = false;
    std::string draft_;
    std::optional<FaceFrame> latest_faces_;
    std::shared_ptr<const ImageFrame> latest_image_, question_frame_;
    bool question_vision_enabled_ = false;
    nlohmann::json question_image_ = {{"attached", false}, {"reason", "not_requested"}};
    std::chrono::steady_clock::time_point started_ = std::chrono::steady_clock::now();

};

}  // namespace flexiv::micoultra
