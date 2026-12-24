#pragma once
#include "EmbeddedModels.h"
#include "HeuristicFeatures.h"

namespace HeuristicML
{
    static_assert(kFeatureCount == EmbeddedModels::FeatureCount);

    struct EmbeddedEngine
    {
        bool Ready() const { return true; }
        bool Init() const { return true; }

        bool Predict(HWND hwnd, DWORD eventTime, DWORD previousForegroundPid) const
        {
            return EmbeddedModels::Predict(ExtractFeatures(hwnd, eventTime, previousForegroundPid));
        }
    };

    inline EmbeddedEngine& GetInstance()
    {
        static EmbeddedEngine engine;
        return engine;
    }
}
