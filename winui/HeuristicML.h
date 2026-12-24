#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <array>
#include <algorithm>
#include <memory>
#include <mutex>
#include <fstream>
#include <iterator>
#include <onnxruntime_cxx_api.h>
#include "HeuristicFeatures.h"
#include "UserData.h"

namespace HeuristicML
{
    inline constexpr size_t kTensorRank = 2;   // 输入张量 rank（batch × feature）

    // 从 StaticML/popup_models.json 里提取 "version" 字段（纯 ASCII，够用，不引入 JSON 库）。
    inline std::wstring ReadModelVersion(std::wstring const& jsonPath)
    {
        std::ifstream f(jsonPath, std::ios::binary);
        if (!f) return {};
        std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        auto p = s.find("\"version\"");
        if (p == std::string::npos) return {};
        auto c = s.find(':', p);
        if (c == std::string::npos) return {};
        auto q1 = s.find('"', c);
        if (q1 == std::string::npos) return {};
        auto q2 = s.find('"', q1 + 1);
        if (q2 == std::string::npos) return {};
        std::string v = s.substr(q1 + 1, q2 - q1 - 1);
        return std::wstring(v.begin(), v.end());
    }

    // 模型目录统一在数据目录（与日志/规则同处）；首次调用时由 UserData 从程序目录复制一份
    inline std::wstring ActiveModelDirectory()
    {
        return UserData::ModelDirectory();
    }

    // 只读 popup_models.json 的版本号，不加载 ONNX（供设置页展示）。
    inline std::wstring StaticModelVersion()
    {
        auto dir = ActiveModelDirectory();
        return dir.empty() ? std::wstring{} : ReadModelVersion(dir + L"\\popup_models.json");
    }

    // ONNX 静态 ML 引擎：持有 rf/lr 两个会话；未加载（缺模型、维度不符、加载异常）即禁用 ML。
    struct MLEngine {
        std::unique_ptr<Ort::Env> env;
        std::unique_ptr<Ort::Session> sessionRf;
        std::unique_ptr<Ort::Session> sessionLr;
        bool m_warned = false;
        std::wstring m_version;   // 来自 StaticML/popup_models.json，用于展示/日志

        mutable std::recursive_mutex mutex;
        bool Ready() const {
            std::lock_guard lock(mutex);
            return sessionRf && sessionLr;
        }

        // 模型文件更新后重载：重置会话并重新 Init。
        void Reload() {
            std::lock_guard lock(mutex);
            sessionRf.reset();
            sessionLr.reset();
            m_version.clear();
            Init();
        }

        void WarnOnce(const wchar_t* msg) {
            if (m_warned) return;
            m_warned = true;
            ::OutputDebugStringW(msg);
            ::OutputDebugStringW(L"\n");
        }

        // 从 StaticML 加载 popup_rf.onnx / popup_lr.onnx 并校验输入维度为 kFeatureCount（27）；失败则告警并禁用 ML。
        bool Init() {
            std::lock_guard lock(mutex);
            if (sessionRf || sessionLr) return true;

            const OrtApiBase* base = OrtGetApiBase();
            if (!base || !base->GetApi(ORT_API_VERSION)) {
                WarnOnce(L"ONNX Runtime 不可用或与编译头文件版本不匹配，\n静态ML启发已禁用请重新下载");
                return false;
            }

            if (!env) env = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "PopKillerML");

            std::wstring const dir = ActiveModelDirectory();
            if (dir.empty()) {
                WarnOnce(L"数据目录不可用，静态ML启发已禁用。");
                return false;
            }

            std::wstring rfPath = dir + L"\\popup_rf.onnx";
            std::wstring lrPath = dir + L"\\popup_lr.onnx";
            if (::GetFileAttributesW(rfPath.c_str()) == INVALID_FILE_ATTRIBUTES ||
                ::GetFileAttributesW(lrPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
                std::wstring msg = L"ML 模型文件缺失，静态ML启发已禁用：\n" + rfPath + L"\n" + lrPath;
                WarnOnce(msg.c_str());
                return false;
            }

            Ort::SessionOptions opts;
            opts.SetIntraOpNumThreads(1);
            opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
            try {
                sessionRf = std::make_unique<Ort::Session>(*env, rfPath.c_str(), opts);
                sessionLr = std::make_unique<Ort::Session>(*env, lrPath.c_str(), opts);

                // 模型输入维度必须与 kFeatureCount 一致，否则禁用（避免形状不匹配静默失败）
                auto shape = sessionRf->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
                auto lrShape = sessionLr->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
                if (shape.size() != kTensorRank || shape[1] != static_cast<int64_t>(kFeatureCount) ||
                    lrShape.size() != kTensorRank || lrShape[1] != static_cast<int64_t>(kFeatureCount)) {
                    sessionRf.reset();
                    sessionLr.reset();
                    WarnOnce(L"ML 模型特征维度与当前版本不一致，请重新训练/更新模型；静态ML启发已禁用。");
                    return false;
                }
                m_version = ReadModelVersion(dir + L"\\popup_models.json");
                if (!m_version.empty()) {
                    std::wstring vmsg = L"[PopKiller] ML 模型版本: " + m_version;
                    ::OutputDebugStringW(vmsg.c_str());
                    ::OutputDebugStringW(L"\n");
                }
                m_warned = false;
                return true;
            }
            catch (...) {
                sessionRf.reset();
                sessionLr.reset();
                WarnOnce(L"ML 模型加载异常，静态ML启发已禁用。");
                return false;
            }
        }

        // 单模型推理：输入 27 维特征，输出该模型 label==1 的判定（异常按 false 处理）。
        bool RunSession(Ort::Session* session, const std::array<float, kFeatureCount>& features) {
            try {
                auto inAlloc = session->GetInputNameAllocated(0, Ort::AllocatorWithDefaultOptions());
                auto outAlloc = session->GetOutputNameAllocated(0, Ort::AllocatorWithDefaultOptions());
                const char* inputName = inAlloc.get();
                const char* outputName = outAlloc.get();

                Ort::MemoryInfo info("Cpu", OrtDeviceAllocator, 0, OrtMemTypeDefault);
                auto inputTensor = Ort::Value::CreateTensor<float>(
                    info, const_cast<float*>(features.data()), kFeatureCount,
                    std::array<int64_t, 2>{1, static_cast<int64_t>(kFeatureCount)}.data(), kTensorRank);

                auto outputTensors = session->Run(
                    Ort::RunOptions{ nullptr },
                    &inputName, &inputTensor, 1,
                    &outputName, 1);

                auto labelTensor = outputTensors.front().GetTensorData<int64_t>();
                return labelTensor[0] == 1;
            }
            catch (...) {
                return false;
            }
        }

        // 组装 27 维特征（下标契约见上方 enum）交 rf、lr 两模型推理，二者都为 1 才返回 true；未加载则返回 false。
        bool Predict(HWND hwnd, DWORD evTime, DWORD prevForegroundPid = 0) {
            std::lock_guard lock(mutex);
            if (!sessionRf || !sessionLr) return false;

            auto features = ExtractFeatures(hwnd, evTime, prevForegroundPid);
            bool rf_pred = RunSession(sessionRf.get(), features);
            bool lr_pred = RunSession(sessionLr.get(), features);

            return rf_pred && lr_pred;
        }
    };

    inline MLEngine& GetInstance() {
        static MLEngine instance;
        return instance;
    }
}